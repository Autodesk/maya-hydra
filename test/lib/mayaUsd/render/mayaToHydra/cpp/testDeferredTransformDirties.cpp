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

// Transform and visibility dirties, deferred to the flush before the next draw (HYDRA-2797,
// MAYA_HYDRA_DEFER_ALL_DIRTIES=1).
// - Light tests: the scene is built by testDeferredTransformDirties.py: a spot light
//   "deferSpot" (shape "deferSpotShape") under the group "deferGrp".
// - Mesh tests (with MAYA_HYDRA_USE_MESH_ADAPTER=1): the scene is built by
//   testDeferredShapeTransformDirties.py: a cube "deferCube" (shape "deferCubeShape") under the
//   group "deferCubeGrp".
// - Render item test (default viewport, render items): the scene is built by
//   testDeferredTransformDirties.py: a cube "deferAttrCube" whose shape has a keyed dynamic double
//   attribute "deferAttr".

#include "testUtils.h"

#include <pxr/imaging/hd/lightSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/sceneIndexObserver.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/visibilitySchema.h>
#include <pxr/imaging/hd/xformSchema.h>

#include <maya/MDoubleArray.h>
#include <maya/MGlobal.h>

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const std::string kLightNamePart = "deferSpotShape";
const std::string kLightTransform = "deferSpot";
const std::string kLightGroup = "deferGrp";

const std::string kMeshNamePart = "deferCubeShape";
const std::string kMeshTransform = "deferCube";
const std::string kMeshGroup = "deferCubeGrp";

const std::string kAttrCubeNamePart = "deferAttrCube";
const TfToken     kDynamicAttr("deferAttr");

struct PrimUnderTest
{
    HdSceneIndexBaseRefPtr mayaSceneIndex;
    SdfPath                primPath;
};

// Find the prim of type \p primType whose path contains \p namePart in the MayaHydraSceneIndex.
bool FindPrim(const std::string& namePart, const TfToken& primType, PrimUnderTest* out)
{
    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    if (sceneIndices.empty()) {
        ADD_FAILURE() << "No terminal scene index";
        return false;
    }
    HdSceneIndexBaseRefPtr terminal
        = FindTerminalSceneIndexWithPrim(sceneIndices, namePart, primType);
    if (!terminal) {
        ADD_FAILURE() << "No " << namePart << " prim of type " << primType.GetText() << " (renderer '"
                      << GetActiveRendererName() << "')";
        return false;
    }
    out->mayaSceneIndex = FindMayaHydraSceneIndex(terminal);
    if (!out->mayaSceneIndex) {
        ADD_FAILURE() << "MayaHydraSceneIndex not found in scene index tree";
        return false;
    }
    SceneIndexInspector inspector(out->mayaSceneIndex);
    PrimEntriesVector   found = inspector.FindPrims(CreatePrimPredicate(namePart, primType), 1);
    if (found.empty()) {
        ADD_FAILURE() << "No " << namePart << " prim in the MayaHydraSceneIndex";
        return false;
    }
    out->primPath = found.front().primPath;
    return true;
}

// Under Storm a Maya spot light is a simpleLight prim; other renderers get a sphereLight
// (MayaHydraSpotLightAdapter::LightType).
bool FindLight(PrimUnderTest* out)
{
    const std::string rendererName = GetActiveRendererName();
    if (rendererName.empty()) {
        ADD_FAILURE() << "No Hydra viewport found to determine the renderer";
        return false;
    }
    const TfToken lightType = IsStormRendererName(rendererName) ? HdPrimTypeTokens->simpleLight
                                                                : HdPrimTypeTokens->sphereLight;
    return FindPrim(kLightNamePart, lightType, out);
}

bool ReadWorldTranslationX(const HdSceneIndexBase& sceneIndex, const SdfPath& primPath, double* out)
{
    const HdSceneIndexPrim prim = sceneIndex.GetPrim(primPath);
    if (!prim.dataSource) {
        return false;
    }
    const HdMatrixDataSourceHandle matrix
        = HdXformSchema::GetFromParent(prim.dataSource).GetMatrix();
    if (!matrix) {
        return false;
    }
    *out = matrix->GetTypedValue(0.0f).ExtractTranslation()[0];
    return true;
}

bool ReadVisibility(const HdSceneIndexBase& sceneIndex, const SdfPath& primPath, bool* out)
{
    const HdSceneIndexPrim prim = sceneIndex.GetPrim(primPath);
    if (!prim.dataSource) {
        return false;
    }
    const HdBoolDataSourceHandle visibility
        = HdVisibilitySchema::GetFromParent(prim.dataSource).GetVisibility();
    if (!visibility) {
        return false;
    }
    *out = visibility->GetTypedValue(0.0f);
    return true;
}

bool ReadPrimvarAsDouble(
    const HdSceneIndexBase& sceneIndex,
    const SdfPath&          primPath,
    const TfToken&          name,
    double*                 out)
{
    const HdSceneIndexPrim prim = sceneIndex.GetPrim(primPath);
    if (!prim.dataSource) {
        return false;
    }
    const HdSampledDataSourceHandle value
        = HdPrimvarsSchema::GetFromParent(prim.dataSource).GetPrimvar(name).GetPrimvarValue();
    if (!value) {
        return false;
    }
    const VtValue v = value->GetValue(0.0f);
    if (v.IsHolding<double>()) {
        *out = v.UncheckedGet<double>();
    } else if (v.IsHolding<float>()) {
        *out = v.UncheckedGet<float>();
    } else {
        return false;
    }
    return true;
}

double MayaWorldTranslationX(const std::string& transform)
{
    MDoubleArray matrix;
    MGlobal::executeCommand(("getAttr " + transform + ".worldMatrix[0]").c_str(), matrix);
    return matrix.length() == 16 ? matrix[12] : std::nan("");
}

// Records, for every dirty entry of the prim that intersects the watched locators, the locators
// and the world translation X and visibility read at once, the way an observer that re-reads a
// prim as soon as it is dirtied does (Flash re-reads lights in _PrimsDirtied, and geometry
// through UpdateGeometry).
class SynchronousPrimObserver : public HdSceneIndexObserver
{
public:
    struct Entry
    {
        HdDataSourceLocatorSet locators;
        bool                   translationOk = false;
        double                 translationX = 0.0;
        bool                   visibilityOk = false;
        bool                   visibility = false;
        bool                   primvarOk = false;
        double                 primvar = 0.0;
    };

    /// \p primvarName: a primvar to read as a double too, if not empty.
    SynchronousPrimObserver(
        HdSceneIndexBaseRefPtr        sceneIndex,
        const SdfPath&                primPath,
        const HdDataSourceLocatorSet& watched,
        const TfToken&                primvarName = TfToken())
        : _sceneIndex(sceneIndex)
        , _primPath(primPath)
        , _watched(watched)
        , _primvarName(primvarName)
    {
        _sceneIndex->AddObserver(HdSceneIndexObserverPtr(this));
    }
    ~SynchronousPrimObserver() override
    {
        _sceneIndex->RemoveObserver(HdSceneIndexObserverPtr(this));
    }

    void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries&) override { }
    void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries&) override { }
    void PrimsRenamed(const HdSceneIndexBase&, const RenamedPrimEntries&) override { }
    void PrimsDirtied(const HdSceneIndexBase& sender, const DirtiedPrimEntries& entries) override
    {
        for (const auto& entry : entries) {
            if (entry.primPath != _primPath || !entry.dirtyLocators.Intersects(_watched)) {
                continue;
            }
            Entry recorded;
            recorded.locators = entry.dirtyLocators;
            recorded.translationOk
                = ReadWorldTranslationX(sender, _primPath, &recorded.translationX);
            recorded.visibilityOk = ReadVisibility(sender, _primPath, &recorded.visibility);
            if (!_primvarName.IsEmpty()) {
                recorded.primvarOk
                    = ReadPrimvarAsDouble(sender, _primPath, _primvarName, &recorded.primvar);
            }
            records.push_back(recorded);
        }
    }

    std::vector<Entry> records;

private:
    HdSceneIndexBaseRefPtr       _sceneIndex;
    const SdfPath                _primPath;
    const HdDataSourceLocatorSet _watched;
    const TfToken                _primvarName;
};

const HdDataSourceLocatorSet& LightLocators()
{
    static const HdDataSourceLocatorSet locators { HdXformSchema::GetDefaultLocator(),
                                                   HdLightSchema::GetDefaultLocator() };
    return locators;
}

// setAttr \p plug to 1, then 3, each followed by a draw: the last read of the prim's world
// translation while a notice was delivered must equal \p transform's Maya world translation.
void CheckTranslateSetAttrIsReadAfterStore(
    const PrimUnderTest&          prim,
    const HdDataSourceLocatorSet& watched,
    const std::string&            plug,
    const std::string&            transform)
{
    for (const double value : { 1.0, 3.0 }) {
        SynchronousPrimObserver observer(prim.mayaSceneIndex, prim.primPath, watched);
        MGlobal::executeCommand(("setAttr " + plug + " " + std::to_string(value)).c_str());
        MGlobal::executeCommand("refresh");

        const double expected = MayaWorldTranslationX(transform);
        ASSERT_FALSE(std::isnan(expected)) << "Cannot read " << transform << ".worldMatrix";
        ASSERT_FALSE(observer.records.empty())
            << "setAttr " << plug << " " << value << " did not dirty " << prim.primPath.GetText();
        const auto& last = observer.records.back();
        ASSERT_TRUE(last.translationOk) << "The prim has no xform matrix";
        EXPECT_NEAR(last.translationX, expected, 1e-6)
            << "After setAttr " << plug << " " << value << " and " << observer.records.size()
            << " dirty entr(ies), the last read while a notice was delivered gives world "
               "translation X "
            << last.translationX << " instead of " << expected
            << ": the prim was dirtied before Maya stored the value, and not again after";
    }
}

} // namespace

// What: a setAttr on a light's parent group translate must dirty the light once the value is
//       stored. Maya sends node-dirty before it stores the value; a renderer that reads at once
//       (Flash) otherwise keeps the previous position.
// How: observe the light prim in the MayaHydraSceneIndex and read its xform matrix inside every
//      dirty notice; setAttr deferGrp.translateX, refresh.
// Expect: the last read equals the light's Maya world translation.
TEST(DeferredTransformDirties, ParentSetAttrIsReadAfterStore)
{
    PrimUnderTest light;
    ASSERT_TRUE(FindLight(&light));
    CheckTranslateSetAttrIsReadAfterStore(
        light, LightLocators(), kLightGroup + ".translateX", kLightTransform);
}

// What: as ParentSetAttrIsReadAfterStore, on the light's own transform.
// How: setAttr deferSpot.translateX, refresh.
// Expect: the last read equals the light's Maya world translation.
TEST(DeferredTransformDirties, OwnSetAttrIsReadAfterStore)
{
    PrimUnderTest light;
    ASSERT_TRUE(FindLight(&light));
    CheckTranslateSetAttrIsReadAfterStore(
        light, LightLocators(), kLightTransform + ".translateX", kLightTransform);
}

// What: a light keyed on both its parent's translate and its own intensity is dirtied once per
//       frame: the transform and parameter dirties of one prim go out in one entry.
// How: the Python test keys deferGrp.translateX and deferSpotShape.intensity over frames 1-10;
//      step to frame 2 and draw, then count the light's dirty entries for the step to frame 3.
// Expect: one entry, carrying both the xform and the light locators, read at the frame 3 value.
TEST(DeferredTransformDirties, KeyedTransformAndIntensityDirtyLightOnce)
{
    PrimUnderTest light;
    ASSERT_TRUE(FindLight(&light));

    MGlobal::executeCommand("currentTime 2");
    MGlobal::executeCommand("refresh");

    SynchronousPrimObserver observer(light.mayaSceneIndex, light.primPath, LightLocators());
    MGlobal::executeCommand("currentTime 3");
    MGlobal::executeCommand("refresh");

    ASSERT_FALSE(observer.records.empty()) << "The time change did not dirty the light";
    EXPECT_EQ(observer.records.size(), 1u)
        << "The light was dirtied in " << observer.records.size()
        << " entries for one frame instead of one";
    const auto& last = observer.records.back();
    EXPECT_TRUE(last.locators.Intersects(HdXformSchema::GetDefaultLocator()))
        << "The last entry doesn't carry the xform locator";
    EXPECT_TRUE(last.locators.Intersects(HdLightSchema::GetDefaultLocator()))
        << "The last entry doesn't carry the light locator";
    ASSERT_TRUE(last.translationOk) << "The light prim has no xform matrix";
    EXPECT_NEAR(last.translationX, MayaWorldTranslationX(kLightTransform), 1e-6)
        << "The light was read with a stale world translation";
}

// What: with the mesh adapter, a setAttr on a mesh's parent group translate must dirty the mesh
//       once the value is stored.
// How: observe the mesh prim and read its xform matrix inside every dirty notice; setAttr
//      deferCubeGrp.translateX, refresh.
// Expect: the last read equals the mesh's Maya world translation.
TEST(DeferredTransformDirties, MeshParentSetAttrIsReadAfterStore)
{
    PrimUnderTest mesh;
    ASSERT_TRUE(FindPrim(kMeshNamePart, HdPrimTypeTokens->mesh, &mesh));
    CheckTranslateSetAttrIsReadAfterStore(
        mesh,
        HdDataSourceLocatorSet { HdXformSchema::GetDefaultLocator() },
        kMeshGroup + ".translateX",
        kMeshTransform);
}

// What: with the mesh adapter, a setAttr on a mesh's parent group visibility must dirty the mesh
//       once the value is stored.
// How: observe the mesh prim and read its visibility inside every dirty notice; setAttr
//      deferCubeGrp.visibility 0, refresh, then 1, refresh.
// Expect: the last read of each set equals the value set.
TEST(DeferredTransformDirties, MeshParentVisibilitySetAttrIsReadAfterStore)
{
    PrimUnderTest mesh;
    ASSERT_TRUE(FindPrim(kMeshNamePart, HdPrimTypeTokens->mesh, &mesh));
    const std::string plug = kMeshGroup + ".visibility";
    for (const bool value : { false, true }) {
        SynchronousPrimObserver observer(
            mesh.mayaSceneIndex,
            mesh.primPath,
            HdDataSourceLocatorSet { HdVisibilitySchema::GetDefaultLocator() });
        MGlobal::executeCommand(("setAttr " + plug + " " + (value ? "1" : "0")).c_str());
        MGlobal::executeCommand("refresh");

        ASSERT_FALSE(observer.records.empty())
            << "setAttr " << plug << " " << value << " did not dirty the mesh's visibility";
        const auto& last = observer.records.back();
        ASSERT_TRUE(last.visibilityOk) << "The mesh prim has no visibility";
        EXPECT_EQ(last.visibility, value)
            << "After setAttr " << plug << " " << value << " and " << observer.records.size()
            << " dirty entr(ies), the last read while a notice was delivered gives visibility "
            << last.visibility
            << ": the mesh was dirtied before Maya stored the value, and not again after";
    }
}

// What: in the default viewport (render items), a keyed dynamic attribute must reach its primvar
//       at each time change. A time change sends node-dirty only, no attribute-changed, which
//       was the only message the render item adapter listened to.
// How: the Python test keys deferAttrCubeShape.deferAttr from 1 at frame 1 to 10 at frame 10;
//      step to frame 2 and draw, then read the primvar inside every notice for the step to
//      frame 4.
// Expect: the prim is dirtied, and the last read gives the frame 4 value, 4.
TEST(DeferredTransformDirties, RenderItemKeyedDynamicAttrIsReadAfterStore)
{
    PrimUnderTest mesh;
    ASSERT_TRUE(FindPrim(kAttrCubeNamePart, HdPrimTypeTokens->mesh, &mesh));

    MGlobal::executeCommand("currentTime 2");
    MGlobal::executeCommand("refresh");

    SynchronousPrimObserver observer(
        mesh.mayaSceneIndex,
        mesh.primPath,
        HdDataSourceLocatorSet { HdPrimvarsSchema::GetDefaultLocator() },
        kDynamicAttr);
    MGlobal::executeCommand("currentTime 4");
    MGlobal::executeCommand("refresh");

    ASSERT_FALSE(observer.records.empty())
        << "The time change did not dirty the primvars of " << mesh.primPath.GetText();
    const auto& last = observer.records.back();
    ASSERT_TRUE(last.primvarOk) << "The prim has no " << kDynamicAttr.GetText() << " primvar";
    EXPECT_NEAR(last.primvar, 4.0, 1e-6)
        << "After the step to frame 4 and " << observer.records.size()
        << " dirty entr(ies), the last read gives " << kDynamicAttr.GetText() << " = "
        << last.primvar << " instead of 4";
}
