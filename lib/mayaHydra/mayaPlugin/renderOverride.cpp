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
// Copyright 2024 Autodesk, Inc. All rights reserved.
//


// GL loading library needs to be included before any other OpenGL headers.
#include <pxr/imaging/garch/glApi.h>

#include "renderOverride.h"

#if defined(USD_HAS_GPU_BUFFER_SHARING)
#include <mayaHydraLib/adapters/mhExtGpuBufferBridge.h>
#include <mayaHydraLib/adapters/mhExtGpuStreams.h>   // SetRendererBindsDeviceStreams
#endif
#include "renderRegionCommand.h"
#include "setVisibleFramePassesCommand.h"

#include "mayaColorPreferencesTranslator.h"
#include "outlineSelection.h"
#include "pluginDebugCodes.h"
#include "renderOverrideUtils.h"
#include "renderSettingsUtils.h"

#ifdef MAYAHYDRA_HAS_QT
#include "hoverEventFilter.h"
#include "mouseReleaseEventFilter.h"

#include <QGuiApplication>
#endif

#include <mayaHydraLib/mayaHydraLibInterface.h>
#include <mayaHydraLib/mhSceneModifiedGuard.h>
#include <mayaHydraLib/sceneIndex/registration.h>
#include <mayaHydraLib/sceneIndex/mhGenerativeProceduralResolvingSceneIndex.h>
#include <mayaHydraLib/pick/mhPickHit.h>
#include <mayaHydraLib/pick/mhPickHandler.h>
#include <mayaHydraLib/pick/mhPickHandlerRegistry.h>

#include <mayaHydraLib/profilingUtils.h>
#include <mayaHydraLib/renderThread/renderThreadContext.h>
#include <mayaHydraLib/renderThread/renderThreadCaptureSceneIndex.h>
#include <mayaHydraLib/renderThread/renderThreadStats.h>
#include <mayaHydraLib/hydraUtils.h>
#include <mayaHydraLib/mixedUtils.h>
#include <mayaHydraLib/tokens.h>

#include <flowViewport/fvpCameraFraming.h>
#include <flowViewport/fvpDirtyNotifier.h>
#include <flowViewport/tokens.h>
#include <flowViewport/colorPreferences/fvpColorPreferences.h>
#include <flowViewport/colorPreferences/fvpColorPreferencesTokens.h>
#include <flowViewport/debugCodes.h>
#include <flowViewport/selection/fvpSelection.h>
#include <flowViewport/API/renderViewData/fvpFilteringSceneIndicesChainManager.h>
#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
#include <flowViewport/API/renderViewData/fvpIsolateSelectManager.h>
#include <flowViewport/sceneIndex/fvpIsolateSelectSceneIndex.h>
#include <flowViewport/fvpInstruments.h>
#endif
#include <flowViewport/API/renderViewData/fvpRenderViewDataManager.h>
#include <flowViewport/API/interfacesImp/fvpDataProducerSceneIndexInterfaceImp.h>
#include <flowViewport/API/interfacesImp/fvpFilteringSceneIndexInterfaceImp.h>
#include <flowViewport/sceneIndex/fvpBBoxSceneIndex.h>
#include <flowViewport/sceneIndex/fvpReprSelectorSceneIndex.h>
#include <flowViewport/sceneIndex/fvpPassFilteringSceneIndex.h>
#include <flowViewport/selection/fvpPathMapperRegistry.h>
#include <flowViewport/imageWriter/fvpImageBufferWriter.h>
#include <flowViewport/fvpPurposeRenderTagsForPasses.h>
#include <flowViewport/colorPreferences/fvpColorChanged.h>

#include <hvt/engine/framePass.h>
#include <hvt/engine/framePassUtils.h>
#include <hvt/engine/renderIndexProxy.h>
#include <hvt/engine/taskCreationHelpers.h>
#include <hvt/engine/viewportEngine.h>
#include <hvt/tasks/resources.h>

#include <pxr/base/js/value.h>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/type.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/staticTokens.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/tf/diagnostic.h>

#include <ufe/camera.h>
#include <ufe/hierarchy.h>
#include <ufe/selection.h>
#include <ufe/namedSelection.h>
#include <ufe/path.h>
#include <ufe/pathString.h>
#include <ufe/observableSelection.h>
#include <ufe/globalSelection.h>
#include <ufe/selectionNotification.h>
#include <ufe/observer.h>

#include <ufeExtensions/Global.h>

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/instantiateSingleton.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/glf/contextCaps.h>
#include <pxr/imaging/hd/camera.h>
#include <pxr/imaging/hd/rendererPluginRegistry.h>
#include <pxr/imaging/hd/renderBuffer.h>
#include <pxr/imaging/hd/rprim.h>
#include <pxr/imaging/hd/sceneIndexPluginRegistry.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/sceneIndexPrimView.h>
#include <pxr/imaging/hd/mesh.h>
#include <pxr/imaging/hd/basisCurves.h>
#include <pxr/imaging/hd/points.h>
#include <pxr/imaging/hd/visibilitySchema.h>
#include <pxr/imaging/hdx/pickTask.h>
#include <pxr/imaging/hdx/renderTask.h>
#include <pxr/imaging/hdx/tokens.h>
#include <pxr/imaging/hgi/hgi.h>
#include <pxr/imaging/hgi/tokens.h>
#include <pxr/imaging/hd/purposeSchema.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/basisCurvesSchema.h>
#include <pxr/usd/kind/registry.h>
#include <pxr/usd/usd/prim.h>

#include <pxr/usd/usd/modelAPI.h>
#include <pxr/usd/usdGeom/imageable.h>
#include <pxr/usd/usdLux/lightAPI.h>
#include <pxr/usdImaging/usdImagingGL/engine.h>

#include <mayaUsdAPI/proxyStage.h>
#include <mayaUsdAPI/utils.h>

#include <maya/MDagPath.h>
#include <maya/M3dView.h>
#include <maya/MConditionMessage.h>
#include <maya/MDGMessage.h>
#include <maya/MDrawContext.h>
#include <maya/MFrameContext.h>
#if defined(MAYA_HAS_RENDER_ITEM_OVERRIDE_PRIVATE)
#include <maya/MPxRenderItemOverridePrivate.h>
#endif
#include <maya/MEventMessage.h>
#include <maya/MGlobal.h>
#include <maya/MNodeMessage.h>
#include <maya/MAnimControl.h>
#include <maya/MObjectHandle.h>
#include <maya/MSceneMessage.h>
#include <maya/MSelectionList.h>
#include <maya/MTimerMessage.h>

#include <maya/MUiMessage.h>
#include <maya/MFileIO.h>
#include <maya/MTypes.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <exception>
#include <iterator>
#include <limits>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include <pxr/base/tf/getenv.h>
#include <pxr/base/tf/envSetting.h>
#include <pxr/base/tf/hashset.h>
#include "envSettings.h"

using namespace MayaHydra;

namespace {

PXR_NAMESPACE_USING_DIRECTIVE

const SdfPath MAYA_NATIVE_ROOT = MayaHydraSceneIndex::GetMayaNativeRoot();

inline bool isInComponentsPickingMode(const MHWRender::MSelectionInfo& selectInfo)
{
    return selectInfo.selectable(MSelectionMask::kSelectMeshVerts)
        || selectInfo.selectable(MSelectionMask::kSelectMeshEdges)
        || selectInfo.selectable(MSelectionMask::kSelectMeshFreeEdges)
        || selectInfo.selectable(MSelectionMask::kSelectMeshFaces)
        || selectInfo.selectable(MSelectionMask::kSelectVertices)
        || selectInfo.selectable(MSelectionMask::kSelectEdges)
        || selectInfo.selectable(MSelectionMask::kSelectFacets);
}

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
std::string getRenderingDestination(
    const MHWRender::MFrameContext* frameContext
)
{
    TF_AXIOM(frameContext);
    MString viewportId;
    frameContext->renderingDestination(viewportId);
    return std::string(viewportId.asChar());
}
#endif

inline Fvp::LightsManagementSceneIndex::LightingMode convertFromMayaLightingModeToFlowViewportLightMode(MFrameContext::LightingMode mayaLightingMode)
{
    switch (mayaLightingMode) {
        case MFrameContext::kLightDefault: return Fvp::LightsManagementSceneIndex::LightingMode::kDefaultLighting;
        case MFrameContext::kAmbientLight:
            TF_WARN("Ambient/Flat lighting mode is not supported");//Fall into next switch/case as we want to return kSceneLighting
        case MFrameContext::kSceneLights: return Fvp::LightsManagementSceneIndex::LightingMode::kSceneLighting;
        case MFrameContext::kSelectedLights:
            return Fvp::LightsManagementSceneIndex::LightingMode::kSelectedLightsOnly;
        case MFrameContext::kNoLighting: return Fvp::LightsManagementSceneIndex::LightingMode::kNoLighting;
        default: return Fvp::LightsManagementSceneIndex::LightingMode::kSceneLighting;
    }
}

}

PXR_NAMESPACE_OPEN_SCOPE
// Bring the MayaHydra namespace into scope.
// The following code currently lives inside the pxr namespace, but it would make more sense to
// have it inside the MayaHydra namespace. This using statement allows us to use MayaHydra symbols
// from within the pxr namespace as if we were in the MayaHydra namespace.
// Remove this once the code has been moved to the MayaHydra namespace.
using namespace MayaHydra;

namespace {

// Not sure if we actually need a mutex guarding _allInstances, but
// everywhere that uses it isn't a "frequent" operation, so the
// extra speed loss should be fine, and I'd rather be safe.
std::mutex                       _allInstancesMutex;
std::vector<MtohRenderOverride*> _allInstances;

// Whether the user is dragging: moving a manipulator, moving the camera or scrubbing the
// time slider. MFrameContext::inUserInteraction() cannot tell, as it is also true for a
// refresh from a script.
bool _UserIsDragging()
{
#ifdef MAYAHYDRA_HAS_QT
    return QGuiApplication::mouseButtons() != Qt::NoButton;
#else
    return MHWRender::MFrameContext::userChangingViewContext();
#endif
}

//! \brief  Replaces the Hydra selection with the UFE selection, minus the Maya nodes outside the
//!         DAG (materials, sets, render globals).
//!
//! Those nodes have no Hydra prim; mapping one reports a failed mapping. The selection is copied
//! only when it holds such a node.
void replaceHydraSelection(const Fvp::SelectionSceneIndexRefPtr& selectionSceneIndex,
                           const Ufe::Selection&                 ufeSelection)
{
    const auto isNonDag = [](const Ufe::SceneItem::Ptr& item) {
        return UfeExtensions::isMayaNonDagNodePath(item->path());
    };
    if (std::none_of(ufeSelection.cbegin(), ufeSelection.cend(), isNonDag)) {
        selectionSceneIndex->ReplaceSelection(ufeSelection);
        return;
    }
    Ufe::Selection drawnItems;
    for (const auto& item : ufeSelection) {
        if (!isNonDag(item)) {
            drawnItems.append(item);
        }
    }
    selectionSceneIndex->ReplaceSelection(drawnItems);
}

//! \brief  Whether a display style draws a wireframe for objects, so VP2's wireframe items must be
//!         left alone rather than treated as selection highlighting.
//!
//! kShadeActiveOnly counts: it shades only the active object, so the unselected ones are wireframe
//! whether or not Maya also sets kWireFrame.
bool viewportDrawsWireframes(unsigned int displayStyle)
{
    constexpr unsigned int wireframeDrawingBits
        = static_cast<unsigned int>(MHWRender::MFrameContext::kWireFrame)
        | static_cast<unsigned int>(MHWRender::MFrameContext::kShadeActiveOnly);
    return (displayStyle & wireframeDrawingBits) != 0;
}

//! \brief  Post-multiply onto a projection matrix so the pick region fills the whole viewport.
MMatrix pickProjectionMatrix(
    const MMatrix& projMatrix,
    int            view_x,
    int            view_y,
    int            view_w,
    int            view_h,
    unsigned int   sel_x,
    unsigned int   sel_y,
    unsigned int   sel_w,
    unsigned int   sel_h)
{
    const double center_x = sel_x + sel_w * 0.5;
    const double center_y = sel_y + sel_h * 0.5;

    MMatrix pickMatrix;
    pickMatrix[0][0] = view_w / double(sel_w);
    pickMatrix[1][1] = view_h / double(sel_h);
    pickMatrix[3][0] = (view_w - 2.0 * (center_x - view_x)) / double(sel_w);
    pickMatrix[3][1] = (view_h - 2.0 * (center_y - view_y)) / double(sel_h);

    return projMatrix * pickMatrix;
}

//! \brief  Get the index of the hit nearest to a given cursor point.
int GetNearestHitIndex(
    const MHWRender::MFrameContext& frameContext,
    const PickHitVector&            hits,
    int                             cursor_x,
    int                             cursor_y)
{
    int nearestHitIndex = -1;

    double dist2_min = std::numeric_limits<double>::max();
    float  depth_min = std::numeric_limits<float>::max();

    for (unsigned int i = 0; i < hits.size(); i++) {
        const PickHit& hit = hits[i];
        const MPoint      worldSpaceHitPoint(
            hit.hdxPickHit.worldSpaceHitPoint[0], hit.hdxPickHit.worldSpaceHitPoint[1], hit.hdxPickHit.worldSpaceHitPoint[2]);

        // Calculate the (x, y) coordinate relative to the lower left corner of the viewport.
        double hit_x, hit_y;
        frameContext.worldToViewport(worldSpaceHitPoint, hit_x, hit_y);

        // Calculate the 2D distance between the hit and the cursor
        double dist_x = hit_x - (double)cursor_x;
        double dist_y = hit_y - (double)cursor_y;
        double dist2 = dist_x * dist_x + dist_y * dist_y;

        // Find the hit nearest to the cursor.
        if ((dist2 < dist2_min) || (dist2 == dist2_min && hit.hdxPickHit.normalizedDepth < depth_min)) {
            dist2_min = dist2;
            depth_min = hit.hdxPickHit.normalizedDepth;
            nearestHitIndex = (int)i;
        }
    }

    return nearestHitIndex;
}

// Reads "mayaHydra": { "renderSecondaryGraphics": <bool> } from the renderer plugin's
// plugInfo.json type entry.
bool rendererDrawsSecondaryGraphics(const TfToken& rendererName)
{
    if (rendererName == MayaHydraRendererTokens->HdStormRendererPlugin) {
        return true;
    }
    const TfType rendererType = TfType::FindByName(rendererName.GetString());
    if (rendererType.IsUnknown()) {
        return false;
    }
    const JsValue mayaHydraMetadata
        = PlugRegistry::GetInstance().GetDataFromPluginMetaData(rendererType, "mayaHydra");
    if (!mayaHydraMetadata.IsObject()) {
        return false;
    }
    const JsObject& metadata = mayaHydraMetadata.GetJsObject();
    const auto      it = metadata.find("renderSecondaryGraphics");
    return it != metadata.end() && it->second.IsBool() && it->second.GetBool();
}

// State of the "USD Payload Bounding Boxes" toggle of the viewport Show menu, registered by
// MayaUsd. On when the destination is not a model panel or the filter is not registered.
bool unloadedPayloadBoundsDisplayed(const MHWRender::MFrameContext& frameContext)
{
#if defined(MAYAUSDAPI_API_VERSION) && MAYAUSDAPI_API_VERSION >= 10100
    static const MString filterName = MAYAUSDAPI_NS::getPayloadBoundsDisplayFilter();
#else
    static const MString filterName("mayaUsdPayloadBoundsDisplayFilter");
#endif

    MString modelPanel;
    if (frameContext.renderingDestination(modelPanel) != MHWRender::MFrameContext::k3dViewport) {
        return true;
    }
    M3dView view;
    if (M3dView::getM3dViewFromModelPanel(modelPanel, view) != MStatus::kSuccess) {
        return true;
    }
    MStatus    status;
    const bool displayed = view.pluginObjectDisplay(filterName, &status);
    return status ? displayed : true;
}
} // namespace

class MtohRenderOverride::SelectionObserver : public Ufe::Observer
{
public:
    SelectionObserver(MtohRenderOverride& renderOverride)
        : Ufe::Observer(), _renderOverride(renderOverride)
    {}

    void operator()(const Ufe::Notification& notification) override
    {
        // During Maya file read, each node will be selected in turn, so we get
        // notified for each node in the scene.  Prune this out.
        if (MFileIO::isOpeningFile()) {
            return;
        }

        _renderOverride.SelectionChanged(
            dynamic_cast<const Ufe::SelectionChanged&>(notification));
    }

private:
    MtohRenderOverride& _renderOverride;
};

// Forwards Flow Viewport color preference changes to the render override, so outline and
// wireframe colors update live when the user edits Maya's color preferences.
class MtohRenderOverride::ColorPreferencesObserver : public Ufe::Observer
{
public:
    ColorPreferencesObserver(MtohRenderOverride& renderOverride)
        : Ufe::Observer(), _renderOverride(renderOverride)
    {}

    void operator()(const Ufe::Notification& notification) override
    {
        // Only these three colors are consumed (RefreshColors and _BuildOutlineStyle). Filter out
        // the others (e.g. vertex/edge/face selection colors) since handling a change can dirty
        // the whole scene.
        const auto* colorChanged = dynamic_cast<const Fvp::ColorChanged*>(&notification);
        if (!colorChanged) {
            return;
        }
        const PXR_NS::TfToken& token = colorChanged->token();
        if (token == FvpColorPreferencesTokens->wireframeSelection
            || token == FvpColorPreferencesTokens->wireframeSelectionSecondary
            || token == FvpColorPreferencesTokens->polymeshDormant) {
            // The token is forwarded because the three colors reach different sets of prims.
            _renderOverride.ColorPreferencesChanged(token);
        }
    }

private:
    MtohRenderOverride& _renderOverride;
};

// MtohRenderOverride is a rendering override class for the viewport to use Hydra instead of VP2.0.
MtohRenderOverride::MtohRenderOverride(const MtohRendererDescription& desc)
    : MHWRender::MRenderOverride(desc.overrideName.GetText())
    , _rendererDesc(desc)
    , _sceneIndexRegistry(nullptr)
    , _globals(MtohRenderGlobals::GetInstance())
    , _hgi(Hgi::CreatePlatformDefaultHgi())
    , _hgiDriver { HgiTokens->renderDriver, VtValue(_hgi.get()) }
    , _fvpSelectionTracker(new Fvp::SelectionTracker)
    , _ufeSn(Ufe::NamedSelection::get("MayaSelectTool"))
    , _mayaSelectionObserver(std::make_shared<SelectionObserver>(*this))
    , _colorPreferencesObserver(std::make_shared<ColorPreferencesObserver>(*this))
    , _isUsingHdSt(desc.rendererName == MayaHydraRendererTokens->HdStormRendererPlugin)
    , _isUsingHdFlash(desc.rendererName == MayaHydraRendererTokens->HdFlashRendererPlugin)
{
    TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_RESOURCES)
        .Msg(
            "MtohRenderOverride created (%s - %s - %s)\n",
            _rendererDesc.rendererName.GetText(),
            _rendererDesc.overrideName.GetText(),
            _rendererDesc.displayName.GetText());
    _ID = MAYA_NATIVE_ROOT.AppendChild(
                  TfToken(TfStringPrintf("_MayaHydra_%s_%p", desc.rendererName.GetText(), this)));

    MStatus status;
    auto    id
        = MSceneMessage::addCallback(MSceneMessage::kBeforeNew, _ClearHydraCallback, this, &status);
    if (status) {
        _callbacks.append(id);
    }
    id = MSceneMessage::addCallback(MSceneMessage::kBeforeOpen, _ClearHydraCallback, this, &status);
    if (status) {
        _callbacks.append(id);
    }

    // Observe the UFE selection.
    auto sn = Ufe::GlobalSelection::get();
    TF_AXIOM(sn);
    sn->addObserver(_mayaSelectionObserver);

    // Observe host color preference changes so the outline style stays in sync.
    Fvp::ColorPreferences::getInstance().addObserver(_colorPreferencesObserver);

    // Setup the playblast watch.
    // _playBlasting is forced to true here so we can just use _PlayblastingChanged below
    //
    _playBlasting = true;
    MConditionMessage::addConditionCallback(
        "playblasting", &MtohRenderOverride::_PlayblastingChanged, this, &status);
    MtohRenderOverride::_PlayblastingChanged(false, this);

    _defaultLight.SetSpecular(GfVec4f(0.0f));
    _defaultLight.SetAmbient(GfVec4f(0.0f));

    {
        std::lock_guard<std::mutex> lock(_allInstancesMutex);
        _allInstances.push_back(this);
    }

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
    Fvp::Instruments::instance().set(kNbViewSelectedChangedCalls, VtValue(_nbViewSelectedChangedCalls));
#endif

    // Tell the Viewport Toolbox where to find its resources.
    std::filesystem::path pluginPath = MtohGetMayaHydraPluginLocation();
    // Prefer include/hvt/resources 2 folders up from the plugin folder, else the nearest ancestor
    // of the plugin folder that has it.
    if (!pluginPath.empty()) {
        const std::filesystem::path resourceSubPath
            = std::filesystem::path("include") / "hvt" / "resources";
        std::filesystem::path resourcePath
            = pluginPath.parent_path().parent_path() / resourceSubPath;
        for (std::filesystem::path dir = pluginPath;
             !std::filesystem::exists(resourcePath);
             dir = dir.parent_path()) {
            resourcePath = dir / resourceSubPath;
            if (dir == dir.parent_path()) {
                break;
            }
        }

        // Without the resources, Viewport Toolbox features that load shaders (such as outline
        // selection highlighting) draw incorrectly.
        if (!std::filesystem::exists(resourcePath)) {
            MGlobal::displayError(
                MString(
                    "MayaHydra: Viewport Toolbox resources (include/hvt/resources) not found at or "
                    "above the plugin folder: ")
                + pluginPath.string().c_str()
                + ". Outline selection highlighting and other Viewport Toolbox features will not "
                  "work.");
        } else {
            hvt::SetResourceDirectory(resourcePath);
        }
    }
}

MtohRenderOverride::~MtohRenderOverride()
{
    TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_RESOURCES)
        .Msg(
            "MtohRenderOverride destroyed (%s - %s - %s)\n",
            _rendererDesc.rendererName.GetText(),
            _rendererDesc.overrideName.GetText(),
            _rendererDesc.displayName.GetText());

    if (_mayaSelectionObserver) {
        if (auto sn = Ufe::GlobalSelection::get()) {
            sn->removeObserver(_mayaSelectionObserver);
        }
    }

    if (_colorPreferencesObserver) {
        Fvp::ColorPreferences::getInstance().removeObserver(_colorPreferencesObserver);
    }

    if (_timerCallback) {
        MMessage::removeCallback(_timerCallback);
    }

    if (_timeChangeCallback) {
        MMessage::removeCallback(_timeChangeCallback);
        _timeChangeCallback = 0;
    }

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
    if (_viewSelectedChangedCb) {
        MMessage::removeCallback(_viewSelectedChangedCb);
    }
#endif

    constexpr bool fullReset = true;
    ClearHydraResources(fullReset);

    _operations.clear();

    MMessage::removeCallbacks(_callbacks);
    _callbacks.clear();
    for (auto& panelAndCallbacks : _renderPanelCallbacks) {
        MMessage::removeCallbacks(panelAndCallbacks.second);
    }

    if (!_allInstances.empty()) {
        std::lock_guard<std::mutex> lock(_allInstancesMutex);
        _allInstances.erase(
            std::remove(_allInstances.begin(), _allInstances.end(), this), _allInstances.end());
    }
}

HdRenderDelegate* MtohRenderOverride::_GetRenderDelegate(int framePassIndex /*= 0*/)
{
    if (framePassIndex < 0 || framePassIndex >= static_cast<int> (_framePassesData.size())) {
        TF_CODING_ERROR("Invalid pass index: %d", framePassIndex);
        return nullptr;
    }
    
    const auto& renderIndexProxy = (_framePassesData[framePassIndex] && _framePassesData[framePassIndex]->HasRenderIndexProxy())
        ? _framePassesData[framePassIndex]->GetRenderIndexProxy()
        : nullptr;

    return renderIndexProxy ? renderIndexProxy->RenderIndex()->GetRenderDelegate() : nullptr;
}

HdRenderDelegate* MtohRenderOverride::_GetRenderDelegate(int framePassIndex /*= 0*/) const
{
    if (framePassIndex < 0 || framePassIndex >= static_cast<int> (_framePassesData.size())) {
        TF_CODING_ERROR("Invalid pass index: %d", framePassIndex);
        return nullptr;
    }

    const auto& renderIndexProxy = (_framePassesData[framePassIndex] && _framePassesData[framePassIndex]->HasRenderIndexProxy())
        ? _framePassesData[framePassIndex]->GetRenderIndexProxy()
        : nullptr;

    return renderIndexProxy ? renderIndexProxy->RenderIndex()->GetRenderDelegate()
        : nullptr;
}

void MtohRenderOverride::UpdateRenderGlobals(
    const MtohRenderGlobals& globals,
    const TfToken&           attrName)
{
    // If no attribute or attribute starts with 'mayaHydra', these setting wil be applied on the
    // next call to MtohRenderOverride::Render, so just force an invalidation
    // XXX: This will need to change if mayaHydra settings should ever make it to the delegate
    // itself.

    // If the attribute name does not start with mayaHydra, or mayaHydra is
    // not found.
    if (attrName.GetString().find("mayaHydra") != 0) {
        std::lock_guard<std::mutex> lock(_allInstancesMutex);
        for (auto* instance : _allInstances) {
            const auto& rendererName = instance->_rendererDesc.rendererName;

            // If no attrName or the attrName is the renderer, then update everything
            const size_t attrFilter = (attrName.IsEmpty() || attrName == rendererName) ? 0 : 1;
            if (attrFilter && !instance->_globals.AffectsRenderer(attrName, rendererName)) {
                continue;
            }

            // Will be applied in _InitHydraResources later anyway. A renderer not drawing in any
            // viewport has no frame pass, so skip it rather than ask for one.
            if (instance->_framePassesData.empty()) {
                continue;
            }
            if (auto* renderDelegate = instance->_GetRenderDelegate()) {
                // The render thread reads the settings while it renders.
                instance->_WaitForRenderThreadIdle();
                instance->_globals.ApplySettings(
                    renderDelegate,
                    instance->_rendererDesc.rendererName,
                    TfTokenVector(attrFilter, attrName));
                if (attrFilter) {
                    break;
                }
            }
        }
    } 
    else {
        // mayaHydraSelectionHighlightMode and mayaHydraForceDisableSelectionHighlight are consumed
        // at resource-init time, so changing either flags a clear and reinitialize on the next
        // render. The mode only matters for the renderers that support the outline; force-disable
        // affects every renderer.
        if (attrName.GetString().find("SelectionHighlight") != std::string::npos) {
            const bool outlineRenderersOnly
                = attrName.GetString().find("SelectionHighlightMode") != std::string::npos;
            std::lock_guard<std::mutex> lock(_allInstancesMutex);
            for (auto* instance : _allInstances) {
                if (!outlineRenderersOnly || instance->_RendererSupportsOutline()) {
                    instance->_needsClear = true;
                }
            }
        }
        else if (attrName.GetString().find("DefaultOutlines") != std::string::npos) {
            // enableDefaultOutlines is an OutlineStyle field: a style refresh is enough.
            std::lock_guard<std::mutex> lock(_allInstancesMutex);
            for (auto* instance : _allInstances) {
                instance->_outlineStyleDirty = true;
            }
        }
        else if (attrName.GetString().find("HoverHighlighting") != std::string::npos
                 || attrName.GetString().find("InteractiveHitTest") != std::string::npos) {
            // Push the outline inputs once more so that turning hover or the hit test off clears
            // the last hover path from the manager.
            std::lock_guard<std::mutex> lock(_allInstancesMutex);
            for (auto* instance : _allInstances) {
                instance->_outlineInputsDirty = true;
            }
        }
        else if (attrName.GetString().find("Purpose") != std::string::npos) {
            //One of the render purpose attributes just changed
            //Get purpose render tag from attribute name
            const PXR_NS::TfToken purposeRenderTag
                = RenderGlobalsUtils::GetPurposeRenderTagFromAttrName(attrName);

            if (!purposeRenderTag.IsEmpty()) {
                std::lock_guard<std::mutex> lock(_allInstancesMutex);
                for (auto* instance : _allInstances) {
                    // The render tags are task parameters the render thread reads.
                    instance->_WaitForRenderThreadIdle();
                    Fvp::FramePassDataPtrVector& framePassDataArray
                        = instance->_framePassesData;
                    for (auto& framePassData : framePassDataArray) {
                        if (framePassData && framePassData->IsValid()) {
                            auto params = instance->_globals.delegateParams;
                            framePassData->_renderTagsUpdateFn(params.renderPurpose, params.proxyPurpose, params.guidePurpose);
                            framePassData->DirtyPrimsFromPurposeRenderTag(purposeRenderTag);
                        }
                    }
                }
            }
        }
    }

    // Less than ideal still
    MGlobal::executeCommandOnIdle("refresh -f");
}

VtValue MtohRenderOverride::_GetUsedGPUMemory() const
{
    // Currently, only Storm is the known/tested renderer that provides GPU stats
    // via the Render Delegate.
    HdRenderDelegate* renderDelegate = _GetRenderDelegate();
    if (_isUsingHdSt && renderDelegate)
    {
        VtDictionary hdStRenderStat = renderDelegate->GetRenderStats();
        return hdStRenderStat[HdPerfTokens->gpuMemoryUsed.GetString()];
    }
    return VtValue();
}

int MtohRenderOverride::DrainAllRenderThreads()
{
    int drained = 0;

    std::lock_guard<std::mutex> lock(_allInstancesMutex);
    for (auto* instance : _allInstances) {
        if (!instance->_initializationSucceeded) {
            continue;
        }
        if (instance->_renderThread && instance->_renderThread->IsRunning()) {
            // False only when the GPU work overran its budget; the render thread is idle.
            instance->_renderThread->WaitForQuiescence();
            instance->_ReleaseRenderThreadCapture();
            instance->_SetDeferCallbackRemovals(false);
            ++drained;
        }
    }
    return drained;
}

std::pair<int, int> MtohRenderOverride::LastRenderTargetSize()
{
    std::lock_guard<std::mutex> lock(_allInstancesMutex);
    for (auto* instance : _allInstances) {
        if (!instance->_initializationSucceeded) {
            continue;
        }
        const int width = static_cast<int>(instance->_viewport[2]);
        const int height = static_cast<int>(instance->_viewport[3]);
        if (width > 0 && height > 0) {
            return { width, height };
        }
    }
    return { 0, 0 };
}

int MtohRenderOverride::GetUsedGPUMemory()
{
    size_t totalGPUMemory = 0;
    std::lock_guard<std::mutex> lock(_allInstancesMutex);
    for (auto* instance : _allInstances) {
        const VtValue usedGpuMemory = instance->_GetUsedGPUMemory();
        if (usedGpuMemory.IsHolding<size_t>()) {
            totalGPUMemory += usedGpuMemory.UncheckedGet<size_t>();
        } else if (usedGpuMemory.IsHolding<int>()) {
            totalGPUMemory += usedGpuMemory.UncheckedGet<int>();
        }
    }
    return static_cast<int>(totalGPUMemory / (1024u * 1024u));
}

std::map<std::string, int> MtohRenderOverride::GetSceneStatistics()
{
    std::map<std::string, int> stats = {
        {"primitives", 0},
        {"mesh", 0},
        {"mesh.points", 0},
        {"mesh.faces", 0},
        {"curve", 0},
        {"curve.points", 0},
        {"point", 0},
    };

    // Pick the instance that is actually DRAWING, not merely the first one that
    // initialised.
    //
    // There is one MtohRenderOverride per renderer, and switching renderer does
    // not tear the old one down immediately. The previous version took the first
    // instance with a render index and stopped, so after a renderer switch it
    // reported the previous renderer's (by then empty) scene and returned all
    // zeros. That is indistinguishable from "the scene is empty", which made the
    // command useless for exactly the renderer-comparison it was reached for.
    //
    // _renderPanelCallbacks is non-empty precisely while a panel is drawing
    // through that instance, so it is the honest test for "active".
    MtohRenderOverride* instance = nullptr;
    size_t              candidates = 0;
    {
        std::lock_guard<std::mutex> lock(_allInstancesMutex);
        for (auto* inst : _allInstances) {
            if (!inst->_initializationSucceeded || !inst->renderIndex()) {
                continue;
            }
            ++candidates;
            if (!inst->_renderPanelCallbacks.empty()) {
                instance = inst;   // drawing right now - prefer it
                break;
            }
            if (!instance) {
                instance = inst;   // fallback, keeps the old behaviour
            }
        }
    }

    if (!instance || !instance->renderIndex()) {
        // Say so, rather than returning a zero-filled map that reads as "the
        // scene is empty". A diagnostic that cannot distinguish "no data" from
        // "no geometry" sends the reader chasing the wrong bug.
        stats["error.noActiveRenderer"] = 1;
        stats["error.candidateInstances"] = static_cast<int>(candidates);
        return stats;
    }

    // Which renderer answered, so a renderer comparison cannot silently
    // compare one renderer against itself.
    stats["renderer." + std::string(instance->_rendererDesc.rendererName.GetText())] = 1;

    // THIS COMMAND ONLY SEES RenderIndex-BASED RENDERERS.
    //
    // Everything below walks HdRenderIndex::GetRprimIds(). A renderer that does
    // not go through the render index populates nothing
    // there, so every count comes back 0 and reads exactly like an empty scene.
    // That cost real debugging time: a viewport with visible geometry
    // reported "primitives 0", which was taken as evidence the prims were
    // missing.
    //
    // It cannot be detected reliably from here (an empty render index is an
    // empty render index), so the result says so instead. If you see
    // warning.zeroPrimsWhileDrawing, do not conclude the scene is empty - use
    // the Hydra Scene Browser, which inspects the SCENE INDEX and is therefore
    // renderer-agnostic.
    const bool drawing = !instance->_renderPanelCallbacks.empty();

    // Get stats for all passes, avoiding double-counting when passes share the same render index
    const int numFramePasses = instance->_GetNumFramePasses();
    
    // Track which prims we've already counted to avoid double-counting
    std::set<SdfPath> seenPrims;
    
    // We are going to get the prims from all passes, but avoid double counting
    // the geometry (topology/verts) is defined in only one of the passes
    for (int i = 0; i < numFramePasses; ++i) { 
        auto* renderIndex = instance->renderIndex(i);
        if (!renderIndex) {
            continue;
        }
        
        auto primIds = renderIndex->GetRprimIds();
        
        for (const auto& primId : primIds) {
            auto* rprim = renderIndex->GetRprim(primId);
            if (!rprim) {
                continue;
            }

            // Check if we've already counted this prim
            bool isNewPrim = (seenPrims.find(primId) == seenPrims.end());
            if (isNewPrim) {
                seenPrims.insert(primId);
                stats["primitives"]++;
            }

            auto* mesh = dynamic_cast<const HdMesh*>(rprim);
            if (mesh) {
                if (isNewPrim) {
                    stats["mesh"]++;
                }
                auto sceneIndexPrim = renderIndex->GetTerminalSceneIndex()->GetPrim(primId);
                auto meshSchema = HdMeshSchema::GetFromParent(sceneIndexPrim.dataSource);
                if (meshSchema.IsDefined()) {
                    auto meshTopology = meshSchema.GetTopology();
                    if (meshTopology.IsDefined()) {
                        auto faceVertexCounts = meshTopology.GetFaceVertexCounts();
                        auto faceVertexIndices = meshTopology.GetFaceVertexIndices();
                        if (faceVertexCounts && faceVertexIndices) {
                            auto counts = faceVertexCounts->GetTypedValue(0.0f);
                            auto indices = faceVertexIndices->GetTypedValue(0.0f);
                            stats["mesh.faces"] += counts.size();
                            if (!indices.empty()) {
                                int maxIndex = *std::max_element(indices.begin(), indices.end());
                                stats["mesh.points"] += maxIndex + 1;
                            }
                        }
                    }

                }
                continue;
            }

            auto* curves = dynamic_cast<const HdBasisCurves*>(rprim);
            if (curves) {
                if (isNewPrim) {
                    stats["curve"]++;
                }
                auto sceneIndexPrim = renderIndex->GetTerminalSceneIndex()->GetPrim(primId);
                auto curvesSchema = HdBasisCurvesSchema::GetFromParent(sceneIndexPrim.dataSource);
                if (curvesSchema.IsDefined()) {
                    auto curvesTopology = curvesSchema.GetTopology();
                    if (curvesTopology.IsDefined()) {
                        auto curveIndices = curvesTopology.GetCurveIndices();
                        if (curveIndices) {
                            auto indices = curveIndices->GetTypedValue(0.0f);
                            if (!indices.empty()) {
                                int maxIndex = *std::max_element(indices.begin(), indices.end());
                                stats["curve.points"] += maxIndex + 1;
                            }
                        }
                    }
                }
                continue;
            }

            auto* points = dynamic_cast<const HdPoints*>(rprim);
            if (points) {
                if (isNewPrim) {
                    stats["point"]++;
                }
                continue;
            }
        }
    }
    if (drawing && stats["primitives"] == 0) {
        // Either the scene really is empty, or this renderer does not use the
        // render index. Say both rather than implying the first.
        stats["warning.zeroPrimsWhileDrawing"] = 1;
    }

    return stats;
}

std::vector<MString> MtohRenderOverride::AllActiveRendererNames()
{
    std::vector<MString> renderers;

    std::lock_guard<std::mutex> lock(_allInstancesMutex);
    for (auto* instance : _allInstances) {
        if (instance->_initializationSucceeded) {
            renderers.push_back(instance->_rendererDesc.rendererName.GetText());
        }
    }
    return renderers;
}

TfTokenVector MtohRenderOverride::GetAvailableFramePassAovs(int passIndex)
{
    TfTokenVector aovs;

    std::lock_guard<std::mutex> lock(_allInstancesMutex);
    for (auto* instance : _allInstances) {
        if (instance->_initializationSucceeded
            && passIndex < static_cast<int>(instance->_framePassesData.size())) {
            // Can't rely on UsdImagingGLEngine::GetRenderAovs() as creating a temp UsdImagingGLEngine with same hgi 
            // may interfere with the current renderer, just copy the same implementation here
            TfTokenVector currAovs;
            const auto    renderIndex = instance->renderIndex(passIndex);
            HdRenderDelegate* renderDelegate
                = renderIndex ? renderIndex->GetRenderDelegate() : nullptr;
            if (renderIndex && renderDelegate
                && renderIndex->IsBprimTypeSupported(HdPrimTypeTokens->renderBuffer)) {

                static const TfToken candidates[] = { HdAovTokens->primId,
                                                      HdAovTokens->depth,
                                                      HdAovTokens->normal,
#if PXR_VERSION > 2411
                                                      HdAovTokens->Neye,
#endif
                                                      HdAovTokensMakePrimvar(TfToken("st")) };

                currAovs = { HdAovTokens->color };
                for (auto const& aov : candidates) {
                    if (renderDelegate->GetDefaultAovDescriptor(aov).format
                        != HdFormatInvalid) {
                        currAovs.push_back(aov);
                    }
                }
            }
            aovs.insert(aovs.end(), currAovs.begin(), currAovs.end());
        }
    }
    return aovs;
}

SdfPathVector MtohRenderOverride::RendererRprims(TfToken rendererName, bool visibleOnly)
{
    MtohRenderOverride* instance = GetByName(rendererName);
    if (!instance) {
        return SdfPathVector();
    }

    // We need to find the right render index from a framePassData and get its RPrims.
    SdfPathVector primIds;
    const int     numFramePassesData = static_cast<int>(instance->_framePassesData.size());
    for (int i = 0; i < numFramePassesData; ++i) {
        const auto& framePassData = instance->_framePassesData[i];
        if (!framePassData) {
            continue;
        }
        
        const std::string& rendererNameFromPass = framePassData->_rendererName.GetString();
        if (rendererName != rendererNameFromPass){
            continue;
        }

        auto* renderIndex = (framePassData->_renderIndexProxy)
            ? framePassData->_renderIndexProxy->RenderIndex()
            : nullptr;
        if (!renderIndex) {
            continue;
        }
        
        //Do a copy as we may remove some of them
        SdfPathVector tempPrimIds = renderIndex->GetRprimIds();
        if (visibleOnly) {
            tempPrimIds.erase(
                std::remove_if(
                    tempPrimIds.begin(),
                    tempPrimIds.end(),
                    [renderIndex](const SdfPath& primId) {
                        auto* rprim = renderIndex->GetRprim(primId);
                        if (!rprim)
                            return true;
                        return !rprim->IsVisible();
                    }),
                tempPrimIds.end());
        }

        // Scene-index-native delegates such as Flash consume geometry directly from their
        // terminal scene index and therefore do not publish HdRprims. Include their visible
        // gprims so this testing command remains a renderer-independent view of renderable paths.
        if (const auto& terminalSceneIndex = renderIndex->GetTerminalSceneIndex()) {
            for (const SdfPath& primPath :
                 HdSceneIndexPrimView(terminalSceneIndex, SdfPath::AbsoluteRootPath())) {
                const HdSceneIndexPrim prim = terminalSceneIndex->GetPrim(primPath);
                if (!HdPrimTypeIsGprim(prim.primType)) {
                    continue;
                }
                const HdBoolDataSourceHandle visibility =
                    HdVisibilitySchema::GetFromParent(prim.dataSource).GetVisibility();
                if (visibleOnly && visibility && !visibility->GetTypedValue(0.0f)) {
                    continue;
                }
                tempPrimIds.push_back(primPath);
            }
        }

        // Deduplicate prims in case they were both in the render index and scene index
        tempPrimIds.erase(std::unique(tempPrimIds.begin(), tempPrimIds.end()), tempPrimIds.end());

        // Concatenate results
        if (tempPrimIds.size()) { 
            primIds.reserve(
                primIds.size() + tempPrimIds.size()); // Reserve space to avoid reallocations
            primIds.insert(
                primIds.end(), tempPrimIds.begin(), tempPrimIds.end()); // Insert all elements
        }
    }

    // Sort them by lexicographically order
    std::sort(primIds.begin(), primIds.end(), std::less<SdfPath>());
    return primIds;
}

SdfPath MtohRenderOverride::RendererSceneDelegateId(TfToken rendererName, TfToken sceneDelegateName)
{
    MtohRenderOverride* instance = GetByName(rendererName);
    if (!instance) {
        return SdfPath();
    }

    if (instance->_mayaHydraSceneIndex) {
        return instance->_mayaHydraSceneIndex->GetDelegateID(sceneDelegateName);
    }
    return SdfPath();
}

bool MtohRenderOverride::HasConverged(TfToken rendererName)
{
    MtohRenderOverride* instance = GetByName(rendererName);
    if (!instance) {
        return false;
    }
    return instance->_isConverged;
}

void MtohRenderOverride::_DetectMayaDefaultLighting(const MHWRender::MDrawContext& drawContext)
{
    constexpr auto considerAllSceneLights = MHWRender::MDrawContext::kFilteredIgnoreLightLimit;

    const auto numLights = drawContext.numberOfActiveLights(considerAllSceneLights);
    auto       foundMayaDefaultLight = false;
    if (numLights == 1) {
        auto* lightParam = drawContext.getLightParameterInformation(0, considerAllSceneLights);
        if (lightParam != nullptr && !lightParam->lightPath().isValid()) {
            // This light does not exist so it must be the
            // default maya light
            MFloatPointArray positions;
            MFloatVector     direction;
            auto             intensity = 0.0f;
            MColor           color;
            auto             hasDirection = false;
            auto             hasPosition = false;

            // Maya default light has no position, only direction
            drawContext.getLightInformation(
                0,
                positions,
                direction,
                intensity,
                color,
                hasDirection,
                hasPosition,
                considerAllSceneLights);

            if (hasDirection && !hasPosition) {

#if defined(HD_API_VERSION) && HD_API_VERSION >= 74 // For USD 24.11+
                intensity /= M_PI;//Is a HdPrimTypeTokens->simpleLight
#endif

                // Note for devs : if you update more parameters in the default light, don't forget
                // to update MtohDefaultLightDelegate::SetDefaultLight and MayaViewportSceneIndex::SetDefaultLight, currently there are only 3 :
                // position, diffuse, specular
                GfVec3f position;
                GetDirectionalLightPositionFromDirectionVector(position, {direction.x, direction.y, direction.z});
                _defaultLight.SetPosition({ position.data()[0], position.data()[1], position.data()[2], 0.0f });
                _defaultLight.SetDiffuse(
                    { intensity * color.r, intensity * color.g, intensity * color.b, 1.0f });
                _defaultLight.SetSpecular(
                    { intensity * color.r, intensity * color.g, intensity * color.b, 1.0f });
                foundMayaDefaultLight = true;
            }
        }
    }

    TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_DEFAULT_LIGHTING)
        .Msg(
            "MtohRenderOverride::"
            "_DetectMayaDefaultLighting() "
            "foundMayaDefaultLight=%i\n",
            foundMayaDefaultLight);

    if (foundMayaDefaultLight != _hasDefaultLighting) {
        _hasDefaultLighting = foundMayaDefaultLight;
        TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_DEFAULT_LIGHTING)
            .Msg(
                "MtohRenderOverride::"
                "_DetectMayaDefaultLighting() clearing! "
                "_hasDefaultLighting=%i\n",
                _hasDefaultLighting);
    }
}

SdfPath MtohRenderOverride::_ResolveCameraPrimPath(const MHWRender::MFrameContext& frameContext)
{
    MStatus       status;
    const MString ufePathString = frameContext.getCurrentUfeCameraPath(&status);
    if (!status || ufePathString.length() == 0) {
        return {};
    }
    // Maya builds this string, so it is a valid UFE path.
    const Ufe::Path ufePath = Ufe::PathString::path(ufePathString.asChar());

    if (ufePath.runTimeId() == UfeExtensions::getMayaRunTimeId()) {
        const MDagPath camPath = frameContext.getCurrentCameraPath(&status);
        if (!status || !_mayaHydraSceneIndex) {
            return {};
        }
        return _mayaHydraSceneIndex->GetCameraPrimPath(camPath);
    }

    // Only runtimes that registered a path mapper (MayaUSD) publish camera prims. Checking first
    // keeps the registry's no-mapping warning out of every draw.
    if (!Fvp::PathMapperRegistry::Instance().HasMapper(ufePath)) {
        return {};
    }
    const Fvp::PrimSelections selections = Fvp::ufePathToPrimSelections(ufePath);
    // A camera is not instanced, so it maps to exactly one prim, as in
    // mhExternalCameraResolvingSceneIndex.
    if (selections.size() != 1) {
        return {};
    }
    return selections.front().primPath;
}

MtohRenderOverride::PanelCameraFraming MtohRenderOverride::_ComputePanelCameraFraming(
    const MHWRender::MFrameContext& frameContext,
    const GfMatrix4d&               projectionMatrix,
    const GfVec2i&                  panelSize)
{
    // Every delegate renders through the camera prim translated from the Maya or USD camera, so
    // that it gets the render parameters the free camera lacks. The free camera is only used when
    // there is no camera prim to bind.
    //
    // For USD orthographic cameras, the solved display window reproduces Maya's projection
    // matrix, so that Hydra matches VP2 picking. That matrix comes from the Maya proxy camera
    // shape, which does not pick up the USD camera's orthographic width (EMSUSD-1393), so both
    // differ from the USD camera's own framing until that is fixed.
    PanelCameraFraming result;
    result.cameraPath = _ResolveCameraPrimPath(frameContext);

    // The camera prim holds the raw camera attributes, shared by every panel looking through that
    // camera. Each panel's overscan, 2D pan/zoom, film transforms, etc. are reproduced by
    // disabling window conforming and solving the display window so that the framed prim
    // projection equals Maya's projection matrix.
    // Every pass uses the same Maya projection matrix.
    // The display window is solved once, from the main pass.
    if (!result.cameraPath.IsEmpty() && _GetNumFramePasses() > 0 && _GetFramePass(0)) {
        // Compute the base projection matrix of the camera prim.
        result.cameraPrimProjection = Fvp::computeCameraPrimProjection(
            _GetFramePass(0)->GetRenderIndex()->GetTerminalSceneIndex(), result.cameraPath);
        if (result.cameraPrimProjection) {
            result.solvedWindow = Fvp::solveDisplayWindow(
                projectionMatrix, *result.cameraPrimProjection, panelSize);
        }
    }
    return result;
}

MStatus MtohRenderOverride::Render(
    const MHWRender::MDrawContext&                         drawContext,
    const MHWRender::MDataServerOperation::MViewportScene& scene)
{
    // It would be good to clear the resources of the overrides that are
    // not in active use, but I'm not sure if we have a better way than
    // the idle time we use currently. The approach below would break if
    // two render overrides were used at the same time.
    // for (auto* override: _allInstances) {
    //     if (override != this) {
    //         override->ClearHydraResources();
    //     }
    // }
    MH_PROFILE_FUNCTION();
    // Name the destination, because Render() running more than once per
    // refresh is ambiguous without it: two different destinations mean two
    // panels each drawing their own frame, while the SAME destination twice
    // means one panel is being rendered twice. Those call for different
    // answers, and the bare message could not tell them apart.
    MString destinationName;
    const auto destination = drawContext.renderingDestination(destinationName);
    TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_RENDER)
        .Msg("MtohRenderOverride::Render() destination=%s (type %d) scene.changed=%s\n",
             destinationName.asChar(), int(destination),
             scene.changed() ? "yes" : "no");

    // We can use the mayaHydraSetVisibleFramePasses command to set the visible passes

    // Filled in below once the display style is known; read by renderFrame, which runs later.
    MayaHydraSceneIndex::RenderItemUpdateOptions renderItemOptions;

    // Split into three steps rather than one loop: only the draw touches the GPU, the
    // other two write scene indices and pass parameters. This lets the draw be described
    // entirely by the pass indices preparePasses() returns.
    auto pushSceneState = [&]() {
        MH_PROFILE_SCOPE("MtohRenderOverride::Render pushSceneState lambda");
        {
#if defined(USD_HAS_GPU_BUFFER_SHARING)
            // The copies below overwrite shared buffers the render thread's last
            // frame drew from, on its own context; queue them behind that draw.
            if (MhExtGpuBufferBridge::IsConsumerOnSeparateContext(_hgi.get()) && _renderThread) {
                _renderThread->OrderAfterLastRender();
            }
            // Render items are the only publishers of shared buffers, and the
            // frame passes below are the consumer's frame, so the producer's
            // frame has to close here. Opened even when the scene is
            // unchanged: see MhExtGpuBufferBridge::ProducerFrame.
            const MhExtGpuBufferBridge::ProducerFrame producerFrame;
#endif
            if (scene.changed() && _mayaHydraSceneIndex) {
                _mayaHydraSceneIndex->UpdateRenderItems(scene, renderItemOptions);
            }
        }

        if (_mayaViewportSceneIndex) {
            _mayaViewportSceneIndex->Update(drawContext);

            // The viewport scene index is upstream of the lights management scene index and
            // must not reference it, so forward its disabled lights from here.
            if (_lightsManagementSceneIndex)
            {
                _lightsManagementSceneIndex->SetDisabledLightsPrims(
                    _mayaViewportSceneIndex->GetDisabledLightPrims());
            }
        }

        // Update shadow collection for lights
        if (_mayaHydraSceneIndex) {
            _mayaHydraSceneIndex->UpdateLightsShadowCollection();
        }

        // Update plugin data producers
        for (auto& viewportData : Fvp::RenderViewDataManager::Get().GetAllViewData()) {
            for (auto& dataProducer : viewportData.GetDataProducerSceneIndicesData()) {
                dataProducer->UpdateVisibility();
                dataProducer->UpdateTransform();
            }
        }

        // Update plugin filtering scene indices
        std::string rendererNamesToUpdate;
        for (auto& sceneFilteringSceneIndexData :
             Fvp::FilteringSceneIndexInterfaceImp::get().getSceneFilteringSceneIndicesData()) {
            if (sceneFilteringSceneIndexData->UpdateVisibility()) {
                rendererNamesToUpdate
                    += sceneFilteringSceneIndexData->GetClient()->getRendererNames();
            }
        }
        if (!rendererNamesToUpdate.empty()) {
            Fvp::FilteringSceneIndicesChainManager::get().updateFilteringSceneIndicesChain(
                rendererNamesToUpdate);
        }
    };

    // Returns the passes that will draw, in draw order, as actual pass indices.
    auto preparePasses = [&]() -> std::vector<int> {
        MH_PROFILE_SCOPE("MtohRenderOverride::Render preparePasses lambda");
        const MIntArray& framePassesVisible    = 
            MayaHydraSetVisibleFramePasses::getVisibleFramePasses();
        int                 numVisibleFramePasses = framePassesVisible.length();
        const MString visibleAOVName = MayaHydraSetVisibleFramePasses::getAovName();
        const int           numFramePasses     = _GetNumFramePasses();
        if (numVisibleFramePasses > numFramePasses) {
            numVisibleFramePasses
                = numFramePasses;
        }

        // Drop missing passes up front so first/last below are relative to the passes
        // that actually draw. Filtering inside the draw loop instead left the background
        // uncleared or presentation disabled when an end pass was missing.
        std::vector<int> orderedPassIndices;
        orderedPassIndices.reserve(numVisibleFramePasses);
        for (int visibleIdx = 0; visibleIdx < numVisibleFramePasses; ++visibleIdx) {
            const int actualPassIndex = framePassesVisible[visibleIdx];
            if (_GetFramePass(actualPassIndex)) {
                orderedPassIndices.push_back(actualPassIndex);
            }
        }

        const int numDrawnPasses = static_cast<int>(orderedPassIndices.size());

        for (int drawIdx = 0; drawIdx < numDrawnPasses; ++drawIdx) {
            MH_PROFILE_SCOPE("MayaHydra frame pass params");
            const int actualPassIndex = orderedPassIndices[drawIdx];
            // Non-null: checked while building orderedPassIndices above.
            const hvt::FramePassPtr& currentPass = _GetFramePass(actualPassIndex);

            const bool isFirstVisiblePass   = (drawIdx == 0);
            const bool isLastVisiblePass    = (drawIdx == numDrawnPasses - 1);

            // Clear background for the first visible pass only
            currentPass->params().clearBackgroundColor = isFirstVisiblePass;
            currentPass->params().clearBackgroundDepth = isFirstVisiblePass;

            // Enable presentation for the last visible pass only. With the render thread
            // running the draw must not present: HgiInterop makes GL calls belonging to
            // the presenting thread's context, so the main thread composites instead.
            currentPass->params().enablePresentation =
                isLastVisiblePass && !_SubmitsToRenderThread();
            // Set the AOV to visualize
            // Per HVT, the AOV to visualize must be set on the last visible pass, and HdAovTokens->color must be set on other passes
            TfToken visualizeAOV = HdAovTokens->color;
            if (isLastVisiblePass) {
                const TfToken aovName = TfToken(visibleAOVName.asChar());
                // Can't rely on GetRenderBuffer(aovName) here as the AOV may not have been created yet
                const auto renderDelegate = _GetRenderDelegate(actualPassIndex);
                const bool aovNameExists = renderDelegate
                    ? renderDelegate->GetDefaultAovDescriptor(aovName).format != HdFormatInvalid
                    : false;
                visualizeAOV = (aovNameExists) ? aovName : HdAovTokens->color;
            }
            currentPass->params().visualizeAOV = visualizeAOV;

            if (!isFirstVisiblePass) {
                currentPass->params().renderParams.depthBiasEnable = true;
                currentPass->params().renderParams.depthBiasUseDefault = false;
                currentPass->params().renderParams.depthBiasConstantFactor = -1.0f;
                currentPass->params().renderParams.depthBiasSlopeFactor = -1.0f;
            }
        }

        return orderedPassIndices;
    };

    const std::string writeFileName = Fvp::ImageBufferWriter::GetFileName();
    auto              writeRequestedFile = [&]() {
        if (!writeFileName.empty()
            && !Fvp::ImageBufferWriter::Write(_fileWriterArgs, writeFileName)) {
            TF_RUNTIME_ERROR("Failed to write image to %s", writeFileName.c_str());
        }
    };

    auto renderFrame = [&](bool markTime = false) {
        MH_PROFILE_SCOPE("MtohRenderOverride::Render renderFrame lambda");

        pushSceneState();
        const std::vector<int> orderedPassIndices = preparePasses();
        // An active capture locks around reads unless held, which would serialize
        // Hydra's parallel sync on this thread.
        if (_renderThreadStarted) {
            _PrepareRenderTasks(orderedPassIndices);
            _HoldRenderThreadCapture(false);
        }
        _DrawPasses(orderedPassIndices);
        if (_renderThreadStarted) {
            _ReleaseRenderThreadCapture();
        }

        writeRequestedFile();
        _UpdateConvergence(orderedPassIndices);

        if (markTime) {
            std::lock_guard<std::mutex> lock(_lastRenderTimeMutex);
            _lastRenderTime = std::chrono::system_clock::now();
        }
    };
    if (_initializationAttempted && !_initializationSucceeded) {
        // Initialization must have failed already, stop trying.
        return MStatus::kFailure;
    }

    _DetectMayaDefaultLighting(drawContext);
    // _needsClear is only set by a selection-highlight setting change (see UpdateRenderGlobals).
    const bool clearedForModeSwitch = _needsClear.exchange(false);
    if (clearedForModeSwitch) {
        constexpr bool fullReset = false;
        ClearHydraResources(fullReset);
    }

    const unsigned int currentDisplayStyle = drawContext.getDisplayStyle();
    MayaHydraParams    delegateParams = _globals.delegateParams;
    delegateParams.displaySmoothMeshes
        = !(currentDisplayStyle & MHWRender::MFrameContext::kFlatShaded);
    delegateParams.motionBlurRequested = _motionBlurRequested;
    delegateParams.motionSampleWindow  = _activeMotionSampleWindow;

    if (!_initializationAttempted) {
        _InitHydraResources(drawContext, delegateParams);

        if (!_initializationSucceeded) {
            return MStatus::kFailure;
        }
    }

    // Must precede every scene-index-invalidating operation below, because Hydra refuses
    // invalidation while a SyncAll is in progress and that SyncAll is on the other thread.
    _WaitForRenderThreadIdle();

    const bool timeChangedWhileStopped
        = std::exchange(_timeChangedSinceRender, false) && !MAnimControl::isPlaying();

    if (clearedForModeSwitch) {
        // The rebuild dropped all VP2 render-item adapters, and Maya only re-sends changed render
        // items, so force a full re-send after the rebuild. Run on idle, since executing a command
        // from inside Render() is not safe; this frame is therefore drawn without Maya-native
        // geometry. Tests that need the post-reset state must call maya.utils.processIdleEvents()
        // and refresh again (cmds.refresh() does not flush the idle queue).
        MGlobal::executeCommandOnIdle("ogs -reset");
    }

    _SetRenderPurposeTags(delegateParams);
   
    MFrameContext::LightingMode currentMayaLightingMode = MFrameContext::LightingMode::kSceneLights;

    //This code with strings comparison will go away if we have multiple render proxies when doing multi viewports
    MString panelName;
    std::string panelNameStr;
    auto framecontext = getFrameContext();
    if (framecontext){
        framecontext->renderingDestination(panelName);
        panelNameStr = std::string(panelName.asChar());

        TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_SCENE_INDEX_CHAIN_MGMT)
            .Msg("Rendering destination is %s\n", panelName.asChar());

        currentMayaLightingMode = framecontext->getLightingMode();

        auto& manager = Fvp::RenderViewDataManager::Get();
        if (false == manager.ViewIsAlreadyRegistered(panelNameStr)){
            //Create a HydraViewportInformation
            const Fvp::InformationInterface::RenderViewDesc hydraViewportInformation(panelNameStr, true);
            const bool dataProducerSceneIndicesAdded = manager.AddRenderViewData(
                hydraViewportInformation,
                renderIndex(),
                _dataProducerMergingSceneIndexProxy,
                _CreatePassFilteringSceneIndex(_framePassesData[0])
            );

            //Update the selection since we have added data producer scene indices through manager.AddViewportInformation to the merging scene index
            if (dataProducerSceneIndicesAdded && _selectionSceneIndex){
                _needToReplaceSelection = true;
            }
            //Update the leadObjectTacker in case it could not find the current lead object which could be in a custom data producer scene index or a maya usd proxy shape scene index
            if (_leadObjectPathTracker && _leadObjectPathTracker->updatePrimSelections()) {
                // The lead resolved late, with no selection notification, so flag the outline
                // inputs here to push the lead color this frame.
                _outlineInputsDirty = true;
            }
        }
    }

    // Apply pending MayaUsd proxy shape updates before the data producer updates in renderFrame:
    // a rebuilt chain's new data producer starts at identity and visible. A rebuilt chain also
    // needs the selection replaced: until now the path mapper answered from the previous stage,
    // so a selection made since the stage change holds wrong paths.
    if (_sceneIndexRegistry && _sceneIndexRegistry->ApplyPendingUpdates() && _selectionSceneIndex) {
        _needToReplaceSelection = true;
        if (_leadObjectPathTracker) {
            _leadObjectPathTracker->updatePrimSelections();
        }
    }

    if (_needToReplaceSelection){
        replaceHydraSelection(_selectionSceneIndex, *Ufe::GlobalSelection::get());
        _needToReplaceSelection = false;
        // No selection notification comes with this replace, so push the outline inputs again.
        _outlineInputsDirty = true;
    }

    const bool currentUseDefaultMaterial = (drawContext.getDisplayStyle() & MHWRender::MFrameContext::kDefaultMaterial);

    if (_lightsManagementSceneIndex && _lightingMode != currentMayaLightingMode) {
        _lightsManagementSceneIndex->SetLightingMode(convertFromMayaLightingModeToFlowViewportLightMode(currentMayaLightingMode));
        _lightingMode = currentMayaLightingMode;
        _hasDefaultLighting = (MFrameContext::kLightDefault == _lightingMode);//Update default lighting
    }

    if (_mayaViewportSceneIndex) {
        _mayaViewportSceneIndex->SetDefaultLightEnabled(_hasDefaultLighting);
        _mayaViewportSceneIndex->SetDefaultLight(_defaultLight);
    }

    if (_mayaHydraSceneIndex) {
        _mayaHydraSceneIndex->SetParams(delegateParams);
        _mayaHydraSceneIndex->FlushPendingUpdates();
    }

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
        // Make sure the isolate selection scene index set to the proper
        // isolate selection.  We currently have a single scene index tree,
        // thus a single isolate select scene index is common to and
        // provides prims to render all viewports.
        auto& isolateSelectMgr = Fvp::IsolateSelectManager::Get();
        auto isSi = isolateSelectMgr.GetIsolateSelectSceneIndex();
        auto isolateSelection = isolateSelectMgr.GetOrCreateIsolateSelection(panelNameStr);
        if (isSi && (isSi->GetIsolateSelection() != isolateSelection)) {
            TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_SCENE_INDEX_CHAIN_MGMT)
                .Msg("Switching scene index to isolate selection %p\n", &*isolateSelection);
            // Isolate select scene index is being switched to a different
            // viewport, set its isolate selection.
            isSi->SetViewport(panelNameStr, isolateSelection);
        }
        else {
            // This case includes disabled (null pointer) isolate selection.
            TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_SCENE_INDEX_CHAIN_MGMT)
                .Msg("Re-using isolate selection %p\n", (isolateSelection ? &*isolateSelection : (void*) 0));
        }
#endif

    if (_displayStyleSceneIndex) {
       _displayStyleSceneIndex->SetRefineLevel(delegateParams.refineLevel);
    }

    // Update "Show" menu filters
    {
        auto objectExclusions = framecontext->objectTypeExclusions();

        static const TfTokenVector polygonFilters = {
            FvpPruningTokens->meshes,
            FvpPruningTokens->capsules,
            FvpPruningTokens->cones,
            FvpPruningTokens->cubes,
            FvpPruningTokens->cylinders,
            FvpPruningTokens->spheres
        };
        static const std::map<MUint64, TfTokenVector> mayaFiltersToFvpPruningTokens = {
            { MHWRender::MFrameContext::kExcludeMeshes, polygonFilters },
            { MHWRender::MFrameContext::kExcludeNurbsCurves, {FvpPruningTokens->nurbsCurves} },
            { MHWRender::MFrameContext::kExcludeNurbsSurfaces, {FvpPruningTokens->nurbsPatches} }
        };

        for (auto [mayaFilter, fvpPruningTokens] : mayaFiltersToFvpPruningTokens) {
            for (const auto& fvpPruningToken : fvpPruningTokens) {
                _pruningSceneIndex->SetFilterStatus(fvpPruningToken, objectExclusions & mayaFilter);
            }
        }

        if (_unloadedPayloadBoundsSceneIndex && framecontext) {
            _unloadedPayloadBoundsSceneIndex->SetEnabled(
                unloadedPayloadBoundsDisplayed(*framecontext));
        }
    }

    // Toggle textures in the material network
    const unsigned int currentDisplayMode = drawContext.getDisplayStyle();
    bool isTextured = currentDisplayMode & MHWRender::MFrameContext::kTextured;
    if (_pruneTexturesSceneIndex &&
        _currentlyTextured != isTextured) {
        const bool pruneTextures = !isTextured;
        _pruneTexturesSceneIndex->MarkTexturesDirty(pruneTextures);
        _currentlyTextured = isTextured;
    }

    if (_defaultMaterialSceneIndex && _useDefaultMaterial != currentUseDefaultMaterial){
        _defaultMaterialSceneIndex->Enable(currentUseDefaultMaterial);
        _useDefaultMaterial = currentUseDefaultMaterial;
    }

    // Are we using Bounding Box display style ?
    const bool usingBBoxMode = (currentDisplayStyle & MHWRender::MFrameContext::kBoundingBox) != 0;
    _bboxSceneIndex->Enable(usingBBoxMode);

    // Keyed on the setup() destination, like _hoverStates, so that _RemovePanel can erase it.
    const std::string panelKey
        = (_currentPanelName.length() > 0) ? std::string(_currentPanelName.asChar()) : panelNameStr;
    const auto         oldStyleIt = _oldDisplayStyles.find(panelKey);
    const unsigned int oldDisplayStyle
        = (oldStyleIt != _oldDisplayStyles.end()) ? oldStyleIt->second : 0u;

    renderItemOptions.legacyMayaNativeHighlightEnabled = !_SuppressLegacySelectionHighlight();
    renderItemOptions.viewportDrawsWireframes = viewportDrawsWireframes(currentDisplayStyle);
    renderItemOptions.anyViewportDrawsWireframes
        = _AnyPanelDrawsWireframes(panelKey, currentDisplayStyle);

    // Fetched lazily, at most once per frame: GetFullySelectedPaths() walks the whole selection.
    std::optional<SdfPathVector> cachedFullySelectedPaths;
    auto                         getFullySelectedPaths = [&]() -> const SdfPathVector& {
        if (!cachedFullySelectedPaths) {
            cachedFullySelectedPaths = _selection->GetFullySelectedPaths();

            // Sorted because Selection stores paths in a std::map. set_symmetric_difference and
            // isPathInSelection() rely on it.
            TF_DEV_AXIOM(
                std::is_sorted(cachedFullySelectedPaths->begin(), cachedFullySelectedPaths->end()));
        }
        return *cachedFullySelectedPaths;
    };

    // Set Required Hydra Repr (Wireframe/WireframeOnShaded/Shaded)
    // Hydra supports Wireframe and WireframeOnSurfaceRefined repr for wireframe on shaded mode.
    // Refinement level for Hydra is set in Hydra Render Globals
    const MFrameContext::WireOnShadedMode wireOnShadedMode
        = MFrameContext::wireOnShadedMode(); // Get the user preference

    // _reprSelectorSceneIndex is shared by every panel, so compare the repr this panel wants with
    // the one currently applied, not with this panel's previous display style.
    ReprTreatment wantedRepr { Fvp::ReprSelectorSceneIndex::RepSelectorType::Default,
                               /*needsReprChanged=*/false,
                               delegateParams.refineLevel };
    if ((currentDisplayStyle & MHWRender::MFrameContext::kWireFrame)
        && ((currentDisplayStyle & MHWRender::MFrameContext::kGouraudShaded)
            || (currentDisplayStyle & MHWRender::MFrameContext::kTextured))) {
        // Wireframe on top of shaded
        wantedRepr.reprType
            = (MFrameContext::WireOnShadedMode::kWireframeOnShadedFull == wireOnShadedMode)
            ? Fvp::ReprSelectorSceneIndex::RepSelectorType::WireframeOnSurfaceRefined
            : Fvp::ReprSelectorSceneIndex::RepSelectorType::WireframeOnSurface;
        wantedRepr.needsReprChanged = true;
    } else if (currentDisplayStyle & MHWRender::MFrameContext::kWireFrame) {
        // wireframe only, not on top of shaded
        wantedRepr.reprType = Fvp::ReprSelectorSceneIndex::RepSelectorType::WireframeRefined;
        wantedRepr.needsReprChanged = true;
    }

    // SetReprType() dirties every prim, which makes a whole-scene color invalidation redundant.
    const bool reprWillBePushed = _reprSelectorSceneIndex
        && (!_appliedReprTreatment || *_appliedReprTreatment != wantedRepr);

    // Every prim pulls a wireframe color only in wireframe styles (ReprSelectorSceneIndex) and in
    // bounding box mode. Otherwise only the legacy *WhSi highlight prims do.
    const bool pullsWireframeColorPerPrim = wantedRepr.needsReprChanged || usingBBoxMode;

    // Read by the lead-change notification until the next Render(), so it can be false while
    // another panel needs selection colors. That panel still re-pulls them: the repr and bbox
    // scene indices are shared, and this value is only false for the Default repr without bbox, so
    // a panel pulling per-prim colors always re-pushes its repr or re-enables bbox, which dirties
    // every prim. _SuppressLegacySelectionHighlight() is global, so it does not vary per panel.
    if (_dirtySelectionColorsSceneIndex) {
        _dirtySelectionColorsSceneIndex->setColorDirtiesEnabled(
            pullsWireframeColorPerPrim || !_SuppressLegacySelectionHighlight());
    }

    // A prim's wireframe color is only re-pulled when the prim is dirtied, so selection and color
    // preference changes must dirty the affected prims. Done here rather than in the notification
    // handlers because the Fvp selection is up to date by now, scene index mutation belongs on the
    // render thread, and MayaColorPreferencesTranslator notifies before storing the new color.
    const bool selectionColorPrefChanged = _selectionWireframeColorsDirty.exchange(false);
    const bool dormantColorPrefChanged = _dormantWireframeColorDirty.exchange(false);
    if ((selectionColorPrefChanged || dormantColorPrefChanged) && _wireframeColorInterfaceImp) {
        _wireframeColorInterfaceImp->RefreshColors();
        // Unloaded payload bounding boxes pull a wireframe color in every display style.
        if (_unloadedPayloadBoundsSceneIndex) {
            _unloadedPayloadBoundsSceneIndex->DirtyWireframeColors();
        }
    }

    if (selectionColorPrefChanged && _selection && _dirtySelectionColorsSceneIndex) {
        // Selection colors are pulled only by selected prims and by the *WhSi highlight prims
        // under _highlightHierarchyPrefix.
        SdfPathVector        selectionColorConsumers { _highlightHierarchyPrefix };
        const SdfPathVector& selected = getFullySelectedPaths();
        selectionColorConsumers.insert(
            selectionColorConsumers.end(), selected.begin(), selected.end());
        _dirtySelectionColorsSceneIndex->dirtySelectionRelatedPrims(selectionColorConsumers);
    }

    if (dormantColorPrefChanged && _dirtySelectionColorsSceneIndex && pullsWireframeColorPerPrim
        && !reprWillBePushed) {
        // The dormant color is pulled by every prim. No deferral is needed in the other cases:
        // entering a style that pulls it goes through SetReprType() or BboxSceneIndex::Enable(),
        // both of which dirty every prim.
        _dirtySelectionColorsSceneIndex->dirtySelectionRelatedPrims(
            { SdfPath::AbsoluteRootPath() });
    }

    // Dirty only the prims that were selected or deselected, and only when every prim pulls a
    // wireframe color, for the same reasons as the dormant color above. Lead changes are dirtied by
    // MhLeadObjectPathTracker, subject to setColorDirtiesEnabled() above.
    if (_selection && _dirtySelectionColorsSceneIndex && _selectionColorsDirty.exchange(false)) {
        const SdfPathVector& currentlySelected = getFullySelectedPaths();

        SdfPathVector selectionStateChanged;
        std::set_symmetric_difference(
            currentlySelected.begin(),
            currentlySelected.end(),
            _previouslySelectedPaths.begin(),
            _previouslySelectedPaths.end(),
            std::back_inserter(selectionStateChanged));

        if (!selectionStateChanged.empty() && pullsWireframeColorPerPrim && !reprWillBePushed) {
            _dirtySelectionColorsSceneIndex->dirtySelectionRelatedPrims(selectionStateChanged);
        }
        _previouslySelectedPaths = currentlySelected;
    }

    // Unloaded payload boxes pull a wireframe color in every display style, so they cannot rely on
    // the lead dirties above, which setColorDirtiesEnabled() may suppress. Dirty only the boxes of
    // the old and new lead: the global color dirties would walk every prim under the selection.
    if (_unloadedPayloadBoundsSceneIndex && _leadObjectPathTracker) {
        SdfPathVector currentLeadPaths;
        for (const Fvp::PrimSelection& leadSelection :
             _leadObjectPathTracker->getLeadObjectPrimSelections()) {
            currentLeadPaths.push_back(leadSelection.primPath);
        }
        if (currentLeadPaths != _previousLeadPaths) {
            _unloadedPayloadBoundsSceneIndex->DirtyWireframeColors(_previousLeadPaths);
            _unloadedPayloadBoundsSceneIndex->DirtyWireframeColors(currentLeadPaths);
            _previousLeadPaths = std::move(currentLeadPaths);
        }
    }

    if (reprWillBePushed) {
        _reprSelectorSceneIndex->SetReprType(
            wantedRepr.reprType, wantedRepr.needsReprChanged, wantedRepr.refineLevel);
        _appliedReprTreatment = wantedRepr;
    }

    // Maya does not re-send unchanged render items, so re-treat the existing adapters whenever the
    // panel being drawn wants a different treatment from the one applied. The adapters are shared
    // by all panels. viewportDrawsWireframes is irrelevant in legacy mode, so it is normalized out
    // there to avoid re-treating every frame when panels use different display styles.
    const RenderItemTreatment wantedTreatment { renderItemOptions.legacyMayaNativeHighlightEnabled,
                                                renderItemOptions.legacyMayaNativeHighlightEnabled
                                                    ? false
                                                    : renderItemOptions.viewportDrawsWireframes };
    if (_mayaHydraSceneIndex
        && (!_appliedRenderItemTreatment || *_appliedRenderItemTreatment != wantedTreatment)) {
        // Only affects translated wires. Skipped ones are recovered by the reconsider pass below.
        _mayaHydraSceneIndex->RefreshRenderItemLegacyHighlightTreatment(renderItemOptions);
        _appliedRenderItemTreatment = wantedTreatment;
    }

    // When this panel starts drawing wireframes, previously skipped highlight wires must now be
    // translated. Deselection and mode switches recover them through other paths.
    renderItemOptions.reconsiderSkippedHighlightWires = !viewportDrawsWireframes(oldDisplayStyle)
        && renderItemOptions.viewportDrawsWireframes;

    // Set MSAA as per Maya AntiAliasing settings
    const bool isMultiSampled
        = framecontext->getPostEffectEnabled(MHWRender::MFrameContext::kAntiAliasing);

    auto viewMatrix
        = GetGfMatrixFromMaya(drawContext.getMatrix(MHWRender::MFrameContext::kViewMtx));
    auto projectionMatrix
        = GetGfMatrixFromMaya(drawContext.getMatrix(MHWRender::MFrameContext::kProjectionMtx));

    // Apply some settings
    const int numFramePasses = _GetNumFramePasses();
    for (int i = 0; i < numFramePasses; ++i) {
        const hvt::FramePassPtr& currentPass = _GetFramePass(i);
        if (!currentPass) {
            continue;
        }

        currentPass->params().enableMultisampling               = isMultiSampled;
        currentPass->params().viewInfo.viewMatrix               = viewMatrix;
        currentPass->params().viewInfo.projectionMatrix         = projectionMatrix;
        currentPass->params().selectionColor                    = _globals.colorSelectionHighlightColor;// Default color in usdview.
        currentPass->params().enableSelection                   = _globals.colorSelectionHighlight;
        currentPass->params().collection                        = _renderCollection; // Same collection for all passes
    }

    GfVec4f wireframeSelectionColor;
    if (Fvp::ColorPreferences::getInstance().getColor(
            FvpColorPreferencesTokens->wireframeSelection, wireframeSelectionColor)) {
        const int numFramePasses = _GetNumFramePasses();
        for (int i = 0; i < numFramePasses; ++i) {
            const hvt::FramePassPtr& currentPass = _GetFramePass(i);
            if (!currentPass) {
                continue;
            }

            currentPass->params().renderParams.wireframeColor = wireframeSelectionColor;
        }
    }

    int width = 0;
    int height = 0;
    drawContext.getRenderTargetSize(width, height);

    bool vpDirty;
    if ((vpDirty = (width != _viewport[2] || height != _viewport[3]))) {
        _viewport = GfVec4d(0, 0, width, height);
        // Only iterate over all passes
        const int numFramePasses = _GetNumFramePasses();
        for (int i = 0; i < numFramePasses; ++i) {
            const hvt::FramePassPtr& currentPass = _GetFramePass(i);
            if (!currentPass) {
                continue;
            }

            currentPass->params().renderBufferSize  = GfVec2i(width, height);
        }

        // A frame in flight was drawn against the old buffer size, so drop it and prime
        // again at the new size.
        if (_renderThreadStarted && _renderThread) {
            _renderThread->DiscardInFlight();
            _ReleaseRenderThreadCapture();
            _firstFramePrimed = false;
            _compositeOwnFrameNext = true;
        }
    }

    const GfRange2f displayWindow(GfVec2f(0.0f), GfVec2f(width, height));
    GfRect2i renderRegion = MayaHydraRenderRegionCommand::getRenderRegion().has_value() ? MayaHydraRenderRegionCommand::getRenderRegion().value() : GfRect2i(GfVec2i(0.0f), GfVec2i(width, height));
    // Sanitize render region to avoid crash for some renderers (e.g., HdPrman-26)
    const int minX = std::clamp(renderRegion.GetMinX(), 0, width - 1);
    const int minY = std::clamp(renderRegion.GetMinY(), 0, height - 1);
    const int maxX = std::clamp(renderRegion.GetMaxX(), minX, width - 1);
    const int maxY = std::clamp(renderRegion.GetMaxY(), minY, height - 1);
    renderRegion = GfRect2i(GfVec2i(minX, minY), GfVec2i(maxX, maxY));

    const PanelCameraFraming panelCamera
        = _ComputePanelCameraFraming(*getFrameContext(), projectionMatrix, GfVec2i(width, height));
    const SdfPath&                   cameraPath           = panelCamera.cameraPath;
    const std::optional<GfMatrix4d>& cameraPrimProjection = panelCamera.cameraPrimProjection;
    const std::optional<GfRange2f>&  solvedWindow         = panelCamera.solvedWindow;

    // Every frame, update the active viewport's blurred camera.
    _UpdateMotionBlurredCamera(panelKey, cameraPath);

    for (int i = 0; i < numFramePasses; ++i) {
        const hvt::FramePassPtr& currentPass = _GetFramePass(i);
        if (!currentPass) {
            continue;
        }
        auto& params = currentPass->params();

        // Free camera path.
        if (cameraPath.IsEmpty()) {
            params.viewInfo.framing = CameraUtilFraming(displayWindow, renderRegion);
            params.renderParams.camera = SdfPath();
            params.renderParams.overrideWindowPolicy
                = std::optional<CameraUtilConformWindowPolicy>(CameraUtilFit);
            continue;
        }

        params.viewInfo.framing
            = CameraUtilFraming(solvedWindow.value_or(displayWindow), renderRegion);
        params.renderParams.camera = cameraPath;
        params.renderParams.overrideWindowPolicy
            = std::optional<CameraUtilConformWindowPolicy>(CameraUtilDontConform);
    }

    if (!cameraPath.IsEmpty() && !solvedWindow) {
        // Warn once per camera. Panels looking through different cameras render in turn.
        if (_unsolvableFramingWarnedCameras.insert(cameraPath).second) {
            if (cameraPrimProjection) {
                TF_WARN(
                    "The projection of camera %s cannot be reproduced through its camera prim "
                    "(for example because of film roll). The viewport may not match Maya's "
                    "framing.",
                    cameraPath.GetText());
            } else {
                TF_WARN(
                    "The projection of camera prim %s cannot be computed (for example because "
                    "of a zero aperture). The viewport may not match Maya's framing.",
                    cameraPath.GetText());
            }
        }
    } else if (solvedWindow) {
        // The display window solves again (i.e., the film roll was removed).
        _unsolvableFramingWarnedCameras.erase(cameraPath);
    }

    // The scene push and pass preparation complete before the request is submitted: they
    // write to scene indices and pass parameters, which a running render must not see
    // change. The handoff is depth-1 and never replaces a request; the interlock above
    // has already waited for the render thread to finish the previous one.
    bool submittedToRenderThread = false;
    auto submitOrDrawFrame = [&]() {
        if (_SubmitsToRenderThread()) {
            MAYAHYDRA_NS_DEF::RenderThreadRequest request;
            request.frameId       = ++_renderThreadFrameId;
            request.colorAovToken = HdAovTokens->color;
            request.depthAovToken = HdAovTokens->depth;
            request.dstRegion     = GfVec4i(0, 0, width, height);
            pushSceneState();
            request.passIndices = preparePasses();
            if (_RenderThreadDrawsAll()) {
                // Preparing a pass that reads the previous pass's AOVs can make HVT copy
                // them into this pass's buffers. On Maya's GL context that draw would
                // change state Maya tracks and use the render thread's textures without
                // ordering against its GPU work. The render thread is idle here, so this
                // still completes before the request is submitted.
                _renderThread->RunOnRenderThread(
                    [&]() { _PrepareRenderTasks(request.passIndices); });
            } else {
                _PrepareRenderTasks(request.passIndices);
            }
#if defined(USD_HAS_GPU_BUFFER_SHARING)
            // Covers the shared buffer copies the push just issued on Maya's context.
            if (MhExtGpuBufferBridge::IsConsumerOnSeparateContext(_hgi.get())) {
                request.producerFence
                    = MAYAHYDRA_NS_DEF::RenderThreadFence::CreateAndSignal(_hgi.get());
            }
#endif
            // Last, so the copy includes everything the push and pass preparation did.
            _HoldRenderThreadCapture(true);
            _renderThreadPassIndices = request.passIndices;
            _SetDeferCallbackRemovals(true);
            _renderThread->SubmitRequest(std::move(request));
            submittedToRenderThread = true;
            _firstFramePrimed = true;
            {
                std::lock_guard<std::mutex> lock(_lastRenderTimeMutex);
                _lastRenderTime = std::chrono::system_clock::now();
            }
        } else {
            renderFrame(true);
            MAYAHYDRA_NS_DEF::RenderThreadStats::instance().RecordFrameRenderedSynchronously();
            if (_renderThreadStarted) {
                _firstFramePrimed = true;
            }
        }
    };

    // Update all registered plugin before render.
    for (auto& entry : _sceneIndexRegistry->GetRegistrations()) {
        entry.second->Update();
    }

    // One override draws every Hydra panel, and other destinations such as playblasts,
    // but the handoff holds a single frame. A frame drawn for another panel must not be
    // composited into this one, so it is discarded, and this render op composites its
    // own frame instead.
    bool panelChanged = false;
    if (_renderThreadStarted && _renderThread) {
        panelChanged = panelNameStr != _renderThreadPanel;
        if (panelChanged) {
            _renderThread->DiscardInFlight();
            _ReleaseRenderThreadCapture();
            _renderThreadPanel = panelNameStr;
        }
    }

    // Compositing the previous frame's image is only right while more frames follow:
    // during playback and while the user drags in the viewport. Any other redraw, such
    // as a refresh from a script, a playblast, a viewport capture or a time change
    // outside playback, may be the last one, and showing the previous frame would leave
    // the viewport, or the image taken from it, a frame behind. Such a render op
    // composites its own frame once it completes. So does a first frame drawn on the
    // render thread, or the first after a pick or a resize discarded the frame in flight:
    // neither has anything earlier to composite. Maya's framebuffer and viewport are
    // captured now, while they are still bound.
    const bool moreFramesFollow = MAnimControl::isPlaying() || _UserIsDragging();
    const bool primingOnRenderThread = !_firstFramePrimed && _RenderThreadDrawsAll();
    const bool afterDiscard = std::exchange(_compositeOwnFrameNext, false);
    const bool compositeOwnFrame
        = (!moreFramesFollow || !writeFileName.empty() || timeChangedWhileStopped || panelChanged
           || primingOnRenderThread || afterDiscard)
        && _renderThreadStarted;
    GLint      mayaFramebuffer = 0;
    GLint      mayaViewport[4] = { 0, 0, 0, 0 };
    if (compositeOwnFrame) {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &mayaFramebuffer);
        glGetIntegerv(GL_VIEWPORT, mayaViewport);
    }

    // Put the frame the previous render op submitted on screen. The interlock above
    // waited for it, so after playback stops the next redraw shows the final frame.
    if (_renderThreadStarted && _presentBridge && _renderThread && !compositeOwnFrame) {
        // An empty VtValue tells HgiInterop to composite into the currently bound
        // framebuffer, which here is Maya's.
        const VtValue dstFramebuffer;
        _renderThread->CompositeLatest(*_presentBridge, dstFramebuffer);
        // A held button is not always a drag: a click on a toolbar icon or a menu can trigger
        // a single redraw before its release, and no other redraw follows to show this frame.
        if (_UserIsDragging()) {
            _RedrawOnMouseRelease(panelKey);
        }
    }

    // The viewport shadow toggle is a global setting, so it is read for every render
    // delegate. All delegates, Storm included, rely on the lights management scene index
    // turning off shadow casting on the light prims themselves.
    // MLightParameterInformation::getParameter(kGlobalShadowOn) only actually
    // returns data for a light that casts shadows, so every light is asked until
    // one answers. If there is no light or shadows are off, no call succeeds.
    // Therefore, assume shadows are off by default, and only enable them if they
    // are. Note : despite being a Maya API, MLightParameterInformation does
    // indeed work for USD lights.
    bool           enableShadows = false;
    const unsigned lightCount
        = drawContext.numberOfActiveLights(MHWRender::MDrawContext::kFilteredIgnoreLightLimit);
    for (unsigned lightIndex = 0; lightIndex < lightCount; ++lightIndex) {
        auto* lightParam = drawContext.getLightParameterInformation(
            lightIndex, MHWRender::MDrawContext::kFilteredIgnoreLightLimit);
        if (lightParam == nullptr) {
            continue;
        }
        MIntArray intVals;
        if (lightParam->getParameter(
                MHWRender::MLightParameterInformation::kGlobalShadowOn, intVals)
            && intVals.length() > 0) {
            enableShadows = intVals[0] != 0;
            break;
        }
    }
    if (_lightsManagementSceneIndex) {
        _lightsManagementSceneIndex->SetShadowsEnabled(enableShadows);
    }

    if (_isUsingHdSt) {
        HdxShadowTaskParams shadowParams;
        shadowParams.cullStyle = HdCullStyleNothing;

        // The light & shadow parameters currently (19.11-20.08) are only used for tasks specific to
        // Storm
        // Only iterate over passes
        const int numFramePasses = _GetNumFramePasses();
        for (int i = 0; i < numFramePasses; ++i) {
            const hvt::FramePassPtr& currentPass = _GetFramePass(i);
            if (!currentPass) {
                continue;
            }

            // Keep the Storm shadow pipeline always enabled: turning
            // HdxSimpleLightTaskParams::enableShadows off and then on again leaves the shadow
            // task drawing into an incomplete framebuffer on the frame it is re-enabled
            // (GL_INVALID_FRAMEBUFFER_OPERATION), so nothing is drawn in that frame.
            // Shadows are already enabled/disabled for every light by the lights management
            // scene index, so no need to turn the task off. 
            currentPass->SetEnableShadows(true);
            currentPass->SetShadowParams(shadowParams);
        }
        if (_mayaHydraSceneIndex) {
            _mayaHydraSceneIndex->SetShadowsEnabled(enableShadows);
        }
    }

    if (_RendererSupportsOutline()) {
        // Tested before each exchange() so that dirty flags are kept, not consumed, while there is
        // no outline to push them to.
        const bool outlineLive = _outlineManager && _selection;

        // Rebuild and push the outline style only when it is dirty.
        if (outlineLive && _outlineStyleDirty.exchange(false)) {
            _outlineManager->SetStyle(_BuildOutlineStyle());
        }
        
        // If the view moves under a stationary cursor (camera animation, resize), no mouse event
        // fires, so compare the view-projection matrix to dirty the hover.
        HoverState* hover = _GetHoverState(_currentPanelName.asChar());
        const bool  hitTestEnabled = _HitTestEnabled();
        if (hover && hover->active.load() && hitTestEnabled) {
            const MMatrix viewProjMatrix
                = drawContext.getMatrix(MHWRender::MFrameContext::kViewProjMtx);
            if (viewProjMatrix != hover->lastViewProjMatrix) {
                hover->lastViewProjMatrix = viewProjMatrix;
                hover->dirty.store(true);
            }
        }

        const bool selectionChanged = outlineLive && _outlineInputsDirty.exchange(false);
        const bool hoverChanged     = outlineLive && hover && hover->dirty.exchange(false);

        // The pick draws the whole scene, so re-resolve only when the hover is dirty. As a result,
        // geometry animating under a stationary cursor keeps the old hover until the next mouse
        // move. mayaHydraForceEnableInteractiveHitTest (script-only, for profiling) picks every
        // frame.
        const bool hovering = hover && hover->active.load() && hitTestEnabled;
        if (outlineLive && hovering
            && (hoverChanged || _globals.forceEnableInteractiveHitTest)) {
            PickHitVector hoverHits;
            _PickHoverHit(drawContext, hoverHits);
            hover->resolved
                = hoverHits.empty() ? HoverHighlight() : _ResolveHoverHighlight(hoverHits.front());
        }
        else if (hover && !hovering) {
            // Cursor left, or the hit test was turned off: drop the stale hover.
            hover->resolved = HoverHighlight();
        }

        // Empty unless this panel is hovered and hover highlighting is enabled.
        static const HoverHighlight noHover;
        const HoverHighlight&       wantedHover
            = (hovering && _OutlineHoverHighlightingEnabled()) ? hover->resolved : noHover;

        // The OutlineManager is shared by all panels. Push only when the selection changed or this
        // panel's hover differs from the one last pushed.
        if (outlineLive && (selectionChanged || wantedHover != _pushedOutlineHover)) {
            HVT_NS::Outline::OutlineInputs inputs;

            // Native instances are drawn under their instancers, not under their own paths: they
            // also become targets, on the prototypes, read from the instancers of this scene index.
            // The lookups are kept across pushes (see NativeInstancerCache).
            if (!_nativeInstancerCache) {
                _nativeInstancerCache = std::make_unique<NativeInstancerCache>(_selectionSceneIndex);
            }
            NativeInstancerFinder& nativeInstancerFinder = _nativeInstancerCache->GetFinder();

            // Cached so that hover-only pushes don't re-walk the selection. selectionChanged is
            // always true on the first push after Install, so the cache is always seeded.
            // Instance selections (the Instances pick mode) become targets, so that only the
            // selected instances are outlined; the Base pass isolates them without copies.
            if (selectionChanged) {
                getOutlineSelection(
                    *_selection,
                    nativeInstancerFinder,
                    _pushedOutlineSelectedPaths,
                    _pushedOutlineSelectedTargets);
            }
            inputs.selectedPaths = _pushedOutlineSelectedPaths;
            inputs.selectedTargets = _pushedOutlineSelectedTargets;

            // Set the lead (last-selected) object. Read on every push since it is cheap and can
            // resolve after the selection change.
            // An instance lead (the Instances pick mode) becomes a lead target, so that only the
            // lead instances get the lead color, not every instance of the same prims.
            if (_leadObjectPathTracker) {
                getOutlineLead(
                    _leadObjectPathTracker->getLeadObjectPrimSelections(),
                    nativeInstancerFinder,
                    inputs.leadPath,
                    inputs.leadTargets);
            }
            // Exclude the selection-highlight prims from the default (whole-scene) outlines.
            inputs.excludePaths = { _highlightHierarchyPrefix };

            // What a click at the cursor would select, resolved above by _ResolveHoverHighlight().
            inputs.hoverPaths = wantedHover.paths;
            inputs.hoverTargets = wantedHover.targets;
            // Prims hovered whole and all in the selection use the selected-hover color. Only
            // whole selections count here: the rprims that an instance target restricts are
            // colored per instance by the outline, whatever this flag says.
            inputs.isHoverSelected = !wantedHover.paths.empty()
                && std::all_of(
                    wantedHover.paths.begin(), wantedHover.paths.end(), [&](const SdfPath& path) {
                        return isPathInSelection(inputs.selectedPaths, path);
                    });

            _outlineManager->SetInputs(std::move(inputs));
            _pushedOutlineHover = wantedHover;
        }
    }

    if (_isUsingHdSt) {
#ifndef MAYAHYDRALIB_OIT_ENABLED
        // This is required for HdStorm to display transparency.
        // We should fix this upstream, so HdStorm can setup
        // all the required states.
        MayaHydraSetRenderGLState state;
#endif
        submitOrDrawFrame();

    } else {
        submitOrDrawFrame();
    }
    if (compositeOwnFrame && submittedToRenderThread && _renderThread && _presentBridge) {
        // The wait returns false only when the frame's GPU work overran its budget. The
        // render thread is idle either way, so the rest still runs: the image write and the
        // composite are ordered after that GPU work. After a change of panel the handoff was
        // cleared, so it never holds another panel's frame. Releasing the capture lets
        // queries made after this redraw see the scene it drew.
        _renderThread->WaitForQuiescence();
        _ReleaseRenderThreadCapture();
        _SetDeferCallbackRemovals(false);
        if (!_renderThreadPassIndices.empty()) {
            _UpdateConvergence(_renderThreadPassIndices);
        }
        if (_RenderThreadDrawsAll()) {
            _renderThread->RunOnRenderThread(writeRequestedFile);
        } else {
            writeRequestedFile();
        }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(mayaFramebuffer));
        glViewport(mayaViewport[0], mayaViewport[1], mayaViewport[2], mayaViewport[3]);
        const VtValue dstFramebuffer;
        if (_renderThread->CompositeLatest(*_presentBridge, dstFramebuffer)) {
            MAYAHYDRA_NS_DEF::RenderThreadStats::instance().RecordOwnFrameComposited();
        }
    }

    //Store as old display style
    _oldDisplayStyles[panelKey] = currentDisplayStyle;

    return MStatus::kSuccess;
}

MtohRenderOverride* MtohRenderOverride::GetByName(TfToken rendererName)
{
    std::lock_guard<std::mutex> lock(_allInstancesMutex);
    for (auto* instance : _allInstances) {
        if (instance->_rendererDesc.rendererName == rendererName) {
            return instance;
        }
    }
    return nullptr;
}

bool MtohRenderOverride::_RendererSupportsOutline() const
{
    return _isUsingHdSt || _isUsingHdFlash;
}

bool MtohRenderOverride::_UseOutlineSelectionHighlighting() const
{
    return _RendererSupportsOutline() && _globals.outlineSelectionHighlight
        && !_globals.forceDisableSelectionHighlight;
}

bool MtohRenderOverride::_SuppressLegacySelectionHighlight() const
{
    return _UseOutlineSelectionHighlighting() || _globals.forceDisableSelectionHighlight;
}

bool MtohRenderOverride::_AnyPanelDrawsWireframes(
    const std::string& currentPanel,
    unsigned int       currentStyle) const
{
    if (viewportDrawsWireframes(currentStyle)) {
        return true;
    }
    // _oldDisplayStyles holds each other panel's last drawn style. A stale entry can only cause a
    // false positive, which keeps a wire translated rather than losing one.
    for (const auto& [panelName, displayStyle] : _oldDisplayStyles) {
        if (panelName != currentPanel && viewportDrawsWireframes(displayStyle)) {
            return true;
        }
    }
    return false;
}

bool MtohRenderOverride::_HitTestEnabled() const
{
    // Hover needs the pick. mayaHydraForceEnableInteractiveHitTest (script-only, off by default)
    // runs the pick without drawing hover, for profiling. Storm only until hover supports Flash.
    return _OutlineHoverHighlightingEnabled()
        || (_isUsingHdSt && _globals.forceEnableInteractiveHitTest
            && _UseOutlineSelectionHighlighting());
}

bool MtohRenderOverride::_OutlineHoverHighlightingEnabled() const
{
    // Storm only until hover supports Flash.
    return _isUsingHdSt && _globals.outlineHoverHighlighting
        && _UseOutlineSelectionHighlighting();
}

MtohRenderOverride::HoverState* MtohRenderOverride::_GetHoverState(const std::string& panelName)
{
    const auto it = _hoverStates.find(panelName);
    return it == _hoverStates.end() ? nullptr : it->second.get();
}

void MtohRenderOverride::_InstallHoverEventFilter(const MString& panelName)
{
#ifdef MAYAHYDRA_HAS_QT
    // Installed regardless of the highlight mode (see setup()), but only for Storm, the only
    // renderer with hover highlighting (see _OutlineHoverHighlightingEnabled()).
    if (!_isUsingHdSt) {
        return;
    }

    const std::string key(panelName.asChar());
    if (_hoverEventFilters.find(key) != _hoverEventFilters.end()) {
        return; // Already installed for this panel.
    }

    M3dView view;
    if (M3dView::getM3dViewFromModelPanel(panelName, view) != MStatus::kSuccess) {
        return;
    }

    QWidget* widget = view.widget();
    if (!widget) {
        return;
    }

    // Created before the filter, which writes to it.
    _hoverStates.emplace(key, std::make_unique<HoverState>());

    auto filter = std::make_unique<MayaHydra::HoverEventFilter>(
        widget,
        [this, key](int deviceX, int deviceY, bool active) {
            _SetHoverPosition(key, deviceX, deviceY, active);
        });
    _hoverEventFilters.emplace(key, std::move(filter));
#endif
}

void MtohRenderOverride::_RemoveHoverEventFilter(const MString& panelName)
{
    // Drop this panel's hover state so a later Render() cannot push a stale cursor position.
    _hoverStates.erase(std::string(panelName.asChar()));

#ifdef MAYAHYDRA_HAS_QT
    _hoverEventFilters.erase(std::string(panelName.asChar()));
#endif
}

void MtohRenderOverride::_RedrawOnMouseRelease(const std::string& panelName)
{
#ifdef MAYAHYDRA_HAS_QT
    _panelsToRedrawOnMouseRelease.insert(panelName);
    if (_mouseReleaseEventFilter) {
        return;
    }
    _mouseReleaseEventFilter = std::make_unique<MayaHydra::MouseReleaseEventFilter>([this]() {
        for (const std::string& panel : std::exchange(_panelsToRedrawOnMouseRelease, {})) {
            M3dView view;
            if (M3dView::getM3dViewFromModelPanel(MString(panel.c_str()), view)
                == MStatus::kSuccess) {
                view.scheduleRefresh();
            }
        }
    });
#endif
}

void MtohRenderOverride::_SetHoverPosition(
    const std::string& panelName, int deviceX, int deviceY, bool active)
{
    // Don't schedule refreshes while Hydra resources are being created or torn down.
    if (!_initializationSucceeded) {
        return;
    }

    HoverState* hover = _GetHoverState(panelName);
    if (!hover) {
        return;
    }

    // Nothing consumes the cursor position when the hit test is off, so don't trigger refreshes.
    if (!_HitTestEnabled()) {
        // On the disabling transition, clear the state so re-enabling starts clean.
        if (hover->active.exchange(false)) {
            hover->deviceX.store(-1);
            hover->deviceY.store(-1);
            hover->dirty.store(true);
        }
        return;
    }

    // Coalesce redundant updates so a stationary cursor doesn't force refreshes.
    if (hover->active.load() == active && hover->deviceX.load() == (active ? deviceX : -1)
        && hover->deviceY.load() == (active ? deviceY : -1)) {
        return;
    }

    hover->deviceX.store(active ? deviceX : -1);
    hover->deviceY.store(active ? deviceY : -1);
    hover->active.store(active);
    hover->dirty.store(true);

    // Schedule a viewport refresh so Render() runs and re-resolves the hover.
    M3dView view;
    if (M3dView::getM3dViewFromModelPanel(MString(panelName.c_str()), view)
        == MStatus::kSuccess) {
        view.scheduleRefresh();
    }
}

void MtohRenderOverride::_PickHoverHit(
    const MHWRender::MDrawContext& drawContext,
    PickHitVector&                 outHits)
{
    // Only the panel under the cursor has an active hover state.
    const HoverState* hover = _GetHoverState(_currentPanelName.asChar());
    if (!hover || !hover->active.load()) {
        return;
    }
    const int deviceX = hover->deviceX.load();
    const int deviceY = hover->deviceY.load();
    if (deviceX < 0 || deviceY < 0) {
        return;
    }

    // Pick against the pass the outline is installed on (see _InitHydraResources()).
    constexpr int outlinePassIndex = 0;
    const hvt::FramePassPtr& outlinePass = _GetFramePass(outlinePassIndex);
    if (!outlinePass) {
        return;
    }

    MStatus status;
    const MMatrix viewMatrix = drawContext.getMatrix(MHWRender::MFrameContext::kViewMtx, &status);
    if (status != MStatus::kSuccess) {
        return;
    }
    const MMatrix projMatrix =
        drawContext.getMatrix(MHWRender::MFrameContext::kProjectionMtx, &status);
    if (status != MStatus::kSuccess) {
        return;
    }
    int view_x = 0, view_y = 0, view_w = 0, view_h = 0;
    if (drawContext.getViewportDimensions(view_x, view_y, view_w, view_h) != MStatus::kSuccess
        || view_w <= 0 || view_h <= 0) {
        return;
    }

    // Qt device pixels are top-left origin; the pick region is bottom-left origin. Both are
    // relative to the viewport origin, which is (0,0) for a model panel.
    const int flippedY = view_h - 1 - deviceY;
    if (deviceX < 0 || deviceX >= view_w || flippedY < 0 || flippedY >= view_h) {
        return;
    }
    const unsigned int sel_x = static_cast<unsigned int>(deviceX);
    const unsigned int sel_y = static_cast<unsigned int>(flippedY);
    constexpr unsigned int sel_w = 1;
    constexpr unsigned int sel_h = 1;

    const MMatrix adjustedProjMatrix = pickProjectionMatrix(
        projMatrix, view_x, view_y, view_w, view_h, sel_x, sel_y, sel_w, sel_h);

    HdxPickTaskContextParams pickParams;
    pickParams.resolution.Set(sel_w, sel_h);
    pickParams.pickTarget = HdxPickTokens->pickPrimsAndInstances;
    pickParams.resolveMode = HdxPickTokens->resolveNearestToCenter;
    pickParams.doUnpickablesOcclude = false;
    pickParams.viewMatrix.Set(viewMatrix.matrix);
    pickParams.projectionMatrix.Set(adjustedProjMatrix.matrix);
    pickParams.collection = _renderCollection;
    pickParams.collection.SetExcludePaths({ _highlightHierarchyPrefix });

    HdxPickHitVector hits;
    pickParams.outHits = &hits;
    _RunPick([&] { outlinePass->Pick(pickParams); });

    if (hits.empty()) {
        return; // background / no prim under the cursor
    }

    // resolveNearestToCenter resolves to a single hit, the one closest to the cursor.
    outHits.emplace_back(outlinePassIndex, hits.front());
}

MtohRenderOverride::HoverHighlight
MtohRenderOverride::_ResolveHoverHighlight(const PickHit& hit) const
{
    HoverHighlight highlight;

    // Pick handlers resolve the hit in this override's render index and scene indices.
    const PickContextScope pickContextScope(this);

    // What a click on the hit would select, resolved by the same pick handler, so that the hover
    // follows the pick modes and the selection kind. A Maya pick handler does not support it:
    // Maya prims are not instanced, so the picked prim itself is hovered, as before.
    Ufe::SceneItemList  sceneItems;
    PickHandlerConstPtr pickHandler = _PickHandler(hit);
    if (!pickHandler || !pickHandler->resolvePickHit(hit, true, sceneItems)) {
        highlight.paths = { hit.hdxPickHit.objectId };
        return highlight;
    }

    // Into the render index namespace through the path mappers, as a click selection, then split
    // as the selection is, native instances included.
    Fvp::Selection hoverSelection;
    for (const auto& sceneItem : sceneItems) {
        for (const auto& primSelection : Fvp::ufePathToPrimSelections(sceneItem->path())) {
            hoverSelection.Add(primSelection);
        }
    }
    NativeInstancerFinder nativeInstancerFinder(_selectionSceneIndex);
    getOutlineSelection(hoverSelection, nativeInstancerFinder, highlight.paths, highlight.targets);
    return highlight;
}

HVT_NS::Outline::OutlineStyle MtohRenderOverride::_BuildOutlineStyle() const
{
    HVT_NS::Outline::OutlineStyle style;
    style.selectedColor           = { 0.10f, 0.55f, 1.0f,  1.0f  }; // blue
    style.selectedHoverColor      = { 1.0f,  0.64f, 0.12f, 1.0f  }; // orange
    style.selectionLeadColor      = { 0.18f, 0.95f, 0.64f, 1.0f  }; // green
    style.selectionLeadHoverColor = { 1.0f,  0.64f, 0.12f, 1.0f  }; // orange
    style.overlayColor            = { 0.0f,  0.0f,  0.0f,  1.0f  }; // black
    style.overlayHoverColor       = { 0.6f,  0.6f,  0.7f,  1.0f  }; // light gray
    style.unselectedHoverColor    = { 1.0f,  0.64f, 0.12f, 1.0f  }; // orange
    style.defaultColor            = { 0.1f,  0.1f,  0.1f,  1.0f  }; // gray

    // Set explicitly rather than relying on the toolbox default.
    style.enableDefaultOutlines = _globals.enableDefaultOutlines;

    // Debug only: MAYAHYDRA_OUTLINE_VISUALIZATION=primIds | depth | mask3x3 | mask5x5 shows an
    // outline buffer (primIds, depth: the Base layer's) instead of the outline, or the outline
    // with thin (mask3x3, the default) or thick (mask5x5) edges. Read once per session; an unknown
    // value warns once and keeps the default.
    static const HVT_NS::Outline::VisualizationMode visualizationMode = [] {
        using HVT_NS::Outline::VisualizationMode;
        const std::string visualization = TfGetenv("MAYAHYDRA_OUTLINE_VISUALIZATION");
        if (visualization == "primIds") {
            return VisualizationMode::VISUALIZE_PRIM_IDS;
        }
        if (visualization == "depth") {
            return VisualizationMode::VISUALIZE_DEPTH;
        }
        if (visualization == "mask5x5") {
            return VisualizationMode::VISUALIZE_MASK_5x5;
        }
        if (!visualization.empty() && visualization != "mask3x3") {
            TF_WARN(
                "Unknown MAYAHYDRA_OUTLINE_VISUALIZATION value '%s': expected primIds, depth, "
                "mask3x3 or mask5x5. Using mask3x3.",
                visualization.c_str());
        }
        return VisualizationMode::VISUALIZE_MASK_3x3;
    }();
    style.maskVisualizationMode = visualizationMode;

    // The colors above are fallbacks. Colors with a Maya preference equivalent are replaced in
    // full, alpha included.
    Fvp::ColorPreferences& colorPrefs = Fvp::ColorPreferences::getInstance();
    GfVec4f prefColor;
    // Non-lead selected prims use the secondary (active) selection color.
    if (colorPrefs.getColor(FvpColorPreferencesTokens->wireframeSelectionSecondary, prefColor)) {
        style.selectedColor = prefColor;
    }
    // The lead selection prim uses the primary selection color.
    if (colorPrefs.getColor(FvpColorPreferencesTokens->wireframeSelection, prefColor)) {
        style.selectionLeadColor = prefColor;
    }

    return style;
}

void MtohRenderOverride::_ClearMayaHydraSceneIndex()
{
#ifndef CODE_COVERAGE_WORKAROUND
    // Under code coverage the scene index is deliberately leaked instead, as its base
    // class HdRetainedSceneIndex dtor crashes in the Windows clang code coverage build.
    if (_dataProducerMergingSceneIndexProxy && _mayaHydraSceneIndex) {
        _dataProducerMergingSceneIndexProxy->RemoveSceneIndex(_mayaHydraSceneIndex);
    }
#endif
    // Tear down explicitly rather than trusting the refcount to reach zero before
    // ClearHydraResources() frees the render index (HYDRA-2019). _Destroy() removes every
    // adapter's Maya callbacks and latches _isTearingDown, so any holder that outlives this
    // call gets an inert object. Idempotent.
    if (_mayaHydraSceneIndex) {
        _mayaHydraSceneIndex->_Destroy();
    }
    _mayaHydraSceneIndex.Reset();
}

void MtohRenderOverride::_InitHydraResources(
    const MHWRender::MDrawContext& drawContext,
    const MayaHydraParams& delegateParams)
{
    MH_PROFILE_FUNCTION();
    TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_RESOURCES)
        .Msg("MtohRenderOverride::_InitHydraResources(%s)\n", _rendererDesc.rendererName.GetText());

    _initializationAttempted = true;

    // Initializing Hydra adds attributes to defaultRenderGlobals and has MayaUSD populate
    // UsdDefaultRenderDescription. Neither is a user edit, so keep them from marking the scene as
    // modified.
    const MayaHydra::SceneModifiedGuard sceneModifiedGuard;

    // Absorb the opened scene's defaultRenderGlobals first: the selection-highlight mode decides
    // below whether the outline manager or the legacy highlight scene indices get installed, and
    // that decision is not revisited for the life of these resources. If the scene has no
    // defaultRenderGlobals, fall back to the user defaults (current state).
    {
        constexpr bool filterRenderer = true;
        constexpr bool fallbackToUserDefaults = true;
        MtohRenderGlobals::GlobalChanged(
            { _rendererDesc.rendererName, filterRenderer, fallbackToUserDefaults });
    }

    GlfContextCaps::InitInstance();

    static const TfTokenVector allPurposeRenderTags = { HdRenderTagTokens->geometry,
                                                        HdRenderTagTokens->render,
                                                        HdRenderTagTokens->proxy,
                                                        HdRenderTagTokens->guide };
    // Secondary graphics pass index
    static const int           secondaryGraphicsPassIndex = 1;

    // This is where the passes and their information is created
    _CreateFramePassesData();

    //Using passes data
    _CreateFramePasses();
  
    // The SkydomeTask is Storm-specific. HdxSkydomeTask::Execute will cast 
    // the render pass state to HdStRenderPassState and return if it's not
    // of that type.
    if (_isUsingHdSt)
    {
        // Add the 'SkyDome' task to the frame pass.
        // Get the first render task path.
        constexpr int skyDomePassIndex = 0; // first pass index
        const hvt::FramePassPtr& skyDomePass = _GetFramePass(skyDomePassIndex);

        auto renderTasks
            = skyDomePass->GetTaskManager()->GetTasks(hvt::TaskFlagsBits::kRenderTaskBit);
        
        const PXR_NS::SdfPath firstRenderTaskPath = renderTasks[0]->GetId();

        // Define a getter for the layer settings.
        const auto getLayerSettings
            = [&]() -> hvt::BasicLayerParams const* { return &skyDomePass->params(); };

        // Create the SkyDomeTask and insert it before the first existing render task.
        //This task is to display the skydome, it needs to be in one pass only
        
        hvt::CreateSkyDomeTask(
            skyDomePass->GetTaskManager(),
            skyDomePass->GetRenderBufferAccessor(),
            getLayerSettings,
            firstRenderTaskPath,
            hvt::TaskManager::InsertionOrder::insertBefore);
    }

    // Install the outline on the main pass (pass 0, Storm or Flash), whose render index contains
    // all scene geometry. The secondary graphics pass (pass 1, when there are two passes) holds no
    // USD prims, so it cannot render their prim IDs.
    if (_UseOutlineSelectionHighlighting()) {
        constexpr int outlinePassIndex = 0;
        const hvt::FramePassPtr& outlinePass = _GetFramePass(outlinePassIndex);
        if (outlinePass) {
            // Insert before colorCorrectionTask so the outline is drawn before PresentTask.
            const SdfPath ccPath =
                outlinePass->GetTaskManager()->GetTaskPath(TfToken("colorCorrectionTask"));
            _outlineManager = std::make_unique<HVT_NS::Outline::OutlineManager>();
            _outlineManager->Install(*outlinePass,
                ccPath,
                hvt::TaskManager::InsertionOrder::insertBefore);
            _outlineManager->SetStyle(_BuildOutlineStyle());
            // Push the current selection on the next Render.
            _outlineInputsDirty = true;
        }
    }

    //Set passes constant parameters
    for (int i=0;i< _GetNumFramePasses(); ++i) {
        const auto& currentPass = _GetFramePass(i);
        // Set the passes to render all purposes by default, the actual render tag filtering will be done in
        // the scene indices filtering lambda function

        // Special case for the secondary graphics pass which has its own render tag
        // as Fvp::secondaryGraphicsRenderTagToken
        const bool isTheSecondaryGraphicsFramePass
            = (1 == _GetNumFramePasses() ) 
            ? true // When we have a single pass, it's also the secondary graphics pass
            : secondaryGraphicsPassIndex == i; // When we have multiple passes, index secondaryGraphicsPassIndex is 
                                               // the secondary graphics pass
        if (isTheSecondaryGraphicsFramePass) {
            // It's the secondary graphics pass, add the secondary graphics render tag
            //If it's not already inside allPurposeRenderTags
            TfTokenVector secondaryGraphicsRenderTags = allPurposeRenderTags;
            const bool hasAlreadyTheSecondaryGraphicsRenderTag = std::find( secondaryGraphicsRenderTags.cbegin(), 
                                                                            secondaryGraphicsRenderTags.cend(), 
                                                                            Fvp::secondaryGraphicsRenderTagToken) 
                                                                    != secondaryGraphicsRenderTags.cend();
            if ( ! hasAlreadyTheSecondaryGraphicsRenderTag) {
                secondaryGraphicsRenderTags.push_back(Fvp::secondaryGraphicsRenderTagToken);//Add it
            }

            currentPass->params().renderTags = secondaryGraphicsRenderTags;
        }
        else{
            currentPass->params().renderTags = allPurposeRenderTags;
        }
        
        //Register teminal scene index
        GetMayaHydraLibInterface().RegisterTerminalSceneIndex(
            currentPass->GetRenderIndex()->GetTerminalSceneIndex());

        //Set default values
        currentPass->params().backgroundColor                   = GfVec4f(0.0f, 0.0f, 0.0f, 0.0f);//For clearing
        currentPass->params().backgroundDepth                   = 1.0f;//For clearing
        currentPass->params().renderParams.enableLighting       = true;
#if PXR_VERSION <= 2508
        currentPass->params().renderParams.enableSceneMaterials = true;
#endif
        currentPass->params().renderParams.cullStyle            = HdCullStyleBackUnlessDoubleSided;
        currentPass->params().enableColorCorrection             = false; // Disable color correction to let Maya take care of it
        currentPass->params().visualizeAOV                      = HdAovTokens->color;
    }

    // Note that if there are multiple passes and they share render buffers,
    // the resulting image will depend on when the image writing code is
    // called, rather than which frame pass is passed as an argument.
    _fileWriterArgs = VtDictionary { { "framePass", VtValue(_GetFramePass(0).get()) } };//Use first pass
    if (_hgi) {
        _fileWriterArgs.SetValueAtPath("hgi", VtValue(_hgi.get()));
    }

    MayaHydraInitData mhInitData(
        *renderIndex(),
        MAYA_NATIVE_ROOT,
        _rendererDesc.rendererName,
        _hgi.get()
    );

    // Data producer merging scene index sets up the Flow Viewport merging scene index, must
    // be created first, as it is required for:
    // - Selection scene index, which uses the Flow Viewport merging scene
    //   index as input.
    // - Maya scene producer, which needs the render index proxy to insert
    //   itself.

    _dataProducerMergingSceneIndexProxy = std::make_shared<Fvp::DataProducerMergingSceneIndexProxy>();

    constexpr bool interactive = true;
    _mayaHydraSceneIndex = MayaHydraSceneIndex::New(mhInitData, interactive);
    TF_VERIFY(_mayaHydraSceneIndex, "Maya Hydra scene index not found, check mayaHydra plugin installation.");

    VtValue fvpSelectionTrackerValue(_fvpSelectionTracker);
    for (int i = 0; i < _GetNumFramePasses(); ++i) {
        const auto& currentPass = _GetFramePass(i);
        currentPass->SetTaskContextData(
            FvpTokens->fvpSelectionState, fvpSelectionTrackerValue);
    }

    _mayaHydraSceneIndex->Populate();
    //Add the scene index as an input scene index of the merging scene index
    _dataProducerMergingSceneIndexProxy->InsertSceneIndex(_mayaHydraSceneIndex, MAYA_NATIVE_ROOT);
    
    if (!_sceneIndexRegistry) {
        _sceneIndexRegistry.reset(new MayaHydraSceneIndexRegistry(_dataProducerMergingSceneIndexProxy->GetMergingSceneIndex()));
    }

    // Create internal scene indices chain
    _inputSceneIndexOfFilteringSceneIndicesChain = _dataProducerMergingSceneIndexProxy->GetMergingSceneIndex();

    //Put BlockPrimRemovalPropagationSceneIndex first as it can block/unblock the prim removal propagation on the whole scene indices chain
    _blockPrimRemovalPropagationSceneIndex = Fvp::BlockPrimRemovalPropagationSceneIndex::New(_inputSceneIndexOfFilteringSceneIndicesChain);
    _inputSceneIndexOfFilteringSceneIndicesChain = _blockPrimRemovalPropagationSceneIndex;

    // Adding the MayaViewportSceneIndex right after _blockPrimRemovalPropagationSceneIndex so that it's very early on in the chain, 
    // to keep it close to the Maya data it is primarily designed towards. However, in theory its placement shouldn't matter too much, 
    // as it is not designed around being in a specific place in the chain.
    _mayaViewportSceneIndex = MayaViewportSceneIndex::New(_inputSceneIndexOfFilteringSceneIndicesChain, _mayaHydraSceneIndex);
    _inputSceneIndexOfFilteringSceneIndicesChain = _mayaViewportSceneIndex;


    _mayaPickRegistration = PickHandlerRegistry::Instance().Register(
        _mayaHydraSceneIndex->GetRprimPath(), MayaViewportSceneIndex::CreatePickHandler());
    TF_VERIFY(_mayaPickRegistration, "Maya pick handler registration failed.");

    // Render globals are initialized after this method is called, so
    // included purposes attributes do not yet exist on the
    // defaultRenderGlobals node.  Pass in an empty set of included
    // purposes here.
    _purposeFilteringSceneIndex = Fvp::PurposeFilteringSceneIndex::New(
        _inputSceneIndexOfFilteringSceneIndicesChain, {});
        // RenderGlobalsUtils::GetIncludedPurposes());
    _pruningSceneIndex = Fvp::PruningSceneIndex::New(_purposeFilteringSceneIndex);
    if (!_mayaHydraSceneIndex ->useMeshAdapter()) {
        _pruningSceneIndex->AddExcludedSceneRoot(MAYA_NATIVE_ROOT); // Maya filtering is handled by VP2/OGS.
    }

    // Scene globals must be before the GP resolver so procedurals can
    // read the current frame during cooking
    _sceneGlobalsSceneIndex = HdsiSceneGlobalsSceneIndex::New(_pruningSceneIndex);

    // Set initial frame from Maya when scene globals scene index is created
    if (_sceneGlobalsSceneIndex) {
        const MTime  currentTime = MAnimControl::currentTime();
        const double currentFrame = currentTime.value();
        _SetCurrentFrameInHydraGlobalSceneIndex(currentFrame);

        // Register time change callback if not already registered
        if (_timeChangeCallback == 0) {
            MStatus status;
            _timeChangeCallback = MEventMessage::addEventCallback(
                "timeChanged", _TimeChangedCallback, this, &status);
            if (!status) {
                TF_WARN("Failed to register time change callback");
            }
        }
    }

    // Create HdGp before selection so generated prims are selectable/highlightable.
    // Use MhGenerativeProceduralResolvingSceneIndex so we match other MayaHydra
    // scene indices, can ApplyExcludedSceneRoot for Maya native content, and keep
    // HdGp usage centralized in mayaHydraLib.
    _gpResolvingSceneIndex = MhGenerativeProceduralResolvingSceneIndex::New(_sceneGlobalsSceneIndex);

    _selection = std::make_shared<Fvp::Selection>();
    _selectionSceneIndex = Fvp::SelectionSceneIndex::New(_gpResolvingSceneIndex, _selection);
    _selectionSceneIndex->SetDisplayName("Flow Viewport Selection Scene Index");
    _inputSceneIndexOfFilteringSceneIndicesChain = _selectionSceneIndex;

    _dirtySelectionColorsSceneIndex = MAYAHYDRA_NS::MhDirtySelectionColorsSceneIndex::New(_inputSceneIndexOfFilteringSceneIndicesChain);
    _inputSceneIndexOfFilteringSceneIndicesChain = _dirtySelectionColorsSceneIndex;

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
    // _InitHydraResources() is always called from Render(), so
    // getFrameContext() will be valid and non-null.
    auto viewportId = getRenderingDestination(getFrameContext());

    // Add isolate select scene index.
    auto& isolateSelectMgr = Fvp::IsolateSelectManager::Get();
    auto selection = isolateSelectMgr.GetOrCreateIsolateSelection(viewportId);
    auto isSi = Fvp::IsolateSelectSceneIndex::New(
        viewportId, selection, _inputSceneIndexOfFilteringSceneIndicesChain);
    // At time of writing we have a single selection scene index serving
    // all viewports.
    isolateSelectMgr.SetIsolateSelectSceneIndex(isSi);
    _isolateSelectSceneIndex = isSi;
    _inputSceneIndexOfFilteringSceneIndicesChain = isSi;
#endif

    // Set the initial selection onto the selection scene index later.
    _needToReplaceSelection = true;

    _CreateSceneIndicesChainAfterMergingSceneIndex(drawContext);

    _hasMotionBlurPostFlag = false;
    if (auto* renderDelegate = _GetRenderDelegate()) {
        // The globals were absorbed at the top of this function; apply them now that the delegate
        // exists.
        _globals.ApplySettings(renderDelegate, _rendererDesc.rendererName);
        static const TfToken kMotionBlurEnabled("hdFlash:motionBlurEnabled");
        for (const auto& desc : renderDelegate->GetRenderSettingDescriptors()) {
            if (desc.key == kMotionBlurEnabled) {
                _hasMotionBlurPostFlag = true;
                break;
            }
        }
    }

    // We need to setup the viewport and matrices to avoid warnings
    // when calling GetRenderTasks; they will get updated when
    // actual rendering occurs anyway.
    int width = 0;
    int height = 0;
    drawContext.getRenderTargetSize(width, height);
    auto viewMatrix
        = GetGfMatrixFromMaya(drawContext.getMatrix(MHWRender::MFrameContext::kViewMtx));
    auto projectionMatrix
        = GetGfMatrixFromMaya(drawContext.getMatrix(MHWRender::MFrameContext::kProjectionMtx));

    HdTaskSharedPtrVector tasks;//From all passes
    const int numFramePasses = _GetNumFramePasses();
    for (int i = 0; i < numFramePasses; ++i) {
        const auto& currentPass = _GetFramePass(i);
        currentPass->params().renderBufferSize          = GfVec2i(width, height);
        currentPass->params().viewInfo.viewMatrix       = viewMatrix;
        currentPass->params().viewInfo.projectionMatrix = projectionMatrix;
    }
    
    _initializationSucceeded = true;

    // From here on the render thread owns the graphics context it draws with and is the
    // only caller of FramePass::Render. The main thread composites the latest completed
    // frame at render op entry, so the screen lags the scene by one frame. The first
    // frame is drawn synchronously, so a render op always leaves an image behind.
    if (MAYAHYDRA_NS_DEF::usePipelineOverlap()) {
        // Recorded before anything below can fail, so a test can distinguish the flag
        // never taking effect from the thread declining to start.
        MAYAHYDRA_NS_DEF::RenderThreadStats::instance().SetOverlapEnabled(true);
        if (!_presentBridge) {
            _presentBridge = MAYAHYDRA_NS_DEF::CreateGlPresentBridge();
        }
        if (!_renderThread) {
            // Must be created here, on the main thread, while Maya's context is current:
            // _InitHydraResources only runs from Render(), and a context captured
            // anywhere else would be null. The thread then takes ownership.
            //
            // Vulkan and Metal submit to command queues rather than a current context,
            // so they get a null one and the thread skips MakeCurrent and the HgiGL
            // arena. The thread also copies each frame into the interop's GL-readable
            // storage through the present bridge, which orders the composite against
            // that copy: with semaphores under Vulkan, with waits on the main thread
            // under Metal.
            const TfToken hgiApi = _hgi ? _hgi->GetAPIName() : TfToken();
            const bool    isVulkan = hgiApi == HgiTokens->Vulkan;
            const bool    isMetal = hgiApi == HgiTokens->Metal;
            std::unique_ptr<MAYAHYDRA_NS_DEF::RenderThreadContext> context;
            bool contextReady = false;
            if (isVulkan) {
                contextReady = MAYAHYDRA_NS_DEF::CanRunVulkanRenderThread();
                MAYAHYDRA_NS_DEF::RenderThreadStats::instance().SetSupported(contextReady);
                if (!contextReady) {
                    TF_WARN("MayaHydra: this USD's HgiVulkan cannot take submissions from "
                            "a render thread. Falling back to synchronous rendering.");
                }
            } else if (isMetal) {
                // Without the interop's Metal copy every frame would be dropped, and
                // HgiMetal, which is not thread-safe, would be driven from both threads.
                contextReady = MAYAHYDRA_NS_DEF::CanPrepareMetalFrames();
                MAYAHYDRA_NS_DEF::RenderThreadStats::instance().SetSupported(contextReady);
                if (!contextReady) {
                    TF_WARN("MayaHydra: this USD's HgiInterop cannot prepare Metal frames "
                            "on the render thread. Falling back to synchronous rendering.");
                }
            } else {
                context = MAYAHYDRA_NS_DEF::CreateGlRenderThreadContext();
                MAYAHYDRA_NS_DEF::RenderThreadStats::instance().SetSupported(context != nullptr);
                if (context) {
                    contextReady
                        = context->CreateShared(MAYAHYDRA_NS_DEF::CaptureCurrentHostContext());
                    if (!contextReady) {
                        TF_WARN("MayaHydra: could not create a shared GL context for the "
                                "render thread (%s). Falling back to synchronous rendering.",
                                context->LastError().c_str());
                    }
                } else {
                    TF_WARN("MayaHydra: the render thread has no GL context implementation "
                            "on this platform. Falling back to synchronous rendering.");
                }
            }

            if (contextReady) {
                _renderThread = std::make_unique<MAYAHYDRA_NS_DEF::RenderThread>();
                // Runs on the render thread and makes no Maya API calls. The FramePass it
                // touches is owned by the override and outlives the thread, which
                // ClearHydraResources stops before freeing anything.
                const bool started = _renderThread->Start(
                    [this](const MAYAHYDRA_NS_DEF::RenderThreadRequest& request)
                        -> MAYAHYDRA_NS_DEF::RenderThread::RenderResult {
                        MAYAHYDRA_NS_DEF::RenderThread::RenderResult result;
                        if (request.passIndices.empty()) {
                            return result;
                        }
                        if (_isUsingHdSt && _hgi->GetAPIName() == HgiTokens->OpenGL) {
#ifndef MAYAHYDRALIB_OIT_ENABLED
                            // As on the main thread, Storm needs this for transparency,
                            // and this thread's context does not share Maya's state.
                            MayaHydraSetRenderGLState state;
#endif
                            // A pass drawing into another pass's AOVs has Storm's OIT
                            // resolve size its buffers from the GL viewport. Maya's
                            // context has it at the target size; this context's is its
                            // hidden window's, which leaves those buffers empty.
                            glViewport(request.dstRegion[0], request.dstRegion[1],
                                request.dstRegion[2], request.dstRegion[3]);
                            _DrawPasses(request.passIndices);
                        } else {
                            _DrawPasses(request.passIndices);
                        }

                        // The last pass drawn is the one with presentation enabled, and so
                        // the one holding the finished image.
                        const hvt::FramePassPtr& presentPass
                            = _GetFramePass(request.passIndices.back());
                        if (!presentPass) {
                            return result;
                        }
                        result.srcColor = presentPass->GetRenderTexture(request.colorAovToken);
                        result.srcDepth = presentPass->GetRenderTexture(request.depthAovToken);
                        result.srcHgi = _hgi.get();
                        return result;
                    },
                    std::move(context),
                    _hgi.get(),
                    _presentBridge.get());

                // Start() returns false when the context would not come current on the
                // thread, having already joined it.
                _renderThreadStarted = started;
                if (!started) {
                    _renderThread.reset();
                    _presentBridge.reset();
                }
#if defined(USD_HAS_GPU_BUFFER_SHARING)
                // Before the first scene push publishes anything. Storm on its own GL
                // context cannot read VP2's buffers in place; Vulkan copies anyway, and
                // Metal does not share them.
                MhExtGpuBufferBridge::SetConsumerOnSeparateContext(
                    _hgi.get(), started && !isVulkan && !isMetal);
#endif
            } else {
                // Leaving _renderThreadStarted false keeps every overlap-gated site on
                // the synchronous path.
                _presentBridge.reset();
            }
        }
    }

    // This instance starts drawing now: producers should hand it what it can use.
    _PublishDeviceStreamSupport();
}

void MtohRenderOverride::_PublishDeviceStreamSupport()
{
#if defined(USD_HAS_GPU_BUFFER_SHARING)
    // The same test MhExtGpuStreams applies per stream: a bridge for this
    // renderer's Hgi means it can bind the buffers; none means CPU readback.
    const bool binds = _mayaHydraSceneIndex
        && static_cast<bool>(MhExtGpuBufferBridge::ForHgi(_mayaHydraSceneIndex->GetHgi()));
    MhExtGpuStreams::SetRendererBindsDeviceStreams(binds);
#endif
}

//When fullReset is true, we remove the data producer scene indices that apply to all viewports.
//It means you are doing a full reset of hydra such as when doing "File New".
//Use fullReset = false when you still want to see the previously registered data producer scene indices when using an hydra viewport.
void MtohRenderOverride::ClearHydraResources(bool fullReset)
{
    MH_PROFILE_FUNCTION();
    if (!_initializationAttempted) {
        return;
    }

    TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_RESOURCES)
        .Msg("MtohRenderOverride::ClearHydraResources(%s)\n", _rendererDesc.rendererName.GetText());

    _hasMotionBlurPostFlag    = false;
    _motionBlurRequested      = false;
    _activeMotionSampleWindow = GfInterval(0.0, 0.0);
    _activeMotionBlurPanel.clear();

    // Must come before the resources below are freed: the thread releases its own context
    // and GPU objects on its way out.
    if (_renderThreadStarted) {
        if (_renderThread) {
            _renderThread->Stop();
            _renderThread.reset();
        }
        _ReleaseRenderThreadCapture();
        _presentBridge.reset();
        _renderThreadStarted = false;
        _firstFramePrimed = false;
        _renderThreadPanel.clear();
        if (_mayaHydraSceneIndex) {
            _mayaHydraSceneIndex->SetDeferCallbackRemovals(false);
        }
#if defined(USD_HAS_GPU_BUFFER_SHARING)
        MhExtGpuBufferBridge::SetConsumerOnSeparateContext(_hgi.get(), false);
#endif
    }

#if defined(USD_HAS_GPU_BUFFER_SHARING)
    // Before the renderer goes, because the bridge's GL objects alias memory
    // the renderer owns and its imported semaphores need both a current
    // context and a live diagnostic manager to be destroyed on.
    MhExtGpuBufferBridge::Shutdown();
#endif

    // Stop render delegates before tearing down scene indices or render indices.
    // Matches hvt::ViewportEngine::CreateRenderer(), which calls Stop() before
    // replacing a render index.
    for (int i = 0; i < _GetNumFramePasses(); ++i) {
        const auto& renderIndexProxy = _framePassesData[i]->_renderIndexProxy;
        if (renderIndexProxy && renderIndexProxy->RenderIndex()) {
            if (HdRenderDelegate* renderDelegate = renderIndexProxy->RenderIndex()->GetRenderDelegate()) {
                renderDelegate->Stop();
            }
        }
    }

    // Remove this override's views only: another render override may still be drawing its own,
    // and removing them would take its filtering chain out of its render index.
    auto& renderViewDataManager = Fvp::RenderViewDataManager::Get();
    std::vector<std::string> ownViewIds;
    for (const auto& viewData : renderViewDataManager.GetAllViewData()) {
        if (viewData.GetRenderIndex() == renderIndex()) {
            ownViewIds.push_back(viewData.GetViewDesc()._viewId);
        }
    }
    for (const auto& viewId : ownViewIds) {
        renderViewDataManager.RemoveRenderViewData(viewId);
    }

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
    // The isolate select manager is process-wide: reset it only if it still holds this
    // override's isolate select scene index.
    auto& isolateSelectMgr = Fvp::IsolateSelectManager::Get();
    if (_isolateSelectSceneIndex
        && HdSceneIndexBaseRefPtr(isolateSelectMgr.GetIsolateSelectSceneIndex())
            == _isolateSelectSceneIndex) {
        isolateSelectMgr.Reset();
    }
#endif
    _isolateSelectSceneIndex = nullptr;

    if (fullReset){
        //Remove the data producer scene indices that apply to all views
        Fvp::DataProducerSceneIndexInterfaceImp::get().ClearDataProducerSceneIndicesThatApplyToAllViews();
    }

    // Remove the scene index registry
    _sceneIndexRegistry.reset();

    _ClearMayaHydraSceneIndex();

    // Unregisters the Maya pick handler if no other render override uses it.
    _mayaPickRegistration.reset();

    // Tear down explicitly rather than waiting for the destructor: the downstream filtering
    // scene indices still hold this one through their input until the next
    // _InitHydraResources() replaces them. Destroy() is idempotent, so the later destructor
    // call is a no-op (HYDRA-2019).
    if (_mayaViewportSceneIndex) {
        _mayaViewportSceneIndex->Destroy();
        _mayaViewportSceneIndex.Reset();
    }

    _displayStyleSceneIndex = nullptr;
    _pruneTexturesSceneIndex = nullptr;
    _defaultMaterialSceneIndex = nullptr;
    _currentlyTextured = false;
    // Before the scene index it observes, which it otherwise keeps alive.
    _nativeInstancerCache.reset();
    _selectionSceneIndex.Reset();
    _selection.reset();
    _wireframeColorInterfaceImp.reset();
    _leadObjectPathTracker.reset();
    // Must precede the frame pass teardown below: the frame pass must outlive the manager, which
    // caches a pointer to it.
    _outlineManager.reset();
    // A stale value would suppress the first hover push after reinstall.
    _pushedOutlineHover = HoverHighlight();
    _pushedOutlineSelectedPaths.clear();
    _pushedOutlineSelectedPaths.shrink_to_fit();
    _pushedOutlineSelectedTargets.clear();
    _pushedOutlineSelectedTargets.shrink_to_fit();
    // Reset the legacy wireframe selection-highlight scene indices so they do not survive a
    // clear/reinit cycle (e.g. when toggling the selection-highlight mode).
    _geomSubsetWhSi.Reset();
    _meshWhSi.Reset();
    _niInstanceWhSi.Reset();
    _niPrototypeWhSi.Reset();
    _piInstancerWhSi.Reset();
    _piPrototypeWhSi.Reset();
    _oldDisplayStyles.clear();
    _appliedRenderItemTreatment.reset();
    // Re-seeded by _CreateSceneIndicesChainAfterMergingSceneIndex when it recreates the repr
    // scene index.
    _appliedReprTreatment.reset();
    _previouslySelectedPaths.clear();
    _previouslySelectedPaths.shrink_to_fit();
    _previousLeadPaths.clear();
    _previousLeadPaths.shrink_to_fit();

    // Cleanup passes

    // Now safely cleanup passes
    for (int i = 0; i < _GetNumFramePasses(); ++i) {
        auto& currentPass = _GetFramePass(i);
        if (currentPass) {
            auto renderIndex = currentPass->GetRenderIndex();
            if (renderIndex) {
                GetMayaHydraLibInterface().UnregisterTerminalSceneIndex(renderIndex->GetTerminalSceneIndex());
            }
            currentPass.reset();
        }

        _framePassesData[i]->_passFilteringSceneIndex = nullptr;//Reset scene index
        auto& _framePassesRenderer = _framePassesData[i]->_renderIndexProxy;
        if (_framePassesRenderer) {
#ifdef CODE_COVERAGE_WORKAROUND
            // Store the pointers so they don't get immediately destroyed,
            // as hvt::RenderIndexProxy's dtor will call HdRenderIndex's dtor,
            // which crashes on Clang.
            static std::vector<hvt::RenderIndexProxyPtr> leakedRenderIndexProxyPtrs;
            leakedRenderIndexProxyPtrs.push_back(_framePassesRenderer);
#endif
            _framePassesRenderer.reset();
        }
    }

    _ClearFramePassesData();

    _fileWriterArgs.clear();

    //Decrease ref count on the render index proxy which owns the merging scene index at the end of this function as some previous calls may likely use it to remove some scene indices
    _dataProducerMergingSceneIndexProxy.reset();

    _viewport = GfVec4d(0, 0, 0, 0);
    
    // Reset scene index refs to prevent use-after-destroy in callbacks
    _sceneGlobalsSceneIndex.Reset();
    
    // Unregister Maya event callbacks to prevent them from firing on cleared resources
    if (_timeChangeCallback) {
        MMessage::removeCallback(_timeChangeCallback);
        _timeChangeCallback = 0;
    }
    
    _initializationSucceeded = false;
    _initializationAttempted = false;
}

HdSceneIndexBaseRefPtr MtohRenderOverride::_CreatePassFilteringSceneIndex(
    Fvp::FramePassDataPtr& filteringData)
{
    auto passFilteringSceneIndex = Fvp::PassFilteringSceneIndex::New(
        _lastFilteringSceneIndexBeforeCustomFiltering, filteringData);
    filteringData->SetPassFilteringSceneIndex(passFilteringSceneIndex);//Store in pass filtering data
    return passFilteringSceneIndex;
}

void MtohRenderOverride::_CreateSceneIndicesChainAfterMergingSceneIndex(const MHWRender::MDrawContext& drawContext)
{
    // We need to recreate the filtering scene index chain after the merging scene index as there
    // was a change such as in the BBox display style which has been turned on or off.
    _lastFilteringSceneIndexBeforeCustomFiltering = nullptr; // Release

    //This function is where happens the ordering of filtering scene indices that are after the merging scene index
    //We use as its input scene index : _inputSceneIndexOfFilteringSceneIndicesChain
    _lastFilteringSceneIndexBeforeCustomFiltering = _inputSceneIndexOfFilteringSceneIndicesChain;

    // Add display style scene index
    _lastFilteringSceneIndexBeforeCustomFiltering = _displayStyleSceneIndex =
            Fvp::DisplayStyleOverrideSceneIndex::New(_lastFilteringSceneIndexBeforeCustomFiltering);
    _displayStyleSceneIndex->addExcludedSceneRoot(MAYA_NATIVE_ROOT); // Maya native prims don't use global refinement

    // Add texture disabling Scene Index
    const bool pruneTextures = !(drawContext.getDisplayStyle() & MHWRender::MFrameContext::kTextured);
    _lastFilteringSceneIndexBeforeCustomFiltering = _pruneTexturesSceneIndex =
        Fvp::PruneTexturesSceneIndex::New(_lastFilteringSceneIndexBeforeCustomFiltering, pruneTextures);
    _currentlyTextured = !pruneTextures;

    // Add default material scene index
    _lastFilteringSceneIndexBeforeCustomFiltering = _defaultMaterialSceneIndex = Fvp::DefaultMaterialSceneIndex::New(_lastFilteringSceneIndexBeforeCustomFiltering,
                                                                                _mayaViewportSceneIndex ? _mayaViewportSceneIndex->GetDefaultMaterialPath() : SdfPath(),
                                                                                _mayaViewportSceneIndex ? _mayaViewportSceneIndex->GetDefaultMaterialExclusionPaths(): SdfPathVector());

    if(! _leadObjectPathTracker){
        _leadObjectPathTracker = std::make_shared<MAYAHYDRA_NS_DEF::MhLeadObjectPathTracker>(_dirtySelectionColorsSceneIndex);
    }

    if (! _wireframeColorInterfaceImp){
        _wireframeColorInterfaceImp = std::make_shared<MAYAHYDRA_NS_DEF::MhWireframeColorInterfaceImp>(_selection, _leadObjectPathTracker);
    }
    // Insert the bounding box filtering scene index which converts geometries into a bounding box
    // using the extent attribute
    _bboxSceneIndex = Fvp::BboxSceneIndex::New(
        _lastFilteringSceneIndexBeforeCustomFiltering, _wireframeColorInterfaceImp);
    _bboxSceneIndex->AddExcludedSceneRoot(
        MAYA_NATIVE_ROOT); // Maya native prims are already converted by OGS
    _lastFilteringSceneIndexBeforeCustomFiltering = _bboxSceneIndex;

    // Bounding boxes of unloaded USD payloads. After the bounding box scene index, as they already
    // are boxes. Only the USD stages that are not fully loaded can have unloaded prims.
    const std::weak_ptr<MayaHydraSceneIndexRegistry> sceneIndexRegistry = _sceneIndexRegistry;
    _lastFilteringSceneIndexBeforeCustomFiltering = _unloadedPayloadBoundsSceneIndex
        = Fvp::UnloadedPayloadBoundsSceneIndex::New(
            _lastFilteringSceneIndexBeforeCustomFiltering,
            _wireframeColorInterfaceImp,
            [sceneIndexRegistry](const SdfPath& primPath) {
                // Maya native prims never have unloaded payloads.
                if (primPath.HasPrefix(MAYA_NATIVE_ROOT)) {
                    return false;
                }
                const auto registry = sceneIndexRegistry.lock();
                return registry && registry->MayHaveUnloadedPrims(primPath);
            },
            unloadedPayloadBoundsDisplayed(drawContext));

    // Repr selector Scene Index
    _lastFilteringSceneIndexBeforeCustomFiltering = _reprSelectorSceneIndex =
                                                 Fvp::ReprSelectorSceneIndex::New(_lastFilteringSceneIndexBeforeCustomFiltering,
                                                 _wireframeColorInterfaceImp);
    _reprSelectorSceneIndex->addExcludedSceneRoot(MAYA_NATIVE_ROOT);
    _reprSelectorSceneIndex->SetReprType(Fvp::ReprSelectorSceneIndex::RepSelectorType::Default, false, _globals.delegateParams.refineLevel);
    // Record it so Render() does not re-push it, since each push dirties every prim.
    _appliedReprTreatment = ReprTreatment { Fvp::ReprSelectorSceneIndex::RepSelectorType::Default,
                                            /*needsReprChanged=*/false,
                                            _globals.delegateParams.refineLevel };

    // Setup selection highlight scene indices, only in legacy mode (not outline, not force-disabled)
    if (!_SuppressLegacySelectionHighlight()) {
        //// At time of writing, wireframe selection highlighting of Maya native data
        //// is done by Maya at render item creation time, so avoid double wireframe
        //// selection highlighting by excluding MAYA_NATIVE_ROOT.

#if PXR_VERSION >= 2405
        _lastFilteringSceneIndexBeforeCustomFiltering = _geomSubsetWhSi = Fvp::GeomSubsetWhSi::New(_lastFilteringSceneIndexBeforeCustomFiltering, _highlightHierarchyPrefix, _wireframeColorInterfaceImp);
        _geomSubsetWhSi->AddExcludedPath(MAYA_NATIVE_ROOT);
#endif

        _lastFilteringSceneIndexBeforeCustomFiltering = _meshWhSi = Fvp::MeshWhSi::New(_lastFilteringSceneIndexBeforeCustomFiltering, _highlightHierarchyPrefix, _wireframeColorInterfaceImp);
        _meshWhSi->AddExcludedPath(MAYA_NATIVE_ROOT);

        _lastFilteringSceneIndexBeforeCustomFiltering = _niInstanceWhSi = Fvp::NiInstanceWhSi::New(_lastFilteringSceneIndexBeforeCustomFiltering, _highlightHierarchyPrefix, _wireframeColorInterfaceImp);
        _niInstanceWhSi->AddExcludedPath(MAYA_NATIVE_ROOT);

        _lastFilteringSceneIndexBeforeCustomFiltering = _niPrototypeWhSi = Fvp::NiPrototypeWhSi::New(_lastFilteringSceneIndexBeforeCustomFiltering, _highlightHierarchyPrefix, _wireframeColorInterfaceImp);
        _niPrototypeWhSi->AddExcludedPath(MAYA_NATIVE_ROOT);

        _lastFilteringSceneIndexBeforeCustomFiltering = _piInstancerWhSi = Fvp::PiInstancerWhSi::New(_lastFilteringSceneIndexBeforeCustomFiltering, _highlightHierarchyPrefix, _wireframeColorInterfaceImp);
        _piInstancerWhSi->AddExcludedPath(MAYA_NATIVE_ROOT);

        _lastFilteringSceneIndexBeforeCustomFiltering = _piPrototypeWhSi = Fvp::PiPrototypeWhSi::New(_lastFilteringSceneIndexBeforeCustomFiltering, _highlightHierarchyPrefix, _wireframeColorInterfaceImp);
        _piPrototypeWhSi->AddExcludedPath(MAYA_NATIVE_ROOT);
    }

    TF_AXIOM(_mayaViewportSceneIndex);
    _lastFilteringSceneIndexBeforeCustomFiltering = _lightsManagementSceneIndex = Fvp::LightsManagementSceneIndex::New(
        _lastFilteringSceneIndexBeforeCustomFiltering, _mayaViewportSceneIndex->DefaultLightPath());
    _lightsManagementSceneIndex->SetLightingMode(convertFromMayaLightingModeToFlowViewportLightMode(_lightingMode));

#ifdef CODE_COVERAGE_WORKAROUND
    Fvp::leakSceneIndex(_lastFilteringSceneIndexBeforeCustomFiltering);//Should this be on the frame pass filtering scene index ?
#endif

    // Non main graphics passes
    _CreateNonMainFramePassesFilteringSceneIndices();
}

void MtohRenderOverride::_RemovePanel(MString panelName)
{
    // Stop tracking the mouse before teardown, so no mouse move can push hover inputs into a
    // half-removed scene index chain.
    _RemoveHoverEventFilter(panelName);

    // Panel names can be reused, so drop this panel's display-style memo.
    _oldDisplayStyles.erase(std::string(panelName.asChar()));
    if (_activeMotionBlurPanel == panelName) {
        _activeMotionBlurPanel.clear();
        _motionBlurRequested      = false;
        _activeMotionSampleWindow = GfInterval(0.0, 0.0);
        if (_mayaViewportSceneIndex) {
            _mayaViewportSceneIndex->SetMotionBlurredCamera(SdfPath());
        }
    }

    auto foundPanelCallbacks = _FindPanelCallbacks(panelName);
    if (foundPanelCallbacks != _renderPanelCallbacks.end()) {
        MMessage::removeCallbacks(foundPanelCallbacks->second);
        Fvp::RenderViewDataManager::Get().RemoveRenderViewData(std::string(panelName.asChar()));
        _renderPanelCallbacks.erase(foundPanelCallbacks);
    }

    if (_renderPanelCallbacks.empty()) {
        constexpr bool fullReset = false;
        ClearHydraResources(fullReset);
    }

}

void MtohRenderOverride::SelectionChanged(
    const Ufe::SelectionChanged& notification
)
{
    MH_PROFILE_FUNCTION();
    TF_DEBUG(FVP_APP_SELECTION_CHANGE)
        .Msg("MtohRenderOverride::SelectionChanged(Ufe::SelectionChanged) called.\n");

    if (!_initializationSucceeded) {
        return;
    }

    TF_AXIOM(_selectionSceneIndex);

    // Three considerations:
    // 1) Reading from the Maya active selection list only returns
    //    Maya objects, so must read from the UFE selection.
    // 2) The UFE selection does not have Maya component selections.
    //    When we are ready to support these, must be read from the Maya
    //    selection.  A tricky aspect is that the UFE selection
    //    notification is sent before the Maya selection is ready, so
    //    reading the Maya selection must be done from the Maya selection
    //    changed callback, not the UFE selection changed callback.
    // 3) Maya nodes outside the DAG (materials, sets, render globals)
    //    can be selected but have no Hydra prim, so they are skipped.
    using SnOp = Ufe::SelectionCompositeNotification::Op;
    using SnSiPtr = Fvp::SelectionSceneIndexRefPtr;
    static auto appendSn = [](const SnOp& op, const SnSiPtr& si) {
        if (!UfeExtensions::isMayaNonDagNodePath(op.item->path())) {
            si->AddSelection(op.item->path());
        }
    };
    static auto removeSn = [](const SnOp& op, const SnSiPtr& si) {
        if (!UfeExtensions::isMayaNonDagNodePath(op.item->path())) {
            si->RemoveSelection(op.item->path());
        }
    };
    // FLOW_VIEWPORT_TODO  Support selection insert.  PPT, 19-Oct-2023
    static auto insertSn = [](const SnOp&, const SnSiPtr& si) {
        TF_WARN("Insert into selection not supported.");
    };
    static auto clearSn = [](const SnOp&, const SnSiPtr& si) {
        si->ClearSelection();
    };
    static auto replaceWithSn = [](const SnOp& op, const SnSiPtr& si) {
        replaceHydraSelection(si, *Ufe::GlobalSelection::get());
    };
    static std::function<void(const SnOp&, const SnSiPtr&)> changeSn[] = {appendSn, removeSn, insertSn, clearSn, replaceWithSn};

    if (notification.opType() ==
        Ufe::SelectionChanged::SelectionCompositeNotification) {

        const auto& compositeNotification = notification.staticCast<Ufe::SelectionCompositeNotification>();

        for (const auto& op : compositeNotification) {
            changeSn[op.opType](op, _selectionSceneIndex);
        }
    }
    else {
        SnOp op(notification);

        changeSn[op.opType](op, _selectionSceneIndex);
    }


    // FLOW_VIEWPORT_TODO  Clarify new Flow Viewport selection tracker
    // architecture.  Here is where we would set the selection onto the
    // selection tracker, or trackers, if data provider plugins need to have
    // their own selection tracker.  The selection tracker makes the selection
    // and selection-derived data availabel to a selection task or selection
    // tasks through the task context data.  PPT, 18-Sep-2023

    // Outline inputs and prim wireframe colors depend on the selection; both are refreshed in
    // Render().
    _outlineInputsDirty = true;
    _selectionColorsDirty = true;
}

void MtohRenderOverride::ColorPreferencesChanged(const TfToken& token)
{
    const bool isSelectionColor = (token == FvpColorPreferencesTokens->wireframeSelection)
        || (token == FvpColorPreferencesTokens->wireframeSelectionSecondary);

    // _BuildOutlineStyle() only reads the two selection colors.
    if (isSelectionColor) {
        _outlineStyleDirty = true;
    }

    // Wireframe colors are cached and pulled by prims only when dirtied; the cache refresh and
    // prim invalidation happen in Render(). Selection colors reach fewer prims than the dormant
    // color, so they are flagged separately.
    if (isSelectionColor) {
        _selectionWireframeColorsDirty = true;
    } else {
        _dormantWireframeColorDirty = true;
    }

    // Refresh only the panels this override drives: every override has its own observer.
    for (const auto& panelAndCallbacks : _renderPanelCallbacks) {
        M3dView view;
        if (M3dView::getM3dViewFromModelPanel(panelAndCallbacks.first, view)
            == MStatus::kSuccess) {
            view.scheduleRefresh();
        }
    }
}

MHWRender::DrawAPI MtohRenderOverride::supportedDrawAPIs() const
{
    return MHWRender::kOpenGLCoreProfile | MHWRender::kOpenGL;
}

MStatus MtohRenderOverride::setup(const MString& destination)
{
    MStatus status;

    // Maya calls setup() before each render of a panel; Render() uses this to find the panel.
    _currentPanelName = destination;

    auto panelNameAndCallbacks = _FindPanelCallbacks(destination);
    if (panelNameAndCallbacks == _renderPanelCallbacks.end()) {
        // Install the panel callbacks
        MCallbackIdArray newCallbacks;

        auto id = MUiMessage::add3dViewDestroyMsgCallback(
            destination, _PanelDeletedCallback, this, &status);
        if (status) {
            newCallbacks.append(id);
        }

        id = MUiMessage::add3dViewRendererChangedCallback(
            destination, _RendererChangedCallback, this, &status);
        if (status) {
            newCallbacks.append(id);
        }

        id = MUiMessage::add3dViewRenderOverrideChangedCallback(
            destination, _RenderOverrideChangedCallback, this, &status);
        if (status) {
            newCallbacks.append(id);
        }

        const bool firstPanel = _renderPanelCallbacks.empty();
        _renderPanelCallbacks.emplace_back(destination, newCallbacks);

        // Back to an instance that already has its Hydra resources (switching
        // renderers): restore its device-stream answer. A new instance sets it
        // from _InitHydraResources instead, which runs later, from Render().
        if (firstPanel && _initializationSucceeded) {
            _PublishDeviceStreamSupport();
        }
    }

    // Every frame, pass the shutter values to Maya for EM evaluation.
    _UpdateMotionBlurRequest();

    // Track the mouse for hover highlighting. Idempotent. Installed regardless of the highlight
    // mode so that enabling hover takes effect on the next mouse move; when hover is off the cost
    // is one early return per mouse move.
    _InstallHoverEventFilter(destination);

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
    if (!_viewSelectedChangedCb) {
        _viewSelectedChangedCb = MUiMessage::add3dViewSelectedChangedCallback(
            _ViewSelectedChangedCb, this, &status);
        if (status != MStatus::kSuccess) {
            return status;
        }
    }
#endif

    auto* renderer = MHWRender::MRenderer::theRenderer();
    if (renderer == nullptr) {
        return MStatus::kFailure;
    }

    if (_operations.empty()) {
        // Clear and draw pre scene elements (grid not pushed into hydra)
        _operations.push_back(std::make_unique<MayaHydraPreRender>("HydraRenderOverride_PreScene"));

        // The main hydra render
        // For the data server, this also invokes scene update then syncs the scene index after scene update
        _operations.push_back(std::make_unique<MayaHydraRender>("HydraRenderOverride_DataServer", this));

        // Draw post scene elements (cameras, CVs, shapes not pushed into hydra)
        _operations.push_back(std::make_unique<MayaHydraPostRender>("HydraRenderOverride_PostScene"));

        // Draw HUD elements
        _operations.push_back(std::make_unique<MHWRender::MHUDRender>());

        // Set final buffer options
        auto presentTarget = std::make_unique<MHWRender::MPresentTarget>("HydraRenderOverride_Present");
        presentTarget->setPresentDepth(true);
        presentTarget->setTargetBackBuffer(MHWRender::MPresentTarget::kCenterBuffer);
        _operations.push_back(std::move(presentTarget));
    }

    return MS::kSuccess;
}

MStatus MtohRenderOverride::cleanup()
{
    _currentOperation = -1;
    return MS::kSuccess;
}

bool MtohRenderOverride::startOperationIterator()
{
    _currentOperation = 0;
    return true;
}

MHWRender::MRenderOperation* MtohRenderOverride::renderOperation()
{
    if (_currentOperation >= 0 && _currentOperation < static_cast<int>(_operations.size())) {
        return _operations[_currentOperation].get();
    }
    return nullptr;
}

bool MtohRenderOverride::nextRenderOperation()
{
    return ++_currentOperation < static_cast<int>(_operations.size());
}

void MtohRenderOverride::_PopulateSelectionList(
    const PickHitVector&             hits,
    const MHWRender::MSelectionInfo& selectInfo,
    MSelectionList&                  selectionList,
    MPointArray&                     worldSpaceHitPts,
    bool&                            isOneMayaNodeInComponentsPickingMode)
{
    if (hits.empty() || !_mayaHydraSceneIndex || !_ufeSn) {
        return;
    }

    PickHandler::Output pickOutput(selectionList, worldSpaceHitPts, _ufeSn);

    MStatus status;
    for (const PickHit& hit : hits) {
        PickHandler::Input pickInput(hit, selectInfo, hits.size() == 1u);

        auto pickHandler = _PickHandler(hit);
        if (TF_VERIFY(pickHandler, "No pick handler found for pick hit %s!", hit.hdxPickHit.objectId.GetText())) {

            if (pickHandler->inSingleNodeComponentsPick(hit)) {
                isOneMayaNodeInComponentsPickingMode = true;
                return;
            }

            pickHandler->handlePickHit(pickInput, pickOutput);
        }
    }
}

PickHandlerConstPtr
MtohRenderOverride::_PickHandler(const PickHit& pickHit) const
{
    return PickHandlerRegistry::Instance().GetHandler(pickHit.hdxPickHit.objectId);
}

void MtohRenderOverride::_PickByRegion(
    PickHitVector& outHits,
    const MMatrix& viewMatrix,
    const MMatrix& projMatrix,
    bool singlePick,
    const TfToken& geomSubsetsPickMode,
    bool pointSnappingActive,
    int view_x,
    int view_y,
    int view_w,
    int view_h,
    unsigned int sel_x,
    unsigned int sel_y,
    unsigned int sel_w,
    unsigned int sel_h,
    const std::optional<HVT_NS::PickViewParams>& pickView)
{
    const MMatrix adjustedProjMatrix = pickProjectionMatrix(
        projMatrix, view_x, view_y, view_w, view_h, sel_x, sel_y, sel_w, sel_h);

    // Set up picking params.
    HdxPickTaskContextParams pickParams;
    // Use the same size as selection region is enough to get all pick results.
    pickParams.resolution.Set(sel_w, sel_h);
    pickParams.pickTarget = HdxPickTokens->pickPrimsAndInstances;
    pickParams.resolveMode = singlePick ? HdxPickTokens->resolveNearestToCenter : HdxPickTokens->resolveUnique;
    pickParams.doUnpickablesOcclude = false;
    pickParams.viewMatrix.Set(viewMatrix.matrix);
    pickParams.projectionMatrix.Set(adjustedProjMatrix.matrix);
    pickParams.collection = _renderCollection;
    pickParams.collection.SetExcludePaths({_highlightHierarchyPrefix});

    if (geomSubsetsPickMode == GeomSubsetsPickModeTokens->Faces) {
        pickParams.pickTarget = HdxPickTokens->pickFaces;
    }

    if (pointSnappingActive) {
        pickParams.pickTarget = HdxPickTokens->pickPoints;

        // Exclude selected Rprims to avoid self-snapping issue.
        pickParams.collection = _pointSnappingCollection;
        auto excludePaths = _selectionSceneIndex->GetFullySelectedPaths();
        excludePaths.push_back(_highlightHierarchyPrefix);
        pickParams.collection.SetExcludePaths(excludePaths);
    }

    // Execute picking tasks.
    //Accumulate the pick hits from all passes.
    for (int i = 0; i < _GetNumFramePasses(); ++i) {
        const hvt::FramePassPtr& pass = _GetFramePass(i);
        if (!pass) {
            continue;
        }

        // Set a temp HdxPickHitVector to avoid modifying the outHits vector
        // in order to accumulate the pick hits from multiple passes.
        HdxPickHitVector tempHits;
        pickParams.outHits = &tempHits;
        if (pickView) {
            // The panels of this override share the frame passes, which hold the camera and
            // framing of the last panel drawn: give the picked panel's.
            HVT_NS::PickViewParams view = *pickView;
            // Maya's selection rectangle is y-up in the window, the pick region y-down in the
            // panel.
            view.pickRegion = GfRect2i(
                GfVec2i(int(sel_x) - view_x, view_h - (int(sel_y) - view_y) - int(sel_h)),
                int(sel_w),
                int(sel_h));
            _RunPick([&] { pass->Pick(pickParams, view); });
        } else {
            _RunPick([&] { pass->Pick(pickParams); });
        }

        //Combine the 2 PickHitVector
        if (!tempHits.empty()) {
            // Reserve memory for efficiency
            outHits.reserve(outHits.size() + tempHits.size());
            // Insert all hits from tempHits into outHits
            for (const auto& hit : tempHits) {
                outHits.emplace_back(i, hit);
            }
        }
    }
}

bool MtohRenderOverride::select(
    const MHWRender::MFrameContext&  frameContext,
    const MHWRender::MSelectionInfo& selectInfo,
    bool /*useDepth*/,
    MSelectionList& selectionList,
    MPointArray&    worldSpaceHitPts)
{
    MH_PROFILE_FUNCTION();
    /*
    * There are 2 modes of selection picking for components in maya :
    * 1) You can be in components picking mode, this setting is global.This is detected in the function "isInComponentsPickingMode(selectInfo)"
    * 2) The second mode is when you right click on a node and choose a component to pick it (e.g : Face), this is
    * where we use the variable "isOneNodeInComponentsPickingMode" to detect that case, later in this function.
    */
    if (isInComponentsPickingMode(selectInfo)) {
        return false; //When being in components picking, returning false will use maya/OGS for components selection
    }

    // A frame rendered before the pick must not be composited after it, or the viewport
    // shows a pre-pick image without the new selection.
    if (_renderThreadStarted && _renderThread) {
        _renderThread->DiscardInFlight();
        _ReleaseRenderThreadCapture();
        _SetDeferCallbackRemovals(false);
        _compositeOwnFrameNext = true;
    }

    MStatus status = MStatus::kFailure;

    MMatrix viewMatrix = frameContext.getMatrix(MHWRender::MFrameContext::kViewMtx, &status);
    if (status != MStatus::kSuccess)
        return false;

    MMatrix projMatrix = frameContext.getMatrix(MHWRender::MFrameContext::kProjectionMtx, &status);
    if (status != MStatus::kSuccess)
        return false;

    int view_x, view_y, view_w, view_h;
    status = frameContext.getViewportDimensions(view_x, view_y, view_w, view_h);
    if (status != MStatus::kSuccess)
        return false;

    unsigned int sel_x, sel_y, sel_w, sel_h;
    status = selectInfo.selectRect(sel_x, sel_y, sel_w, sel_h);
    if (status != MStatus::kSuccess)
        return false;

    // The camera prim and framing this panel is drawn with, as in Render(). The frame passes hold
    // those of the last panel drawn, which can be another panel of this override.
    // A panel without a camera prim is drawn with the free camera: the frame passes then pick
    // with it, as before.
    std::optional<HVT_NS::PickViewParams> pickView;
    const PanelCameraFraming panelCamera = _ComputePanelCameraFraming(
        frameContext, GetGfMatrixFromMaya(projMatrix), GfVec2i(view_w, view_h));
    if (!panelCamera.cameraPath.IsEmpty()) {
        const GfRange2f panelWindow(GfVec2f(0.0f), GfVec2f(view_w, view_h));
        HVT_NS::PickViewParams view;
        view.cameraId = panelCamera.cameraPath;
        // The render region does not limit picking: the data window is the whole panel.
        view.framing = CameraUtilFraming(
            panelCamera.solvedWindow.value_or(panelWindow),
            GfRect2i(GfVec2i(0, 0), view_w, view_h));
        view.overrideWindowPolicy = CameraUtilDontConform;
        pickView = view;
    }

    PickHitVector outHits;
    const bool singlePick = selectInfo.singleSelection();
    const TfToken geomSubsetsPickMode = GetGeomSubsetsPickMode();
    const bool pointSnappingActive = selectInfo.pointSnapping();
    if (pointSnappingActive)
    {
        int cursor_x, cursor_y;
        status = selectInfo.cursorPoint(cursor_x, cursor_y);
        if (status != MStatus::kSuccess)
            return false;

        // Performance optimization for large picking region.
        // The idea is start to do picking from a small region (width = 100), return the hit result if there's one.
        // Otherwise, increase the region size and do picking repeatly till the original region size is reached.
        static bool pickPerfOptEnabled = true;
        unsigned int curr_sel_w = 100;
        while (pickPerfOptEnabled && curr_sel_w < sel_w && outHits.empty())
        {
            unsigned int curr_sel_h = curr_sel_w * double(sel_h) / double(sel_w);

            unsigned int curr_sel_x = cursor_x > (int)curr_sel_w / 2 ? cursor_x - (int)curr_sel_w / 2 : 0;
            unsigned int curr_sel_y = cursor_y > (int)curr_sel_h / 2 ? cursor_y - (int)curr_sel_h / 2 : 0;

            _PickByRegion(outHits, viewMatrix, projMatrix, singlePick, geomSubsetsPickMode, pointSnappingActive,
                view_x, view_y, view_w, view_h, curr_sel_x, curr_sel_y, curr_sel_w, curr_sel_h, pickView);

            // Increase the size of picking region.
            curr_sel_w *= 2;
        }
    }

    // Pick from original region directly when point snapping is not active or no hit is found yet.
    if (outHits.empty())
    {
        _PickByRegion(outHits, viewMatrix, projMatrix, singlePick, geomSubsetsPickMode, pointSnappingActive,
            view_x, view_y, view_w, view_h, sel_x, sel_y, sel_w, sel_h, pickView);
    }

    if (pointSnappingActive) {
        // Find the hit nearest to the cursor point and use it for point snapping.
        int nearestHitIndex = -1;
        int cursor_x, cursor_y;
        if (selectInfo.cursorPoint(cursor_x, cursor_y)) {
            nearestHitIndex = GetNearestHitIndex(frameContext, outHits, cursor_x, cursor_y);
        }

        if (nearestHitIndex >= 0) {
            const auto hit = outHits[nearestHitIndex];
            outHits.clear();
            outHits.push_back(hit);
        } else {
            outHits.clear();
        }
    }

    //isOneMayaNodeInComponentsPickingMode will be true if one of the picked node is in components picking mode
    bool isOneMayaNodeInComponentsPickingMode = false;
    const unsigned int ufeSnSizeBefore = _ufeSn ? _ufeSn->size() : 0;
    const unsigned int mayaSnLengthBefore = selectionList.length();
    {
        // Pick handlers resolve the hits in this override's render index and scene indices.
        const PickContextScope pickContextScope(this);
        _PopulateSelectionList(outHits, selectInfo, selectionList, worldSpaceHitPts, isOneMayaNodeInComponentsPickingMode);
    }
    if (isOneMayaNodeInComponentsPickingMode){
        return false;//When being in components picking on a node, returning false will use maya/OGS for components selection
    }

    // If a marquee selection is done with GeomSubset picking enabled, and there are more than 1 pick hits,
    // only GeomSubsets will be considered for picking. If the user forgets they have GeomSubset picking on, 
    // this can lead to situations where they do a marquee select on USD data and nothing is selected.
    // Warn the user about this so they are aware and potentially adjust their GeomSubset selection mode.
    if (geomSubsetsPickMode == GeomSubsetsPickModeTokens->Faces
        && !singlePick
        && !pointSnappingActive
        && !outHits.empty()
        && _ufeSn && _ufeSn->size() == ufeSnSizeBefore
        && selectionList.length() == mayaSnLengthBefore)
    {
        MGlobal::displayWarning(
            "Marquee selection found pick hits but no selectable data. Note that for USD data, marquee selections with "
            "GeomSubset picking enabled only select GeomSubsets and not the base geometry prims. "
            "Please adjust the USD GeomSubset selection mode if necessary.");
    }

    return true;
}

void MtohRenderOverride::_ClearHydraCallback(void* data)
{
    auto* instance = reinterpret_cast<MtohRenderOverride*>(data);
    if (!TF_VERIFY(instance)) {
        return;
    }
    constexpr bool fullReset = true;
    instance->ClearHydraResources(fullReset);
}

void MtohRenderOverride::_PlayblastingChanged(bool playBlasting, void* userData)
{
    auto* instance = reinterpret_cast<MtohRenderOverride*>(userData);
    if (std::atomic_exchange(&instance->_playBlasting, playBlasting) == playBlasting)
        return;

    MStatus status;
    if (!playBlasting) {
        assert(instance->_timerCallback == 0 && "Callback exists");
        instance->_timerCallback
            = MTimerMessage::addTimerCallback(1.0f / 10.0f, _TimerCallback, instance, &status);
    } else {
        status = MMessage::removeCallback(instance->_timerCallback);
        instance->_timerCallback = 0;
    }
    CHECK_MSTATUS(status);
}

void MtohRenderOverride::_TimerCallback(float, float, void* data)
{
    auto* instance = reinterpret_cast<MtohRenderOverride*>(data);
    if (instance->_playBlasting || instance->_isConverged) {
        return;
    }

    std::lock_guard<std::mutex> lock(instance->_lastRenderTimeMutex);
    if ((std::chrono::system_clock::now() - instance->_lastRenderTime) < std::chrono::seconds(5)) {
        MGlobal::executeCommandOnIdle("refresh -f");
    }
}

void MtohRenderOverride::_PanelDeletedCallback(const MString& panelName, void* data)
{
    auto* instance = reinterpret_cast<MtohRenderOverride*>(data);
    if (!TF_VERIFY(instance)) {
        return;
    }

    instance->_RemovePanel(panelName);
}

void MtohRenderOverride::_TimeChangedCallback(void* data)
{
    auto* instance = reinterpret_cast<MtohRenderOverride*>(data);
    if (!TF_VERIFY(instance)) {
        return;
    }

    // Guard against use-after-destroy: don't access scene indices if Hydra resources are not initialized
    if (!instance->_initializationSucceeded) {
        return;
    }

    // Only update if scene globals scene index is initialized
    if (!instance->_sceneGlobalsSceneIndex) {
        return;
    }

    // Get current frame from Maya
    const MTime currentTime = MAnimControl::currentTime();
    const double currentFrame = currentTime.value();

    // Update frame in Hydra scene globals scene index
    instance->_SetCurrentFrameInHydraGlobalSceneIndex(currentFrame);
    instance->_timeChangedSinceRender = true;

    // A delegate bound to a camera prim is driven by that prim, and Maya's world-matrix
    // callbacks don't fire reliably under the Evaluation Manager during playback.
    if (instance->_mayaHydraSceneIndex) {
        instance->_mayaHydraSceneIndex->RefreshCamerasOnTimeChange();
    }
}

void MtohRenderOverride::_RendererChangedCallback(
    const MString& panelName,
    const MString& oldRenderer,
    const MString& newRenderer,
    void*          data)
{
    auto* instance = reinterpret_cast<MtohRenderOverride*>(data);
    if (!TF_VERIFY(instance)) {
        return;
    }

    if (newRenderer != oldRenderer) {
        instance->_RemovePanel(panelName);
    }
}

void MtohRenderOverride::_RenderOverrideChangedCallback(
    const MString& panelName,
    const MString& oldOverride,
    const MString& newOverride,
    void*          data)
{
    auto* instance = reinterpret_cast<MtohRenderOverride*>(data);
    if (!TF_VERIFY(instance)) {
        return;
    }

    if (newOverride != instance->name()) {
        instance->_RemovePanel(panelName);
    }
}

#ifdef MAYA_HAS_VIEW_SELECTED_OBJECT_API
namespace {

void
_LogPrimSelectionsForViewSelectedIsolate(const char* ufePathCStr, const Fvp::PrimSelections& primSelections)
{
    if (primSelections.empty()) {
        TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
            .Msg(
                "    ufePathToPrimSelections returned 0 mapping(s) for %s - isolate will not include this "
                "object.\n",
                ufePathCStr);
        return;
    }
    TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
        .Msg("    ufePathToPrimSelections returned %zu mapping(s) for %s\n", primSelections.size(), ufePathCStr);
    for (const auto& ps : primSelections) {
        TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED).Msg("      primPath=%s\n", ps.primPath.GetText());
        for (const auto& nested : ps.nestedInstanceIndices) {
            TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                .Msg(
                    "        nested instancer=%s prototypeIndex=%d instanceIndexCount=%zu\n",
                    nested.instancerPath.GetText(),
                    nested.prototypeIndex,
                    nested.instanceIndices.size());
            constexpr size_t kMaxLoggedInstanceIndices = 16;
            size_t loggedCount = 0;
            for (int instIdx : nested.instanceIndices) {
                if (loggedCount >= kMaxLoggedInstanceIndices) {
                    TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                        .Msg("          ... and %zu more\n",
                             nested.instanceIndices.size() - kMaxLoggedInstanceIndices);
                    break;
                }
                TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED).Msg("          instanceIndex=%d\n", instIdx);
                ++loggedCount;
            }
        }
    }
}

//! If \p prim carries pull customData (key \c Maya:Pull:DagPath, same as mayaUsd pullInformation.cpp),
//! resolve the edited-as-Maya root DAG path. Keeps mayaHydra on mayaUsdAPI only (no mayaUsd link).
bool ReadMayaDagPathFromUsdPullMetadata(const UsdPrim& prim, MDagPath& outDagPath)
{
    static const TfToken kPullPrimMetadataKey("Maya:Pull:DagPath");
    VtValue              value = prim.GetCustomDataByKey(kPullPrimMetadataKey);
    if (value.IsEmpty() || !value.CanCast<std::string>()) {
        return false;
    }
    const std::string dagPathStr = value.Get<std::string>();
    if (dagPathStr.empty()) {
        return false;
    }
    MSelectionList sel;
    if (sel.add(dagPathStr.c_str()) != MS::kSuccess) {
        return false;
    }
    return sel.getDagPath(0, outDagPath) == MS::kSuccess && outDagPath.isValid();
}

} // namespace

// When isolate select is built from view-selected UFE paths, USD cameras and lights
// have native Maya visual representations (gizmo rprims, HdCamera sprims) drawn under
// MAYA_NATIVE_ROOT. These native rprims are render items whose paths include the source DAG path:
//   MAYA_NATIVE_ROOT/rprims/{source_dag}/{proxy_dag_}/{PrimName}_<suffix>_<id>
// Because {source_dag} is prepended, the native rprim lives under a different SdfPath subtree than
// the proxy prefix, and Fvp::Selection prefix/ancestor matching treats them as unrelated -- so they
// get hidden by isolate select.
//
// This function searches the scene index tree for native rprims whose leaf name starts with the
// selected USD prim name and whose path contains the proxy shape name, then adds them to the isolate
// selection. Camera-specific handling (panel camera drawables, defaultUfeProxyCamera) is also
// performed for camera prims. Light-specific handling adds ufeLightProxy gizmo rprims
// created by the drawUfe plugin for light prims.
//
// Invoked from _ViewSelectedChangedCb on the same MtohRenderOverride instance as the callback's
// clientData: multiple overrides each register a view-selected callback, and a single global
// expander would capture the wrong `this`.
TfHashSet<SdfPath, SdfPath::Hash> MtohRenderOverride::_ExpandIsolateSelectionForUsdPrims(
    Fvp::Selection&               selection,
    const std::vector<Ufe::Path>& selectedUfePaths,
    const MDagPath&               panelCameraDag)
{
    TfHashSet<SdfPath, SdfPath::Hash> forceVisiblePaths;
    if (!_mayaHydraSceneIndex || selectedUfePaths.empty()) {
        return forceVisiblePaths;
    }

    TfHashSet<SdfPath, SdfPath::Hash> added;

    // When forceVis is true, paths added via addPrimPath are also inserted
    // into forceVisiblePaths so the IsolateSelectSceneIndex forces their
    // visibility ON.  Callers pass false for user-hidden USD prims so their
    // gizmo render items stay hidden during isolate select.
    auto addPrimPath = [&](const SdfPath& p, bool forceVis) {
        if (p.IsEmpty() || added.count(p) != 0) {
            return;
        }
        if (selection.Add(Fvp::PrimSelection { p })) {
            added.insert(p);
            if (forceVis) {
                forceVisiblePaths.insert(p);
            }
        }
    };

    auto resolveProxyDag = [](const Ufe::Path& ufePath) -> MDagPath {
        if (ufePath.nbSegments() < 2) {
            return MDagPath();
        }
        return UfeExtensions::ufeToDagPath(Ufe::Path(ufePath.getSegments()[0]));
    };

    auto addMayaUsdProxyShapeNativePrefix = [&](const MDagPath& proxyDag, bool forceVis) {
        if (!proxyDag.isValid()) {
            return;
        }

        const SdfPath proxyRprimPrefix = _mayaHydraSceneIndex->GetPrimPath(proxyDag, false);
        if (proxyRprimPrefix.IsEmpty() || !proxyRprimPrefix.HasPrefix(MAYA_NATIVE_ROOT)) {
            return;
        }

        addPrimPath(proxyRprimPrefix, forceVis);
        const TfToken underscoredName(proxyRprimPrefix.GetNameToken().GetString() + "_");
        addPrimPath(proxyRprimPrefix.GetParentPath().AppendChild(underscoredName), forceVis);
    };

    // Native visual rprims (camera gizmos, light shapes) live in the frame-pass render index
    // that feeds the viewport; fall back to the scene index render index when the frame-pass
    // index is unavailable.
    HdRenderIndex* renderIndexForScan = renderIndex(0);
    if (!renderIndexForScan) {
        renderIndexForScan = _mayaHydraSceneIndex->GetRenderIndexPtr();
    }

    bool needDefaultUfeProxyCamera = false;
    const SdfPath rprimRoot = MAYA_NATIVE_ROOT.AppendChild(TfToken("rprims"));

    // Pre-collect all native rprim paths once from both the render index
    // and the scene index tree so all subsequent matching is
    // O(numCachedNativeRprims) without repeated full scans of all rprims.
    std::vector<SdfPath> nativeRprims;
    {
        TfHashSet<SdfPath, SdfPath::Hash> seen;
        if (renderIndexForScan) {
            for (const SdfPath& id : renderIndexForScan->GetRprimIds()) {
                if (id.HasPrefix(MAYA_NATIVE_ROOT) && seen.insert(id).second) {
                    nativeRprims.push_back(id);
                }
            }
        }
        for (const SdfPath& p :
             HdSceneIndexPrimView(_mayaHydraSceneIndex, rprimRoot)) {
            if (seen.insert(p).second) {
                nativeRprims.push_back(p);
            }
        }
    }

    static const std::string kDefaultUfeProxyToken("defaultUfeProxyCamera");
    static const std::string kUfeLightProxy("ufeLightProxy");

    auto addMayaCameraDrawables = [&](const MDagPath& camShapeDag, bool forceVis) {
        if (!camShapeDag.isValid() || !camShapeDag.hasFn(MFn::kCamera)) {
            return;
        }
        const SdfPath cameraSprimPath = _mayaHydraSceneIndex->GetPrimPath(camShapeDag, true);
        addPrimPath(cameraSprimPath, forceVis);

        MDagPath xfDag = camShapeDag;
        xfDag.pop();
        const SdfPath xfRprimPrefix = _mayaHydraSceneIndex->GetPrimPath(xfDag, false);
        const SdfPath shapeRprimPrefix = _mayaHydraSceneIndex->GetPrimPath(camShapeDag, false);

        // Isolate visibility matches via ancestor/descendant prefix on paths in the selection map.
        // Always register these Hydra prefixes, not only concrete rprim ids from GetRprimIds():
        // USD camera frustum/body rprims (e.g. .../Camera1_cameraBody_*) are often absent from
        // GetRprimIds() at isolate-build time, or may appear in a different HdRenderIndex than
        // renderIndexForScan, but still resolve under the same DAG-derived prefixes at draw time.
        if (!xfRprimPrefix.IsEmpty()) {
            addPrimPath(xfRprimPrefix, forceVis);
        }
        if (!shapeRprimPrefix.IsEmpty()) {
            addPrimPath(shapeRprimPrefix, forceVis);
        }

        for (const SdfPath& id : nativeRprims) {
            if ((!xfRprimPrefix.IsEmpty() && id.HasPrefix(xfRprimPrefix))
                || (!shapeRprimPrefix.IsEmpty() && id.HasPrefix(shapeRprimPrefix))
                || id.GetString().find(kDefaultUfeProxyToken) != std::string::npos)
            {
                addPrimPath(id, forceVis);
            }
        }
    };

    // Frustum/body gizmos for a selected USD camera are authored under the *panel* camera's branch
    // in Hydra (e.g. .../cameraShape_1/.../mayaUsdProxyShape1_/Camera1_cameraBody_*), not only under
    // defaultUfeProxyCamera. We add the DAG-derived rprim prefix paths themselves (see
    // addMayaCameraDrawables) so isolate select matches descendants even when GetRprimIds() is
    // incomplete at selection time; we still scan ids for any additional paths under those prefixes.
    if (panelCameraDag.isValid() && panelCameraDag.hasFn(MFn::kCamera)) {
        addMayaCameraDrawables(panelCameraDag, /*forceVis=*/true);
    }

    for (const Ufe::Path& ufePath : selectedUfePaths) {
        // Filter to the USD UFE clients we know how to expand for.  Non-USD
        // view-selected paths are handled by upstream isolate-selection only.
        if (ufePath.empty()
            || ufePath.runTimeId() != MayaUsdAPI::getUsdRunTimeId()) {
            continue;
        }
        const UsdPrim prim = MayaUsdAPI::ufePathToPrim(ufePath);
        if (!prim.IsValid()) {
            continue;
        }
        // UsdLuxLightAPI covers all USD light types.  Ufe::Light2::light()
        // cannot be used here because its handler only supports RectLight.
        const bool isLight = prim.HasAPI<UsdLuxLightAPI>();
        bool isCamera = false;
        if (!isLight) {
            auto sceneItem = Ufe::Hierarchy::createItem(ufePath);
            isCamera = sceneItem && (Ufe::Camera::camera(sceneItem) != nullptr);
            if (!isCamera) {
                continue;
            }
        }

        // Only force gizmo render items visible when the USD prim itself
        // is visible.  If the user has hidden the prim, its gizmo should
        // stay hidden during isolate select (matching VP2 behavior).
        UsdGeomImageable imageable(prim);
        const bool forceVis = !imageable
            || imageable.ComputeVisibility() != UsdGeomTokens->invisible;

        // Include the MayaUsd proxy shape's native Hydra rprim prefix so
        // the proxy shape itself stays visible during isolate select.
        // This prefix (e.g. .../rprims/stage1/stageShape1) is NOT an
        // ancestor of individual camera/light body rprims (which live
        // under a different source-DAG branch), so it does not make
        // unrelated native rprims visible.
        const MDagPath proxyDag = resolveProxyDag(ufePath);
        addMayaUsdProxyShapeNativePrefix(proxyDag, forceVis);

        // Generic native rprim search for camera gizmos and light shapes
        // that Maya creates as render items under MAYA_NATIVE_ROOT.
        // These rprims have paths:
        //   rprims/{source_dag}/{proxy_dag_}/{PrimName}_<suffix>_<id>
        // Search all native rprims for paths whose leaf name starts with
        // the USD prim name and whose path contains the proxy shape name.
        {
            const std::string primNamePrefix = prim.GetName().GetString() + "_";

            std::string proxyPathToken;
            if (proxyDag.isValid()) {
                const SdfPath proxyRprimPfx = _mayaHydraSceneIndex->GetPrimPath(proxyDag, false);
                if (!proxyRprimPfx.IsEmpty() && proxyRprimPfx.HasPrefix(rprimRoot)) {
                    proxyPathToken = proxyRprimPfx.GetNameToken().GetString();
                }
            }

            std::string proxySlash;
            std::string proxyUnderscore;
            if (!proxyPathToken.empty()) {
                proxySlash      = "/" + proxyPathToken + "/";
                proxyUnderscore = "/" + proxyPathToken + "_";
            }

            TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                .Msg("    _Expand: searching for primNamePrefix='%s' proxyPathToken='%s'\n",
                     primNamePrefix.c_str(), proxyPathToken.c_str());

            for (const SdfPath& id : nativeRprims) {
                if (id.GetNameToken().GetString().compare(
                        0, primNamePrefix.size(), primNamePrefix) != 0) {
                    continue;
                }
                if (!proxyPathToken.empty()) {
                    const std::string& pathStr = id.GetString();
                    if (pathStr.find(proxyUnderscore) == std::string::npos
                        && pathStr.find(proxySlash) == std::string::npos) {
                        continue;
                    }
                }
                TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                    .Msg("    _Expand: native rprim match: %s\n", id.GetText());
                addPrimPath(id, forceVis);
            }
        }

        if (isCamera) {
            // Camera-specific handling: pulled cameras and defaultUfeProxyCamera.
            MDagPath pulledDag;
            const bool pulledOk = ReadMayaDagPathFromUsdPullMetadata(
                prim, pulledDag) && pulledDag.isValid();
            if (pulledOk && pulledDag.hasFn(MFn::kCamera)) {
                addMayaCameraDrawables(pulledDag, forceVis);
            } else {
                needDefaultUfeProxyCamera = true;
            }
        } else {
            // Light-specific handling: ufeLightProxy gizmo rprims.
            // The drawUfe plugin creates internal Maya proxy light nodes
            // (ufeLightProxy{N} / ufeLightProxyGizmo{N}) for each USD light.
            // Their rprim paths follow the pattern:
            //   rprims/ufeLightProxy{N}/ufeLightProxyGizmo{N}/Gizmo_{id}
            // which does not match the generic primNamePrefix search above.
            // NOTE: when multiple USD lights exist this currently includes all
            // proxy gizmos, not only the one for the selected light, because the
            // proxy nodes carry no attribute linking them back to a specific
            // USD prim.  This is acceptable: the IsolateSelectSceneIndex already
            // keeps excluded lights contributing lighting (visOff is skipped for
            // light prims), so extra gizmo geometry is the only side-effect.
            for (const SdfPath& id : nativeRprims) {
                if (id.GetString().find(kUfeLightProxy) != std::string::npos) {
                    TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                        .Msg("    _Expand: ufeLightProxy rprim match: %s\n",
                             id.GetText());
                    addPrimPath(id, forceVis);
                }
            }
        }
    }

    if (!needDefaultUfeProxyCamera) {
        return forceVisiblePaths;
    }

    static const MString kDefaultUfeProxyCameraShapePath(
        "|defaultUfeProxyCameraTransformParent|defaultUfeProxyCameraTransform|defaultUfeProxyCameraShape");
    MSelectionList sl;
    if (sl.add(kDefaultUfeProxyCameraShapePath) != MS::kSuccess) {
        return forceVisiblePaths;
    }
    MDagPath camDag;
    if (sl.getDagPath(0, camDag) != MS::kSuccess || !camDag.isValid()) {
        return forceVisiblePaths;
    }
    addMayaCameraDrawables(camDag, /*forceVis=*/true);
    return forceVisiblePaths;
}

/* static */
void MtohRenderOverride::_ViewSelectedChangedCb(
    const MString& viewName,
    bool           viewSelectedObjectsChanged,
    void*          data
)
{
    // For simplicity, we leave the view selected changed callback active even
    // when Maya Hydra isn't the renderer, and early out.  Another option would
    // be to add and remove the callback in _InitHydraResources() and
    // ClearHydraResources().
    auto* instance = reinterpret_cast<MtohRenderOverride*>(data);
    if (!TF_VERIFY(instance)) {
        return;
    }
    if (!instance->_initializationSucceeded) {
        return;
    }

    auto& nbCalls = instance->_nbViewSelectedChangedCalls;
    ++nbCalls;
    Fvp::Instruments::instance().set(
        kNbViewSelectedChangedCalls, VtValue(nbCalls));

    M3dView view;
    if (!TF_VERIFY(M3dView::getM3dViewFromModelPanel(viewName, view) == MS::kSuccess,
                   "No view found for view name %s.", viewName.asChar())) {
        return;
    }

    // Every MtohRenderOverride registers this callback; all of them fire for each panel. Only the
    // override that is actually driving the panel may call ReplaceIsolateSelection - otherwise a
    // different instance can overwrite the isolate set without USD-camera native rprim expansion
    // (wrong HdRenderIndex / scene index), hiding e.g. Camera1_cameraBody_* under MAYA_NATIVE_ROOT.
    MStatus panelRoStatus;
    const MString panelRenderOverride = view.renderOverrideName(&panelRoStatus);
    if (panelRoStatus == MS::kSuccess && panelRenderOverride.length() > 0) {
        if (panelRenderOverride != instance->name()) {
            TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                .Msg(
                    "  _ViewSelectedChangedCb skip panel=%s: active override=%s != this instance "
                    "%s\n",
                    viewName.asChar(),
                    panelRenderOverride.asChar(),
                    instance->name().asChar());
            return;
        }
    }

    auto found = instance->_isolateSelectState.find(viewName.asChar());
    if (found == instance->_isolateSelectState.end()) {
        found = instance->_isolateSelectState.insert(found, VpIsolateSelectStates::value_type(viewName.asChar(), IsolateSelectState::IsolateSelectOff));
    }

    auto isolateStateLabel = [](IsolateSelectState s) -> const char* {
        switch (s) {
        case IsolateSelectState::IsolateSelectOff: return "IsolateSelectOff";
        case IsolateSelectState::IsolateSelectPendingObjects: return "IsolateSelectPendingObjects";
        case IsolateSelectState::IsolateSelectOn: return "IsolateSelectOn";
        default: return "IsolateSelectUnknown";
        }
    };

    TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
        .Msg(
            "_ViewSelectedChangedCb panel=%s viewSelectedObjectsChanged=%d state=%s viewSelected=%d "
            "numViewSelectedObjects=%u\n",
            viewName.asChar(),
            viewSelectedObjectsChanged ? 1 : 0,
            isolateStateLabel(found->second),
            view.viewSelected() ? 1 : 0,
            view.numViewSelectedObjects());

    // The M3dView returns the list of view selected objects as strings.
    // If isolate select is turned off, we want to disable isolate selection.
    // Otherwise, replace with what is in the M3dView.
    auto& isolateSelectMgr = Fvp::IsolateSelectManager::Get();
    if (!view.viewSelected()) {
        TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
            .Msg("  isolate select disabled for panel=%s\n", viewName.asChar());
        // Set state to Off BEFORE notifying.  DisableIsolateSelection triggers
        // _SendPrimsDirtied, which can synchronously re-enter this callback via
        // Hydra-to-Maya observers (more likely with larger dirty sets, i.e. when
        // numViewSelectedObjects > 1).  If the re-entrant call reads state==On
        // it falls through to the "stay on, notify" branch and rebuilds the
        // isolate set from the still-stale view-selected list, leaving the
        // outer disable in an inconsistent state.  Setting the state first
        // makes any re-entry see Off and take the correct path.
        found->second = IsolateSelectState::IsolateSelectOff;
        // DisableIsolateSelection also clears the per-viewport force-visible
        // paths inside the manager, so no separate Clear call is needed.
        isolateSelectMgr.DisableIsolateSelection(viewName.asChar());
        return;
    }

    // Deal with IsolateSelectState changes.  The messages we receive are
    // viewSelectedObjectsChanged true or false.
    //
    // State transitions:
    //
    // off: message false --> go to pendingObjects, do not notify.
    // off: message true --> illegal, warn, do not notify.
    //
    // pendingObjects: message false --> illegal, warn, do not notify.
    // pendingObjects: message true --> notify, go to on.
    //
    // on: message false --> go to off, notify.
    // on: message true --> stay on, notify.

    if (found->second == IsolateSelectState::IsolateSelectOff) {
        if (TF_VERIFY(!viewSelectedObjectsChanged)) {
            found->second = IsolateSelectState::IsolateSelectPendingObjects;
        }
        TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
            .Msg(
                "  state transition -> IsolateSelectPendingObjects (waiting for object list); panel=%s\n",
                viewName.asChar());
        return;
    }
    else if (found->second == IsolateSelectState::IsolateSelectPendingObjects) {
        if (!TF_VERIFY(viewSelectedObjectsChanged)) {
            TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                .Msg(
                    "  expected viewSelectedObjectsChanged while PendingObjects; skipping isolate update "
                    "panel=%s\n",
                    viewName.asChar());
            return;
        }
        found->second = IsolateSelectState::IsolateSelectOn;
        TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
            .Msg("  state transition -> IsolateSelectOn; building isolate set panel=%s\n", viewName.asChar());
    }

    TF_VERIFY(found->second == IsolateSelectState::IsolateSelectOn);

    // The M3dView returns the list of view selected objects as strings.
    // Loop over the view selected objects and try to create UFE paths from
    // them.  When objectStrings has a single element it is a regular object
    // selection.  When it has more than one element, Maya is using a component
    // representation - this happens for point instances of the same
    // PointInstancer when multiple are selected simultaneously (each string is
    // the UFE path of one instance).  We handle both cases by iterating over
    // all strings in the array.  The single-element case where that one string
    // itself encodes a component range (e.g. "pMesh1.f[0:10]") is not yet
    // supported and is logged as a warning.
    auto isolateSelection = std::make_shared<Fvp::Selection>();
    const auto nbObjects = view.numViewSelectedObjects();
    TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
        .Msg("  building isolate selection from %u view-selected object(s)\n", nbObjects);

    std::vector<Ufe::Path> selectedUfePaths;
    selectedUfePaths.reserve(nbObjects);
    for (unsigned int i = 0; i < nbObjects; ++i) {
        MStringArray objectStrings;
        TF_VERIFY(view.viewSelectedObject(i, objectStrings) == MS::kSuccess);

        // Iterate over every string in the array.  For a normal object there
        // is exactly one string.  For multiple point instances from the same
        // PointInstancer there is one UFE-path string per selected instance.
        for (unsigned int j = 0; j < objectStrings.length(); ++j) {
            const char* ufeStr = objectStrings[j].asChar();

            // A string that contains a Maya-component separator ('.') is a
            // legacy component selector (e.g. "pMesh1.f[0]") that we don't
            // support yet.
            if (std::strchr(ufeStr, '.') != nullptr) {
                TF_WARN("Isolate select: unsupported component selector '%s' "
                        "skipped.", ufeStr);
                continue;
            }

            TF_DEBUG(FVP_ISOLATE_SELECT_VIEW_SELECTED)
                .Msg("  [%u][%u] viewSelectedObject UFE string: %s\n", i, j, ufeStr);
            auto path = Ufe::PathString::path(ufeStr);
            auto primSelections = Fvp::ufePathToPrimSelections(path);

            _LogPrimSelectionsForViewSelectedIsolate(ufeStr, primSelections);
            for (const auto& primSelection : primSelections) {
                isolateSelection->Add(primSelection);
            }
            if (!path.empty()) {
                selectedUfePaths.push_back(std::move(path));
            }
        }
    }

    MDagPath panelCameraDag;
    if (view.getCamera(panelCameraDag) != MS::kSuccess || !panelCameraDag.isValid()) {
        panelCameraDag = MDagPath();
    }

    TfHashSet<SdfPath, SdfPath::Hash> forceVisiblePaths = instance->_ExpandIsolateSelectionForUsdPrims(
        *isolateSelection, selectedUfePaths, panelCameraDag);

    // Store the force-visible paths in the manager BEFORE calling
    // ReplaceIsolateSelection: ReplaceIsolateSelection switches the shared
    // scene index to this viewport and pushes the corresponding per-viewport
    // force-visible set, so it must already be present in the manager.
    isolateSelectMgr.SetForceVisiblePaths(viewName.asChar(), std::move(forceVisiblePaths));
    isolateSelectMgr.ReplaceIsolateSelection(viewName.asChar(), isolateSelection);
}
#endif

std::shared_ptr<const MayaHydraSceneIndexRegistry>
MtohRenderOverride::sceneIndexRegistry() const
{
    return _sceneIndexRegistry;
}

std::string MtohRenderOverride::renderIndexName(int passIndex /*= 0*/) const
{
    if (passIndex < 0 || passIndex >= static_cast<int>(_framePassesData.size())) {
        TF_CODING_ERROR(
            "Invalid pass index %d, must be in range [0, %d)",
            passIndex,
            static_cast<int> (_framePassesData.size()));
        return nullptr;
    }
    return (_framePassesData[passIndex]) 
        ? _framePassesData[passIndex]->_rendererName.GetString()
        : "";
}

HdRenderIndex* MtohRenderOverride::renderIndex(int passIndex /*= 0*/) const
{
    const int numPasses = static_cast<int>(_framePassesData.size());
    if (passIndex < 0 || passIndex >= numPasses)
        {
            TF_CODING_ERROR(
                "Invalid pass index %d, must be in range [0, %d)",
                passIndex, numPasses);
        return nullptr;
    }
    return (_framePassesData[passIndex] && _framePassesData[passIndex]->HasRenderIndexProxy())
        ? _framePassesData[passIndex]->GetRenderIndexProxy()->RenderIndex()
        : nullptr;
}

MAYAHYDRA_NS::MayaViewportSceneIndex* MtohRenderOverride::mayaViewportSceneIndex() const
{
    return get_pointer(_mayaViewportSceneIndex);
}

const hvt::FramePassPtr&
MtohRenderOverride::_GetFramePass(int passIndex)const
{   
    if (passIndex < 0 || passIndex >= static_cast<int> (_framePassesData.size())
        || !_framePassesData[passIndex]
        || !_framePassesData[passIndex]->IsValid()) {
        static const hvt::FramePassPtr nullFramePass;
        TF_CODING_ERROR("Invalid pass index: %d", passIndex);
        return nullFramePass;
    }
    return _framePassesData[passIndex]->GetFramePass();
}

hvt::FramePassPtr& MtohRenderOverride::_GetFramePass(int passIndex)
{
    if (passIndex < 0 || passIndex >= static_cast<int> (_framePassesData.size())
        || !_framePassesData[passIndex]
        || !_framePassesData[passIndex]->IsValid()) {
        static hvt::FramePassPtr nullFramePass;
        return nullFramePass;
    }
    return _framePassesData[passIndex]->_framePass;
}

int MtohRenderOverride::_GetNumFramePasses()const
{
    return static_cast<int>(_framePassesData.size());
}

void MtohRenderOverride::_HoldRenderThreadCapture(bool activate)
{
    const int numFramePasses = _GetNumFramePasses();
    for (int i = 0; i < numFramePasses; ++i) {
        const hvt::FramePassPtr& pass = _GetFramePass(i);
        auto*                    capture = pass
            ? MAYAHYDRA_NS_DEF::RenderThreadCaptureSceneIndex::Find(pass->GetRenderIndex())
            : nullptr;
        if (!capture) {
            static bool warned = false;
            if (pass && !warned) {
                warned = true;
                HdRenderIndex* const renderIndex = pass->GetRenderIndex();
                TF_WARN(
                    "The render thread capture is not in the scene index chain of "
                    "renderer \"%s\", so the render thread will read the live scene. "
                    "Capture scene indices created so far: %d. The chain:\n%s",
                    renderIndex && renderIndex->GetRenderDelegate()
                        ? renderIndex->GetRenderDelegate()->GetRendererDisplayName().c_str()
                        : "",
                    MAYAHYDRA_NS_DEF::RenderThreadCaptureSceneIndex::InstancesCreated(),
                    MAYAHYDRA_NS_DEF::RenderThreadCaptureSceneIndex::DescribeChain(renderIndex)
                        .c_str());
            }
            continue;
        }
        if (activate) {
            capture->Activate();
        }
        capture->Hold();
    }
}

void MtohRenderOverride::_ReleaseRenderThreadCapture()
{
    const int numFramePasses = _GetNumFramePasses();
    for (int i = 0; i < numFramePasses; ++i) {
        const hvt::FramePassPtr& pass = _GetFramePass(i);
        if (auto* capture = pass
                ? MAYAHYDRA_NS_DEF::RenderThreadCaptureSceneIndex::Find(pass->GetRenderIndex())
                : nullptr) {
            capture->Release();
        }
    }
}

void MtohRenderOverride::_WaitForRenderThreadIdle()
{
    if (!_renderThreadStarted || !_renderThread) {
        return;
    }
    _renderThread->WaitForIdle();
    // Applies what changed upstream while the last frame was rendering.
    _ReleaseRenderThreadCapture();
    _SetDeferCallbackRemovals(false);
    if (!_renderThreadPassIndices.empty()) {
        _UpdateConvergence(_renderThreadPassIndices);
    }
}

void MtohRenderOverride::_SetDeferCallbackRemovals(bool defer)
{
    if (_mayaHydraSceneIndex) {
        _mayaHydraSceneIndex->SetDeferCallbackRemovals(defer);
    }
}

void MtohRenderOverride::_UpdateConvergence(const std::vector<int>& orderedPassIndices)
{
    // Check convergence from the tasks first
    _isConverged = true;
    for (int passIndex : orderedPassIndices) {
        const hvt::FramePassPtr& currentPass = _GetFramePass(passIndex);
        if (!currentPass) {
            continue;
        }

        if (!currentPass->IsConverged()) {
            _isConverged = false;
            break;
        }
    }

    if (!_isConverged) {
        // Check with AOVs as a second step, as some renderers may not properly set convergence
        // on the tasks
        // Check if all AOVs are converged for each visible pass.
        // Get the AOVs and check each render buffer's IsConverged().
        // Note: For Arnold, _taskController->IsConverged() always returns false; we must check
        // each AOV buffer directly.
        auto isConverged = [this, &orderedPassIndices]() {
            for (int i : orderedPassIndices) {
                const hvt::FramePassPtr& currentPass = _GetFramePass(i);
                if (!currentPass) {
                    continue;
                }

                const auto* bufferManager = currentPass->GetRenderBufferManager().get();
                if (!bufferManager) {
                    return false;
                }

                TfTokenVector renderOutputs = bufferManager->GetRenderOutputs();
                if (renderOutputs.empty()) {
                    renderOutputs = GetAvailableFramePassAovs(i);
                }
                if (renderOutputs.empty()) {
                    TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_RENDER)
                        .Msg("RenderOutputs list is empty; assuming not converged.\n");
                    return false;
                }

                for (const TfToken& aovToken : renderOutputs) {
                    HdRenderBuffer* buffer = currentPass->GetRenderBuffer(aovToken);
                    if (!buffer) {
                        TF_DEBUG(MAYAHYDRALIB_RENDEROVERRIDE_RENDER)
                            .Msg("Render output '%s' not found; assuming not converged.\n",
                                 aovToken.GetText());
                        return false;
                    }
                    if (!buffer->IsConverged()) {
                        return false;
                    }
                }
            }
            return true;
        };

        _isConverged = isConverged();
    }
}

bool MtohRenderOverride::_RenderThreadDrawsAll() const
{
    return _renderThreadStarted && _renderThread && _hgi
        && _hgi->GetAPIName() == HgiTokens->OpenGL;
}

bool MtohRenderOverride::_SubmitsToRenderThread() const
{
    return _renderThreadStarted && (_firstFramePrimed || _RenderThreadDrawsAll());
}

void MtohRenderOverride::_RunPick(const std::function<void()>& pick)
{
    if (!_RenderThreadDrawsAll()) {
        pick();
        return;
    }
    _HoldRenderThreadCapture(true);
    _renderThread->RunOnRenderThread(pick);
    _ReleaseRenderThreadCapture();
}

bool MtohRenderOverride::_GetPassRenderTasks(
    const std::vector<int>& orderedPassIndices,
    int                     idx,
    HdTaskSharedPtrVector&  outTasks)
{
    const int                passIndex   = orderedPassIndices[idx];
    const hvt::FramePassPtr& currentPass = _GetFramePass(passIndex);
    if (!currentPass) {
        return false;
    }

    if (passIndex == 0) {
        // Do not share the AOVs, for the first pass only
        outTasks = currentPass->GetRenderTasks();
    } else {
        // Share AOVs from the previous drawn pass, or pass0 as a fallback
        const int          previousPassIndex = (idx > 0) ? orderedPassIndices[idx - 1] : 0;
        hvt::FramePassPtr& previousPass      = _GetFramePass(previousPassIndex);
        if (!previousPass) {
            return false;
        }
        const hvt::RenderBufferBindings inputAOVs
            = previousPass->GetRenderBufferBindingsForNextPass(
                { PXR_NS::HdAovTokens->color, PXR_NS::HdAovTokens->depth });
        outTasks = currentPass->GetRenderTasks(inputAOVs);
    }
#if PXR_VERSION >= 2605
    if (_sceneGlobalsSceneIndex) {
        const SdfPath& cameraPath = currentPass->params().renderParams.camera;
        if (!cameraPath.IsEmpty()) {
            _sceneGlobalsSceneIndex->SetPrimaryCameraPrimPath(cameraPath);
        }
    }
#endif
    return true;
}

void MtohRenderOverride::_PrepareRenderTasks(const std::vector<int>& orderedPassIndices)
{
    const int numPasses = static_cast<int>(orderedPassIndices.size());
    for (int idx = 0; idx < numPasses; ++idx) {
        HdTaskSharedPtrVector tasks;
        _GetPassRenderTasks(orderedPassIndices, idx, tasks);
    }
}

void MtohRenderOverride::_DrawPasses(const std::vector<int>& orderedPassIndices)
{
    const int numPasses = static_cast<int>(orderedPassIndices.size());
    for (int idx = 0; idx < numPasses; ++idx) {
        MH_PROFILE_SCOPE("MayaHydra frame pass");
        // Taken again right before each pass renders: a pass reads the AOVs of the
        // one before it, which are known only once that one has rendered.
        HdTaskSharedPtrVector passTasks;
        if (_GetPassRenderTasks(orderedPassIndices, idx, passTasks)) {
            _GetFramePass(orderedPassIndices[idx])->Render(passTasks);
        }
    }
}

int MtohRenderOverride::_GetNumVisibleFramePasses() const
{
    const MIntArray& framePassesVisible
        = MayaHydraSetVisibleFramePasses::getVisibleFramePasses();

    return framePassesVisible.length();
}

void MtohRenderOverride::_ClearFramePassesData()
{
    _framePassesData.clear();
    _renderThreadPassIndices.clear();
}

void MtohRenderOverride::_CreateFramePass(
    const std::string& rendererName,
    const SdfPath&     passId,
    const int passIndex)
{
    // Create renderer
    hvt::RendererDescriptor rendererDescriptor;
    rendererDescriptor.hgiDriver    = &_hgiDriver;
    rendererDescriptor.rendererName = rendererName;

    hvt::RenderIndexProxyPtr renderer;
    hvt::ViewportEngine::CreateRenderer(renderer, rendererDescriptor);

    // Create frame pass
    hvt::FramePassDescriptor framePassDescriptor;
    framePassDescriptor.renderIndex = renderer->RenderIndex();
    framePassDescriptor.uid         = passId;
    auto framePass                  = hvt::ViewportEngine::CreateFramePass(framePassDescriptor);

    // MayaHydra draws its own selection highlighting.
    // Remove the default selection tasks as we do not use them.
    framePass->GetTaskManager()->RemoveTask(HdxPrimitiveTokens->colorizeSelectionTask);
    framePass->GetTaskManager()->RemoveTask(TfToken("selectionTask"));

    // Also tell the render delegate not to draw one too. 
    // Only meaningful for delegates that implement the setting, others ignore it.
    renderer->RenderIndex()->GetRenderDelegate()->SetRenderSetting(
        TfToken("selectionHighlightEnabled"), VtValue(false));

    // Update the consolidated frame pass data
    _framePassesData[passIndex]->_renderIndexProxy = renderer;
    _framePassesData[passIndex]->_framePass = std::move(framePass);
}

void MtohRenderOverride::_CreateFramePasses()
{
    // Keep the number of passes to create
    const int numPasses = static_cast<int> (_framePassesData.size());

    // Create passes for each renderer
    for (int i = 0; i < numPasses; ++i) {
        std::string passNumber = std::string("/Pass") + std::to_string(i);
        _CreateFramePass(_framePassesData[i]->_rendererName.GetString(), SdfPath(passNumber), i);
    }
}

void MtohRenderOverride::_CreateNonMainFramePassesFilteringSceneIndices()
{
    // Note that we start at the second pass index
    // because the main pass is already done
    constexpr int secondFramePassIndex = 1; 
    for (int i = secondFramePassIndex; i < _GetNumFramePasses(); ++i) {
        const auto& pass = _GetFramePass(i);
        if (!pass || ! (pass->GetRenderIndex())) {
            continue;
        }
        
        pass->GetRenderIndex()->InsertSceneIndex(
            _CreatePassFilteringSceneIndex(_framePassesData[i]),
            SdfPath::AbsoluteRootPath());
    }
}


//This is where the passes and their information is created
void MtohRenderOverride::_CreateFramePassesData()
{ 
    _ClearFramePassesData();

    // Check if we should use single frame pass when using the same renderer
    static const bool _useSingleFramePass = useSingleFramePass();
    const bool shouldUseSingleFramePass = _useSingleFramePass && 
        (_rendererDesc.rendererName == MayaHydraRendererTokens->HdStormRendererPlugin);

    // Main pass
    {
        auto filteringData = std::make_shared<Fvp::FramePassData>();
        filteringData->_rendererName = _rendererDesc.rendererName;//Render delegate chosen by the user
        filteringData->_includePaths = {};
        filteringData->_excludePaths = (shouldUseSingleFramePass) 
                                        ? SdfPathVector{}
                                        : SdfPathVector{_highlightHierarchyPrefix}; // Ignore selection highlight prims if we have multiple passes
        filteringData->_removeLights = false; // Keep all lights in this pass
        filteringData->_supportPrimsWithNoPurposeRenderTag
            = true; // Main graphics pass supports prims with no purpose render tag
        
        _framePassesData.emplace_back(filteringData);
        
        // Define the render tags update function after emplacing, capturing shared ptr to the element
        const size_t currentIndex = _framePassesData.size() - 1;
        _framePassesData[currentIndex]->_renderTagsUpdateFn = [this, currentIndex, shouldUseSingleFramePass](
                  bool includeRenderPurpose, bool includeProxyPurpose, bool includeGuidePurpose) {
            auto& filteringData = _framePassesData[currentIndex];
            filteringData->_includeRenderTags = { HdRenderTagTokens->geometry }; // main pass
            if (includeRenderPurpose) {
                filteringData->_includeRenderTags.insert(HdRenderTagTokens->render); // main pass
            }
            if (includeProxyPurpose) {
                filteringData->_includeRenderTags.insert(HdRenderTagTokens->proxy); // main pass
            }

            if (shouldUseSingleFramePass) { 
                // When using a single pass, everything should be included in the main pass
                filteringData->_includeRenderTags.insert(Fvp::secondaryGraphicsRenderTagToken);
                // Include guide tags in the main pass
                if (includeGuidePurpose) {
                    filteringData->_includeRenderTags.insert(HdRenderTagTokens->guide);
                }
            }
        };
    }

    // Secondary graphics pass - only create if not using single frame pass
    if (!shouldUseSingleFramePass) {
        auto filteringData = std::make_shared<Fvp::FramePassData>();
        filteringData->_rendererName
            = (secondaryGraphicsUseActiveRenderer() && rendererDrawsSecondaryGraphics(_rendererDesc.rendererName))
            ? _rendererDesc.rendererName
            : MayaHydraRendererTokens->HdStormRendererPlugin;
        filteringData->_includePaths = { _highlightHierarchyPrefix, MayaViewportSceneIndex::DefaultLightPath() }; // include selection highlight prims.
        filteringData->_excludePaths = { };
        filteringData->_removeLights = true; // Remove lights from this pass except for the default light, kept through the include paths
        filteringData->_supportPrimsWithNoPurposeRenderTag
            = false; // Secondary graphics pass does not support prims with no purpose render tag
        _framePassesData.emplace_back(filteringData);

         // Define the render tags update function after emplacing, capturing shared ptr to the
        // element
        const size_t currentIndex = _framePassesData.size() - 1;
        _framePassesData[currentIndex]->_renderTagsUpdateFn
            = [this, currentIndex](
                  bool includeRenderPurpose, bool includeProxyPurpose, bool includeGuidePurpose) {
                  auto& filteringData = _framePassesData[currentIndex];
                  
                  // Set the render tags for the secondary graphics pass
                  filteringData->_includeRenderTags = { Fvp::secondaryGraphicsRenderTagToken };

                  if (includeGuidePurpose) {
                      // Insert guide tag (std::set automatically handles duplicates)
                      filteringData->_includeRenderTags.insert(HdRenderTagTokens->guide);
                  }
               };
    }
}

bool MtohRenderOverride::_PanelIsActiveWithMotionBlur(const MString& panelName)
{
    M3dView view;
    if (M3dView::getM3dViewFromModelPanel(panelName, view) != MS::kSuccess || !view.isVisible()) {
        return false;
    }
    MStatus status;
    M3dView activeView = M3dView::active3dView(&status);
    if (status != MS::kSuccess || view.widget() != activeView.widget()) {
        return false;
    }
#ifdef MAYA_HAS_VIEW_MOTION_BLUR_API
    return view.motionBlur();
#else
    // No per-viewport toggle: the active visible viewport blurs its camera, and the global shutter
    // (mtohMotionSampleStart/End) decides whether there is any motion blur.
    return true;
#endif
}

GfInterval MtohRenderOverride::_ResolveMotionSampleWindow(const SdfPath& cameraPath) const
{
    const auto globalWindow = [&]() -> GfInterval {
        const double start = static_cast<double>(_globals.delegateParams.motionSampleStart);
        const double end   = static_cast<double>(_globals.delegateParams.motionSampleEnd);
        return (start < end) ? GfInterval(start, end) : GfInterval(0.0, 0.0);
    };

    if (cameraPath.IsEmpty()) {
        return globalWindow();
    }
    // Maya camera prims read their shutter from MayaHydraParams, which may not have been flushed
    // via SetParams() yet when setup() runs; read _globals.delegateParams directly to avoid 1-frame lag.
    // This workaround will be removed when we implement the per-camera shutter on Maya cameras.
    if (_mayaHydraSceneIndex
        && _mayaHydraSceneIndex->GetPrim(cameraPath).primType == HdPrimTypeTokens->camera) {
        return globalWindow();
    }
    if (_mayaViewportSceneIndex) {
        return _mayaViewportSceneIndex->GetCameraShutter(cameraPath);
    }
    return globalWindow();
}

void MtohRenderOverride::_UpdateMotionBlurredCamera(
    const std::string& panelKey,
    const SdfPath&     cameraPath)
{
    const MString panelName(panelKey.c_str());
    const bool    isActiveMB
        = _rendererDesc.supportsMotionBlur && _PanelIsActiveWithMotionBlur(panelName);
    const bool    panelShouldBlur
        = isActiveMB && (_activeMotionSampleWindow.GetMin() < _activeMotionSampleWindow.GetMax());

    if (_mayaViewportSceneIndex) {
        if (panelShouldBlur) {
            _mayaViewportSceneIndex->SetMotionBlurredCamera(cameraPath);
        } else if (_activeMotionBlurPanel.length() == 0 || panelName == _activeMotionBlurPanel) {
            _mayaViewportSceneIndex->SetMotionBlurredCamera(SdfPath());
        }
    }

    // Per-viewport gate for delegates that expose hdFlash:motionBlurEnabled.
    if (_hasMotionBlurPostFlag) {
        if (auto* renderDelegate = _GetRenderDelegate()) {
            static const TfToken kMotionBlurEnabled("hdFlash:motionBlurEnabled");
            renderDelegate->SetRenderSetting(kMotionBlurEnabled, VtValue(panelShouldBlur));
        }
    }
}

void MtohRenderOverride::_UpdateMotionBlurRequest()
{
    // Enforce single motion-blur viewport: only the active visible panel may blur.
    MString newActivePanel;
    if (_rendererDesc.supportsMotionBlur) {
        for (const auto& panelAndCallbacks : _renderPanelCallbacks) {
            if (_PanelIsActiveWithMotionBlur(panelAndCallbacks.first)) {
                newActivePanel = panelAndCallbacks.first;
                break;
            }
        }
    }

    // When focus leaves a blurred viewport (or its MB is toggled off), refresh it so it redraws
    // sharp immediately instead of keeping stale motion blur.
    if (_activeMotionBlurPanel.length() > 0 && _activeMotionBlurPanel != newActivePanel) {
        M3dView prevView;
        if (M3dView::getM3dViewFromModelPanel(_activeMotionBlurPanel, prevView) == MS::kSuccess
            && prevView.isVisible()) {
            prevView.scheduleRefresh();
        }
    }
    _activeMotionBlurPanel = newActivePanel;

    if (newActivePanel.length() == 0) {
        _motionBlurRequested      = false;
        _activeMotionSampleWindow = GfInterval(0.0, 0.0);
    } else if (newActivePanel == _currentPanelName) {
        const auto*   frameContext = getFrameContext();
        const SdfPath cameraPath   = frameContext ? _ResolveCameraPrimPath(*frameContext) : SdfPath();
        _activeMotionSampleWindow  = _ResolveMotionSampleWindow(cameraPath);
        _motionBlurRequested
            = _activeMotionSampleWindow.GetMin() < _activeMotionSampleWindow.GetMax();
    }

#if defined(MAYA_HAS_RENDER_ITEM_OVERRIDE_PRIVATE)
    // Give Maya the resolved active camera's shutter values for the EM.
    MHWRender::MRenderItemOverrideRegistry::setShutter(
        static_cast<float>(_activeMotionSampleWindow.GetMin()),
        static_cast<float>(_activeMotionSampleWindow.GetMax()));
#endif
}

void MtohRenderOverride::_SetRenderPurposeTags(const MayaHydraParams& delegateParams)
{
    const bool renderPurpose = delegateParams.renderPurpose;
    const bool proxyPurpose = delegateParams.proxyPurpose;
    const bool guidePurpose = delegateParams.guidePurpose;

    // Update the render tags for each pass
    const int numFramePassesData = static_cast<int>(_framePassesData.size());
    for (int i = 0; i < numFramePassesData; ++i) {
        auto& filteringData = _framePassesData[i];
        if (filteringData && filteringData->_renderTagsUpdateFn) {
            filteringData->_renderTagsUpdateFn(renderPurpose, proxyPurpose, guidePurpose);
        }
    }

    _purposeFilteringSceneIndex->UpdatePrimsFromIncludedPurposes(RenderGlobalsUtils::GetIncludedPurposes());
}

void MtohRenderOverride::_SetCurrentFrameInHydraGlobalSceneIndex(double currentFrame)
{
    if (!TF_VERIFY(_sceneGlobalsSceneIndex, "Scene globals scene index not yet initialized")) {
        return;
    }

    _sceneGlobalsSceneIndex->SetCurrentFrame(currentFrame);
}

PXR_NAMESPACE_CLOSE_SCOPE
