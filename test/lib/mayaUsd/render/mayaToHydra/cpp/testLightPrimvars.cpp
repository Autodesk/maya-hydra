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

#include <mayaHydraLib/adapters/lightAdapter.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>

#include <pxr/imaging/hd/light.h>
#include <pxr/imaging/hd/lightSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/sceneIndexObserver.h>
#include <pxr/imaging/hd/tokens.h>

#include <maya/MGlobal.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const char* kLightShapeOptionVar = "mhLightShape";
const char* kLightShapeFallback = "aiSkyDomeLightShape1";
const char* kSpotLightShapeFallback = "spotLightShape1";

// Search for a primvars-dirty entry whose primvar value matches an expected float.
bool FindDirtyPrimWithPrimvarValueSince(
    SceneIndexNotificationsAccumulator& accumulator,
    size_t                              startIndex,
    const TfToken&                      primvarName,
    float                               expectedValue)
{
    const auto& entries = accumulator.GetDirtiedPrimEntries();
    auto        sceneIndex = accumulator.GetObservedSceneIndex();

    for (size_t i = startIndex; i < entries.size(); ++i) {
        if (!entries[i].dirtyLocators.Contains(HdPrimvarsSchema::GetDefaultLocator())) {
            continue;
        }

        HdSceneIndexPrim prim = sceneIndex->GetPrim(entries[i].primPath);
        if (!prim.dataSource) {
            continue;
        }

        HdSampledDataSourceHandle valueDs
            = HdPrimvarsSchema::GetFromParent(prim.dataSource)
                  .GetPrimvar(primvarName)
                  .GetPrimvarValue();
        if (!valueDs) {
            continue;
        }

        VtValue value = valueDs->GetValue(0.0f);
        float   actual = 0.0f;
        if (value.IsHolding<float>()) {
            actual = value.UncheckedGet<float>();
        } else if (value.IsHolding<double>()) {
            actual = static_cast<float>(value.UncheckedGet<double>());
        } else {
            continue;
        }
        if (std::abs(actual - expectedValue) <= 1e-5f) {
            return true;
        }
    }
    return false;
}

// Scan dirtied entries for a light prim and report primvars vs light-schema dirty.
void CheckLightDirtySince(
    SceneIndexNotificationsAccumulator& accumulator,
    size_t                              startIndex,
    const SdfPath&                      lightPrimPath,
    bool&                               outHadPrimvarsDirty,
    bool&                               outHadLightSchemaDirty)
{
    outHadPrimvarsDirty = false;
    outHadLightSchemaDirty = false;
    const auto& entries = accumulator.GetDirtiedPrimEntries();
    const auto  primvarsLocator = HdPrimvarsSchema::GetDefaultLocator();
    const auto  lightSchemaLocator = HdLightSchema::GetDefaultLocator();

    for (size_t i = startIndex; i < entries.size(); ++i) {
        if (entries[i].primPath != lightPrimPath) {
            continue;
        }
        if (entries[i].dirtyLocators.Intersects(primvarsLocator)) {
            outHadPrimvarsDirty = true;
        }
        if (entries[i].dirtyLocators.Intersects(lightSchemaLocator)) {
            outHadLightSchemaDirty = true;
        }
    }
}

// Count primvars-dirty notices for the light prim since a starting index.
size_t CountPrimvarsDirtyEntriesSince(
    SceneIndexNotificationsAccumulator& accumulator,
    size_t                              startIndex,
    const SdfPath&                      lightPrimPath)
{
    size_t count = 0;
    const auto& entries = accumulator.GetDirtiedPrimEntries();
    const auto  primvarsLocator = HdPrimvarsSchema::GetDefaultLocator();

    for (size_t i = startIndex; i < entries.size(); ++i) {
        if (entries[i].primPath == lightPrimPath
            && entries[i].dirtyLocators.Intersects(primvarsLocator)) {
            ++count;
        }
    }
    return count;
}

// Reads the light's shadowEnable param from \p sceneIndex. Returns false if it can't be read.
bool ReadShadowEnable(const HdSceneIndexBase& sceneIndex, const SdfPath& primPath, bool* outValue)
{
    const HdSceneIndexPrim prim = sceneIndex.GetPrim(primPath);
    if (!prim.dataSource) {
        return false;
    }
    const HdLightSchema lightSchema = HdLightSchema::GetFromParent(prim.dataSource);
    if (!lightSchema) {
        return false;
    }
    const HdSampledDataSourceHandle ds
        = HdSampledDataSource::Cast(lightSchema.GetContainer()->Get(HdLightTokens->shadowEnable));
    if (!ds) {
        return false;
    }
    const VtValue value = ds->GetValue(0.0f);
    if (!value.IsHolding<bool>()) {
        return false;
    }
    *outValue = value.UncheckedGet<bool>();
    return true;
}

// Reads the light's shadowEnable param at the time of each light dirty notice, the way an
// observer that re-reads a prim as soon as it is dirtied does (Flash re-reads lights in
// _PrimsDirtied).
class SynchronousShadowEnableObserver : public HdSceneIndexObserver
{
public:
    SynchronousShadowEnableObserver(HdSceneIndexBaseRefPtr sceneIndex, const SdfPath& primPath)
        : _sceneIndex(sceneIndex)
        , _primPath(primPath)
    {
        _sceneIndex->AddObserver(HdSceneIndexObserverPtr(this));
    }
    ~SynchronousShadowEnableObserver() override
    {
        _sceneIndex->RemoveObserver(HdSceneIndexObserverPtr(this));
    }

    const std::vector<bool>& GetReads() const { return _reads; }

    void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries&) override { }
    void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries&) override { }
    void PrimsRenamed(const HdSceneIndexBase&, const RenamedPrimEntries&) override { }
    void PrimsDirtied(const HdSceneIndexBase& sender, const DirtiedPrimEntries& entries) override
    {
        for (const auto& entry : entries) {
            if (entry.primPath != _primPath
                || !entry.dirtyLocators.Intersects(HdLightSchema::GetDefaultLocator())) {
                continue;
            }
            bool value = false;
            if (ReadShadowEnable(sender, _primPath, &value)) {
                _reads.push_back(value);
            }
        }
    }

private:
    HdSceneIndexBaseRefPtr _sceneIndex;
    const SdfPath          _primPath;
    std::vector<bool>      _reads;
};

} // namespace

// What: non-default extension attrs appear as primvars; defaults remain absent.
// How: validate initial primvars, then update aiExposure and observe dirtied primvar values.
// Expect: aiExposure/aiDiffuse primvars exist at non-default values; default aiSpecular absent.
TEST(LightPrimvars, testTranslationAndDirtying)
{
    const std::string lightShapeFull = GetOptionVarOrDefault(kLightShapeOptionVar, kLightShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(lightShapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    // ----- Test case 1: Translation (non-default present, default absent) -----
    // Find which scene index contains the light - we must observe that same index for dirty
    // notifications, since different terminal indices may not all receive Maya light data.
    HdSceneIndexBaseRefPtr sceneIndexWithLight = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->domeLight);
    ASSERT_TRUE(sceneIndexWithLight) << "aiSkyDomeLight prim not found in scene index";

    SceneIndexInspector inspector(sceneIndexWithLight);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->domeLight), 1);
    ASSERT_GE(foundPrims.size(), 1u);

    HdSceneIndexPrim prim = foundPrims.front().prim;
    ASSERT_EQ(prim.primType, HdPrimTypeTokens->domeLight);
    ASSERT_NE(prim.dataSource, nullptr);

    HdPrimvarsSchema primvarsSchema = HdPrimvarsSchema::GetFromParent(prim.dataSource);

    // Non-default attrs present: aiExposure=2.0, aiDiffuse=0.5
    HdPrimvarSchema aiExposureSchema = primvarsSchema.GetPrimvar(TfToken("aiExposure"));
    ASSERT_TRUE(aiExposureSchema.GetPrimvarValue())
        << "aiExposure (non-default) should appear as primvar";
    VtValue aiExposureVal = aiExposureSchema.GetPrimvarValue()->GetValue(0.0f);
    ASSERT_TRUE(aiExposureVal.IsHolding<float>() || aiExposureVal.IsHolding<double>())
        << "aiExposure should be float or double";
    const float aiExposureFloat = aiExposureVal.IsHolding<float>()
        ? aiExposureVal.UncheckedGet<float>()
        : static_cast<float>(aiExposureVal.UncheckedGet<double>());
    EXPECT_FLOAT_EQ(aiExposureFloat, 2.0f);

    HdPrimvarSchema aiDiffuseSchema = primvarsSchema.GetPrimvar(TfToken("aiDiffuse"));
    ASSERT_TRUE(aiDiffuseSchema.GetPrimvarValue())
        << "aiDiffuse (non-default) should appear as primvar";
    VtValue aiDiffuseVal = aiDiffuseSchema.GetPrimvarValue()->GetValue(0.0f);
    ASSERT_TRUE(aiDiffuseVal.IsHolding<float>() || aiDiffuseVal.IsHolding<double>())
        << "aiDiffuse should be float or double";
    const float aiDiffuseFloat = aiDiffuseVal.IsHolding<float>()
        ? aiDiffuseVal.UncheckedGet<float>()
        : static_cast<float>(aiDiffuseVal.UncheckedGet<double>());
    EXPECT_FLOAT_EQ(aiDiffuseFloat, 0.5f);

    // Default-value attr absent: aiSpecular at 1.0
    HdPrimvarSchema aiSpecularSchema = primvarsSchema.GetPrimvar(TfToken("aiSpecular"));
    EXPECT_FALSE(aiSpecularSchema.GetPrimvarValue())
        << "aiSpecular (default) should NOT appear as primvar";

    // ----- Test case 2: Dirty notification and value update -----
    // Observe MayaHydraSceneIndex - it's the one that sends dirty when Maya attrs change.
    // Terminal scene indices may not propagate these notifications.
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithLight);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    MGlobal::executeCommand(
        ("setAttr \"" + lightShapeFull + ".aiExposure\" 3.5").c_str());
    MGlobal::executeCommand("refresh");

    EXPECT_TRUE(FindDirtyPrimWithPrimvarValueSince(
        notifsAccumulator,
        startIndex,
        TfToken("aiExposure"),
        3.5f))
        << "Dirty notification with updated aiExposure=3.5 should have been received";
}

// What: non-param light attributes should dirty primvars only.
// How: set aiShadowDensity (primvar-only) and inspect dirtied locators.
// Expect: primvars dirty is present; light schema dirty is absent.
TEST(LightPrimvars, NonParamAttrTriggersOnlyPrimvarDirty)
{
    const std::string lightShapeFull = GetOptionVarOrDefault(kLightShapeOptionVar, kLightShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(lightShapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    // Find which scene index contains the light - observe that same index for dirty notifications
    HdSceneIndexBaseRefPtr sceneIndexWithLight = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->domeLight);
    ASSERT_TRUE(sceneIndexWithLight) << "aiSkyDomeLight prim not found in any scene index";

    // Observe MayaHydraSceneIndex - it sends dirty when Maya attrs change.
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithLight);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    // Get light path from MayaHydraSceneIndex (paths may differ from terminal)
    SceneIndexInspector inspector(mayaSceneIndex);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->domeLight), 1);
    ASSERT_GE(foundPrims.size(), 1u) << "aiSkyDomeLight not found in MayaHydraSceneIndex";
    const SdfPath lightPrimPath = foundPrims.front().primPath;

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    // Change aiShadowDensity (not in param attr list - primvar-only); setup sets it to 0
    MGlobal::executeCommand(
        ("setAttr \"" + lightShapeFull + ".aiShadowDensity\" 0.5").c_str());
    MGlobal::executeCommand("refresh");

    bool hadPrimvarsDirty = false;
    bool hadLightSchemaDirty = false;
    CheckLightDirtySince(
        notifsAccumulator, startIndex, lightPrimPath, hadPrimvarsDirty, hadLightSchemaDirty);

    EXPECT_TRUE(hadPrimvarsDirty)
        << "Changing aiShadowDensity (non-param-attr) should trigger DirtyPrimvar";
    EXPECT_FALSE(hadLightSchemaDirty)
        << "Changing aiShadowDensity (non-param-attr) must NOT trigger DirtyParams - "
           "only primvars dirty expected";
}

// What: param attribute updates should not duplicate primvars dirty notices.
// How: change aiExposure and count primvars dirty entries since the change.
// Expect: exactly one primvars dirty entry for the light.
TEST(LightPrimvars, IntensityUpdateNoDuplicatePrimvarsDirty)
{
    const std::string lightShapeFull = GetOptionVarOrDefault(kLightShapeOptionVar, kLightShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(lightShapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr sceneIndexWithLight = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->domeLight);
    ASSERT_TRUE(sceneIndexWithLight) << "aiSkyDomeLight prim not found in any scene index";

    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithLight);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    SceneIndexInspector inspector(mayaSceneIndex);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->domeLight), 1);
    ASSERT_GE(foundPrims.size(), 1u) << "aiSkyDomeLight not found in MayaHydraSceneIndex";
    const SdfPath lightPrimPath = foundPrims.front().primPath;

    SceneIndexNotificationsAccumulator notifsAccumulator(mayaSceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    // Change aiExposure (intensity for Arnold lights) - param attribute
    MGlobal::executeCommand(
        ("setAttr \"" + lightShapeFull + ".aiExposure\" 4.0").c_str());
    MGlobal::executeCommand("refresh");

    const size_t primvarsDirtyCount = CountPrimvarsDirtyEntriesSince(
        notifsAccumulator, startIndex, lightPrimPath);

    EXPECT_EQ(primvarsDirtyCount, 1u)
        << "Updating aiExposure (intensity) should trigger exactly one primvars dirty "
           "notification, got " << primvarsDirtyCount << " (duplicate notifications)";
}

// What: Maya's depth-map shadow attributes reach the shadow:* light params.
// How: read shadow:resolution / shadow:bias / shadow:blur off a spot light prim.
// Expect: resolution and bias match the authored values; blur is filter size / resolution.
TEST(LightPrimvars, ShadowMapParamsRoundTrip)
{
    const std::string lightShapeFull
        = GetOptionVarOrDefault(kLightShapeOptionVar, kSpotLightShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(lightShapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    // Under Storm a Maya spot light is translated to a simpleLight prim; other renderers
    // get a sphereLight (see MayaHydraSpotLightAdapter::LightType).
    const std::string rendererName = GetActiveRendererName();
    ASSERT_FALSE(rendererName.empty()) << "No Hydra viewport found to determine the renderer";
    const TfToken lightType = IsStormRendererName(rendererName) ? HdPrimTypeTokens->simpleLight
                                                                : HdPrimTypeTokens->sphereLight;

    HdSceneIndexBaseRefPtr sceneIndexWithLight
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeNamePart, lightType);
    ASSERT_TRUE(sceneIndexWithLight)
        << "Spot light prim of type " << lightType.GetText()
        << " not found in scene index (renderer '" << rendererName << "')";

    SceneIndexInspector inspector(sceneIndexWithLight);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, lightType), 1);
    ASSERT_GE(foundPrims.size(), 1u);

    HdSceneIndexPrim prim = foundPrims.front().prim;
    ASSERT_NE(prim.dataSource, nullptr);

    // The shadow:* params are not HdLightSchema members, but they still live in the
    // light container, which is where a render delegate resolves light params from.
    HdLightSchema lightSchema = HdLightSchema::GetFromParent(prim.dataSource);
    ASSERT_TRUE(lightSchema) << "Light prim has no light container";

    auto readParam = [&lightSchema](const char* name) -> VtValue {
        HdSampledDataSourceHandle ds
            = HdSampledDataSource::Cast(lightSchema.GetContainer()->Get(TfToken(name)));
        if (!ds) {
            ADD_FAILURE() << "Missing light datasource for " << name;
            return VtValue();
        }
        return ds->GetValue(0.0f);
    };

    // dmapResolution is 1024, under the 2048 default clamp.
    VtValue resolution = readParam("shadow:resolution");
    ASSERT_TRUE(resolution.IsHolding<int>()) << "shadow:resolution should be an int";
    EXPECT_EQ(resolution.UncheckedGet<int>(), 1024);

    // dmapBias is 0.02, served as a positive depth bias.
    VtValue bias = readParam("shadow:bias");
    ASSERT_TRUE(bias.IsHolding<float>()) << "shadow:bias should be a float";
    EXPECT_FLOAT_EQ(bias.UncheckedGet<float>(), 0.02f);

    // dmapFilterSize is 4, normalized by the 1024 resolution.
    VtValue blur = readParam("shadow:blur");
    ASSERT_TRUE(blur.IsHolding<float>()) << "shadow:blur should be a float";
    EXPECT_FLOAT_EQ(blur.UncheckedGet<float>(), 4.0f / 1024.0f);
}

// What: when Maya sets a second attribute from inside a setAttr, the light must still be dirtied
//       once the outer value is stored (HYDRA-2778). Setting useDepthMapShadows on a spot light
//       with ray trace shadows makes Maya turn useRayTraceShadows off from inside the set; the
//       attribute-changed message of that inner set comes first, while useDepthMapShadows is
//       still off, and sends the dirty both node-dirty messages deferred. Without another dirty
//       from the outer message, an observer that reads the light as soon as it is dirtied keeps
//       "shadows disabled".
// How: spot light with ray trace shadows on; observe the light prim; setAttr useDepthMapShadows
//      1; compare the last value the observer read while a dirty notice was delivered with the
//      value read once the set is complete.
// Expect: Maya turned useRayTraceShadows off (the nested set happened), shadows are enabled
//         after the set, and the last synchronous read says so too.
TEST(LightPrimvars, NestedSetAttrDirtiesAfterOuterValueIsStored)
{
    const std::string lightShapeFull
        = GetOptionVarOrDefault(kLightShapeOptionVar, kSpotLightShapeFallback);
    const std::string shapeNamePart = GetShapeNameFromFullPath(lightShapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    // Under Storm a Maya spot light is translated to a simpleLight prim; other renderers
    // get a sphereLight (see MayaHydraSpotLightAdapter::LightType).
    const std::string rendererName = GetActiveRendererName();
    ASSERT_FALSE(rendererName.empty()) << "No Hydra viewport found to determine the renderer";
    const TfToken lightType = IsStormRendererName(rendererName) ? HdPrimTypeTokens->simpleLight
                                                                : HdPrimTypeTokens->sphereLight;

    HdSceneIndexBaseRefPtr sceneIndexWithLight
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeNamePart, lightType);
    ASSERT_TRUE(sceneIndexWithLight)
        << "Spot light prim of type " << lightType.GetText()
        << " not found in scene index (renderer '" << rendererName << "')";
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithLight);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    SceneIndexInspector inspector(mayaSceneIndex);
    PrimEntriesVector   foundPrims
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, lightType), 1);
    ASSERT_GE(foundPrims.size(), 1u);
    const SdfPath lightPrimPath = foundPrims.front().primPath;

    // Start with ray trace shadows on (Maya turns depth map shadows off), then flush, so the
    // next set is the only pending change.
    MGlobal::executeCommand(("setAttr \"" + lightShapeFull + ".useRayTraceShadows\" 1").c_str());
    MGlobal::executeCommand("refresh");
    bool before = false;
    ASSERT_TRUE(ReadShadowEnable(*mayaSceneIndex, lightPrimPath, &before))
        << "The light prim has no shadowEnable param";
    ASSERT_TRUE(before) << "The test needs shadows enabled before the set";

    SynchronousShadowEnableObserver observer(mayaSceneIndex, lightPrimPath);
    MGlobal::executeCommand(("setAttr \"" + lightShapeFull + ".useDepthMapShadows\" 1").c_str());
    MGlobal::executeCommand("refresh");

    int rayTraceAfter = 1;
    MGlobal::executeCommand(
        ("getAttr \"" + lightShapeFull + ".useRayTraceShadows\"").c_str(), rayTraceAfter);
    ASSERT_EQ(rayTraceAfter, 0)
        << "Maya did not turn useRayTraceShadows off: the nested set this test needs did not happen";
    bool after = false;
    ASSERT_TRUE(ReadShadowEnable(*mayaSceneIndex, lightPrimPath, &after));
    ASSERT_TRUE(after) << "The test needs shadows enabled after the set";

    ASSERT_FALSE(observer.GetReads().empty()) << "The light was never dirtied";
    EXPECT_EQ(observer.GetReads().back(), after)
        << "After " << observer.GetReads().size()
        << " dirty notice(s), the last read while a notice was delivered says shadows are "
           "disabled: the light was not dirtied once useDepthMapShadows was stored";
}

// What: light dirties deferred to the next draw go out as one notice, not one per light
//       (HYDRA-2778): each notice goes through the whole scene index chain.
// How: three spot lights whose intensity is driven by one node (set up by the Python test); set
//      the driver, refresh, and record how many light entries each dirty notice carried.
// Expect: a single notice, carrying the three lights.
TEST(LightPrimvars, DrivenLightsAreDirtiedInOneNotice)
{
    const std::string kLightNamePart = "batchSpot";
    const std::string kDriverPlug = "batchDriver.input1X";
    const size_t      kLightCount = 3;

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    const std::string rendererName = GetActiveRendererName();
    ASSERT_FALSE(rendererName.empty()) << "No Hydra viewport found to determine the renderer";
    const TfToken lightType = IsStormRendererName(rendererName) ? HdPrimTypeTokens->simpleLight
                                                                : HdPrimTypeTokens->sphereLight;

    HdSceneIndexBaseRefPtr sceneIndexWithLight
        = FindTerminalSceneIndexWithPrim(sceneIndices, kLightNamePart, lightType);
    ASSERT_TRUE(sceneIndexWithLight) << "No " << kLightNamePart << " light prim of type "
                                     << lightType.GetText() << " (renderer '" << rendererName << "')";
    auto mayaSceneIndex = FindMayaHydraSceneIndex(sceneIndexWithLight);
    ASSERT_TRUE(mayaSceneIndex) << "MayaHydraSceneIndex not found in scene index tree";

    // A first driven change, drawn: the lights are read, so the next change propagates.
    MGlobal::executeCommand(("setAttr \"" + kDriverPlug + "\" 2").c_str());
    MGlobal::executeCommand("refresh");

    // Light entries per dirty notice.
    class LightNoticeCounter : public HdSceneIndexObserver
    {
    public:
        LightNoticeCounter(HdSceneIndexBaseRefPtr sceneIndex, const std::string& namePart)
            : _sceneIndex(sceneIndex)
            , _namePart(namePart)
        {
            _sceneIndex->AddObserver(HdSceneIndexObserverPtr(this));
        }
        ~LightNoticeCounter() override
        {
            _sceneIndex->RemoveObserver(HdSceneIndexObserverPtr(this));
        }
        void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries&) override { }
        void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries&) override { }
        void PrimsRenamed(const HdSceneIndexBase&, const RenamedPrimEntries&) override { }
        void PrimsDirtied(const HdSceneIndexBase&, const DirtiedPrimEntries& entries) override
        {
            size_t count = 0;
            for (const auto& entry : entries) {
                if (entry.primPath.GetString().find(_namePart) != std::string::npos
                    && entry.dirtyLocators.Intersects(HdLightSchema::GetDefaultLocator())) {
                    ++count;
                }
            }
            if (count > 0) {
                lightEntriesPerNotice.push_back(count);
            }
        }
        std::vector<size_t> lightEntriesPerNotice;

    private:
        HdSceneIndexBaseRefPtr _sceneIndex;
        const std::string      _namePart;
    };

    LightNoticeCounter counter(mayaSceneIndex, kLightNamePart);
    MGlobal::executeCommand(("setAttr \"" + kDriverPlug + "\" 3").c_str());
    MGlobal::executeCommand("refresh");

    size_t total = 0;
    for (size_t count : counter.lightEntriesPerNotice) {
        total += count;
    }
    ASSERT_EQ(total, kLightCount) << "Each driven light must be dirtied exactly once";
    EXPECT_EQ(counter.lightEntriesPerNotice.size(), 1u)
        << "The " << kLightCount << " light dirties were sent in "
        << counter.lightEntriesPerNotice.size() << " notices instead of one";
}

// What: light param attributes list must match the adapter's attribute usage.
// How: compare an expected list against the adapter's param attribute set.
// Expect: all attributes used by the light adapter logic are present in the set.
TEST(LightPrimvars, ParamAttributesMatchGetLogic)
{
    static const std::vector<std::string> kAttrsUsedInGetLogic = {
        // GetMayaLightParams
        "intensity", "color", "shadowColor",
        "aiExposure", "aiNormalize", "aiDiffuse", "aiSpecular",
        "aiUseColorTemperature", "aiColorTemperature", "aiRadius",
        // _CalculateShadowParams, _CalculateShadowProjectionMatrix
        "decayRate", "emitDiffuse", "emitSpecular",
        "dmapResolution", "dmapBias", "dmapFilterSize",
        "useDmapAutoFocus", "dmapWidthFocus", "dmapFarClipPlane", "dmapNearClipPlane",
        "coneAngle", "dropoff", "lightAngle",
        // GetLightMaterialNetwork (dome lights)
        "format",
        // Shadow-related Arnold attrs (affect GetShadowsEnabled / light behavior)
        "aiCastVolumetricShadows", "aiVolumeSamples", "aiCastShadows",
        "useDepthMapShadows", "useRayTraceShadows",
        // Read through MFn*Light methods: MFnSpotLight::penumbraAngle() (spotLightAdapter.cpp
        // GetSpotCutoffAndSoftness, RenderMan light network) and MFnNonExtendedLight::shadowRadius()
        // (lightRadius attribute, shadow blur in spotLightAdapter.cpp and
        // directionalLightAdapter.cpp).
        "penumbraAngle", "lightRadius",
    };

    const auto& paramAttrs = MayaHydraLightAdapter::GetLightParamAttributeNamesForTest();
    for (const std::string& attr : kAttrsUsedInGetLogic) {
        EXPECT_TRUE(paramAttrs.count(attr)) << "Attribute '" << attr
            << "' is used in GetMayaLightParams/GetLightParamValue/_CalculateShadowParams/"
               "_CalculateShadowProjectionMatrix/GetLightMaterialNetwork but is missing from "
               "kLightParamAttributeNames in lightAdapter.cpp. Add it to keep the param attr list in sync.";
    }
}
