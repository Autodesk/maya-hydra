//
// Copyright 2026 Autodesk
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
//
// Translates an Arnold aiVolume node into the UsdVol-style Hydra prims that
// volume-capable render delegates (Flash, Storm) consume:
//
//   <shape>                          volume      field:<grid> bindings, xform, visibility
//   <shape>/field_<grid>             openvdbAsset  volumeField: filePath, fieldName
//   <shape>/mayaHydraVolumeMaterial  material    volume terminal, arnold:standard_volume
//
// The material is published only when the shading group's volume (or surface)
// shader is an aiStandardVolume; its parameters keep their Arnold
// standard_volume names.
//
// The volume prim layers the field bindings and the material binding over the
// generic Maya prim data source. Which prims exist (the fields, and the material
// when there is an aiStandardVolume) and the resolved file path are kept from the
// main thread, when the prim is populated and from the Maya callbacks, which also
// dirty what changed. The material reads the shader's parameters when Hydra pulls
// it, under the DG access lock, like the other adapters' data. Parameter changes
// are picked up from node-dirty, so slider drags and keyed or driven parameters
// update the viewport, and their dirty is deferred until Maya has stored the value
// (see MayaHydraSceneIndex::DeferDirtyScope).
//

#include <mayaHydraLib/adapters/adapterDebugCodes.h>
#include <mayaHydraLib/adapters/adapterRegistry.h>
#include <mayaHydraLib/adapters/mayaAttrs.h>
#include <mayaHydraLib/adapters/shapeAdapter.h>
#include <mayaHydraLib/mayaUtils.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndexUtils.h>

#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/material.h>
#include <pxr/imaging/hd/materialBindingSchema.h>
#include <pxr/imaging/hd/materialBindingsSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/overlayContainerDataSource.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/volumeFieldBindingSchema.h>
#include <pxr/imaging/hd/volumeFieldSchema.h>
#include <pxr/usd/sdf/assetPath.h>

#include <maya/MEventMessage.h>
#include <maya/MFileObject.h>
#include <maya/MFnAttribute.h>
#include <maya/MFnDependencyNode.h>
#include <maya/MFnEnumAttribute.h>
#include <maya/MNodeMessage.h>
#include <maya/MObjectHandle.h>
#include <maya/MPlug.h>
#include <maya/MPlugArray.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

PXR_NAMESPACE_OPEN_SCOPE

// clang-format off
TF_DEFINE_PRIVATE_TOKENS(
    _tokens,

    (aiVolume)
    (aiStandardVolume)
    (openvdbAsset)
    (mayaHydraVolumeMaterial)
    (standard_volume)
    ((arnoldStandardVolume, "arnold:standard_volume"))
);
// clang-format on

namespace {

// aiVolume "shape" value for a volume read from an OpenVDB file; the other
// values are implicit shapes Hydra cannot draw.
constexpr int kVolumeShapeFile = 0;

// aiStandardVolume float and color attributes, as (Maya attribute, standard_volume parameter).
const std::pair<const char*, const char*> _floatParams[] = {
    { "density", "density" },
    { "scatter", "scatter" },
    { "scatterAnisotropy", "scatter_anisotropy" },
    { "emission", "emission" },
    { "temperature", "temperature" },
    { "blackbodyKelvin", "blackbody_kelvin" },
    { "blackbodyIntensity", "blackbody_intensity" },
    { "blackbodyContrast", "blackbody_contrast" },
    { "transparentDepth", "transparent_depth" },
};
const std::pair<const char*, const char*> _colorParams[] = {
    { "scatterColor", "scatter_color" },
    { "emissionColor", "emission_color" },
    { "transparent", "transparent" },
};
const std::pair<const char*, const char*> _stringParams[] = {
    { "densityChannel", "density_channel" },
    { "emissionChannel", "emission_channel" },
    { "temperatureChannel", "temperature_channel" },
};
// Enum attributes, passed as their lowercased field name.
const std::pair<const char*, const char*> _enumParams[] = {
    { "emissionMode", "emission_mode" },
    { "emissionScaling", "emission_scaling" },
};

// Whether \p attrName is an aiStandardVolume attribute the material translates.
bool _IsTranslatedParam(const MString& attrName)
{
    const auto contains = [&attrName](const auto& params) {
        return std::any_of(std::begin(params), std::end(params), [&attrName](const auto& param) {
            return attrName == param.first;
        });
    };
    return contains(_floatParams) || contains(_colorParams) || contains(_stringParams)
        || contains(_enumParams);
}

// Replaces the first run of '#' in \p path with \p frame, zero-padded to the run length.
std::string _SubstituteFrame(const std::string& path, int frame)
{
    const auto start = path.find('#');
    if (start == std::string::npos) {
        return path;
    }
    auto end = path.find_first_not_of('#', start);
    if (end == std::string::npos) {
        end = path.size();
    }
    std::string digits = std::to_string(std::abs(frame));
    if (digits.size() < end - start) {
        digits.insert(0, end - start - digits.size(), '0');
    }
    if (frame < 0) {
        digits.insert(0, 1, '-');
    }
    return path.substr(0, start) + digits + path.substr(end);
}

MObject _SourceNode(const MPlug& plug)
{
    MPlugArray conns;
    if (plug.isNull() || !plug.connectedTo(conns, true, false) || conns.length() == 0) {
        return MObject::kNullObj;
    }
    return conns[0].node();
}

/// Material prim data: a volume terminal fed by an arnold:standard_volume node carrying the
/// parameter values of \p shader, an aiStandardVolume.
HdContainerDataSourceHandle
_BuildMaterialDataSource(const MObject& shader, const SdfPath& materialPrimPath)
{
    MayaHydra::DgAccessLock dgLock;

    MFnDependencyNode shaderNode(shader);

    HdMaterialNode node;
    node.path = materialPrimPath.AppendChild(_tokens->standard_volume);
    node.identifier = _tokens->arnoldStandardVolume;
    for (const auto& [attr, param] : _floatParams) {
        const MPlug plug = shaderNode.findPlug(attr, true);
        if (!plug.isNull()) {
            node.parameters[TfToken(param)] = VtValue(plug.asFloat());
        }
    }
    for (const auto& [attr, param] : _colorParams) {
        const MPlug plug = shaderNode.findPlug(attr, true);
        if (!plug.isNull() && plug.numChildren() == 3) {
            node.parameters[TfToken(param)] = VtValue(
                GfVec3f(plug.child(0).asFloat(), plug.child(1).asFloat(), plug.child(2).asFloat()));
        }
    }
    for (const auto& [attr, param] : _stringParams) {
        const MPlug plug = shaderNode.findPlug(attr, true);
        if (!plug.isNull()) {
            node.parameters[TfToken(param)] = VtValue(std::string(plug.asString().asChar()));
        }
    }
    for (const auto& [attr, param] : _enumParams) {
        const MPlug plug = shaderNode.findPlug(attr, true);
        if (!plug.isNull()) {
            MFnEnumAttribute enumAttr(plug.attribute());
            node.parameters[TfToken(param)]
                = VtValue(TfStringToLower(enumAttr.fieldName(plug.asShort()).asChar()));
        }
    }

    HdMaterialNetwork network;
    network.nodes.push_back(node);
    HdMaterialNetworkMap networkMap;
    networkMap.map[HdMaterialTerminalTokens->volume] = network;
    networkMap.terminals.push_back(node.path);

    HdContainerDataSourceHandle materialDs;
    if (!_ConvertHdMaterialNetworkToHdDataSources(networkMap, &materialDs)) {
        return nullptr;
    }
    return materialDs;
}

} // namespace

/**
 * \brief MayaHydraAiVolumeAdapter translates an Arnold aiVolume to a Hydra volume prim bound to
 * one OpenVDB field prim per grid listed in the node's "grids" attribute.
 */
class MayaHydraAiVolumeAdapter : public MayaHydraShapeAdapter
{
public:
    MayaHydraAiVolumeAdapter(MayaHydraSceneIndex* mayaHydraSceneIndex, const MDagPath& dag)
        : MayaHydraShapeAdapter(mayaHydraSceneIndex->GetPrimPath(dag, false), mayaHydraSceneIndex, dag)
        , _materialPrimPath(GetID().AppendChild(_tokens->mayaHydraVolumeMaterial))
    {
    }

    ~MayaHydraAiVolumeAdapter() override { _RemoveShaderCallbacks(); }

    bool IsSupported() const override
    {
        return GetMayaHydraSceneIndex()->IsRprimTypeSupported(HdPrimTypeTokens->volume);
    }

    void Populate() override
    {
        if (_isPopulated) {
            return;
        }
        // Read before the insert, which publishes the field and material bindings: observers
        // that track field-to-volume dependencies read them when the volume is added.
        _SetFields(_ReadFields());
        _filenameHasFrame = _FilenameHasFrame();
        _RefreshFilePath();
        _shader = _FindVolumeShader();
        _RefreshMaterial();

        auto* sceneIndex = GetMayaHydraSceneIndex();
        // InsertPrim() also publishes the prim's ancestors, so let it add the Maya data source
        // and then republish the prim with the volume's own data layered over it.
        sceneIndex->InsertPrim(this, HdPrimTypeTokens->volume, GetID());
        sceneIndex->AddPrims(
            { { GetID(),
                HdPrimTypeTokens->volume,
                HdOverlayContainerDataSource::New(
                    _VolumePrimDataSource::New(_snapshot),
                    sceneIndex->GetPrim(GetID()).dataSource) } });
        for (const auto& field : _fields) {
            _AddFieldPrim(field);
        }
        if (!_shader.isNull()) {
            _AddMaterialPrim();
        }
        // A prim rebuild can change the shader after CreateCallbacks() registered them.
        if (_callbacksCreated) {
            _AddShaderCallbacks();
        }
        _isPopulated = true;
    }

    void RemovePrim() override
    {
        if (!_isPopulated) {
            return;
        }
        auto* sceneIndex = GetMayaHydraSceneIndex();
        SdfPathVector owned;
        for (const auto& field : _fields) {
            owned.push_back(field.second);
        }
        if (!_shader.isNull()) {
            owned.push_back(_materialPrimPath);
        }
        sceneIndex->RemovePrims({ owned.begin(), owned.end() });

        // Render item prims of this shape live below its path; removing the volume prim would
        // take them along, so leave an untyped placeholder while any remain.
        if (sceneIndex->GetChildPrimPaths(GetID()).empty()) {
            sceneIndex->RemovePrim(GetID());
        } else {
            sceneIndex->AddPrims(
                { { GetID(), TfToken(), HdRetainedContainerDataSource::New() } });
        }
        _SetFields({});
        _isPopulated = false;
    }

    void CreateCallbacks() override
    {
        MStatus status;
        auto    obj = GetNode();
        if (obj != MObject::kNullObj) {
            TF_DEBUG(MAYAHYDRALIB_ADAPTER_CALLBACKS)
                .Msg("Creating aiVolume adapter callbacks for prim (%s).\n", GetID().GetText());

            auto id = MNodeMessage::addAttributeChangedCallback(
                obj, _ShapeAttributeChanged, this, &status);
            if (status) {
                AddCallback(id);
            }
            // "frame" is usually driven by time, and attribute-changed callbacks do not fire
            // for time-driven plugs.
            id = MEventMessage::addEventCallback("timeChanged", _TimeChanged, this, &status);
            if (status) {
                AddCallback(id);
            }
        }
        _AddShaderCallbacks();
        _callbacksCreated = true;
        MayaHydraDagAdapter::CreateCallbacks();
    }

    void RemoveCallbacks() override
    {
        _callbacksCreated = false;
        _RemoveShaderCallbacks();
        MayaHydraShapeAdapter::RemoveCallbacks();
    }

private:
    using Field = std::pair<TfToken, SdfPath>;

    // What the volume, field and material data sources serve. Written on the main thread, read
    // by whichever thread pulls the data sources; shared so a data source outliving the adapter
    // stays valid.
    class _Snapshot
    {
    public:
        std::vector<Field> GetFields() const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            return _fields;
        }
        void SetFields(std::vector<Field> fields)
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _fields = std::move(fields);
        }
        std::string GetFilePath() const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            return _filePath;
        }
        // Returns whether the path changed.
        bool SetFilePath(std::string path)
        {
            std::lock_guard<std::mutex> lock(_mutex);
            if (path == _filePath) {
                return false;
            }
            _filePath = std::move(path);
            return true;
        }
        // Material prim the volume binds, or an empty path to keep the scene index's binding.
        SdfPath GetMaterialPath() const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            return _materialPath;
        }
        // The aiStandardVolume the material reads, or an invalid handle.
        MObjectHandle GetShader() const
        {
            std::lock_guard<std::mutex> lock(_mutex);
            return _shader;
        }
        void SetMaterial(const SdfPath& path, const MObject& shader)
        {
            std::lock_guard<std::mutex> lock(_mutex);
            _materialPath = path;
            _shader = shader.isNull() ? MObjectHandle() : MObjectHandle(shader);
        }

    private:
        mutable std::mutex _mutex;
        std::vector<Field> _fields;
        std::string        _filePath;
        SdfPath            _materialPath;
        MObjectHandle      _shader;
    };
    using _SnapshotPtr = std::shared_ptr<_Snapshot>;

    // Main thread only.
    void _SetFields(std::vector<Field> fields)
    {
        _fields = std::move(fields);
        _snapshot->SetFields(_fields);
    }

    // Main thread only. Returns whether the snapshot's path changed.
    bool _RefreshFilePath() { return _snapshot->SetFilePath(_ResolveFilePath()); }

    // Main thread only.
    void _RefreshMaterial()
    {
        _snapshot->SetMaterial(_shader.isNull() ? SdfPath() : _materialPrimPath, _shader);
    }

    /// Resolved OpenVDB file for the current frame, or an empty string for implicit shapes.
    std::string _ResolveFilePath() const
    {
        MayaHydra::DgAccessLock dgLock;

        MFnDependencyNode node(GetNode());
        if (node.findPlug("shape", true).asInt() != kVolumeShapeFile) {
            return {};
        }
        std::string path = node.findPlug("filename", true).asString().asChar();
        if (path.empty()) {
            return {};
        }
        const auto frame = static_cast<int>(std::lround(node.findPlug("frame", true).asFloat()));
        path = _SubstituteFrame(path, frame);

        MFileObject file;
        file.setRawFullName(MString(path.c_str()));
        file.setResolveMethod(MFileObject::kInputFile);
        const MString resolved = file.resolvedFullName();
        return resolved.length() > 0 ? resolved.asChar() : file.expandedFullName().asChar();
    }

    // Layered over the volume prim's Maya data source: the field bindings, and the binding to
    // the volume material, which takes precedence over the scene index's.
    class _VolumePrimDataSource : public HdContainerDataSource
    {
    public:
        HD_DECLARE_DATASOURCE(_VolumePrimDataSource);

        TfTokenVector GetNames() override
        {
            return { HdVolumeFieldBindingSchema::GetSchemaToken(),
                     HdMaterialBindingsSchema::GetSchemaToken() };
        }

        HdDataSourceBaseHandle Get(const TfToken& name) override
        {
            if (name == HdVolumeFieldBindingSchema::GetSchemaToken()) {
                const auto                          fields = _snapshot->GetFields();
                TfTokenVector                       names;
                std::vector<HdDataSourceBaseHandle> paths;
                names.reserve(fields.size());
                paths.reserve(fields.size());
                for (const auto& [gridName, fieldPath] : fields) {
                    names.push_back(gridName);
                    paths.push_back(HdRetainedTypedSampledDataSource<SdfPath>::New(fieldPath));
                }
                return HdVolumeFieldBindingSchema::BuildRetained(
                    names.size(), names.data(), paths.data());
            }
            if (name == HdMaterialBindingsSchema::GetSchemaToken()) {
                const SdfPath path = _snapshot->GetMaterialPath();
                if (path.IsEmpty()) {
                    return nullptr;
                }
                static const TfToken purposes[] = { HdMaterialBindingsSchemaTokens->allPurpose };
                HdDataSourceBaseHandle const bindings[] = {
                    HdMaterialBindingSchema::Builder()
                        .SetPath(HdRetainedTypedSampledDataSource<SdfPath>::New(path))
                        .Build()
                };
                return HdMaterialBindingsSchema::BuildRetained(
                    TfArraySize(purposes), purposes, bindings);
            }
            return nullptr;
        }

    private:
        explicit _VolumePrimDataSource(_SnapshotPtr snapshot)
            : _snapshot(std::move(snapshot))
        {
        }

        _SnapshotPtr _snapshot;
    };

    // volumeField data source of one field prim: the file path follows "filename" and "frame"
    // without republishing the prim.
    class _FieldPrimDataSource : public HdContainerDataSource
    {
    public:
        HD_DECLARE_DATASOURCE(_FieldPrimDataSource);

        TfTokenVector GetNames() override { return { HdVolumeFieldSchema::GetSchemaToken() }; }

        HdDataSourceBaseHandle Get(const TfToken& name) override
        {
            if (name != HdVolumeFieldSchema::GetSchemaToken()) {
                return nullptr;
            }
            const std::string path = _snapshot->GetFilePath();
            return HdVolumeFieldSchema::Builder()
                .SetFilePath(HdRetainedTypedSampledDataSource<SdfAssetPath>::New(
                    SdfAssetPath(path, path)))
                .SetFieldName(HdRetainedTypedSampledDataSource<TfToken>::New(_gridName))
                .SetFieldIndex(HdRetainedTypedSampledDataSource<int>::New(0))
                .Build();
        }

    private:
        _FieldPrimDataSource(_SnapshotPtr snapshot, const TfToken& gridName)
            : _snapshot(std::move(snapshot))
            , _gridName(gridName)
        {
        }

        _SnapshotPtr _snapshot;
        TfToken      _gridName;
    };

    // Reads the shader's parameters on each pull, so a material dirty needs no refresh first.
    class _MaterialPrimDataSource : public HdContainerDataSource
    {
    public:
        HD_DECLARE_DATASOURCE(_MaterialPrimDataSource);

        TfTokenVector GetNames() override { return { HdMaterialSchema::GetSchemaToken() }; }

        HdDataSourceBaseHandle Get(const TfToken& name) override
        {
            if (name != HdMaterialSchema::GetSchemaToken()) {
                return nullptr;
            }
            const MObjectHandle shader = _snapshot->GetShader();
            if (!shader.isValid()) {
                return nullptr;
            }
            return _BuildMaterialDataSource(shader.object(), _materialPrimPath);
        }

    private:
        _MaterialPrimDataSource(_SnapshotPtr snapshot, const SdfPath& materialPrimPath)
            : _snapshot(std::move(snapshot))
            , _materialPrimPath(materialPrimPath)
        {
        }

        _SnapshotPtr _snapshot;
        SdfPath      _materialPrimPath;
    };

    // Grids named by the "grids" attribute (space separated), each with its field prim path.
    std::vector<Field> _ReadFields() const
    {
        MayaHydra::DgAccessLock dgLock;

        std::vector<Field> fields;
        MFnDependencyNode node(GetNode());
        if (node.findPlug("shape", true).asInt() != kVolumeShapeFile) {
            return fields;
        }
        std::vector<std::string> usedNames;
        for (const std::string& grid :
             TfStringTokenize(node.findPlug("grids", true).asString().asChar())) {
            const TfToken gridToken(grid);
            bool          duplicate = false;
            for (const auto& field : fields) {
                duplicate |= (field.first == gridToken);
            }
            if (duplicate) {
                continue;
            }
            // Distinct grids can share an identifier ("vel.x" and "vel_x").
            const std::string base = "field_" + TfMakeValidIdentifier(grid);
            std::string       primName = base;
            for (int i = 1; std::find(usedNames.begin(), usedNames.end(), primName) != usedNames.end();
                 ++i) {
                primName = base + "_" + std::to_string(i);
            }
            usedNames.push_back(primName);
            fields.emplace_back(gridToken, GetID().AppendChild(TfToken(primName)));
        }
        return fields;
    }

    bool _FilenameHasFrame() const
    {
        MayaHydra::DgAccessLock dgLock;
        const MString filename = MFnDependencyNode(GetNode()).findPlug("filename", true).asString();
        return filename.index('#') >= 0;
    }

    void _AddFieldPrim(const Field& field)
    {
        GetMayaHydraSceneIndex()->AddPrims(
            { { field.second,
                _tokens->openvdbAsset,
                _FieldPrimDataSource::New(_snapshot, field.first) } });
    }

    void _AddMaterialPrim()
    {
        GetMayaHydraSceneIndex()->AddPrims(
            { { _materialPrimPath,
                HdPrimTypeTokens->material,
                _MaterialPrimDataSource::New(_snapshot, _materialPrimPath) } });
    }

    // The aiStandardVolume driving this volume: the shading group's volumeShader, else its
    // surfaceShader. Null for any other shader type.
    MObject _FindVolumeShader()
    {
        const MObject shadingEngine = GetMaterial();
        _shadingEngine = shadingEngine;
        if (shadingEngine.isNull()) {
            return MObject::kNullObj;
        }
        MayaHydra::DgAccessLock dgLock;
        MFnDependencyNode       sg(shadingEngine);
        for (const char* slot : { "volumeShader", "surfaceShader" }) {
            const MObject shader = _SourceNode(sg.findPlug(slot, true));
            if (!shader.isNull()) {
                return MFnDependencyNode(shader).typeName() == _tokens->aiStandardVolume.GetText()
                    ? shader
                    : MObject::kNullObj;
            }
        }
        return MObject::kNullObj;
    }

    bool _CanNotify() const
    {
        return _isPopulated && !ShouldSkipHydraUpdates(GetMayaHydraSceneIndex());
    }

    void _DirtyFieldFilePaths()
    {
        HdSceneIndexObserver::DirtiedPrimEntries entries;
        for (const auto& field : _fields) {
            entries.emplace_back(
                field.second, HdDataSourceLocatorSet(HdVolumeFieldSchema::GetDefaultLocator()));
        }
        GetMayaHydraSceneIndex()->DirtyPrims(entries);
    }

    // Follows "frame" when it selects the file through a '#' frame pattern in the filename.
    void _UpdateFrame()
    {
        if (_fields.empty() || !_filenameHasFrame || !_CanNotify()) {
            return;
        }
        if (_RefreshFilePath()) {
            _DirtyFieldFilePaths();
        }
    }

    // Re-reads the grid list; republishes the field prims when it changed, else only dirties
    // their file paths.
    void _UpdateFields()
    {
        if (!_CanNotify()) {
            return;
        }
        auto* sceneIndex = GetMayaHydraSceneIndex();
        auto  fields = _ReadFields();
        _filenameHasFrame = _FilenameHasFrame();
        const bool pathChanged = _RefreshFilePath();
        if (fields == _fields) {
            if (pathChanged) {
                _DirtyFieldFilePaths();
            }
            return;
        }
        SdfPathVector removed;
        for (const auto& field : _fields) {
            removed.push_back(field.second);
        }
        sceneIndex->RemovePrims({ removed.begin(), removed.end() });
        _SetFields(std::move(fields));
        for (const auto& field : _fields) {
            _AddFieldPrim(field);
        }
        sceneIndex->DirtyPrims(
            { { GetID(), HdDataSourceLocatorSet(HdVolumeFieldBindingSchema::GetDefaultLocator()) } });
    }

    // Re-resolves the shader after an assignment or shading group change.
    void _UpdateShader()
    {
        if (!_CanNotify()) {
            return;
        }
        const MObject shadingEngine = _shadingEngine;
        const MObject shader = _FindVolumeShader();
        if (shader == _shader) {
            if (_shadingEngine != shadingEngine) {
                _AddShaderCallbacks();
            }
            _RefreshMaterial();
            _DirtyMaterial();
            return;
        }
        const bool hadMaterial = !_shader.isNull();
        _shader = shader;
        _RefreshMaterial();
        _AddShaderCallbacks();
        if (_shader.isNull()) {
            GetMayaHydraSceneIndex()->RemovePrims({ _materialPrimPath });
        } else if (!hadMaterial) {
            _AddMaterialPrim();
        }
        _DirtyMaterial();
    }

    // Flash rebuilds a volume's shading only when the volume is re-unpacked, which a field
    // binding dirty triggers.
    void _DirtyMaterial()
    {
        HdSceneIndexObserver::DirtiedPrimEntries entries;
        if (!_shader.isNull()) {
            entries.emplace_back(
                _materialPrimPath, HdDataSourceLocatorSet(HdMaterialSchema::GetDefaultLocator()));
        }
        HdDataSourceLocatorSet volumeLocators;
        volumeLocators.insert(HdMaterialBindingsSchema::GetDefaultLocator());
        volumeLocators.insert(HdVolumeFieldBindingSchema::GetDefaultLocator());
        entries.emplace_back(GetID(), volumeLocators);
        GetMayaHydraSceneIndex()->DirtyPrims(entries);
    }

    // Sends the material dirty _ShaderPlugDirty deferred. Returns false when none was deferred.
    bool _FlushDeferredMaterialDirty()
    {
        auto*      sceneIndex = GetMayaHydraSceneIndex();
        const bool materialFlushed = sceneIndex->FlushDeferredDirty(_materialPrimPath);
        const bool volumeFlushed = sceneIndex->FlushDeferredDirty(GetID());
        return materialFlushed || volumeFlushed;
    }

    // Replaces the shader and shading group callbacks with ones on the current nodes.
    void _AddShaderCallbacks()
    {
        _RemoveShaderCallbacks();
        MStatus status;
        if (!_shader.isNull()) {
            _shaderCallbacks.push_back(MNodeMessage::addAttributeChangedCallback(
                _shader, _ShaderAttributeChanged, this, &status));
            if (!status) {
                _shaderCallbacks.pop_back();
            }
            _shaderCallbacks.push_back(
                MNodeMessage::addNodeDirtyPlugCallback(_shader, _ShaderPlugDirty, this, &status));
            if (!status) {
                _shaderCallbacks.pop_back();
            }
        }
        if (!_shadingEngine.isNull()) {
            _shaderCallbacks.push_back(MNodeMessage::addAttributeChangedCallback(
                _shadingEngine, _ShadingEngineAttributeChanged, this, &status));
            if (!status) {
                _shaderCallbacks.pop_back();
            }
        }
    }

    void _RemoveShaderCallbacks()
    {
        for (const auto id : _shaderCallbacks) {
            MMessage::removeCallback(id);
        }
        _shaderCallbacks.clear();
    }

    static void _ShapeAttributeChanged(
        MNodeMessage::AttributeMessage msg,
        MPlug&                         plug,
        MPlug&                         otherPlug,
        void*                          clientData)
    {
        TF_UNUSED(otherPlug);
        auto* adapter = reinterpret_cast<MayaHydraAiVolumeAdapter*>(clientData);
        const MPlug topPlug = MayaHydra::GetTopPlug(plug);
        if (topPlug == MayaAttrs::dagNode::instObjGroups) {
            if (msg & (MNodeMessage::kConnectionMade | MNodeMessage::kConnectionBroken)) {
                adapter->_UpdateShader();
            }
            return;
        }
        if (!(msg & MNodeMessage::kAttributeSet)) {
            return;
        }
        const MString name = topPlug.partialName(false, false, false, false, false, true);
        if (name == "grids" || name == "filename" || name == "shape") {
            adapter->_UpdateFields();
        } else if (name == "frame") {
            adapter->_UpdateFrame();
        }
    }

    static void _TimeChanged(void* clientData)
    {
        reinterpret_cast<MayaHydraAiVolumeAdapter*>(clientData)->_UpdateFrame();
    }

    static void _ShaderAttributeChanged(
        MNodeMessage::AttributeMessage msg,
        MPlug&                         plug,
        MPlug&                         otherPlug,
        void*                          clientData)
    {
        TF_UNUSED(otherPlug);
        auto* adapter = reinterpret_cast<MayaHydraAiVolumeAdapter*>(clientData);
        if (!(msg & MNodeMessage::kAttributeSet) || !adapter->_CanNotify()) {
            return;
        }
        // _ShaderPlugDirty deferred the dirty, and this message comes once the value is stored:
        // send that dirty and nothing more, or Flash would re-unpack the volume twice. With
        // nothing deferred, dirty here: an attribute-changed message nested in this set may have
        // sent it before this value was stored (see MayaHydraSceneIndex::FlushDeferredDirty).
        if (!adapter->_FlushDeferredMaterialDirty()
            && _IsTranslatedParam(MFnAttribute(MayaHydra::GetTopPlug(plug).attribute()).name())) {
            adapter->_DirtyMaterial();
        }
    }

    // An Attribute Editor slider drag sends node-dirty at every step but attribute-changed only
    // when the mouse is released, and keyed or driven parameters send only node-dirty. Maya sends
    // it before it stores the new value, so the dirty is deferred (HYDRA-2778, see
    // MayaHydraSceneIndex::DeferDirtyScope) until _ShaderAttributeChanged or the next draw.
    static void _ShaderPlugDirty(MObject& node, MPlug& plug, void* clientData)
    {
        TF_UNUSED(node);
        auto* adapter = reinterpret_cast<MayaHydraAiVolumeAdapter*>(clientData);
        if (!adapter->_CanNotify()) {
            return;
        }
        // Dirty propagation also reaches the shader's outputs, which the material does not read.
        if (!_IsTranslatedParam(MFnAttribute(MayaHydra::GetTopPlug(plug).attribute()).name())) {
            return;
        }
        const MayaHydraSceneIndex::DeferDirtyScope deferScope(*adapter->GetMayaHydraSceneIndex());
        adapter->_DirtyMaterial();
    }

    static void _ShadingEngineAttributeChanged(
        MNodeMessage::AttributeMessage msg,
        MPlug&                         plug,
        MPlug&                         otherPlug,
        void*                          clientData)
    {
        TF_UNUSED(plug);
        TF_UNUSED(otherPlug);
        if (msg & (MNodeMessage::kConnectionMade | MNodeMessage::kConnectionBroken)) {
            reinterpret_cast<MayaHydraAiVolumeAdapter*>(clientData)->_UpdateShader();
        }
    }

    const SdfPath            _materialPrimPath;
    const _SnapshotPtr       _snapshot { std::make_shared<_Snapshot>() };
    std::vector<Field>       _fields;
    MObject                  _shader;
    MObject                  _shadingEngine;
    std::vector<MCallbackId> _shaderCallbacks;
    bool                     _callbacksCreated { false };
    bool                     _filenameHasFrame { false };
};

TF_REGISTRY_FUNCTION(TfType)
{
    TfType::Define<MayaHydraAiVolumeAdapter, TfType::Bases<MayaHydraShapeAdapter>>();
}

TF_REGISTRY_FUNCTION_WITH_TAG(MayaHydraAdapterRegistry, aiVolume)
{
    MayaHydraAdapterRegistry::RegisterShapeAdapter(
        _tokens->aiVolume,
        [](MayaHydraSceneIndex* mayaHydraSceneIndex, const MDagPath& dag) -> MayaHydraShapeAdapterPtr {
            return MayaHydraShapeAdapterPtr(new MayaHydraAiVolumeAdapter(mayaHydraSceneIndex, dag));
        });
}

PXR_NAMESPACE_CLOSE_SCOPE
