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
// C++ GTest suite for Arnold custom attribute translation on native Maya nodes.
//
// Tests must run with the Arnold renderer active so that mtoaSIP is inserted
// into the scene index chain.  The Python driver (testArnoldCustomAttributesMayaNodes.py) sets the
// Arnold renderer and creates the required scene nodes.
//
// Mesh/Camera ai* attrs -> arnold:* primvars (mtoaSIP _RemapMtoaAiName).
// Light param attrs (aiExposure, aiUseColorTemperature, aiColorTemperature, aiRadius) ->
// HdLight schema (light.exposure, light.enableColorTemperature, light.colorTemperature,
// light.radius) via MayaHydraLightAdapter.
// Light non-param ai* attrs (aiAngle, aiResolution, aiSpread, aiRoundness) ->
// arnold:* primvars.
// aiAreaLight shapes (aiTranslator) -> light prim type, UsdLux-oriented transform, unscaled
// sizes and the RenderMan light shader.
//

#include "testUtils.h"

#include <mayaHydraLib/mayaUtils.h>

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/tf/token.h>
#include <pxr/base/vt/value.h>
#include <pxr/imaging/hd/dataSource.h>
#include <pxr/imaging/hd/light.h>
#include <pxr/imaging/hd/lightSchema.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/xformSchema.h>

#include <maya/MFnDependencyNode.h>
#include <maya/MPlug.h>

#include <gtest/gtest.h>

#include <string>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace MayaHydra;

namespace {

// Convenience: read a float from a sampled data source, accepting both float
// and double storage (MtoA stores many attrs as double).
float GetFloatValue(const HdSampledDataSourceHandle& ds, float fallback = 0.0f)
{
    if (!ds)
        return fallback;
    const VtValue v = ds->GetValue(0.0f);
    if (v.IsHolding<float>())
        return v.UncheckedGet<float>();
    if (v.IsHolding<double>())
        return static_cast<float>(v.UncheckedGet<double>());
    return fallback;
}

// The light prim in the MayaHydraSceneIndex, which also holds the light's material network.
HdSceneIndexPrim FindMayaHydraLightPrim(const std::string& shapeNamePart, const TfToken& primType)
{
    const SceneIndicesVector&    sceneIndices = GetTerminalSceneIndices();
    const HdSceneIndexBaseRefPtr terminal
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeNamePart, primType);
    const HdSceneIndexBaseRefPtr mayaSceneIndex
        = terminal ? FindMayaHydraSceneIndex(terminal) : nullptr;
    if (!mayaSceneIndex) {
        return {};
    }
    SceneIndexInspector     inspector(mayaSceneIndex);
    const PrimEntriesVector found
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, primType), 1);
    return found.empty() ? HdSceneIndexPrim() : found.front().prim;
}

float GetLightFloat(const HdSceneIndexPrim& prim, const TfToken& name)
{
    HdLightSchema lightSchema = HdLightSchema::GetFromParent(prim.dataSource);
    auto          container = lightSchema.GetContainer();
    return container ? GetFloatValue(HdSampledDataSource::Cast(container->Get(name)), -1.0f)
                     : -1.0f;
}

// The light shader node of the light's material network, the one hdPrman reads.
HdMaterialNodeSchema GetLightShaderNode(const HdSceneIndexPrim& prim, TfToken* identifier)
{
    HdMaterialNodeContainerSchema nodes
        = HdMaterialSchema::GetFromParent(prim.dataSource).GetMaterialNetwork().GetNodes();
    for (const TfToken& nodeName : nodes.GetNames()) {
        HdMaterialNodeSchema node = nodes.Get(nodeName);
        if (HdTokenDataSourceHandle idDs = node.GetNodeIdentifier()) {
            *identifier = idDs->GetTypedValue(0.0f);
            return node;
        }
    }
    return HdMaterialNodeSchema(nullptr);
}

float GetNodeFloat(const HdMaterialNodeSchema& node, const TfToken& name)
{
    return GetFloatValue(node.GetParameters().Get(name).GetValue(), -1.0f);
}

} // namespace

// What: mtoaSIP remaps mesh ai* attrs to arnold:* primvars.
// How:  Python creates mesh with non-default aiSubdivType, aiDispHeight, aiOpaque,
//       aiMatte, aiSelfShadows.
// Expect: arnold:subdiv_type, disp_height, opaque, matte, self_shadows primvars match.
TEST(ArnoldCustomAttributesMayaNodes, meshArnoldPrimvars)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeFull(argv[0]);
    const std::string shapeNamePart = GetShapeNameFromFullPath(shapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr si
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeNamePart, HdPrimTypeTokens->mesh);
    ASSERT_TRUE(si) << "mesh prim for '" << shapeNamePart << "' not found in any scene index";

    SceneIndexInspector inspector(si);
    PrimEntriesVector   found
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->mesh), 1);
    ASSERT_GE(found.size(), 1u);

    const HdSceneIndexPrim& prim = found.front().prim;
    ASSERT_NE(prim.dataSource, nullptr);

    HdPrimvarsSchema primvarsSchema = HdPrimvarsSchema::GetFromParent(prim.dataSource);

    auto subdivTypeDs = primvarsSchema.GetPrimvar(TfToken("arnold:subdiv_type")).GetPrimvarValue();
    ASSERT_TRUE(subdivTypeDs);
    const VtValue subdivTypeVal = subdivTypeDs->GetValue(0.0f);
    ASSERT_TRUE(subdivTypeVal.IsHolding<short>());
    EXPECT_EQ(subdivTypeVal.UncheckedGet<short>(), 1)
        << "aiSubdivType should map to arnold:subdiv_type";

    auto dispHeightDs = primvarsSchema.GetPrimvar(TfToken("arnold:disp_height")).GetPrimvarValue();
    ASSERT_TRUE(dispHeightDs);
    EXPECT_NEAR(GetFloatValue(dispHeightDs), 0.25f, 1e-5f)
        << "aiDispHeight should map to arnold:disp_height";

    auto opaqueDs = primvarsSchema.GetPrimvar(TfToken("arnold:opaque")).GetPrimvarValue();
    ASSERT_TRUE(opaqueDs);
    const VtValue opaqueVal = opaqueDs->GetValue(0.0f);
    ASSERT_TRUE(opaqueVal.IsHolding<bool>());
    EXPECT_FALSE(opaqueVal.UncheckedGet<bool>()) << "aiOpaque=0 should map to arnold:opaque";

    auto matteDs = primvarsSchema.GetPrimvar(TfToken("arnold:matte")).GetPrimvarValue();
    ASSERT_TRUE(matteDs);
    const VtValue matteVal = matteDs->GetValue(0.0f);
    ASSERT_TRUE(matteVal.IsHolding<bool>());
    EXPECT_TRUE(matteVal.UncheckedGet<bool>()) << "aiMatte=1 should map to arnold:matte";

    auto selfShadowsDs
        = primvarsSchema.GetPrimvar(TfToken("arnold:self_shadows")).GetPrimvarValue();
    ASSERT_TRUE(selfShadowsDs);
    const VtValue selfShadowsVal = selfShadowsDs->GetValue(0.0f);
    ASSERT_TRUE(selfShadowsVal.IsHolding<bool>());
    EXPECT_FALSE(selfShadowsVal.UncheckedGet<bool>())
        << "aiSelfShadows=0 should map to arnold:self_shadows";
}

// What: mtoaSIP remaps camera ai* attrs to arnold:* primvars.
// How:  Python creates camera with aiExposure=1.0, aiFocusDistance=12.5.
// Expect: arnold:exposure and arnold:focus_distance primvars match.
TEST(ArnoldCustomAttributesMayaNodes, cameraArnoldPrimvars)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeFull(argv[0]);
    const std::string shapeNamePart = GetShapeNameFromFullPath(shapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr si
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeNamePart, HdPrimTypeTokens->camera);
    ASSERT_TRUE(si) << "camera prim for '" << shapeNamePart << "' not found in any scene index";

    SceneIndexInspector inspector(si);
    PrimEntriesVector   found
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->camera), 1);
    ASSERT_GE(found.size(), 1u);

    const HdSceneIndexPrim& prim = found.front().prim;
    ASSERT_NE(prim.dataSource, nullptr);

    HdPrimvarsSchema primvarsSchema = HdPrimvarsSchema::GetFromParent(prim.dataSource);

    auto exposureDs = primvarsSchema.GetPrimvar(TfToken("arnold:exposure")).GetPrimvarValue();
    ASSERT_TRUE(exposureDs);
    EXPECT_NEAR(GetFloatValue(exposureDs), 1.0f, 1e-5f)
        << "aiExposure should map to arnold:exposure";

    auto focusDistanceDs
        = primvarsSchema.GetPrimvar(TfToken("arnold:focus_distance")).GetPrimvarValue();
    ASSERT_TRUE(focusDistanceDs);
    EXPECT_NEAR(GetFloatValue(focusDistanceDs), 12.5f, 1e-5f)
        << "aiFocusDistance should map to arnold:focus_distance";
}

// What: directionalLight ai* attrs map to light schema inputs and arnold:* primvars.
// How:  Python creates directionalLight with aiAngle=2.5, aiExposure=1.5,
//       aiCastVolumetricShadows=0, aiColorTemperature=3200 (temperature enabled).
// Expect: arnold:angle and arnold:cast_volumetric_shadows primvars;
//         light.exposure and light.colorTemperature on distantLight.
TEST(ArnoldCustomAttributesMayaNodes, directionalLightAttributes)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeFull(argv[0]);
    const std::string shapeNamePart = GetShapeNameFromFullPath(shapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr si = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->distantLight);
    ASSERT_TRUE(si) << "distantLight prim for '" << shapeNamePart
                    << "' not found in any scene index";

    SceneIndexInspector inspector(si);
    PrimEntriesVector   found = inspector.FindPrims(
        CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->distantLight), 1);
    ASSERT_GE(found.size(), 1u);

    const HdSceneIndexPrim& prim = found.front().prim;
    ASSERT_NE(prim.dataSource, nullptr);
    ASSERT_EQ(prim.primType, HdPrimTypeTokens->distantLight);

    HdPrimvarsSchema primvarsSchema = HdPrimvarsSchema::GetFromParent(prim.dataSource);

    auto angleDs = primvarsSchema.GetPrimvar(TfToken("arnold:angle")).GetPrimvarValue();
    ASSERT_TRUE(angleDs);
    EXPECT_NEAR(GetFloatValue(angleDs), 2.5f, 1e-5f) << "aiAngle should map to arnold:angle";

    MObject lightNode;
    ASSERT_TRUE(GetDependNodeFromNodeName(shapeNamePart.c_str(), lightNode));
    MFnDependencyNode lightDepNode(lightNode);
    const MPlug       castVolShadowsPlug = lightDepNode.findPlug("aiCastVolumetricShadows", true);
    ASSERT_FALSE(castVolShadowsPlug.isNull());
    const bool expectedCastVolShadows = castVolShadowsPlug.asBool();

    auto castVolShadowsDs
        = primvarsSchema.GetPrimvar(TfToken("arnold:cast_volumetric_shadows")).GetPrimvarValue();
    ASSERT_TRUE(castVolShadowsDs);
    const VtValue castVolShadowsVal = castVolShadowsDs->GetValue(0.0f);
    ASSERT_TRUE(castVolShadowsVal.IsHolding<bool>());
    EXPECT_EQ(castVolShadowsVal.UncheckedGet<bool>(), expectedCastVolShadows)
        << "aiCastVolumetricShadows should map to arnold:cast_volumetric_shadows";

    HdLightSchema lightSchema = HdLightSchema::GetFromParent(prim.dataSource);
    ASSERT_TRUE(lightSchema);
    auto container = lightSchema.GetContainer();
    ASSERT_TRUE(container);
    auto lightExposureDs = HdSampledDataSource::Cast(container->Get(HdLightTokens->exposure));
    ASSERT_TRUE(lightExposureDs);
    EXPECT_NEAR(GetFloatValue(lightExposureDs), 1.5f, 1e-5f)
        << "aiExposure should map to light.exposure";
    auto colorTempDs = HdSampledDataSource::Cast(container->Get(HdLightTokens->colorTemperature));
    ASSERT_TRUE(colorTempDs);
    EXPECT_NEAR(GetFloatValue(colorTempDs), 3200.0f, 1e-3f)
        << "aiColorTemperature should map to light.colorTemperature";
    auto enableColorTempDs
        = HdBoolDataSource::Cast(container->Get(HdLightTokens->enableColorTemperature));
    ASSERT_TRUE(enableColorTempDs);
    EXPECT_TRUE(enableColorTempDs->GetTypedValue(0.0f))
        << "aiUseColorTemperature should map to light.enableColorTemperature";
}

// What: pointLight Arnold attrs map to sphereLight schema inputs.
// How:  Python creates pointLight with aiRadius=2, aiExposure=15,
//       aiUseColorTemperature=1, aiColorTemperature=4000.
// Expect: sphereLight with radius=2, treatAsPoint=false, exposure=15,
//         enableColorTemperature=true, colorTemperature=4000.
TEST(ArnoldCustomAttributesMayaNodes, pointLightAttributes)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeFull(argv[0]);
    const std::string shapeNamePart = GetShapeNameFromFullPath(shapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr si = FindTerminalSceneIndexWithPrim(
        sceneIndices, shapeNamePart, HdPrimTypeTokens->sphereLight);
    ASSERT_TRUE(si) << "sphereLight prim for '" << shapeNamePart
                    << "' not found in any scene index";

    SceneIndexInspector inspector(si);
    PrimEntriesVector   found
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->sphereLight), 1);
    ASSERT_GE(found.size(), 1u);

    const HdSceneIndexPrim& prim = found.front().prim;
    ASSERT_NE(prim.dataSource, nullptr);

    HdLightSchema lightSchema = HdLightSchema::GetFromParent(prim.dataSource);
    ASSERT_TRUE(lightSchema);
    auto container = lightSchema.GetContainer();
    ASSERT_TRUE(container);

    auto radiusDs = HdSampledDataSource::Cast(container->Get(HdLightTokens->radius));
    ASSERT_TRUE(radiusDs);
    EXPECT_NEAR(GetFloatValue(radiusDs), 2.0f, 1e-5f) << "aiRadius should map to light.radius";

    auto treatAsPointDs = HdBoolDataSource::Cast(container->Get(TfToken("treatAsPoint")));
    ASSERT_TRUE(treatAsPointDs);
    EXPECT_FALSE(treatAsPointDs->GetTypedValue(0.0f))
        << "A point light with a non-zero aiRadius should not be treated as a point";

    auto exposureDs = HdSampledDataSource::Cast(container->Get(HdLightTokens->exposure));
    ASSERT_TRUE(exposureDs);
    EXPECT_NEAR(GetFloatValue(exposureDs), 15.0f, 1e-5f)
        << "aiExposure should map to light.exposure";

    auto enableColorTempDs
        = HdBoolDataSource::Cast(container->Get(HdLightTokens->enableColorTemperature));
    ASSERT_TRUE(enableColorTempDs);
    EXPECT_TRUE(enableColorTempDs->GetTypedValue(0.0f))
        << "aiUseColorTemperature should map to light.enableColorTemperature";

    auto colorTempDs = HdSampledDataSource::Cast(container->Get(HdLightTokens->colorTemperature));
    ASSERT_TRUE(colorTempDs);
    EXPECT_NEAR(GetFloatValue(colorTempDs), 4000.0f, 1e-3f)
        << "aiColorTemperature should map to light.colorTemperature";
}

// What: mtoaSIP remaps areaLight ai* attrs to arnold:* primvars.
// How:  Python creates areaLight with aiResolution=256, aiSpread=0.5, aiRoundness=0.25.
// Expect: arnold:resolution, arnold:spread, arnold:roundness primvars match.
TEST(ArnoldCustomAttributesMayaNodes, areaLightArnoldPrimvars)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeFull(argv[0]);
    const std::string shapeNamePart = GetShapeNameFromFullPath(shapeFull);

    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    ASSERT_GT(sceneIndices.size(), 0u);

    HdSceneIndexBaseRefPtr si
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeNamePart, HdPrimTypeTokens->rectLight);
    ASSERT_TRUE(si) << "rectLight prim for '" << shapeNamePart << "' not found in any scene index";

    SceneIndexInspector inspector(si);
    PrimEntriesVector   found
        = inspector.FindPrims(CreatePrimPredicate(shapeNamePart, HdPrimTypeTokens->rectLight), 1);
    ASSERT_GE(found.size(), 1u);

    const HdSceneIndexPrim& prim = found.front().prim;
    ASSERT_NE(prim.dataSource, nullptr);
    ASSERT_EQ(prim.primType, HdPrimTypeTokens->rectLight);

    HdPrimvarsSchema primvarsSchema = HdPrimvarsSchema::GetFromParent(prim.dataSource);

    auto resolutionDs = primvarsSchema.GetPrimvar(TfToken("arnold:resolution")).GetPrimvarValue();
    ASSERT_TRUE(resolutionDs);
    const VtValue resolutionVal = resolutionDs->GetValue(0.0f);
    ASSERT_TRUE(resolutionVal.IsHolding<int>());
    EXPECT_EQ(resolutionVal.UncheckedGet<int>(), 256)
        << "aiResolution should map to arnold:resolution";

    auto spreadDs = primvarsSchema.GetPrimvar(TfToken("arnold:spread")).GetPrimvarValue();
    ASSERT_TRUE(spreadDs);
    EXPECT_NEAR(GetFloatValue(spreadDs), 0.5f, 1e-5f) << "aiSpread should map to arnold:spread";

    auto roundnessDs = primvarsSchema.GetPrimvar(TfToken("arnold:roundness")).GetPrimvarValue();
    ASSERT_TRUE(roundnessDs);
    EXPECT_NEAR(GetFloatValue(roundnessDs), 0.25f, 1e-5f)
        << "aiRoundness should map to arnold:roundness";
}

// What: an aiAreaLight cylinder is a UsdLux cylinder light along the right axis, unscaled.
// How:  Python creates an aiAreaLight with aiTranslator=cylinder, translate (1, 2, 3) and
//       scale (2, 3, 4).
// Expect: a cylinderLight whose transform maps UsdLux X (the cylinder's axis) onto Maya Y and
//         carries the scale; light radius 1 and length 2, the unscaled Arnold shape; a
//         PxrCylinderLight shader with the same sizes and transform for RenderMan.
TEST(ArnoldCustomAttributesMayaNodes, aiAreaLightCylinder)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeNamePart = GetShapeNameFromFullPath(std::string(argv[0]));

    const HdSceneIndexPrim prim
        = FindMayaHydraLightPrim(shapeNamePart, HdPrimTypeTokens->cylinderLight);
    ASSERT_TRUE(prim.dataSource) << "cylinderLight prim for '" << shapeNamePart
                                 << "' not found in the MayaHydraSceneIndex";

    // clang-format off
    const GfMatrix4d expected(
        0.0, 3.0, 0.0, 0.0,
        0.0, 0.0, 4.0, 0.0,
        2.0, 0.0, 0.0, 0.0,
        1.0, 2.0, 3.0, 1.0);
    // clang-format on
    HdMatrixDataSourceHandle matrixDs = HdXformSchema::GetFromParent(prim.dataSource).GetMatrix();
    ASSERT_TRUE(matrixDs);
    const GfMatrix4d transform = matrixDs->GetTypedValue(0.0f);
    EXPECT_TRUE(GfIsClose(transform, expected, 1e-6))
        << "cylinder transform " << transform << ", expected " << expected;

    EXPECT_NEAR(GetLightFloat(prim, HdLightTokens->radius), 1.0f, 1e-6f);
    EXPECT_NEAR(GetLightFloat(prim, HdLightTokens->length), 2.0f, 1e-6f);

    TfToken                    identifier;
    const HdMaterialNodeSchema node = GetLightShaderNode(prim, &identifier);
    ASSERT_TRUE(node) << "the light has no material network";
    EXPECT_EQ(identifier, TfToken("PxrCylinderLight"));
    EXPECT_NEAR(GetNodeFloat(node, HdLightTokens->radius), 1.0f, 1e-6f);
    EXPECT_NEAR(GetNodeFloat(node, HdLightTokens->length), 2.0f, 1e-6f);
    HdSampledDataSourceHandle nodeTransformDs
        = node.GetParameters().Get(HdTokens->transform).GetValue();
    ASSERT_TRUE(nodeTransformDs);
    const VtValue nodeTransform = nodeTransformDs->GetValue(0.0f);
    ASSERT_TRUE(nodeTransform.IsHolding<GfMatrix4d>());
    EXPECT_TRUE(GfIsClose(nodeTransform.UncheckedGet<GfMatrix4d>(), expected, 1e-6));
}

// What: an aiAreaLight disk is a disk light, unscaled, with a disk shader for RenderMan.
// How:  Python creates an aiAreaLight with aiTranslator=disk, translate (1, 2, 3) and
//       scale (2, 3, 4).
// Expect: a diskLight whose transform is Maya's; light radius 1, the unscaled Arnold disk; a
//         PxrDiskLight shader of radius 1.
TEST(ArnoldCustomAttributesMayaNodes, aiAreaLightDisk)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeNamePart = GetShapeNameFromFullPath(std::string(argv[0]));

    const HdSceneIndexPrim prim
        = FindMayaHydraLightPrim(shapeNamePart, HdPrimTypeTokens->diskLight);
    ASSERT_TRUE(prim.dataSource) << "diskLight prim for '" << shapeNamePart
                                 << "' not found in the MayaHydraSceneIndex";

    GfMatrix4d expected(GfVec4d(2.0, 3.0, 4.0, 1.0));
    expected.SetTranslateOnly(GfVec3d(1.0, 2.0, 3.0));
    HdMatrixDataSourceHandle matrixDs = HdXformSchema::GetFromParent(prim.dataSource).GetMatrix();
    ASSERT_TRUE(matrixDs);
    const GfMatrix4d transform = matrixDs->GetTypedValue(0.0f);
    EXPECT_TRUE(GfIsClose(transform, expected, 1e-6))
        << "disk transform " << transform << ", expected " << expected;

    EXPECT_NEAR(GetLightFloat(prim, HdLightTokens->radius), 1.0f, 1e-6f);

    TfToken                    identifier;
    const HdMaterialNodeSchema node = GetLightShaderNode(prim, &identifier);
    ASSERT_TRUE(node) << "the light has no material network";
    EXPECT_EQ(identifier, TfToken("PxrDiskLight"));
    EXPECT_NEAR(GetNodeFloat(node, HdLightTokens->radius), 1.0f, 1e-6f);
}
