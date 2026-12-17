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
// C++ tests for the aiVolume adapter, which publishes an Arnold aiVolume as a volume prim bound
// to one openvdbAsset field prim per grid, and to an arnold:standard_volume material when the
// shading group has an aiStandardVolume. The Python driver (testAiVolumeAdapter.py) creates the
// nodes. The tests read the MayaHydraSceneIndex, so they do not depend on the OpenVDB files.
//

#include "testUtils.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/imaging/hd/materialBindingSchema.h>
#include <pxr/imaging/hd/materialBindingsSchema.h>
#include <pxr/imaging/hd/materialConnectionSchema.h>
#include <pxr/imaging/hd/materialNetworkSchema.h>
#include <pxr/imaging/hd/materialNodeParameterSchema.h>
#include <pxr/imaging/hd/materialNodeSchema.h>
#include <pxr/imaging/hd/materialSchema.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/volumeFieldBindingSchema.h>
#include <pxr/imaging/hd/volumeFieldSchema.h>

#include <maya/MGlobal.h>

#include <gtest/gtest.h>

#include <set>
#include <string>
#include <utility>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace MayaHydra;

namespace {

const TfToken kOpenvdbAsset("openvdbAsset");
const TfToken kStandardVolume("arnold:standard_volume");
const TfToken kVolumeMaterialName("mayaHydraVolumeMaterial");

// The MayaHydraSceneIndex and the path of the volume prim of the aiVolume shape \p shapeName, or
// a null scene index when not found.
std::pair<HdSceneIndexBaseRefPtr, SdfPath> FindVolumePrim(const std::string& shapeName)
{
    const SceneIndicesVector&    sceneIndices = GetTerminalSceneIndices();
    const HdSceneIndexBaseRefPtr terminalSceneIndex
        = FindTerminalSceneIndexWithPrim(sceneIndices, shapeName, HdPrimTypeTokens->volume);
    if (!terminalSceneIndex) {
        return { };
    }
    HdSceneIndexBaseRefPtr mayaSceneIndex = FindMayaHydraSceneIndex(terminalSceneIndex);
    if (!mayaSceneIndex) {
        return { };
    }
    SceneIndexInspector     inspector(mayaSceneIndex);
    const PrimEntriesVector found
        = inspector.FindPrims(CreatePrimPredicate(shapeName, HdPrimTypeTokens->volume), 1);
    if (found.empty()) {
        return { };
    }
    return { mayaSceneIndex, found.front().primPath };
}

// The prims whose path contains \p shapeName, with their types, in each terminal scene index and
// its MayaHydraSceneIndex, to tell in a failure message whether the volume is missing or has
// another type.
std::string DescribeShapePrims(const std::string& shapeName)
{
    const FindPrimPredicate containsShape
        = [&shapeName](const HdSceneIndexBasePtr&, const SdfPath& primPath) {
              return primPath.GetAsString().find(shapeName) != std::string::npos;
          };
    std::string description;
    const auto describe = [&](const char* label, const HdSceneIndexBaseRefPtr& sceneIndex) {
        description += std::string("\n") + label + ":";
        const PrimEntriesVector found = SceneIndexInspector(sceneIndex).FindPrims(containsShape);
        if (found.empty()) {
            description += " no prims";
        }
        for (const PrimEntry& entry : found) {
            description += "\n  " + entry.primPath.GetAsString() + " ("
                + entry.prim.primType.GetString() + ")";
        }
    };
    const SceneIndicesVector& sceneIndices = GetTerminalSceneIndices();
    description += "\n" + std::to_string(sceneIndices.size()) + " terminal scene indices";
    for (const HdSceneIndexBaseRefPtr& terminalSceneIndex : sceneIndices) {
        describe("terminal scene index", terminalSceneIndex);
        if (HdSceneIndexBaseRefPtr mayaSceneIndex = FindMayaHydraSceneIndex(terminalSceneIndex)) {
            describe("MayaHydraSceneIndex", mayaSceneIndex);
        }
    }
    return description;
}

} // namespace

// What: the volume prim binds one openvdbAsset field prim per grid, reading the current frame's
//       file.
// How:  the Python driver sets the aiVolume's filename to a '#' frame sequence, its grids and its
//       frame. Arguments: shape path, expected file name, expected grid names.
// Expect: the volume field bindings name exactly the expected grids; each binds a child
//         openvdbAsset prim whose field name is the grid and whose file is the expected one; no
//         other field prims remain below the volume.
TEST(AiVolumeAdapter, fields)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 2);
    const std::string shapeName = GetShapeNameFromFullPath(argv[0]);
    const std::string expectedFileName(argv[1]);
    std::set<TfToken> expectedGrids;
    for (int i = 2; i < argc; ++i) {
        expectedGrids.insert(TfToken(argv[i]));
    }

    const auto [sceneIndex, volumePath] = FindVolumePrim(shapeName);
    ASSERT_TRUE(sceneIndex) << "volume prim for '" << shapeName << "' not found"
                            << DescribeShapePrims(shapeName);
    const HdSceneIndexPrim volumePrim = sceneIndex->GetPrim(volumePath);

    const HdVolumeFieldBindingSchema bindings
        = HdVolumeFieldBindingSchema::GetFromParent(volumePrim.dataSource);
    ASSERT_TRUE(bindings) << "no volume field bindings on " << volumePath;
    const TfTokenVector gridNames = bindings.GetVolumeFieldBindingNames();
    EXPECT_EQ(std::set<TfToken>(gridNames.begin(), gridNames.end()), expectedGrids);

    for (const TfToken& grid : gridNames) {
        const HdPathDataSourceHandle fieldPathDs = bindings.GetVolumeFieldBinding(grid);
        ASSERT_TRUE(fieldPathDs) << "no field binding for grid " << grid;
        const SdfPath fieldPath = fieldPathDs->GetTypedValue(0.0f);
        EXPECT_EQ(fieldPath.GetParentPath(), volumePath);

        const HdSceneIndexPrim fieldPrim = sceneIndex->GetPrim(fieldPath);
        EXPECT_EQ(fieldPrim.primType, kOpenvdbAsset) << fieldPath;
        const HdVolumeFieldSchema field = HdVolumeFieldSchema::GetFromParent(fieldPrim.dataSource);
        ASSERT_TRUE(field.GetFieldName()) << "no field name on " << fieldPath;
        ASSERT_TRUE(field.GetFilePath()) << "no file path on " << fieldPath;
        EXPECT_EQ(field.GetFieldName()->GetTypedValue(0.0f), grid);
        EXPECT_EQ(
            TfGetBaseName(field.GetFilePath()->GetTypedValue(0.0f).GetAssetPath()),
            expectedFileName)
            << fieldPath;
    }

    size_t fieldPrimCount = 0;
    for (const SdfPath& child : sceneIndex->GetChildPrimPaths(volumePath)) {
        if (sceneIndex->GetPrim(child).primType == kOpenvdbAsset) {
            ++fieldPrimCount;
        }
    }
    EXPECT_EQ(fieldPrimCount, expectedGrids.size());
}

// What: an aiStandardVolume in the shading group's volumeShader becomes the volume's material.
// How:  the Python driver assigns an aiStandardVolume with a known scatterColor and density.
//       Arguments: shape path, expected density.
// Expect: the volume is bound to its mayaHydraVolumeMaterial child, a material whose network has
//         a volume terminal and a single arnold:standard_volume node carrying the density and
//         scatter color.
TEST(AiVolumeAdapter, standardVolumeMaterial)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 2);
    const std::string shapeName = GetShapeNameFromFullPath(argv[0]);
    const float       expectedDensity = std::stof(argv[1]);

    const auto [sceneIndex, volumePath] = FindVolumePrim(shapeName);
    ASSERT_TRUE(sceneIndex) << "volume prim for '" << shapeName << "' not found"
                            << DescribeShapePrims(shapeName);
    const HdSceneIndexPrim volumePrim = sceneIndex->GetPrim(volumePath);

    const HdMaterialBindingSchema binding
        = HdMaterialBindingsSchema::GetFromParent(volumePrim.dataSource)
              .GetMaterialBinding(HdMaterialBindingsSchemaTokens->allPurpose);
    ASSERT_TRUE(binding.GetPath()) << "no material binding on " << volumePath;
    const SdfPath materialPath = binding.GetPath()->GetTypedValue(0.0f);
    EXPECT_EQ(materialPath, volumePath.AppendChild(kVolumeMaterialName));

    const HdSceneIndexPrim materialPrim = sceneIndex->GetPrim(materialPath);
    ASSERT_EQ(materialPrim.primType, HdPrimTypeTokens->material) << materialPath;
    const HdMaterialNetworkSchema network
        = HdMaterialSchema::GetFromParent(materialPrim.dataSource).GetMaterialNetwork();
    ASSERT_TRUE(network) << "no material network on " << materialPath;
    EXPECT_TRUE(network.GetTerminals().Get(HdMaterialTerminalTokens->volume))
        << "no volume terminal on " << materialPath;

    const HdMaterialNodeContainerSchema nodes = network.GetNodes();
    const TfTokenVector                 nodeNames = nodes.GetNames();
    ASSERT_EQ(nodeNames.size(), 1u);
    const HdMaterialNodeSchema node = nodes.Get(nodeNames.front());
    ASSERT_TRUE(node.GetNodeIdentifier());
    EXPECT_EQ(node.GetNodeIdentifier()->GetTypedValue(0.0f), kStandardVolume);

    const HdSampledDataSourceHandle densityDs
        = node.GetParameters().Get(TfToken("density")).GetValue();
    ASSERT_TRUE(densityDs) << "no density parameter";
    const VtValue density = densityDs->GetValue(0.0f);
    ASSERT_TRUE(density.IsHolding<float>()) << "density is not a float: " << density;
    EXPECT_NEAR(density.UncheckedGet<float>(), expectedDensity, 1e-5f);

    const HdSampledDataSourceHandle scatterColorDs
        = node.GetParameters().Get(TfToken("scatter_color")).GetValue();
    ASSERT_TRUE(scatterColorDs) << "no scatter_color parameter";
    const VtValue scatterColor = scatterColorDs->GetValue(0.0f);
    ASSERT_TRUE(scatterColor.IsHolding<GfVec3f>())
        << "scatter_color is not a GfVec3f: " << scatterColor;
    EXPECT_TRUE(GfIsClose(scatterColor.UncheckedGet<GfVec3f>(), GfVec3f(0.2f, 0.4f, 0.6f), 1e-5))
        << scatterColor.UncheckedGet<GfVec3f>();
}

// What: one value change dirties the volume material once, whether Maya sends node-dirty and
//       attribute-changed for it (setAttr on the shader) or node-dirty only (a driven parameter,
//       which is also what an Attribute Editor slider drag sends until the mouse is released).
// How:  the Python driver assigns an aiStandardVolume. Arguments: shape path, plug to set, value.
//       Sets the plug, refreshes, and counts the material dirties of the volume material.
// Expect: exactly one material dirty.
TEST(AiVolumeAdapter, materialDirtiedOnce)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 3);
    const std::string shapeName = GetShapeNameFromFullPath(argv[0]);

    const auto [sceneIndex, volumePath] = FindVolumePrim(shapeName);
    ASSERT_TRUE(sceneIndex) << "volume prim for '" << shapeName << "' not found"
                            << DescribeShapePrims(shapeName);
    const SdfPath materialPath = volumePath.AppendChild(kVolumeMaterialName);

    SceneIndexNotificationsAccumulator notifsAccumulator(sceneIndex);
    const size_t startIndex = notifsAccumulator.GetDirtiedPrimEntries().size();

    const std::string cmd = std::string("setAttr ") + argv[1] + " " + argv[2] + "; refresh;";
    ASSERT_EQ(MGlobal::executeCommand(cmd.c_str()), MStatus::kSuccess) << cmd;

    const auto& entries = notifsAccumulator.GetDirtiedPrimEntries();
    size_t      materialDirties = 0;
    for (size_t i = startIndex; i < entries.size(); ++i) {
        if (entries[i].primPath == materialPath
            && entries[i].dirtyLocators.Intersects(HdMaterialSchema::GetDefaultLocator())) {
            ++materialDirties;
        }
    }
    EXPECT_EQ(materialDirties, 1u) << DescribeDirtyPrimEntriesSince(notifsAccumulator, startIndex);
}

// What: a volume without an aiStandardVolume has no volume material.
// How:  the Python driver removes the aiStandardVolume from the shading group.
//       Argument: shape path.
// Expect: no mayaHydraVolumeMaterial prim below the volume, and no binding to it.
TEST(AiVolumeAdapter, noVolumeMaterial)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_GE(argc, 1);
    const std::string shapeName = GetShapeNameFromFullPath(argv[0]);

    const auto [sceneIndex, volumePath] = FindVolumePrim(shapeName);
    ASSERT_TRUE(sceneIndex) << "volume prim for '" << shapeName << "' not found"
                            << DescribeShapePrims(shapeName);
    const SdfPath materialPath = volumePath.AppendChild(kVolumeMaterialName);

    for (const SdfPath& child : sceneIndex->GetChildPrimPaths(volumePath)) {
        EXPECT_NE(child, materialPath);
    }
    const HdMaterialBindingSchema binding
        = HdMaterialBindingsSchema::GetFromParent(sceneIndex->GetPrim(volumePath).dataSource)
              .GetMaterialBinding(HdMaterialBindingsSchemaTokens->allPurpose);
    if (binding.GetPath()) {
        EXPECT_NE(binding.GetPath()->GetTypedValue(0.0f), materialPath);
    }
}
