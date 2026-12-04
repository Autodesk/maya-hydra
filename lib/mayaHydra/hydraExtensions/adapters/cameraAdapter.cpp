//
// Copyright 2021 Autodesk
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
#include "cameraAdapter.h"

#include <mayaHydraLib/adapters/mhDirtyNotifier.h>

#include <mayaHydraLib/adapters/adapterDebugCodes.h>
#include <mayaHydraLib/adapters/adapterRegistry.h>
#include <mayaHydraLib/adapters/mayaAttrs.h>
#include <mayaHydraLib/mayaUtils.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>

#include <pxr/base/gf/interval.h>
#include <pxr/base/tf/scoped.h>
#include <pxr/imaging/hd/camera.h>
#include <pxr/imaging/hd/cameraSchema.h>
#include <pxr/imaging/hd/changeTracker.h>

#include <maya/MDagMessage.h>
#include <maya/MFnAttribute.h>
#include <maya/MFnCamera.h>
#include <maya/MFnDependencyNode.h>
#include <maya/MFnTransform.h>
#include <maya/MMatrix.h>
#include <maya/MNodeMessage.h>
#include <maya/MPlug.h>

#include <cmath>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

// Either Maya's own attribute or the Arnold camera extension counts as enabled: the
// UI toggles only the latter when Arnold DOF is turned on.
bool _IsDofEnabledOnCamera(MFnCamera& camera)
{
    MStatus status;
    if (camera.isDepthOfField(&status) && !status.error())
        return true;

    MFnDependencyNode dep(camera.object());
    MPlug aiDofPlug = dep.findPlug("aiEnableDOF", false, &status);
    if (!status.error() && !aiDofPlug.isNull() && aiDofPlug.asBool())
        return true;

    return false;
}

// Returns 0 for "not set", leaving Maya's own focusDistance to be used instead.
float _ReadArnoldFocusDistanceIfSet(MFnCamera& camera)
{
    MStatus status;
    MFnDependencyNode dep(camera.object());
    MPlug aiFocusPlug = dep.findPlug("aiFocusDistance", false, &status);
    if (status.error() || aiFocusPlug.isNull())
        return 0.0f;
    const double v = aiFocusPlug.asDouble(&status);
    if (status.error() || !(v > 0.0))
        return 0.0f;
    return static_cast<float>(v);
}

#if PXR_VERSION >= 2505
// Maya's cameraShape.exposure is in EV stops. Hydra's linearExposureScale is the linear
// multiplier applied to scene radiance.
// Returns 1.0 (no scaling) if the exposure plug can't be read.
// Note that for now we only support the exposure attribute. Later on when we support attributes
// like exposure:fStop/time/iso/responsivity, we will use the full formula from
// UsdGeomCamera::ComputeLinearExposureScale. For now, with all default values in that method,
// the formula is equivalent to 2^ev.
float _ComputeLinearExposureScale(const MDagPath& cameraShape)
{
    MStatus           status;
    MFnDependencyNode dep(cameraShape.node(), &status);
    if (status.error())
        return 1.0f;
    MPlug exposurePlug = dep.findPlug("exposure", false, &status);
    if (status.error() || exposurePlug.isNull())
        return 1.0f;
    const double ev = exposurePlug.asDouble(&status);
    if (status.error())
        return 1.0f;
    return static_cast<float>(std::exp2(ev));
}
#endif

// Attributes that affect HdCamera params (from GetCameraParamValue). When these change,
// we mark DirtyParams | DirtyPrimvar in one call to avoid duplicates.
// The callbacks match the top-level plug, so the compound parents (cameraAperture, filmOffset,
// shake) must be listed for changes to their children to be detected.
const char* const kCameraParamAttributeNames[] = {
    "nearClipPlane", "farClipPlane", "shutterAngle", "focusDistance", "focalLength",
    "fStop", "cameraAperture", "horizontalFilmAperture", "verticalFilmAperture",
    "lensSqueezeRatio", "shakeEnabled", "filmOffset", "horizontalFilmOffset",
    "verticalFilmOffset", "shake", "horizontalShake", "verticalShake", "filmFit",
    "depthOfField", "aiEnableDOF", "aiFocusDistance", "orthographic", "orthographicWidth",
#if PXR_VERSION >= 2505
    "exposure",
#endif
};

// Dirties the camera params; see _cameraAttributeChanged for why the primvars too.
void _dirtyCameraParams(MayaHydraCameraAdapter* adapter)
{
    MayaHydra::DirtyNotifier notifier(adapter);
    notifier.dirtyCameraParams().dirtyPrimvars();
    adapter->SendDirty(notifier);
}

// Dirties what a value change of \p topPlug affects: the camera params, or the primvars for an
// extension or dynamic attribute.
void _dirtyCameraForValueChange(MayaHydraCameraAdapter* adapter, const MPlug& topPlug)
{
    if (MayaHydraAdapter::IsParamAttribute(
            topPlug,
            MayaHydraAdapter::GetParamAttributeSet(kCameraParamAttributeNames))) {
        _dirtyCameraParams(adapter);
    } else {
        adapter->MaybeMarkPrimvarDirtyForAttributeChange(topPlug);
    }
}

// Handles every attribute value change, driven or set directly. Dragging an Attribute Editor
// slider sends node-dirty at every step but attribute-changed only when the mouse is released
// (HYDRA-2778), and a setAttr sends both, so value changes are only handled here. Maya sends
// this message before it stores a new value, and a driven plug can be driven by a value that is
// not stored yet either, so the dirty is always deferred (see
// MayaHydraAdapter::DeferDirtyScope): nothing reads Maya during dirty propagation.
void _cameraPlugDirty(MObject& node, MPlug& plug, void* clientData)
{
    TF_UNUSED(node);
    auto* adapter = reinterpret_cast<MayaHydraCameraAdapter*>(clientData);
    const MPlug topPlug = MayaHydra::GetTopPlug(plug);
    const MayaHydraAdapter::DeferDirtyScope deferScope(*adapter);
    _dirtyCameraForValueChange(adapter, topPlug);
}

// A setAttr sends this message once the value is stored: send what _cameraPlugDirty deferred.
// When nothing is deferred, an attribute-changed message nested in this set already sent it,
// before this value was stored (see MayaHydraAdapter::FlushDeferredDirty): dirty for this plug now.
// Otherwise only handles the DG structure changes node-dirty doesn't report: an attribute added,
// removed or renamed (e.g. undo/redo of addAttr on an extension attribute such as aiUScale).
void _cameraAttributeChanged(
    MNodeMessage::AttributeMessage msg,
    MPlug&                        plug,
    MPlug&                        otherPlug,
    void*                         clientData)
{
    TF_UNUSED(otherPlug);
    auto* adapter = reinterpret_cast<MayaHydraCameraAdapter*>(clientData);
    if ((msg & MNodeMessage::kAttributeSet) && !adapter->FlushDeferredDirty()) {
        _dirtyCameraForValueChange(adapter, MayaHydra::GetTopPlug(plug));
    }
    if (!MayaHydraAdapter::IsAttributeStructureMessage(msg)) {
        return;
    }
    const MPlug topPlug = MayaHydra::GetTopPlug(plug);
    if (MayaHydraAdapter::IsParamAttribute(
            topPlug,
            MayaHydraAdapter::GetParamAttributeSet(kCameraParamAttributeNames))) {
        // dirtyPrimvars() is intentional: cameras are sprims but support extension-attribute
        // primvars (custom Maya attrs translated as constant primvars). The broad primvars
        // locator ensures those are re-pulled alongside the camera schema.
        _dirtyCameraParams(adapter);
        return;
    }
    if (!adapter->ShouldMarkPrimvarDirtyForAttributeChange(topPlug)) {
        return;
    }
    adapter->MaybeMarkPrimvarDirtyForAttributeChange(topPlug);
}

TF_DEFINE_PRIVATE_TOKENS(
    _tokens,
    (depthOfField)
);

TF_REGISTRY_FUNCTION(TfType)
{
    TfType::Define<MayaHydraCameraAdapter, TfType::Bases<MayaHydraShapeAdapter>>();
}

TF_REGISTRY_FUNCTION_WITH_TAG(MayaHydraAdapterRegistry, camera)
{
    MayaHydraAdapterRegistry::RegisterCameraAdapter(
        HdPrimTypeTokens->camera,
        [](MayaHydraSceneIndex* mayaHydraSceneIndex, const MDagPath& dag) -> MayaHydraCameraAdapterPtr {
            return MayaHydraCameraAdapterPtr(new MayaHydraCameraAdapter(mayaHydraSceneIndex, dag));
        });
}

} // namespace

// MayaHydraCameraAdapter is used to handle the translation from a Maya camera to hydra.
MayaHydraCameraAdapter::MayaHydraCameraAdapter(MayaHydraSceneIndex* mayaHydraSceneIndex, const MDagPath& dag)
    : MayaHydraShapeAdapter(mayaHydraSceneIndex->GetPrimPath(dag, true), mayaHydraSceneIndex, dag)
{
}

MayaHydraCameraAdapter::~MayaHydraCameraAdapter() { }

TfToken MayaHydraCameraAdapter::CameraType() { return HdPrimTypeTokens->camera; }

bool MayaHydraCameraAdapter::IsSupported() const
{
    return GetMayaHydraSceneIndex()->IsSprimTypeSupported(CameraType());
}

void MayaHydraCameraAdapter::Populate()
{
    if (_isPopulated) {
        return;
    }
    GetMayaHydraSceneIndex()->InsertPrim(this, CameraType(), GetID());
    _isPopulated = true;
}

void MayaHydraCameraAdapter::CreateCallbacks()
{
    MStatus status;
    auto    dag = GetDagPath();
    auto    obj = dag.node();

    auto plugDirty = MNodeMessage::addNodeDirtyPlugCallback(obj, _cameraPlugDirty, this, &status);
    if (status) {
        AddCallback(plugDirty);
    }

    auto attrChanged = MNodeMessage::addAttributeChangedCallback(obj, _cameraAttributeChanged, this, &status);
    if (status) {
        AddCallback(attrChanged);
    }

    auto xformChanged = MDagMessage::addWorldMatrixModifiedCallback(
        dag,
        +[](MObject& transformNode, MDagMessage::MatrixModifiedFlags& modified, void* clientData) {
            TF_UNUSED(transformNode);
            TF_UNUSED(modified);
            auto* adapter = reinterpret_cast<MayaHydraCameraAdapter*>(clientData);
            // Maya fires this callback when it evaluates a changed world matrix, which can happen
            // inside _ComputeTransform(), i.e. while Hydra syncs this camera (HYDRA-2738). The
            // matrix being read is then the new one, and dirtying the prim during the sync is
            // both redundant and unsafe.
            if (adapter->_computingTransform) {
                return;
            }
            adapter->InvalidateTransform();
            // The camera params and primvars come from camera shape plugs, not from the world
            // matrix: moving the camera only changes its transform.
            MayaHydra::DirtyNotifier(adapter).dirtyTransform();
        },
        reinterpret_cast<void*>(this),
        &status);
    if (status) {
        AddCallback(xformChanged);
    }

    // Skip over MayaHydraShapeAdapter's CreateCallbacks
    MayaHydraAdapter::CreateCallbacks();
}

void MayaHydraCameraAdapter::RemovePrim()
{
    if (!_isPopulated) {
        return;
    }
    GetMayaHydraSceneIndex()->RemovePrim(GetID());
    _isPopulated = false;
}

bool MayaHydraCameraAdapter::HasType(const TfToken& typeId) const { return typeId == CameraType(); }

VtValue MayaHydraCameraAdapter::Get(const TfToken& key) { return MayaHydraShapeAdapter::Get(key); }

GfMatrix4d MayaHydraCameraAdapter::_ComputeTransform() const
{
    // Reading the matrix below can make Maya evaluate it and fire the world-matrix-modified
    // callback synchronously, see CreateCallbacks(). Restored on every return path.
    const TfScopedVar<bool> computingScope(_computingTransform, true);

    // VP2 removes the camera transform's own scale from the view matrix, so scaling that
    // transform does not change the image. Remove it here too, or the camera prim's view matrix
    // squeezes the image and no longer matches the pick, which uses VP2's view matrix.
    MDagPath transformPath = GetDagPath();
    transformPath.pop();
    MStatus      status;
    MFnTransform transform(transformPath, &status);
    double       scale[3] = { 1.0, 1.0, 1.0 };

    // Sanity check.
    if (!status || !transform.getScale(scale) || scale[0] == 0.0 || scale[1] == 0.0
        || scale[2] == 0.0) {
        return MayaHydraShapeAdapter::_ComputeTransform();
    }

    // Row vectors: the inverse scale applies first, in the camera transform's local space.
    MMatrix inverseScale;
    for (int i = 0; i < 3; ++i) {
        inverseScale.matrix[i][i] = 1.0 / scale[i];
    }
    return MayaHydra::GetGfMatrixFromMaya(inverseScale * GetDagPath().inclusiveMatrix());
}

VtValue MayaHydraCameraAdapter::GetCameraParamValue(const TfToken& paramName)
{
    MayaHydra::DgAccessLock dgLock;

    constexpr double inchToMM = 25.4;

    MStatus status;

    auto convertFit = [&](const MFnCamera& camera) -> CameraUtilConformWindowPolicy {
        const auto mayaFit = camera.filmFit(&status);
        switch (mayaFit) {
            case MFnCamera::kFillFilmFit:
                return CameraUtilConformWindowPolicy::CameraUtilCrop;
            case MFnCamera::kHorizontalFilmFit:
                return CameraUtilConformWindowPolicy::CameraUtilMatchHorizontally;
            case MFnCamera::kVerticalFilmFit:
                return CameraUtilConformWindowPolicy::CameraUtilMatchVertically;
            default:
                return CameraUtilConformWindowPolicy::CameraUtilFit;
        }
    };

    auto hadError = [&](MStatus& status) -> bool {
        if (status)
            return false;
        TF_WARN(
            "Error in MayaHydraCameraAdapter::GetCameraParamValue(%s): %s",
            paramName.GetText(),
            status.errorString().asChar());
        return true;
    };

#if PXR_VERSION >= 2505
    if (paramName == HdCameraSchemaTokens->linearExposureScale) {
        return VtValue(_ComputeLinearExposureScale(GetDagPath()));
    }
#endif

    MFnCamera camera(GetDagPath(), &status);
    if (hadError(status))
        return {};

    const bool isOrtho = camera.isOrtho(&status);
    if (hadError(status)) {
        return {};
    }

    // clippingRange is required for all cameras (ortho and perspective)
    if (paramName == HdCameraTokens->clippingRange) {
        const double cameraNear = camera.nearClippingPlane();
        const double cameraFar = camera.farClippingPlane();
        return VtValue(GfRange1f(float(cameraNear), float(cameraFar)));
    }
    if (paramName == HdCameraTokens->shutterOpen || paramName == HdCameraTokens->shutterClose) {
        // No motion samples, instantaneous shutter
        if (!GetMayaHydraSceneIndex()->GetParams().motionSamplesEnabled())
            return VtValue(double(0));
        // The shutter angle shortens the motion sample offsets toward the
        // current frame, so the shutter keeps their placement around it:
        // [-1, 1] at 180 degrees is [-0.5, 0.5], and [0, 1] is [0, 0.5].
        const auto shutterAngle = camera.shutterAngle(&status);
        if (hadError(status))
            return {};
        auto constexpr maxRadians = M_PI * 2.0;
        const double openFraction = std::min(std::max(0.0, shutterAngle), maxRadians) / maxRadians;
        const GfInterval interval = GetMayaHydraSceneIndex()->GetCurrentTimeSamplingInterval();
        const double offset = paramName == HdCameraTokens->shutterOpen ? interval.GetMin()
                                                                       : interval.GetMax();
        return VtValue(offset * openFraction);
    }

    if (paramName == HdCameraTokens->projection) {
        return VtValue(isOrtho ? HdCamera::Orthographic : HdCamera::Perspective);
    }
    if (paramName == HdCameraTokens->windowPolicy) {
        const auto windowPolicy = convertFit(camera);
        if (hadError(status))
            return {};
        return VtValue(windowPolicy);
    }

    if (isOrtho) {
        // Maya's orthographic film is a square of orthographicWidth world units (cm), and only
        // shake moves it: Maya ignores the film aperture, film offset and lens squeeze.
        // The render override solves the remaining Maya settings (film fit, overscan,
        // pan/zoom...) into the display window.
        if (paramName == HdCameraTokens->horizontalAperture
            || paramName == HdCameraTokens->verticalAperture) {
            const double orthoWidth = camera.orthoWidth(&status);
            if (hadError(status))
                return {};
            return VtValue(float(orthoWidth));
        }
        if (paramName == HdCameraTokens->horizontalApertureOffset
            || paramName == HdCameraTokens->verticalApertureOffset) {
            const bool   horizontal = paramName == HdCameraTokens->horizontalApertureOffset;
            double shake;
            if (!camera.shakeEnabled(&status)) {
                shake = 0.0;
            } else if (horizontal) {
                shake = camera.horizontalShake(&status);
            } else {
                shake = camera.verticalShake(&status);
            }
            if (hadError(status))
                return {};
            return VtValue(float(shake));
        }
        return {};
    }
    if (paramName == HdCameraTokens->focusDistance) {
        if (const float aiFocus = _ReadArnoldFocusDistanceIfSet(camera); aiFocus > 0.0f)
            return VtValue(aiFocus);
        auto focusDistance = camera.focusDistance(&status);
        if (hadError(status))
            return {};
        return VtValue(float(focusDistance));
    }
    if (paramName == HdCameraTokens->focalLength) {
        auto focalLength = camera.focalLength(&status);
        if (hadError(status))
            return {};
        return VtValue(float(focalLength)); /// focalLength is in mm, so no conversion needed
    }
    if (paramName == HdCameraTokens->fStop) {
        // For USD/Hydra fStop=0 should disable depthOfField
        if (!_IsDofEnabledOnCamera(camera))
            return VtValue(0.f);
        const auto fStop = camera.fStop(&status);
        if (hadError(status))
            return {};
        return VtValue(float(fStop));
    }
    if (paramName == HdCameraTokens->horizontalAperture) {
        // Lens squeeze ratio applies horizontally only.
        const double horizontalAperture =  camera.horizontalFilmAperture(&status) * camera.lensSqueezeRatio(&status);
        if (hadError(status))
            return {};
        return VtValue(float(horizontalAperture * inchToMM));
    }
    if (paramName == HdCameraTokens->verticalAperture) {
        const double verticalAperture = camera.verticalFilmAperture();
        if (hadError(status))
            return {};
        return VtValue(float(verticalAperture * inchToMM));
    }
    if (paramName == HdCameraTokens->horizontalApertureOffset) {
        // Film offset and shake (when enabled) have the same effect on film back
        const double horizontalApertureOffset =
            (camera.shakeEnabled(&status) ? camera.horizontalFilmOffset(&status) + camera.horizontalShake(&status)
                                  : camera.horizontalFilmOffset(&status));
        if (hadError(status))
            return {};
        return VtValue(float(horizontalApertureOffset * inchToMM));
    }
    if (paramName == HdCameraTokens->verticalApertureOffset) {
        // Film offset and shake (when enabled) have the same effect on film back
        const double verticalApertureOffset =
            (camera.shakeEnabled(&status) ? camera.verticalFilmOffset(&status) + camera.verticalShake(&status)
                                  : camera.verticalFilmOffset(&status));
        if (hadError(status))
            return {};
        return VtValue(float(verticalApertureOffset * inchToMM));
    }
    if (paramName == _tokens->depthOfField) {
        const bool depthOfField = camera.isDepthOfField(&status);
        if (hadError(status))
            return {};
        return VtValue(depthOfField);
    }
    return {};
}

bool MayaHydraCameraAdapter::ShouldMarkPrimvarDirtyForAttributeChange(const MPlug& plug) const
{
    return MayaHydraAdapter::ShouldMarkPrimvarDirtyForParamAttrs(plug, kCameraParamAttributeNames);
}

const std::unordered_set<std::string>& MayaHydraCameraAdapter::GetCameraParamAttributeNamesForTest()
{
    return MayaHydraAdapter::GetParamAttributeSet(kCameraParamAttributeNames);
}

PXR_NAMESPACE_CLOSE_SCOPE
