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

#include "testUtils.h"

#include <mayaHydraLib/adapters/cameraAdapter.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>
#include <mayaHydraLib/sceneIndex/mayaViewportSceneIndex.h>

#include <pxr/base/gf/interval.h>
#include <pxr/base/gf/vec2d.h>
#include <pxr/imaging/hd/cameraSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/tokens.h>

#include <maya/MGlobal.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const char* kCameraShapeOptionVar = "mhCameraShape";
const char* kCameraShapeFallback = "cameraShape1";

// Scan dirty entries and report whether primvars or camera schema were dirtied.
void CheckCameraDirtySince(
    SceneIndexNotificationsAccumulator& accumulator,
    size_t                              startIndex,
    const SdfPath&                      cameraPrimPath,
    bool&                               outHadPrimvarsDirty,
    bool&                               outHadCameraSchemaDirty)
{
    outHadPrimvarsDirty = false;
    outHadCameraSchemaDirty = false;
    const auto& entries = accumulator.GetDirtiedPrimEntries();
    const auto  primvarsLocator = HdPrimvarsSchema::GetDefaultLocator();
    const auto  cameraSchemaLocator = HdCameraSchema::GetDefaultLocator();

    for (size_t i = startIndex; i < entries.size(); ++i) {
        if (entries[i].primPath != cameraPrimPath) {
            continue;
        }
        if (entries[i].dirtyLocators.Intersects(primvarsLocator)) {
            outHadPrimvarsDirty = true;
        }
        if (entries[i].dirtyLocators.Intersects(cameraSchemaLocator)) {
            outHadCameraSchemaDirty = true;
        }
    }
}

// Count primvars-dirty notices for the camera prim since a starting index.
size_t CountPrimvarsDirtyEntriesSince(
    SceneIndexNotificationsAccumulator& accumulator,
    size_t                              startIndex,
    const SdfPath&                      cameraPrimPath)
{
    size_t count = 0;
    const auto& entries = accumulator.GetDirtiedPrimEntries();
    const auto  primvarsLocator = HdPrimvarsSchema::GetDefaultLocator();

    for (size_t i = startIndex; i < entries.size(); ++i) {
        if (entries[i].primPath == cameraPrimPath
            && entries[i].dirtyLocators.Intersects(primvarsLocator)) {
            ++count;
        }
    }
    return count;
}

} // namespace

// What: non-param attribute changes should dirty primvars only.
// How: set a custom camera attribute and inspect notices since the change.
// Expect: primvars dirty is present; camera schema dirty is absent.
TEST(CameraPrimvars, NonParamAttrTriggersOnlyPrimvarDirty)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr sceneIndexWithCamera = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->camera);
    ASSERT_TRUE(sceneIndexWithCamera) << "Camera prim not found in any scene index";

    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithCamera);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    SceneIndexInspector inspector(mayaSceneIndex);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->camera), 1);
    ASSERT_GE(foundPrims.size(), 1u) << "Camera not found in MayaHydraSceneIndex";
    const SdfPath cameraPrimPath = foundPrims.front().primPath;

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    // Change testCustomAttr (not in param attr list - primvar-only); Python adds this attr
    MGlobal::executeCommand(
        ("setAttr \"" + cameraShapeFull + ".testCustomAttr\" 0.5").c_str());
    MGlobal::executeCommand("refresh");

    bool hadPrimvarsDirty = false;
    bool hadCameraSchemaDirty = false;
    CheckCameraDirtySince(
        notifsAccumulator, startIndex, cameraPrimPath, hadPrimvarsDirty, hadCameraSchemaDirty);

    EXPECT_TRUE(hadPrimvarsDirty)
        << "Changing testCustomAttr (non-param-attr) should trigger DirtyPrimvar";
    EXPECT_FALSE(hadCameraSchemaDirty)
        << "Changing testCustomAttr (non-param-attr) must NOT trigger DirtyParams - "
           "only primvars dirty expected";
}

// What: param attribute updates should not duplicate primvars dirty notices.
// How: change focalLength and count primvars dirty entries since the change.
// Expect: exactly one primvars dirty entry for the camera.
TEST(CameraPrimvars, FocalLengthUpdateNoDuplicatePrimvarsDirty)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr sceneIndexWithCamera = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->camera);
    ASSERT_TRUE(sceneIndexWithCamera) << "Camera prim not found in any scene index";

    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithCamera);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    SceneIndexInspector inspector(mayaSceneIndex);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->camera), 1);
    ASSERT_GE(foundPrims.size(), 1u) << "Camera not found in MayaHydraSceneIndex";
    const SdfPath cameraPrimPath = foundPrims.front().primPath;

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    // Change focalLength (param attribute)
    MGlobal::executeCommand(
        ("setAttr \"" + cameraShapeFull + ".focalLength\" 100").c_str());
    MGlobal::executeCommand("refresh");

    const size_t primvarsDirtyCount = CountPrimvarsDirtyEntriesSince(
        notifsAccumulator, startIndex, cameraPrimPath);

    EXPECT_EQ(primvarsDirtyCount, 1u)
        << "Updating focalLength (param attr) should trigger exactly one primvars dirty "
           "notification, got " << primvarsDirtyCount << " (duplicate notifications)";
}

// What: camera param attributes list must cover GetCameraParamValue usage.
// How: compare the expected list against the adapter's param attribute set.
// Expect: every attribute used in GetCameraParamValue is present in the set.
TEST(CameraPrimvars, ParamAttributesMatchGetLogic)
{
    static const std::vector<std::string> kAttrsUsedInGetLogic = {
        "nearClipPlane", "farClipPlane", "focusDistance", "focalLength",
        "fStop", "horizontalFilmAperture", "verticalFilmAperture", "lensSqueezeRatio",
        "shakeEnabled", "horizontalFilmOffset", "horizontalShake", "verticalFilmOffset",
        "verticalShake", "filmFit", "depthOfField", "aiEnableDOF", "aiFocusDistance",
        "orthographic", "orthographicWidth",
#if PXR_VERSION >= 2505
        "exposure",
#endif
    };

    const auto& paramAttrs = MayaHydraCameraAdapter::GetCameraParamAttributeNamesForTest();
    for (const std::string& attr : kAttrsUsedInGetLogic) {
        EXPECT_TRUE(paramAttrs.count(attr)) << "Attribute '" << attr
            << "' is used in GetCameraParamValue but is missing from "
               "kCameraParamAttributeNames in cameraAdapter.cpp.";
    }
}

namespace {

HdSceneIndexBaseRefPtr FindSceneIndexWithCamera(
    const std::string& shapeNamePart,
    SdfPath*           outCameraPrimPath)
{
    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    if (sceneIndices.empty()) {
        return nullptr;
    }

    HdSceneIndexBaseRefPtr sceneIndexWithCamera = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->camera);
    if (!sceneIndexWithCamera) {
        return nullptr;
    }

    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithCamera);
    if (!mayaSceneIndex) {
        return nullptr;
    }

    SceneIndexInspector inspector(mayaSceneIndex);
    PrimEntriesVector foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->camera), 1);
    if (foundPrims.empty()) {
        return nullptr;
    }

    *outCameraPrimPath = foundPrims.front().primPath;
    return sceneIndexWithCamera;
}

template <typename T>
T ReadCameraSampledValue(
    const HdSceneIndexBaseRefPtr& sceneIndex,
    const SdfPath&                cameraPrimPath,
    const TfToken&                name)
{
    HdSceneIndexPrim prim = sceneIndex->GetPrim(cameraPrimPath);
    if (!prim.dataSource) {
        ADD_FAILURE() << "Camera prim has no data source";
        return T();
    }
    // The camera fields are nested inside the prim's camera container.
    HdCameraSchema cameraSchema = HdCameraSchema::GetFromParent(prim.dataSource);
    if (!cameraSchema) {
        ADD_FAILURE() << "Camera prim has no camera container";
        return T();
    }
    HdSampledDataSourceHandle ds
        = HdSampledDataSource::Cast(cameraSchema.GetContainer()->Get(name));
    if (!ds) {
        ADD_FAILURE() << "Missing camera datasource for " << name.GetString();
        return T();
    }
    VtValue v = ds->GetValue(0.0f);
    EXPECT_TRUE(v.IsHolding<T>()) << "Unexpected type for " << name.GetString();
    return v.IsHolding<T>() ? v.UncheckedGet<T>() : T();
}

// Reads the camera's focal length from the prim's data source at the time of each camera dirty
// notice, the way an observer that re-reads a prim as soon as it is dirtied does (Flash re-reads
// cameras and lights in _PrimsDirtied).
class SynchronousFocalLengthObserver : public HdSceneIndexObserver
{
public:
    SynchronousFocalLengthObserver(HdSceneIndexBaseRefPtr sceneIndex, const SdfPath& primPath)
        : _sceneIndex(sceneIndex)
        , _primPath(primPath)
    {
        _sceneIndex->AddObserver(HdSceneIndexObserverPtr(this));
    }
    ~SynchronousFocalLengthObserver() override
    {
        _sceneIndex->RemoveObserver(HdSceneIndexObserverPtr(this));
    }

    const std::vector<float>& GetReads() const { return _reads; }

    void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries&) override { }
    void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries&) override { }
    void PrimsRenamed(const HdSceneIndexBase&, const RenamedPrimEntries&) override { }
    void PrimsDirtied(const HdSceneIndexBase& sender, const DirtiedPrimEntries& entries) override
    {
        for (const auto& entry : entries) {
            if (entry.primPath != _primPath
                || !entry.dirtyLocators.Intersects(HdCameraSchema::GetDefaultLocator())) {
                continue;
            }
            const HdSceneIndexPrim prim = sender.GetPrim(_primPath);
            const HdCameraSchema   schema = HdCameraSchema::GetFromParent(prim.dataSource);
            if (schema && schema.GetFocalLength()) {
                _reads.push_back(schema.GetFocalLength()->GetTypedValue(0.0f));
            }
        }
    }

private:
    HdSceneIndexBaseRefPtr _sceneIndex;
    const SdfPath          _primPath;
    std::vector<float>     _reads;
};

} // namespace

// What: a camera param change must not be announced before the new value can be read
//       (HYDRA-2778). Maya sends node-dirty before it stores a plug set directly, so dirtying
//       from node-dirty would make a synchronous reader see the previous value.
// How: observe the camera prim; setAttr focalLength; compare what the observer read while the
//      dirty notice was delivered with the value read once the set is complete.
// Expect: the camera is dirtied at least once, and every synchronous read equals the new value.
TEST(CameraPrimvars, ParamValueIsReadableWhenDirtied)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    SdfPath cameraPrimPath;
    HdSceneIndexBaseRefPtr sceneIndex = FindSceneIndexWithCamera(shapeNamePart, &cameraPrimPath);
    ASSERT_TRUE(sceneIndex) << "Camera prim not found in scene index";
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndex);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    // Start from a known value, then flush, so the next set is the only pending change.
    MGlobal::executeCommand(("setAttr \"" + cameraShapeFull + ".focalLength\" 35").c_str());
    MGlobal::executeCommand("refresh");
    const float oldValue = ReadCameraSampledValue<float>(
        sceneIndex, cameraPrimPath, HdCameraSchemaTokens->focalLength);

    SynchronousFocalLengthObserver observer(mayaSceneIndex, cameraPrimPath);
    MGlobal::executeCommand(("setAttr \"" + cameraShapeFull + ".focalLength\" 100").c_str());
    MGlobal::executeCommand("refresh");
    const float newValue = ReadCameraSampledValue<float>(
        sceneIndex, cameraPrimPath, HdCameraSchemaTokens->focalLength);

    ASSERT_NE(oldValue, newValue) << "The test needs the focal length to change";
    ASSERT_FALSE(observer.GetReads().empty()) << "The camera was never dirtied";
    for (const float read : observer.GetReads()) {
        EXPECT_FLOAT_EQ(read, newValue)
            << "The camera was dirtied before the new focal length could be read (read " << read
            << ", previous value " << oldValue << ")";
    }
}

// What: DOF camera attrs published on HdCameraSchema round-trip through scene index.
// How: read focusDistance/fStop/depthOfField; toggle depthOfField off.
// Expect: fStop becomes 0 when DOF disabled.
TEST(CameraPrimvars, DepthOfFieldSchemaFieldsRoundTrip)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    SdfPath cameraPrimPath;
    HdSceneIndexBaseRefPtr sceneIndex = FindSceneIndexWithCamera(shapeNamePart, &cameraPrimPath);
    ASSERT_TRUE(sceneIndex) << "Camera prim not found in scene index";

    // Enable DOF with known values.
    MGlobal::executeCommand(("setAttr \"" + cameraShapeFull + ".depthOfField\" 1").c_str());
    MGlobal::executeCommand(("setAttr \"" + cameraShapeFull + ".focusDistance\" 9.0").c_str());
    MGlobal::executeCommand(("setAttr \"" + cameraShapeFull + ".fStop\" 5.6").c_str());
    MGlobal::executeCommand("refresh");

    const float focusDistance = ReadCameraSampledValue<float>(sceneIndex, cameraPrimPath,
        HdCameraSchemaTokens->focusDistance);
    const float fStop = ReadCameraSampledValue<float>(sceneIndex, cameraPrimPath,
        HdCameraSchemaTokens->fStop);
    const bool depthOfField = ReadCameraSampledValue<bool>(sceneIndex, cameraPrimPath,
        TfToken("depthOfField"));

    EXPECT_NEAR(focusDistance, 9.0f, 0.01f);
    EXPECT_NEAR(fStop, 5.6f, 0.01f);
    EXPECT_TRUE(depthOfField);

    MGlobal::executeCommand(("setAttr \"" + cameraShapeFull + ".depthOfField\" 0").c_str());
    MGlobal::executeCommand("refresh");

    const float fStopDisabled = ReadCameraSampledValue<float>(sceneIndex, cameraPrimPath,
        HdCameraSchemaTokens->fStop);
    const bool depthOfFieldDisabled = ReadCameraSampledValue<bool>(sceneIndex, cameraPrimPath,
        TfToken("depthOfField"));

    EXPECT_FLOAT_EQ(fStopDisabled, 0.0f);
    EXPECT_FALSE(depthOfFieldDisabled);
}

// What: an orthographic Maya camera publishes its square film and shake on HdCameraSchema.
// How: make the camera orthographic, set orthographicWidth and shake, then change
// orthographicWidth again.
// Expect: projection is orthographic, both apertures equal orthographicWidth, the offsets equal
// the shake, and changing orthographicWidth dirties the camera schema and updates the apertures.
TEST(CameraPrimvars, OrthographicSchemaFields)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    SdfPath cameraPrimPath;
    HdSceneIndexBaseRefPtr sceneIndex = FindSceneIndexWithCamera(shapeNamePart, &cameraPrimPath);
    ASSERT_TRUE(sceneIndex) << "Camera prim not found in scene index";
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndex);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    const auto setAttr = [&cameraShapeFull](const std::string& attr, const std::string& value) {
        MGlobal::executeCommand(
            ("setAttr \"" + cameraShapeFull + "." + attr + "\" " + value).c_str());
    };
    setAttr("orthographic", "1");
    setAttr("orthographicWidth", "25");
    setAttr("shakeEnabled", "1");
    setAttr("horizontalShake", "0.3");
    setAttr("verticalShake", "-0.2");
    MGlobal::executeCommand("refresh");

    EXPECT_EQ(
        ReadCameraSampledValue<TfToken>(sceneIndex, cameraPrimPath, HdCameraSchemaTokens->projection),
        HdCameraSchemaTokens->orthographic);
    EXPECT_NEAR(
        ReadCameraSampledValue<float>(sceneIndex, cameraPrimPath, HdCameraSchemaTokens->horizontalAperture),
        25.0f, 1e-4f);
    EXPECT_NEAR(
        ReadCameraSampledValue<float>(sceneIndex, cameraPrimPath, HdCameraSchemaTokens->verticalAperture),
        25.0f, 1e-4f);
    EXPECT_NEAR(
        ReadCameraSampledValue<float>(
            sceneIndex, cameraPrimPath, HdCameraSchemaTokens->horizontalApertureOffset),
        0.3f, 1e-4f);
    EXPECT_NEAR(
        ReadCameraSampledValue<float>(
            sceneIndex, cameraPrimPath, HdCameraSchemaTokens->verticalApertureOffset),
        -0.2f, 1e-4f);

    // Shake off: no offset. Maya ignores the film offset for orthographic cameras.
    setAttr("shakeEnabled", "0");
    setAttr("horizontalFilmOffset", "0.5");
    MGlobal::executeCommand("refresh");
    EXPECT_NEAR(
        ReadCameraSampledValue<float>(
            sceneIndex, cameraPrimPath, HdCameraSchemaTokens->horizontalApertureOffset),
        0.0f, 1e-4f);

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();
    setAttr("orthographicWidth", "40");
    MGlobal::executeCommand("refresh");

    bool hadPrimvarsDirty = false;
    bool hadCameraSchemaDirty = false;
    CheckCameraDirtySince(
        notifsAccumulator, startIndex, cameraPrimPath, hadPrimvarsDirty, hadCameraSchemaDirty);
    EXPECT_TRUE(hadCameraSchemaDirty) << "Changing orthographicWidth should dirty the camera schema";
    EXPECT_NEAR(
        ReadCameraSampledValue<float>(sceneIndex, cameraPrimPath, HdCameraSchemaTokens->horizontalAperture),
        40.0f, 1e-4f);
}

// Requires OpenUSD 25.05+ for HdCameraSchema::linearExposureScale. The Python wrappers skip these tests when
// the Maya camera has no exposure attribute.
#if PXR_VERSION >= 2505
namespace {

const char* kSecondCameraShapeOptionVar = "mhSecondCameraShape";
const char* kUsdCameraPrimNameOptionVar = "mhUsdCameraPrimName";

float ReadLinearExposureScale(const HdSceneIndexBaseRefPtr& sceneIndex, const SdfPath& cameraPrimPath)
{
    return ReadCameraSampledValue<float>(
        sceneIndex, cameraPrimPath, HdCameraSchemaTokens->linearExposureScale);
}

// Report whether the camera prim's linearExposureScale was dirtied since a starting index.
bool LinearExposureScaleDirtiedSince(
    SceneIndexNotificationsAccumulator& accumulator,
    size_t                              startIndex,
    const SdfPath&                      cameraPrimPath)
{
    const auto& entries = accumulator.GetDirtiedPrimEntries();
    const auto  locator = HdCameraSchema::GetLinearExposureScaleLocator();
    for (size_t i = startIndex; i < entries.size(); ++i) {
        if (entries[i].primPath == cameraPrimPath && entries[i].dirtyLocators.Intersects(locator)) {
            return true;
        }
    }
    return false;
}

void SetExposure(const std::string& cameraShapeFull, double ev)
{
    MGlobal::executeCommand(
        ("setAttr \"" + cameraShapeFull + ".exposure\" " + std::to_string(ev)).c_str());
    MGlobal::executeCommand("refresh");
}

} // namespace

// What: a camera with the default exposure must not change the image.
// How: read linearExposureScale on a new camera.
// Expect: 1.0, since exposure 0 EV is a scale of 2^0.
TEST(CameraPrimvars, ExposureDefaultIsNoScale)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    SdfPath cameraPrimPath;
    HdSceneIndexBaseRefPtr sceneIndex = FindSceneIndexWithCamera(shapeNamePart, &cameraPrimPath);
    ASSERT_TRUE(sceneIndex) << "Camera prim not found in scene index";

    EXPECT_FLOAT_EQ(ReadLinearExposureScale(sceneIndex, cameraPrimPath), 1.0f);
}

// What: setting exposure must update linearExposureScale and notify Hydra.
// How: setAttr exposure 2 and inspect the value and the notices since the change.
// Expect: 2^2 = 4.0, and the linearExposureScale locator is dirtied.
TEST(CameraPrimvars, ExposureSetAttrUpdatesLinearExposureScale)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    SdfPath cameraPrimPath;
    HdSceneIndexBaseRefPtr sceneIndex = FindSceneIndexWithCamera(shapeNamePart, &cameraPrimPath);
    ASSERT_TRUE(sceneIndex) << "Camera prim not found in scene index";
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndex);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    SetExposure(cameraShapeFull, 2.0);

    EXPECT_TRUE(LinearExposureScaleDirtiedSince(notifsAccumulator, startIndex, cameraPrimPath))
        << "Changing exposure should dirty camera.linearExposureScale";
    EXPECT_FLOAT_EQ(ReadLinearExposureScale(sceneIndex, cameraPrimPath), 4.0f);

    SetExposure(cameraShapeFull, -1.0);
    EXPECT_FLOAT_EQ(ReadLinearExposureScale(sceneIndex, cameraPrimPath), 0.5f);
}

// What: animated exposure must follow the current frame.
// How: key exposure (frame 1 = -1, frame 10 = 1), then change frames.
// Expect: 0.5 at frame 1 and 2.0 at frame 10, with a dirty notice on the frame change.
TEST(CameraPrimvars, ExposureKeyedFollowsCurrentFrame)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(cameraShapeFull);

    SdfPath cameraPrimPath;
    HdSceneIndexBaseRefPtr sceneIndex = FindSceneIndexWithCamera(shapeNamePart, &cameraPrimPath);
    ASSERT_TRUE(sceneIndex) << "Camera prim not found in scene index";
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndex);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    MGlobal::executeCommand(
        ("setKeyframe -attribute exposure -time 1 -value -1 \"" + cameraShapeFull + "\"").c_str());
    MGlobal::executeCommand(
        ("setKeyframe -attribute exposure -time 10 -value 1 \"" + cameraShapeFull + "\"").c_str());
    MGlobal::executeCommand("currentTime 1");
    MGlobal::executeCommand("refresh");
    EXPECT_FLOAT_EQ(ReadLinearExposureScale(sceneIndex, cameraPrimPath), 0.5f);

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    MGlobal::executeCommand("currentTime 10");
    MGlobal::executeCommand("refresh");

    EXPECT_TRUE(LinearExposureScaleDirtiedSince(notifsAccumulator, startIndex, cameraPrimPath))
        << "A frame change on keyed exposure should dirty camera.linearExposureScale";
    EXPECT_FLOAT_EQ(ReadLinearExposureScale(sceneIndex, cameraPrimPath), 2.0f);
}

// What: exposure belongs to one camera, so it must only affect that camera's prim.
// How: set exposure 2 on the first camera, then read both camera prims.
// Expect: 4.0 on the first camera and 1.0 on the second.
TEST(CameraPrimvars, ExposureIsPerCamera)
{
    const std::string cameraShapeA = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string cameraShapeB = GetOptionVarOrDefault(kSecondCameraShapeOptionVar, "cameraShape2");

    SdfPath                cameraPrimPathA;
    HdSceneIndexBaseRefPtr sceneIndexA
        = FindSceneIndexWithCamera(GetShapeNameFromFullPath(cameraShapeA), &cameraPrimPathA);
    ASSERT_TRUE(sceneIndexA) << "First camera prim not found in scene index";
    SdfPath                cameraPrimPathB;
    HdSceneIndexBaseRefPtr sceneIndexB
        = FindSceneIndexWithCamera(GetShapeNameFromFullPath(cameraShapeB), &cameraPrimPathB);
    ASSERT_TRUE(sceneIndexB) << "Second camera prim not found in scene index";
    ASSERT_NE(cameraPrimPathA, cameraPrimPathB);

    SetExposure(cameraShapeA, 2.0);

    EXPECT_FLOAT_EQ(ReadLinearExposureScale(sceneIndexA, cameraPrimPathA), 4.0f);
    EXPECT_FLOAT_EQ(ReadLinearExposureScale(sceneIndexB, cameraPrimPathB), 1.0f);
}

// What: a Maya camera must publish the same linearExposureScale as a USD camera with the
// same exposure, so the two look the same in the viewport.
// How: set exposure 1 on the Maya camera; the Python side authors exposure 1 on a USD camera.
// Expect: both prims report 2^1 = 2.0.
TEST(CameraPrimvars, ExposureMatchesUsdCamera)
{
    const std::string cameraShapeFull = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string usdCameraName = GetOptionVarOrDefault(kUsdCameraPrimNameOptionVar, "usdExposureCam");

    SdfPath                mayaCameraPrimPath;
    HdSceneIndexBaseRefPtr mayaSceneIndex
        = FindSceneIndexWithCamera(GetShapeNameFromFullPath(cameraShapeFull), &mayaCameraPrimPath);
    ASSERT_TRUE(mayaSceneIndex) << "Maya camera prim not found in scene index";

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);
    const auto usdCameraPredicate = CreatePrimPredicate(usdCameraName, HdPrimTypeTokens->camera);
    HdSceneIndexBaseRefPtr usdSceneIndex
        = FindTerminalSceneIndexWithPrim(sceneIndices, usdCameraPredicate);
    ASSERT_TRUE(usdSceneIndex) << "USD camera prim not found in any scene index";
    SceneIndexInspector inspector(usdSceneIndex);
    PrimEntriesVector   foundPrims = inspector.FindPrims(usdCameraPredicate, 1);
    ASSERT_EQ(foundPrims.size(), 1u);
    const SdfPath usdCameraPrimPath = foundPrims.front().primPath;

    SetExposure(cameraShapeFull, 1.0);

    EXPECT_FLOAT_EQ(ReadLinearExposureScale(usdSceneIndex, usdCameraPrimPath), 2.0f);
    EXPECT_FLOAT_EQ(ReadLinearExposureScale(mayaSceneIndex, mayaCameraPrimPath), 2.0f);
}
#endif // PXR_VERSION >= 2505

namespace {

const char* kShutterUsdCameraPrimNameOptionVar = "mhShutterUsdCameraPrimName";
const char* kAuthoredShutterUsdCameraPrimNameOptionVar = "mhAuthoredShutterUsdCameraPrimName";
// The model panel looking through the test camera, drawn by a renderer that supports motion blur.
const char* kShutterPanelOptionVar = "mhShutterPanel";
// The two Maya cameras of the ShutterPerViewport test.
const char* kShutterCamera1ShapeOptionVar = "mhShutterCamera1Shape";
const char* kShutterCamera2ShapeOptionVar = "mhShutterCamera2Shape";

void SetPanelMotionBlur(const std::string& panel, bool on)
{
    MGlobal::executeCommand(
        ("modelEditor -e -motionBlur " + std::string(on ? "1 " : "0 ") + panel).c_str());
    MGlobal::executeCommand("refresh -force");
}

// Sets the global shutter as the render settings controls do: the render override reads the
// attributes again on 'mayaHydra -updateRenderGlobals'.
void SetGlobalShutter(double open, double close)
{
    MGlobal::executeCommand(
        ("setAttr defaultRenderGlobals.mtohMotionSampleStart " + std::to_string(open)).c_str());
    MGlobal::executeCommand("mayaHydra -updateRenderGlobals mtohMotionSampleStart");
    MGlobal::executeCommand(
        ("setAttr defaultRenderGlobals.mtohMotionSampleEnd " + std::to_string(close)).c_str());
    MGlobal::executeCommand("mayaHydra -updateRenderGlobals mtohMotionSampleEnd");
    MGlobal::executeCommand("refresh");
}

// The terminal scene index and the path of the camera prim whose name contains primName.
HdSceneIndexBaseRefPtr FindTerminalSceneIndexWithCamera(const std::string& primName, SdfPath* outPath)
{
    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    if (sceneIndices.empty()) {
        return nullptr;
    }
    const auto             predicate = CreatePrimPredicate(primName, HdPrimTypeTokens->camera);
    HdSceneIndexBaseRefPtr sceneIndex = FindTerminalSceneIndexWithPrim(sceneIndices, predicate);
    if (!sceneIndex) {
        return nullptr;
    }
    SceneIndexInspector inspector(sceneIndex);
    PrimEntriesVector   foundPrims = inspector.FindPrims(predicate, 1);
    if (foundPrims.empty()) {
        return nullptr;
    }
    *outPath = foundPrims.front().primPath;
    return sceneIndex;
}

MAYAHYDRA_NS::MayaViewportSceneIndexRefPtr
FindMayaViewportSceneIndex(const HdSceneIndexBaseRefPtr& rootSceneIndex)
{
    return TfDynamic_cast<MAYAHYDRA_NS::MayaViewportSceneIndexRefPtr>(
        findSceneIndexInTree(rootSceneIndex, [](const HdSceneIndexBaseRefPtr& sceneIndex) {
            return bool(TfDynamic_cast<MAYAHYDRA_NS::MayaViewportSceneIndexRefPtr>(sceneIndex));
        }));
}

} // namespace

// What: MayaViewportSceneIndex gives only the single active viewport's camera its authored shutter.
// How: two Maya cameras, which MayaHydraSceneIndex produces with the global shutter -0.5 / 0.5.
// The test panel has motion blur off, so the render override blurs neither. Switch which single
// camera blurs on the live MayaViewportSceneIndex.
// Expect: a camera that does not blur reads 0 / 0 (while GetCameraShutter still reports its
// upstream shutter). At most one camera blurs at a time. Each change dirties exactly the cameras
// whose shutter changes.
TEST(CameraPrimvars, ShutterPerViewport)
{
    const SceneIndicesVector& terminalSceneIndices = GetTerminalSceneIndices();
    ASSERT_FALSE(terminalSceneIndices.empty());
    MAYAHYDRA_NS::MayaViewportSceneIndexRefPtr viewportSceneIndex;
    for (const auto& terminalSceneIndex : terminalSceneIndices) {
        viewportSceneIndex = FindMayaViewportSceneIndex(terminalSceneIndex);
        if (viewportSceneIndex) {
            break;
        }
    }
    ASSERT_TRUE(viewportSceneIndex) << "MayaViewportSceneIndex not found";

    // Find the cameras in the terminal scene index. A SceneIndexInspector on
    // viewportSceneIndex would make its first weak pointer here, the leftover then outlives
    // the mayaHydraCppTests plugin and crashes the next chain teardown once the plugin is unloaded.
    const auto findCamera = [&](const char* optionVar, const char* fallback) {
        SdfPath path;
        FindTerminalSceneIndexWithCamera(
            GetShapeNameFromFullPath(GetOptionVarOrDefault(optionVar, fallback)), &path);
        return path;
    };
    const SdfPath cam1Path = findCamera(kShutterCamera1ShapeOptionVar, "shutterCam1Shape");
    const SdfPath cam2Path = findCamera(kShutterCamera2ShapeOptionVar, "shutterCam2Shape");
    ASSERT_FALSE(cam1Path.IsEmpty()) << "First camera prim not found";
    ASSERT_FALSE(cam2Path.IsEmpty()) << "Second camera prim not found";
    ASSERT_NE(cam1Path, cam2Path);

    const auto readShutter = [&](const SdfPath& path) {
        return GfVec2d(
            ReadCameraSampledValue<double>(
                viewportSceneIndex, path, HdCameraSchemaTokens->shutterOpen),
            ReadCameraSampledValue<double>(
                viewportSceneIndex, path, HdCameraSchemaTokens->shutterClose));
    };
    const HdDataSourceLocator shutterOpenLocator(
        HdCameraSchemaTokens->camera, HdCameraSchemaTokens->shutterOpen);
    const auto dirtiedCameras = [&](const SceneIndexNotificationsAccumulator& accumulator) {
        SdfPathSet paths;
        for (const auto& entry : accumulator.GetDirtiedPrimEntries()) {
            if (entry.dirtyLocators.Intersects(shutterOpenLocator)) {
                paths.insert(entry.primPath);
            }
        }
        return paths;
    };

    // No camera blurs by default.
    EXPECT_EQ(readShutter(cam1Path), GfVec2d(0.0, 0.0));
    EXPECT_EQ(readShutter(cam2Path), GfVec2d(0.0, 0.0));
    EXPECT_EQ(viewportSceneIndex->GetCameraShutter(cam1Path), GfInterval(-0.5, 0.5));
    EXPECT_EQ(viewportSceneIndex->GetCameraShutter(cam2Path), GfInterval(-0.5, 0.5));

    {
        // Only one camera (the active viewport's) blurs at a time.
        SceneIndexNotificationsAccumulator accumulator(viewportSceneIndex);
        viewportSceneIndex->SetMotionBlurredCamera(cam1Path);
        EXPECT_EQ(dirtiedCameras(accumulator), SdfPathSet({ cam1Path }));
    }
    EXPECT_EQ(readShutter(cam1Path), GfVec2d(-0.5, 0.5));
    EXPECT_EQ(readShutter(cam2Path), GfVec2d(0.0, 0.0));

    {
        // Setting the same camera again changes nothing.
        SceneIndexNotificationsAccumulator accumulator(viewportSceneIndex);
        viewportSceneIndex->SetMotionBlurredCamera(cam1Path);
        EXPECT_TRUE(dirtiedCameras(accumulator).empty());
    }

    {
        // Switching to a different camera closes the previous camera and opens the new one.
        SceneIndexNotificationsAccumulator accumulator(viewportSceneIndex);
        viewportSceneIndex->SetMotionBlurredCamera(cam2Path);
        EXPECT_EQ(dirtiedCameras(accumulator), SdfPathSet({ cam1Path, cam2Path }));
    }
    EXPECT_EQ(readShutter(cam1Path), GfVec2d(0.0, 0.0));
    EXPECT_EQ(readShutter(cam2Path), GfVec2d(-0.5, 0.5));

    {
        // Clearing closes the blurred camera.
        SceneIndexNotificationsAccumulator accumulator(viewportSceneIndex);
        viewportSceneIndex->SetMotionBlurredCamera(SdfPath());
        EXPECT_EQ(dirtiedCameras(accumulator), SdfPathSet({ cam2Path }));
    }
    EXPECT_EQ(readShutter(cam1Path), GfVec2d(0.0, 0.0));
    EXPECT_EQ(readShutter(cam2Path), GfVec2d(0.0, 0.0));
}

// What: a Maya camera gets the global shutter while a panel looking through it has motion blur
// on, and 0 / 0 otherwise.
// How: the Python side makes the test panel look through the camera, with a renderer that
// supports motion blur. Turn the panel's motion blur on, change the global shutter, turn it off.
// Expect: 0 / 0, then -0.5 / 0.5, then the new global values, then 0 / 0 again, each change
// dirtying the camera shutter.
TEST(CameraPrimvars, ShutterFollowsPanelMotionBlur)
{
    const std::string cameraShapeFull
        = GetOptionVarOrDefault(kCameraShapeOptionVar, kCameraShapeFallback);
    const std::string panel = GetOptionVarOrDefault(kShutterPanelOptionVar, "modelPanel4");
    SdfPath           cameraPrimPath;
    HdSceneIndexBaseRefPtr sceneIndex = FindTerminalSceneIndexWithCamera(
        GetShapeNameFromFullPath(cameraShapeFull), &cameraPrimPath);
    ASSERT_TRUE(sceneIndex) << "Camera prim not found in scene index";

    const auto readShutter = [&]() {
        return GfVec2d(
            ReadCameraSampledValue<double>(
                sceneIndex, cameraPrimPath, HdCameraSchemaTokens->shutterOpen),
            ReadCameraSampledValue<double>(
                sceneIndex, cameraPrimPath, HdCameraSchemaTokens->shutterClose));
    };
    const HdDataSourceLocator shutterOpenLocator(
        HdCameraSchemaTokens->camera, HdCameraSchemaTokens->shutterOpen);
    const auto dirtiesShutter = [&](const SceneIndexNotificationsAccumulator& accumulator) {
        const auto& entries = accumulator.GetDirtiedPrimEntries();
        return std::any_of(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.primPath == cameraPrimPath
                && entry.dirtyLocators.Intersects(shutterOpenLocator);
        });
    };

    EXPECT_EQ(readShutter(), GfVec2d(0.0, 0.0));

    {
        SceneIndexNotificationsAccumulator accumulator(sceneIndex);
        SetPanelMotionBlur(panel, true);
        EXPECT_TRUE(dirtiesShutter(accumulator))
            << "Turning motion blur on did not dirty the shutter";
    }
    EXPECT_EQ(readShutter(), GfVec2d(-0.5, 0.5));

    {
        SceneIndexNotificationsAccumulator accumulator(sceneIndex);
        SetGlobalShutter(-0.25, 0.75);
        EXPECT_TRUE(dirtiesShutter(accumulator))
            << "Changing the global shutter did not dirty the shutter";
    }
    EXPECT_EQ(readShutter(), GfVec2d(-0.25, 0.75));

    SetGlobalShutter(-0.5, 0.5);
    {
        SceneIndexNotificationsAccumulator accumulator(sceneIndex);
        SetPanelMotionBlur(panel, false);
        EXPECT_TRUE(dirtiesShutter(accumulator))
            << "Turning motion blur off did not dirty the shutter";
    }
    EXPECT_EQ(readShutter(), GfVec2d(0.0, 0.0));
}

// What: a USD camera no panel looks through does not blur, even if it authors a shutter.
// How: the Python side makes two USD cameras, one with shutter:open/close authored. Turn motion
// blur on in the test panel, which looks through another camera.
// Expect: both USD cameras read 0 / 0.
TEST(CameraPrimvars, UsdCamerasNotViewedHaveNoShutter)
{
    const std::string plainName
        = GetOptionVarOrDefault(kShutterUsdCameraPrimNameOptionVar, "usdShutterCam");
    const std::string authoredName = GetOptionVarOrDefault(
        kAuthoredShutterUsdCameraPrimNameOptionVar, "usdAuthoredShutterCam");
    const std::string panel = GetOptionVarOrDefault(kShutterPanelOptionVar, "modelPanel4");

    SdfPath                plainPath;
    SdfPath                authoredPath;
    HdSceneIndexBaseRefPtr plainSceneIndex = FindTerminalSceneIndexWithCamera(plainName, &plainPath);
    HdSceneIndexBaseRefPtr authoredSceneIndex
        = FindTerminalSceneIndexWithCamera(authoredName, &authoredPath);
    ASSERT_TRUE(plainSceneIndex) << "USD camera without a shutter not found in scene index";
    ASSERT_TRUE(authoredSceneIndex) << "USD camera with a shutter not found in scene index";

    SetPanelMotionBlur(panel, true);
    for (const TfToken& name :
         { HdCameraSchemaTokens->shutterOpen, HdCameraSchemaTokens->shutterClose }) {
        EXPECT_DOUBLE_EQ(ReadCameraSampledValue<double>(plainSceneIndex, plainPath, name), 0.0);
        EXPECT_DOUBLE_EQ(
            ReadCameraSampledValue<double>(authoredSceneIndex, authoredPath, name), 0.0);
    }

    // GetCameraShutter() still sees the upstream authored shutter even while the camera is gated
    // to 0 / 0, and returns (0, 0) for an unauthored USD camera.
    auto viewportSceneIndex = FindMayaViewportSceneIndex(authoredSceneIndex);
    ASSERT_TRUE(viewportSceneIndex) << "MayaViewportSceneIndex not found in scene index tree";
    EXPECT_EQ(viewportSceneIndex->GetCameraShutter(plainPath), GfInterval(0.0, 0.0));
    const GfInterval authoredShutter = viewportSceneIndex->GetCameraShutter(authoredPath);
    EXPECT_NEAR(authoredShutter.GetMin(), 0.1, 1e-6);
    EXPECT_NEAR(authoredShutter.GetMax(), 0.3, 1e-6);

    SetPanelMotionBlur(panel, false);
}
