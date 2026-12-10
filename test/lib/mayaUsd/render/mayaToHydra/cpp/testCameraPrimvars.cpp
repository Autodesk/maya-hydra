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

#include <pxr/imaging/hd/cameraSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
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
        "nearClipPlane", "farClipPlane", "shutterAngle", "focusDistance", "focalLength",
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
