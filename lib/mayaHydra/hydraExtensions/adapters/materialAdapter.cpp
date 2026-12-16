//
// Copyright 2019 Luma Pictures
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//
// Copyright 2023 Autodesk, Inc. All rights reserved.
//
#include "materialAdapter.h"

#include <mayaHydraLib/adapters/mhDirtyNotifier.h>

#include <mayaHydraLib/adapters/adapterRegistry.h>
#include <mayaHydraLib/adapters/materialNetworkConverter.h>
#include <mayaHydraLib/adapters/mayaAttrs.h>
#include <mayaHydraLib/adapters/tokens.h>
#include <mayaHydraLib/mayaUtils.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>

#include <flowViewport/API/fvpMaterialCreationInterface.h>

#include <pxr/base/tf/stl.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/material.h>
#include <pxr/imaging/hd/changeTracker.h>
#include <pxr/pxr.h>
#include <pxr/usd/sdf/types.h>
#include <pxr/usd/usd/prim.h>
#include <pxr/usd/usd/stage.h>
#ifdef WANT_MATERIALX_BUILD
#include <pxr/imaging/hdMtlx/hdMtlx.h>
#include <pxr/usd/usdMtlx/reader.h>
#include <pxr/usd/usdMtlx/utils.h>
#endif
#include <pxr/usd/usdShade/material.h>
#include <pxr/usdImaging/usdImaging/materialParamUtils.h>
#include <pxr/usdImaging/usdImaging/tokens.h>

#include <maya/MDagPath.h>
#include <maya/MFnAttribute.h>
#include <maya/MNodeMessage.h>
#include <maya/MObjectHandle.h>
#include <maya/MPlug.h>
#include <maya/MPlugArray.h>

#include <ufe/attributes.h>
#include <ufe/attributesNotification.h>
#include <ufe/observer.h>
#include <ufe/path.h>
#include <ufe/pathString.h>
#include <ufeExtensions/Global.h>

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef WANT_MATERIALX_BUILD
#include <MaterialXCore/Document.h>
#include <MaterialXFormat/File.h>
#include <MaterialXFormat/XmlIo.h>
#endif

PXR_NAMESPACE_OPEN_SCOPE

class MayaHydraShadingEngineAdapter;

namespace {

TF_DEFINE_PRIVATE_TOKENS(
    _tokens,
    (mtlx)
    ((mtlxSurface, "mtlx:surface"))
    (surface)
    (GLSLShader)
    (MaterialXSurfaceShader)
    // LookdevX MaterialXSurfaceShader attributes: the MaterialX stack shape it reads its
    // document from, and the UFE path of its surface material in that stack.
    (stack)
    (up)
);

const VtValue       _emptyValue;
const TfToken       _emptyToken;
const TfTokenVector _stSamplerCoords = { TfToken("st") };

#ifdef WANT_MATERIALX_BUILD
// Collect the node-definition identifiers referenced by 'doc' (including inside
// nodegraphs) that UsdMtlxRead cannot resolve: not in the document itself, nor in
// the MaterialX libraries UsdMtlxRead falls back to. Documents usually reference
// library definitions (e.g. ND_surfacematerial) without including them.
void _CollectUnresolvedNodeDefs(const MaterialX::DocumentPtr& doc, std::set<std::string>& out)
{
    // The same cached library document UsdMtlxRead uses.
    const MaterialX::ConstDocumentPtr libraries = UsdMtlxGetDocument("");

    std::vector<MaterialX::NodePtr> nodes = doc->getNodes();
    for (const auto& nodeGraph : doc->getNodeGraphs()) {
        const auto graphNodes = nodeGraph->getNodes();
        nodes.insert(nodes.end(), graphNodes.begin(), graphNodes.end());
    }
    for (const auto& node : nodes) {
        if (node && !node->getNodeDef()) {
            const std::string def = node->getNodeDefString();
            if (!def.empty() && !(libraries && libraries->getNodeDef(def))) {
                out.insert(def);
            }
        }
    }
}

// LookDevX uses geomcolor index 0 for the Maya vertex color stream
// but Hydra doesn't support MaterialX's geomcolor so we replace it here 
// by geompropvalue 'vertexColor', which will be picked by Hydra as
// primvar 'vertexColor' that we publish for meshes that have the vertex color stream.
void _FixVertexColorReference(const MaterialX::DocumentPtr& doc)
{
    static const std::string geomcolor("geomcolor");
    static const std::string geompropvalue("geompropvalue");
    static const std::string color4("color4");
    static const std::string index("index");

    std::vector<MaterialX::NodePtr> nodes = doc->getNodes(geomcolor);
    for (const auto& nodeGraph : doc->getNodeGraphs()) {
        const auto graphNodes = nodeGraph->getNodes(geomcolor);
        nodes.insert(nodes.end(), graphNodes.begin(), graphNodes.end());
    }
    for (const auto& node : nodes) {
        // Only index 0 maps to vertexColor.
        const MaterialX::InputPtr indexInput = node->getInput(index);
        if (indexInput) {
            const MaterialX::ValuePtr value = indexInput->getValue();
            if (!value || !value->isA<int>() || value->asA<int>() != 0) {
                continue;
            }
        }
        const auto graph = node->getParent()->asA<MaterialX::GraphElement>();
        if (!graph) {
            continue;
        }

        MaterialX::NodePtr reader = node;
        const std::string  type = node->getType();
        if (type == "color3") {
            reader = graph->addNode(
                geompropvalue, graph->createValidChildName(node->getName() + "_vertexColor"), color4);
            node->setCategory("convert");
            node->addInput("in", color4)->setConnectedNode(reader);
        } else if (type == color4) {
            node->setCategory(geompropvalue);
        } else {
            continue;
        }
        node->removeInput(index);
        node->removeAttribute(MaterialX::InterfaceElement::NODE_DEF_ATTRIBUTE);
        reader->setInputValue(
            "geomprop", MayaHydraAdapterTokens->vertexColor.GetString(), "string");

        TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
            .Msg("Reading geomcolor node %s from the %s primvar\n",
                 node->getNamePath().c_str(), MayaHydraAdapterTokens->vertexColor.GetText());
    }
}
#endif // WANT_MATERIALX_BUILD

// LookdevX reports edits to a MaterialX document (input values, nodes and connections added or
// removed) through UFE attribute notifications on the document's nodes, for example
// "|materialXStack1|materialXStackShape1,%document1%open_pbr_surface1" inputs:base_color.
// It dirties the MaterialXSurfaceShader node (updateId) only once VP2 has drawn the material, which
// never happens for the shapes Maya hands over to MayaHydra (render item override), so the DG
// callbacks of the shading engine adapters can't see those edits. One global UFE attribute
// observer, active while the render item override is and a LookdevX shading engine adapter exists,
// routes each notification of the MaterialX runtime to the adapters reading that stack shape and
// document: one Maya name lookup and a few hash lookups per notification, whatever the scene
// size. Without the override, VP2 draws the materials and updateId keeps them up to date.
struct _MObjectHandleHash
{
    size_t operator()(const MObjectHandle& handle) const { return handle.hashCode(); }
};

using _AdapterList = std::vector<MayaHydraShadingEngineAdapter*>;
// Stack shape -> document name -> adapters. An empty document name matches every document.
using _DocumentAdapters = std::unordered_map<std::string, _AdapterList>;
std::unordered_map<MObjectHandle, _DocumentAdapters, _MObjectHandleHash> _materialXAdapters;

class _MaterialXDocumentObserver : public Ufe::Observer
{
public:
    void operator()(const Ufe::Notification& notification) override;
};

Ufe::Observer::Ptr _materialXDocumentObserver;
// The UFE runtime of the MaterialX documents (from a surface material path), to skip the other
// runtimes' notifications (USD prims of a proxy shape) before the Maya name lookup. 0: unknown.
Ufe::Rtid _materialXRunTimeId = 0;

void _RegisterMaterialXAdapter(
    const MObjectHandle&           stack,
    const std::string&             document,
    MayaHydraShadingEngineAdapter* adapter)
{
    if (_materialXAdapters.empty()) {
        if (!_materialXDocumentObserver) {
            _materialXDocumentObserver = std::make_shared<_MaterialXDocumentObserver>();
        }
        Ufe::Attributes::addObserver(_materialXDocumentObserver);
    }
    _materialXAdapters[stack][document].push_back(adapter);
}

void _UnregisterMaterialXAdapter(
    const MObjectHandle&           stack,
    const std::string&             document,
    MayaHydraShadingEngineAdapter* adapter)
{
    auto stackIt = _materialXAdapters.find(stack);
    if (stackIt == _materialXAdapters.end()) {
        return;
    }
    auto documentIt = stackIt->second.find(document);
    if (documentIt != stackIt->second.end()) {
        auto& adapters = documentIt->second;
        adapters.erase(std::remove(adapters.begin(), adapters.end(), adapter), adapters.end());
        if (adapters.empty()) {
            stackIt->second.erase(documentIt);
        }
    }
    if (stackIt->second.empty()) {
        _materialXAdapters.erase(stackIt);
    }
    if (_materialXAdapters.empty() && _materialXDocumentObserver) {
        Ufe::Attributes::removeObserver(_materialXDocumentObserver);
    }
}

} // namespace

/* MayaHydraMaterialAdapter is used to handle the translation from a Maya material to hydra.
    If you are looking for how we translate the Maya shaders to hydra and how we do the parameters
   mapping, please see MayaHydraMaterialNetworkConverter::initialize().
*/

MayaHydraMaterialAdapter::MayaHydraMaterialAdapter(
    const SdfPath&        id,
    MayaHydraSceneIndex* mayaHydraSceneIndex,
    const MObject&        node)
    : MayaHydraAdapter(node, id, mayaHydraSceneIndex)
{
}

bool MayaHydraMaterialAdapter::IsSupported() const
{
    return GetMayaHydraSceneIndex()->IsSprimTypeSupported(HdPrimTypeTokens->material);
}

bool MayaHydraMaterialAdapter::HasType(const TfToken& typeId) const
{
    return typeId == HdPrimTypeTokens->material;
}

void MayaHydraMaterialAdapter::RemovePrim()
{
    if (!_isPopulated) {
        return;
    }
    GetMayaHydraSceneIndex()->RemovePrim(GetID());
    _isPopulated = false;
}

void MayaHydraMaterialAdapter::Populate()
{
    TF_DEBUG(MAYAHYDRALIB_ADAPTER_GET)
        .Msg("MayaHydraMaterialAdapter::Populate() - %s\n", GetID().GetText());
    if (_isPopulated) {
        return;
    }
    GetMayaHydraSceneIndex()->InsertPrim(this, HdPrimTypeTokens->material, GetID());
    _isPopulated = true;
}

void MayaHydraMaterialAdapter::EnableXRayShadingMode(bool enable)
{
    _enableXRayShadingMode = enable;
    if (_isPopulated) {
        MayaHydra::DirtyNotifier(this).dirtyMaterial();
    }
}

VtValue MayaHydraMaterialAdapter::GetMaterialResource()
{
    TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
        .Msg("MayaHydraMaterialAdapter::GetMaterialResource()\n");
    return GetPreviewMaterialResource(GetID());
}

VtValue MayaHydraMaterialAdapter::GetPreviewMaterialResource(const SdfPath& materialID)
{
    HdMaterialNetworkMap map;
    HdMaterialNetwork    network;
    HdMaterialNode       node;
    node.path = materialID;
    node.identifier
        = UsdImagingTokens->UsdPreviewSurface; // We translate to a USD preview surface material
    map.terminals.push_back(node.path);
    for (const auto& it : MayaHydraMaterialNetworkConverter::GetPreviewShaderParams()) {
        node.parameters.emplace(it.name, it.fallbackValue);
    }
    network.nodes.push_back(node);
    map.map.emplace(HdMaterialTerminalTokens->surface, network);
    return VtValue(map);
}

/**
 * \brief MayaHydraShadingEngineAdapter is used to handle the translation from a Maya shading engine
 * to hydra.
 */
class MayaHydraShadingEngineAdapter : public MayaHydraMaterialAdapter
{
public:
    typedef MayaHydraMaterialNetworkConverter::PathToMobjMap PathToMobjMap;

    MayaHydraShadingEngineAdapter(
        const SdfPath&        id,
        MayaHydraSceneIndex*  mayaHydraSceneIndex,
        const MObject&        obj)
        : MayaHydraMaterialAdapter(id, mayaHydraSceneIndex, obj)
        , _surfaceShaderCallback(0)
    {
        _CacheNodeAndTypes();
    }

    ~MayaHydraShadingEngineAdapter() override
    {
        _RemoveSurfaceShaderCallbacks();
        _UnregisterMaterialXDocument();
    }

    // A UFE attribute notification on a node of the MaterialX document this adapter reads.
    void OnMaterialXDocumentChanged()
    {
        if (MayaHydraAdapter::ShouldSkipHydraUpdates(GetMayaHydraSceneIndex())) {
            return;
        }
        _DirtySurfaceShaderMaterial();
    }

    void CreateCallbacks() override
    {
        TF_DEBUG(MAYAHYDRALIB_ADAPTER_CALLBACKS)
            .Msg("Creating shading engine adapter callbacks for prim (%s).\n", GetID().GetText());

        MStatus status;
        auto    obj = GetNode();
        // Use attribute-changed only (not node-dirty) to avoid redundant material+primvars dirtying
        // when only custom attributes change.
        auto id = MNodeMessage::addAttributeChangedCallback(obj, _AttributeChangedCallback, this, &status);
        if (status) {
            AddCallback(id);
        }
        _CreateSurfaceMaterialCallback();
        MayaHydraAdapter::CreateCallbacks();
    }

    void Populate() override
    {
        MayaHydraMaterialAdapter::Populate();
#ifdef MAYAHYDRALIB_OIT_ENABLED
        _isTranslucent = IsTranslucent();
#endif
    }

private:
    static void _AttributeChangedCallback(
        MNodeMessage::AttributeMessage msg,
        MPlug&                         plug,
        MPlug&                         otherPlug,
        void*                          clientData)
    {
        auto* adapter = reinterpret_cast<MayaHydraShadingEngineAdapter*>(clientData);
        if (MayaHydraAdapter::ShouldSkipHydraUpdates(adapter->GetMayaHydraSceneIndex())) {
            return;
        }
        if (MayaHydraAdapter::IsExtensionOrDynamicAttribute(plug)) {
            adapter->MaybeMarkPrimvarDirtyForAttributeChange(plug);
            return;
        }
        adapter->_CreateSurfaceMaterialCallback();
        {
            MayaHydra::DirtyNotifier(adapter).dirtyMaterial();
        }
    }
    static void _ShaderAttributeChangedCallback(
        MNodeMessage::AttributeMessage msg,
        MPlug&                         plug,
        MPlug&                         otherPlug,
        void*                          clientData)
    {
        TF_UNUSED(otherPlug);
        auto* adapter = reinterpret_cast<MayaHydraShadingEngineAdapter*>(clientData);
        if (MayaHydraAdapter::ShouldSkipHydraUpdates(adapter->GetMayaHydraSceneIndex())) {
            return;
        }
        if (adapter->_surfaceShaderType == _tokens->MaterialXSurfaceShader) {
            const MPlug   topPlug = MayaHydra::GetTopPlug(plug);
            const MString attrName = MFnAttribute(topPlug.attribute()).name();
            const MString attrShortName = MFnAttribute(topPlug.attribute()).shortName();
            if (attrName == _tokens->stack.GetText() || attrShortName == _tokens->up.GetText()) {
                adapter->_RegisterMaterialXDocument();
            }
        }
        // A value set: _ShaderPlugDirtyCallback deferred its dirty, and this message comes once
        // the value is stored, so send that dirty now and nothing more (dirtying again would make
        // a renderer that rebuilds the material on every dirty, like Flash, rebuild it twice).
        // Connections and attributes added, removed or renamed still dirty below. So does a
        // value set with nothing deferred: an attribute-changed message nested in this set
        // already sent it, before this value was stored (see
        // MayaHydraSceneIndex::FlushDeferredDirty).
        if ((msg & MNodeMessage::kAttributeSet)
            && adapter->GetMayaHydraSceneIndex()->FlushDeferredDirty(adapter->GetID())
            && !MayaHydraAdapter::IsAttributeStructureMessage(msg, true)) {
            return;
        }
        if (MayaHydraAdapter::IsExtensionOrDynamicAttribute(plug)) {
            adapter->MaybeMarkPrimvarDirtyForAttributeChange(plug);
            return;
        }
        adapter->_DirtySurfaceShaderMaterial();
    }
    // Interactive edits (e.g. dragging an Attribute Editor slider) only send node-dirty until the
    // drag ends, so value changes must be picked up here to reach the frames Maya draws during
    // the drag. Upstream changes (e.g. a texture node feeding baseColor) also land here.
    // Maya sends this message before it stores a new value, and a driven input can be driven by
    // a value that is not stored yet either, so the dirty is always deferred (HYDRA-2778, see
    // MayaHydraSceneIndex::DeferDirtyScope): nothing reads Maya during dirty propagation.
    static void _ShaderPlugDirtyCallback(MObject& node, MPlug& plug, void* clientData)
    {
        TF_UNUSED(node);
        auto* adapter = reinterpret_cast<MayaHydraShadingEngineAdapter*>(clientData);
        if (MayaHydraAdapter::ShouldSkipHydraUpdates(adapter->GetMayaHydraSceneIndex())) {
            return;
        }
        const MayaHydraSceneIndex::DeferDirtyScope deferScope(*adapter->GetMayaHydraSceneIndex());
        const MPlug topPlug = MayaHydra::GetTopPlug(plug);
        // Dirty propagation also reaches the shader outputs (e.g. outColor); one input change
        // must dirty once.
        if (!MFnAttribute(topPlug.attribute()).isWritable()) {
            return;
        }
        // Extension and dynamic attributes are not part of the material network, only primvars.
        if (MayaHydraAdapter::IsExtensionOrDynamicAttribute(topPlug)) {
            adapter->MaybeMarkPrimvarDirtyForAttributeChange(topPlug);
            return;
        }
        adapter->_DirtySurfaceShaderMaterial();
    }

    void _DirtySurfaceShaderMaterial()
    {
        MayaHydra::DirtyNotifier(this).dirtyMaterial();
        if (GetMayaHydraSceneIndex()->IsHdSt()) {
            GetMayaHydraSceneIndex()->MaterialTagChanged(GetID());
        }
    }

    void _CacheNodeAndTypes()
    {
        MayaHydra::DgAccessLock dgLock;

        _surfaceShader = MObject::kNullObj;
        _surfaceShaderType = _emptyToken;
        MStatus           status;
        MFnDependencyNode node(GetNode(), &status);
        if (ARCH_UNLIKELY(!status)) {
            return;
        }

        auto       p = node.findPlug(MayaAttrs::shadingEngine::surfaceShader, true);
        MPlugArray conns;
        p.connectedTo(conns, true, false);

        // LookdevX / MaterialX materials connect to the separate
        // "materialXSurfaceShader" attribute rather than "surfaceShader".
        if (conns.length() == 0) {
            auto pMtlx = node.findPlug("materialXSurfaceShader", true);
            if (!pMtlx.isNull()) {
                pMtlx.connectedTo(conns, true, false);
            }
        }

        if (conns.length() > 0) {
            _surfaceShader = conns[0].node();
            MFnDependencyNode surfaceNode(_surfaceShader, &status);
            if (ARCH_UNLIKELY(!status)) {
                return;
            }
            _surfaceShaderType = TfToken(surfaceNode.typeName().asChar());
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg(
                    "Found surfaceShader %s[%s]\n",
                    surfaceNode.name().asChar(),
                    _surfaceShaderType.GetText());
        }
    }

    void _RemoveSurfaceShaderCallbacks()
    {
        if (_surfaceShaderCallback != 0) {
            MNodeMessage::removeCallback(_surfaceShaderCallback);
            _surfaceShaderCallback = 0;
        }
        if (_surfaceShaderDirtyCallback != 0) {
            MNodeMessage::removeCallback(_surfaceShaderDirtyCallback);
            _surfaceShaderDirtyCallback = 0;
        }
    }

    // Route the UFE notifications of the LookdevX MaterialX document read by the surface shader
    // to this adapter (see _MaterialXDocumentObserver).
    void _RegisterMaterialXDocument()
    {
        _UnregisterMaterialXDocument();
        if (!MayaHydraSceneIndex::IsRenderItemOverrideEnabled() || _surfaceShader.isNull()
            || _surfaceShaderType != _tokens->MaterialXSurfaceShader) {
            return;
        }
        MStatus           status;
        MFnDependencyNode shader(_surfaceShader, &status);
        if (!status) {
            return;
        }
        const MPlug stackPlug = shader.findPlug(_tokens->stack.GetText(), true, &status);
        if (!status || stackPlug.isNull()) {
            return;
        }
        const MPlug stackSource = stackPlug.source();
        if (stackSource.isNull()) {
            return;
        }
        // The surface material's UFE path is "<stack shape>,%<document>%<material>". Without it,
        // match every document of the stack.
        std::string document;
        const MPlug upPlug = shader.findPlug(_tokens->up.GetText(), true, &status);
        if (status && !upPlug.isNull()) {
            try {
                const Ufe::Path materialPath = Ufe::PathString::path(upPlug.asString().asChar());
                if (materialPath.nbSegments() == 2) {
                    const auto& components = materialPath.getSegments()[1].components();
                    if (!components.empty()) {
                        document = components.front().string();
                    }
                    _materialXRunTimeId = materialPath.getSegments()[1].runTimeId();
                }
            } catch (const std::exception&) {
                document.clear();
            }
        }
        _materialXStack = MObjectHandle(stackSource.node());
        _materialXDocument = document;
        _materialXRegistered = true;
        _RegisterMaterialXAdapter(_materialXStack, _materialXDocument, this);
    }

    void _UnregisterMaterialXDocument()
    {
        if (!_materialXRegistered) {
            return;
        }
        _UnregisterMaterialXAdapter(_materialXStack, _materialXDocument, this);
        _materialXRegistered = false;
        _materialXStack = MObjectHandle();
        _materialXDocument.clear();
    }

    void _CreateSurfaceMaterialCallback()
    {
        _CacheNodeAndTypes();
        _RemoveSurfaceShaderCallbacks();
        _RegisterMaterialXDocument();

        if (_surfaceShader != MObject::kNullObj) {
            MStatus status;
            _surfaceShaderCallback = MNodeMessage::addAttributeChangedCallback(
                _surfaceShader, _ShaderAttributeChangedCallback, this, &status);
            if (!status) {
                _surfaceShaderCallback = 0;
            }
            _surfaceShaderDirtyCallback = MNodeMessage::addNodeDirtyPlugCallback(
                _surfaceShader, _ShaderPlugDirtyCallback, this, &status);
            if (!status) {
                _surfaceShaderDirtyCallback = 0;
            }
        }
    }

    VtValue _GetCustomMaterialResource() const
    {
        // Support only GLSLShader mapping for now. This can be extended on a customer request.
        if (_surfaceShader.isNull() || _surfaceShaderType != _tokens->GLSLShader) {
            return {};
        }

        static const MString shaderStr("shader");
        MFnDependencyNode    surfaceNode(_surfaceShader);
        MPlug                shaderPlug = surfaceNode.findPlug(shaderStr, true);
        if (shaderPlug.isNull()) {
            return {};
        }

        // Get the shader file name without extension and use the Flow Viewport API 
        // to create a custom material.   
        const std::string shaderName
            = TfStringGetBeforeSuffix(TfGetBaseName(shaderPlug.asString().asChar()));
        return Fvp::MaterialCreationInterface::Get().CreateMaterial(shaderName, GetID());
    }

    bool PopulateMaterialXNetworkMap(HdMaterialNetworkMap& networkMap)
    {
#ifdef WANT_MATERIALX_BUILD
        // Get the dependency node
        MStatus status;
        MFnDependencyNode node(_surfaceShader, &status);
        if (!status) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: Failed to get surface shader node\n");
            return false;
        }

        // Fetch the "renderDocument" attribute from the node
        static const MString renderDocumentStr("renderDocument");
        auto mtlxDocPlug = node.findPlug(renderDocumentStr, true);
        if (mtlxDocPlug.isNull()) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: renderDocument plug not found on node %s\n",
                     node.name().asChar());
            return false;
        }

        // Construct a MaterialX document
        MString mtlxDocStr = mtlxDocPlug.asString();

        if (0 == mtlxDocStr.length()) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: renderDocument is empty, attempting to force evaluation on node %s\n",
                     node.name().asChar());

            // In batch render mode, LookdevX may not have evaluated the node yet.
            // Pull on the actual source plug that drives the shading engine's
            // "materialXSurfaceShader" attribute — this is the definitive output of the
            // LookdevX node and evaluating it triggers its compute function regardless of
            // what the output attribute is named (it is not necessarily "outColor").
            {
                MStatus seStatus;
                MFnDependencyNode seNode(GetNode(), &seStatus); // GetNode() = shading engine
                if (seStatus) {
                    MPlug sePlug = seNode.findPlug("materialXSurfaceShader", true);
                    if (!sePlug.isNull()) {
                        MPlug srcPlug = sePlug.source(); // output plug on the LookdevX node
                        if (!srcPlug.isNull()) {
                            try {
                                MObject val;
                                srcPlug.getValue(val);
                                TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                                    .Msg("PopulateMaterialXNetworkMap: Triggered evaluation via source plug %s, retrying renderDocument\n",
                                         srcPlug.name().asChar());
                                mtlxDocStr = mtlxDocPlug.asString();
                            } catch (...) {
                                TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                                    .Msg("PopulateMaterialXNetworkMap: Source plug evaluation failed\n");
                            }
                        }
                    }
                }
            }

            if (0 == mtlxDocStr.length()) {
                TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                    .Msg("PopulateMaterialXNetworkMap: renderDocument still empty after evaluation attempt\n");
                return false;
            }
        }

        TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
            .Msg("PopulateMaterialXNetworkMap: renderDocument length = %d on node %s\n",
                 (int)mtlxDocStr.length(), node.name().asChar());
        auto mtlxDoc = MaterialX::createDocument();

        // Pass explicit search paths so that any <xi:include> references in the
        // renderDocument (e.g. custom LookdevX / shader libraries) are resolved.
        // Use USD's HdMtlxSearchPaths() - the same paths the rest of Hydra/USD use -
        // and intentionally do NOT inject extra libraries or copy custom node
        // definitions into the document. Doing so changes the network UsdMtlxRead
        // produces (wrong material terminal / corrupted graph) and breaks the material
        // in both the viewport and batch. If a custom definition cannot be resolved
        // with these paths, the warning below reports it instead.
        const MaterialX::FileSearchPath searchPaths = HdMtlxSearchPaths();
        try {
            MaterialX::readFromXmlString(mtlxDoc, mtlxDocStr.asChar(), searchPaths);
        } catch (const std::exception& e) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: Failed to parse MaterialX XML: %s\n", e.what());
            return false;
        }

        // Warn about node definitions that still cannot be resolved.
        // UsdMtlxRead drops unresolved nodes together with the branches feeding them,
        // which silently diverges the viewport from a batch/USD render, so surface the
        // missing definitions and the search paths used to make the failure actionable.
        {
            std::set<std::string> unresolvedDefs;
            _CollectUnresolvedNodeDefs(mtlxDoc, unresolvedDefs);
            if (!unresolvedDefs.empty()) {
                std::string defList;
                for (const std::string& def : unresolvedDefs) {
                    defList += (defList.empty() ? "" : ", ") + def;
                }
                TF_WARN(
                    "MaterialX material '%s': %zu node definition(s) could not be "
                    "resolved [%s]. These nodes and the branches feeding them will be "
                    "dropped, so the viewport may not match a batch/USD render. Check "
                    "the MaterialX library search paths (MATERIALX_SEARCH_PATH / "
                    "PXR_MTLX_STDLIB_SEARCH_PATHS). Search paths used: %s",
                    node.name().asChar(),
                    unresolvedDefs.size(),
                    defList.c_str(),
                    searchPaths.asString().c_str());
            }
        }

        _FixVertexColorReference(mtlxDoc);

        // Create a Usd Stage from the MaterialX document
        auto stage = UsdStage::CreateInMemory("tmp.usda", TfNullPtr);
        UsdMtlxRead(mtlxDoc, stage);

        // Search for material group in the Usd Stage
        static const SdfPath basePath("/MaterialX/Materials");
        auto mtlxRange = stage->GetPrimAtPath(basePath).GetChildren();
        if (mtlxRange.empty()) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: No materials found at /MaterialX/Materials\n");
            return false;
        }

        // There should be only one material. Fetch it.
        UsdShadeMaterial mtlxMaterial(*mtlxRange.begin());
        if (!mtlxMaterial) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: Failed to get material from stage\n");
            return false;
        }

        // Get MaterialX output
        UsdShadeOutput mtlxOutput = mtlxMaterial.GetOutput(_tokens->mtlxSurface);
        if (!mtlxOutput) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: Failed to get mtlx:surface output\n");
            return false;
        }

        // Get MaterialX shader outputs
        UsdShadeAttributeVector mtlxShaderOutputs =
            UsdShadeUtils::GetValueProducingAttributes(mtlxOutput, /*shaderOutputsOnly*/true);
        if (mtlxShaderOutputs.empty()) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: No shader outputs found\n");
            return false;
        }

        // Finally get MaterialX shader
        UsdShadeShader mtlxShader(mtlxShaderOutputs[0].GetPrim());
        if (!mtlxShader) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
                .Msg("PopulateMaterialXNetworkMap: Failed to get shader prim\n");
            return false;
        }

        TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
            .Msg("PopulateMaterialXNetworkMap: Successfully extracted MaterialX shader at path %s\n",
                 mtlxShader.GetPrim().GetPath().GetText());

        // Convert the MaterialX shader to HdMaterialNetwork
        UsdImagingBuildHdMaterialNetworkFromTerminal(
            mtlxShader.GetPrim(), _tokens->surface, {_tokens->mtlx},
            {_tokens->mtlx}, &networkMap, UsdTimeCode());

        TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
            .Msg("PopulateMaterialXNetworkMap: Built HdMaterialNetwork with %zu terminal entries\n",
                 networkMap.map.size());

        return true;
#else
        // MaterialX support (hdMtlx / usdMtlx) is not available in this USD build,
        // so there is no MaterialX network to build. Returning false makes the
        // caller fall back to the standard Maya material network conversion.
        (void)networkMap;
        return false;
#endif // WANT_MATERIALX_BUILD
    }

    VtValue GetMaterialResource() override
    {
        TF_DEBUG(MAYAHYDRALIB_ADAPTER_MATERIALS)
            .Msg("MayaHydraShadingEngineAdapter::GetMaterialResource(): %s\n", GetID().GetText());
        
        MayaHydra::DgAccessLock dgLock;

        VtValue customMaterial = _GetCustomMaterialResource();
        if (!customMaterial.IsEmpty()) {
            return customMaterial;
        }

        HdMaterialNetworkMap materialXNetworkMap;
        if (PopulateMaterialXNetworkMap(materialXNetworkMap)) {
            return VtValue(materialXNetworkMap);
        }
        
        MayaHydraMaterialNetworkConverter::MayaHydraMaterialNetworkConverterInit initStruct(
            GetID(), _enableXRayShadingMode, &_materialPathToMobj);

        MayaHydraMaterialNetworkConverter converter(initStruct);
        if (!converter.GetMaterial(_surfaceShader)) {
            return GetPreviewMaterialResource(GetID());
        }

        HdMaterialNetworkMap materialNetworkMap;
        materialNetworkMap.map[HdMaterialTerminalTokens->surface] = initStruct._materialNetwork;
        if (!initStruct._materialNetwork.nodes.empty()) {
            materialNetworkMap.terminals.push_back(initStruct._materialNetwork.nodes.back().path);
        }

        // HdMaterialNetwork displacementNetwork;
        // materialNetworkMap.map[HdMaterialTerminalTokens->displacement] =
        // displacementNetwork;

        return VtValue(materialNetworkMap);
    };

#ifdef MAYAHYDRALIB_OIT_ENABLED
    bool UpdateMaterialTag() override
    {
        if (IsTranslucent() != _isTranslucent) {
            _isTranslucent = !_isTranslucent;
            return true;
        }
        return false;
    }

    bool IsTranslucent()
    {
        if (_surfaceShaderType == MayaHydraAdapterTokens->usdPreviewSurface
            || _surfaceShaderType == MayaHydraAdapterTokens->pxrUsdPreviewSurface) {
            MFnDependencyNode node(_surfaceShader);
            const auto        plug = node.findPlug(MayaHydraAdapterTokens->opacity.GetText(), true);
            if (!plug.isNull() && (plug.asFloat() < 1.0f || plug.isConnected())) {
                return true;
            }
        }
        return false;
    }

#endif // MAYAHYDRALIB_OIT_ENABLED

    PathToMobjMap _materialPathToMobj;

    MObject _surfaceShader;
    TfToken _surfaceShaderType;
    // So they live long enough

    MCallbackId _surfaceShaderCallback;
    MCallbackId _surfaceShaderDirtyCallback { 0 };

    // The LookdevX MaterialX stack shape and document read by _surfaceShader, if any.
    MObjectHandle _materialXStack;
    std::string   _materialXDocument;
    bool          _materialXRegistered { false };
#ifdef MAYAHYDRALIB_OIT_ENABLED
    bool _isTranslucent = false;
#endif
};

namespace {

void _MaterialXDocumentObserver::operator()(const Ufe::Notification& notification)
{
    const auto* attributeChanged = dynamic_cast<const Ufe::AttributeChanged*>(&notification);
    if (!attributeChanged
        || dynamic_cast<const Ufe::AttributeMetadataChanged*>(attributeChanged)) {
        return;
    }
    // A MaterialX node: the stack shape (Maya segment), then the document and the node.
    const Ufe::Path& path = attributeChanged->path();
    if (path.nbSegments() != 2) {
        return;
    }
    const Ufe::PathSegment& stackSegment = path.getSegments()[0];
    const Ufe::PathSegment& documentSegment = path.getSegments()[1];
    if (stackSegment.runTimeId() != UfeExtensions::getMayaRunTimeId()
        || (_materialXRunTimeId != 0 && documentSegment.runTimeId() != _materialXRunTimeId)
        || documentSegment.components().empty()) {
        return;
    }
    const MDagPath stackDagPath = UfeExtensions::ufeToDagPath(Ufe::Path(stackSegment));
    if (!stackDagPath.isValid()) {
        return;
    }
    const auto stackIt = _materialXAdapters.find(MObjectHandle(stackDagPath.node()));
    if (stackIt == _materialXAdapters.end()) {
        return;
    }
    // Copy: an adapter may unregister while it is being dirtied.
    _AdapterList adapters;
    for (const std::string& document :
         { documentSegment.components().front().string(), std::string() }) {
        const auto documentIt = stackIt->second.find(document);
        if (documentIt != stackIt->second.end()) {
            adapters.insert(adapters.end(), documentIt->second.begin(), documentIt->second.end());
        }
    }
    for (MayaHydraShadingEngineAdapter* adapter : adapters) {
        adapter->OnMaterialXDocumentChanged();
    }
}

} // namespace

TF_REGISTRY_FUNCTION(TfType)
{
    TfType::Define<MayaHydraMaterialAdapter, TfType::Bases<MayaHydraAdapter>>();
    TfType::Define<MayaHydraShadingEngineAdapter, TfType::Bases<MayaHydraMaterialAdapter>>();
}

TF_REGISTRY_FUNCTION_WITH_TAG(MayaHydraAdapterRegistry, shadingEngine)
{
    MayaHydraAdapterRegistry::RegisterMaterialAdapter(
        TfToken("shadingEngine"),
        [](const SdfPath&        id,
            MayaHydraSceneIndex* mayaHydraSceneIndex,
           const MObject&        obj) -> MayaHydraMaterialAdapterPtr {
            return MayaHydraMaterialAdapterPtr(
                new MayaHydraShadingEngineAdapter(id, mayaHydraSceneIndex, obj));
        });
}

PXR_NAMESPACE_CLOSE_SCOPE
