// Copyright 2024 Autodesk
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

#include <mayaHydraLib/mayaHydra.h>
#include <mayaHydraLib/mayaUtils.h>
#include <flowViewport/selection/fvpPathMapperRegistry.h>
#include <flowViewport/selection/fvpPathMapper.h>

#include <pxr/base/gf/vec3d.h>
#include <pxr/imaging/hd/xformSchema.h>

#include <ufe/pathString.h>

#include <gtest/gtest.h>

#include <string>

PXR_NAMESPACE_USING_DIRECTIVE
using namespace MayaHydra;

namespace {

class TestPathMapper : public Fvp::PathMapper {
public:

    TestPathMapper() = default;

    static Fvp::PathMapperConstPtr create() {
        return std::make_shared<TestPathMapper>();
    }

    Fvp::PrimSelections
    UfePathToPrimSelections(const Ufe::Path&) const override { return {}; }

    std::string Name() const override { return "TestPathMapper"; }
};

}

TEST(TestPathMapperRegistry, testRegistry)
{
    // Exercise the path mapper registry.
    auto& r = Fvp::PathMapperRegistry::Instance();
    
    auto dummy = TestPathMapper::create();

    // Can't register for an empty path.
    ASSERT_FALSE(r.Register(Ufe::Path(), dummy));

    std::vector<Ufe::Path> registered;
    auto fooBarM = TestPathMapper::create();
    auto fooBarP = Ufe::PathString::path("|foo|bar");
    auto fooP = Ufe::PathString::path("|foo");

    ASSERT_TRUE(r.Register(fooBarP, fooBarM));
    ASSERT_TRUE(r.HasMapper(fooBarP));
    registered.push_back(fooBarP);

    // fooBarM is the mapper for its own path and descendants, not ancestors
    // or unrelated paths.
    ASSERT_TRUE(r.HasMapper(Ufe::PathString::path("|foo|bar|bli")));
    ASSERT_FALSE(r.HasMapper(fooP));
    ASSERT_FALSE(r.HasMapper(Ufe::PathString::path("|bar")));
    ASSERT_FALSE(r.HasMapper(Ufe::PathString::path("|zebra")));

    // Add mappers for siblings, legal.
    auto fooBackM = TestPathMapper::create();
    auto fooRedM = TestPathMapper::create();
    auto fooBackP = Ufe::PathString::path("|foo|back");
    auto fooRedP = Ufe::PathString::path("|foo|red");

    ASSERT_TRUE(r.Register(fooBackP, fooBackM));
    ASSERT_TRUE(r.Register(fooRedP, fooRedM));
    registered.push_back(fooBackP);
    registered.push_back(fooRedP);

    ASSERT_TRUE(r.HasMapper(Ufe::PathString::path("|foo|bar|bli")));
    ASSERT_TRUE(r.HasMapper(Ufe::PathString::path("|foo|back|bli")));
    ASSERT_TRUE(r.HasMapper(Ufe::PathString::path("|foo|red|bli")));

    // Add mappers for ancestors, descendants, illegal.
    ASSERT_FALSE(r.Register(fooP, dummy));
    ASSERT_FALSE(r.Register(Ufe::PathString::path("|foo|bar|bli"), dummy));

    // Add other mappers to the registry.
    auto appleP = Ufe::PathString::path("|apple");
    auto wizardP = Ufe::PathString::path("|wizard");
    auto appleM = TestPathMapper::create();
    auto wizardM = TestPathMapper::create();

    ASSERT_TRUE(r.Register(appleP, appleM));
    ASSERT_TRUE(r.Register(wizardP, wizardM));
    registered.push_back(appleP);
    registered.push_back(wizardP);

    ASSERT_TRUE(r.HasMapper(Ufe::PathString::path("|apple|pear")));
    ASSERT_TRUE(r.HasMapper(Ufe::PathString::path("|wizard|sorcerer")));

    // Update the path for an entry.
    auto potatoP = Ufe::PathString::path("|potato");
    ASSERT_TRUE(r.Update(appleP, potatoP));
    ASSERT_FALSE(r.HasMapper(Ufe::PathString::path("|apple|pear")));
    ASSERT_TRUE(r.HasMapper(Ufe::PathString::path("|potato|baked")));
    ASSERT_TRUE(r.Update(potatoP, appleP));

    // Clean up.
    for (const auto& h : registered) {
        ASSERT_TRUE(r.Unregister(h));
    }
}

// Testing argument: a UFE path string.  A path mapper is registered for it
// (the fallback mapper does not count).
TEST(TestPathMapperRegistry, hasMapper)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_EQ(argc, 1);
    ASSERT_TRUE(Fvp::PathMapperRegistry::Instance().HasMapper(Ufe::PathString::path(argv[0])))
        << argv[0];
}

// Testing arguments: a UFE path string, then the expected world translation
// x y z.  The path is mapped to a scene index prim, and each of its children
// has that world translation, e.g. the sole and heel of a footprint node,
// which follow the transform of the node's Maya parent.
TEST(TestPathMapperRegistry, mappedChildrenWorldTranslation)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_EQ(argc, 4);
    const auto appPath = Ufe::PathString::path(argv[0]);
    ASSERT_TRUE(Fvp::PathMapperRegistry::Instance().HasMapper(appPath)) << argv[0];
    const SdfPath primPath = Fvp::sceneIndexPath(appPath);
    ASSERT_FALSE(primPath.IsEmpty()) << argv[0];
    const GfVec3d expected(std::stod(argv[1]), std::stod(argv[2]), std::stod(argv[3]));

    // Frame pass filtering keeps the paths of the prims it filters out, with
    // an empty type: use the terminal scene index where the children are typed.
    const auto sceneIndex = FindTerminalSceneIndexWithPrim(
        GetTerminalSceneIndices(),
        [&primPath](const HdSceneIndexBasePtr& si, const SdfPath& path) {
            return path.GetParentPath() == primPath && !si->GetPrim(path).primType.IsEmpty();
        });
    ASSERT_TRUE(sceneIndex) << "No typed child prim under " << primPath.GetText();

    const auto children = sceneIndex->GetChildPrimPaths(primPath);
    ASSERT_FALSE(children.empty()) << primPath.GetText();
    for (const auto& child : children) {
        const auto prim = sceneIndex->GetPrim(child);
        auto xformSchema = HdXformSchema::GetFromParent(prim.dataSource);
        ASSERT_TRUE(xformSchema) << child.GetText();
        auto matrixDs = xformSchema.GetMatrix();
        ASSERT_TRUE(matrixDs) << child.GetText();
        const GfVec3d translation = matrixDs->GetTypedValue(0.0f).ExtractTranslation();
        EXPECT_TRUE(GfIsClose(translation, expected, 1e-6))
            << child.GetText() << ": " << translation << " != " << expected;
    }
}

// Testing argument: a UFE path string.  The path is mapped, and the scene
// index prim it maps to is fully selected, i.e. highlighted.
TEST(TestPathMapperRegistry, mappedFullySelected)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_EQ(argc, 1);
    const auto appPath = Ufe::PathString::path(argv[0]);
    ASSERT_TRUE(Fvp::PathMapperRegistry::Instance().HasMapper(appPath)) << argv[0];
    const SdfPath primPath = Fvp::sceneIndexPath(appPath);
    ASSERT_FALSE(primPath.IsEmpty()) << argv[0];

    const auto& sceneIndices = GetTerminalSceneIndices();
    ASSERT_FALSE(sceneIndices.empty());
    const auto snSi = findSelectionSceneIndexInTree(sceneIndices.front());
    ASSERT_TRUE(snSi);
    EXPECT_TRUE(snSi->IsFullySelected(primPath)) << argv[0] << " -> " << primPath.GetText();
}

// The default render description node is mapped while any registry has its scene index: a
// render override, or a batch render. The registries share the path mapper registration.
TEST(TestPathMapperRegistry, renderDescriptionMapperRegistered)
{
    ASSERT_TRUE(Fvp::PathMapperRegistry::Instance().HasMapper(UsdDefaultRenderDescriptionNodePath()));
}
