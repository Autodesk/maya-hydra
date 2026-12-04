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

#include <flowViewport/fvpWireframeColorInterface.h>
#include <flowViewport/sceneIndex/fvpUnloadedPayloadBoundsSceneIndex.h>

#include <pxr/imaging/hd/extentSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/retainedSceneIndex.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/usd/usd/errors.h>
#include <pxr/usdImaging/usdImaging/usdPrimInfoSchema.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE

using namespace MayaHydra;

namespace {
constexpr const char* kBoundsName = "__unloadedPayloadBounds";

class TestWireframeColorInterface : public Fvp::WireframeColorInterface
{
public:
    GfVec4f getWireframeColor(const SdfPath&) const override { return GfVec4f(1.0f); }
    GfVec4f getWireframeColor(const Fvp::PrimSelection&) const override { return GfVec4f(1.0f); }
};

// Like the data sources of a UsdImaging prim whose USD prim has expired, which throw
// UsdExpiredPrimAccessError when read.
class ThrowingBoolDataSource : public HdBoolDataSource
{
public:
    HD_DECLARE_DATASOURCE(ThrowingBoolDataSource);

    VtValue GetValue(Time shutterOffset) override { return VtValue(GetTypedValue(shutterOffset)); }
    bool    GetTypedValue(Time) override { throw UsdExpiredPrimAccessError("Used expired prim"); }
    bool    GetContributingSampleTimesForInterval(Time, Time, std::vector<Time>*) override
    {
        return false;
    }
};

HdContainerDataSourceHandle primSource(const HdBoolDataSourceHandle& isLoaded)
{
    return HdRetainedContainerDataSource::New(
        UsdImagingUsdPrimInfoSchema::GetSchemaToken(),
        UsdImagingUsdPrimInfoSchema::Builder().SetIsLoaded(isLoaded).Build(),
        HdExtentSchema::GetSchemaToken(),
        HdExtentSchema::Builder()
            .SetMin(HdRetainedTypedSampledDataSource<GfVec3d>::New(GfVec3d(-1.0)))
            .SetMax(HdRetainedTypedSampledDataSource<GfVec3d>::New(GfVec3d(1.0)))
            .Build());
}

bool hasBox(const HdSceneIndexBaseRefPtr& sceneIndex, const SdfPath& primPath)
{
    const SdfPathVector children = sceneIndex->GetChildPrimPaths(primPath);
    return std::find(
               children.begin(),
               children.end(),
               primPath.AppendChild(TfToken(kBoundsName)))
        != children.end();
}
} // namespace

// The input can throw when read while it notifies, e.g. UsdImaging native instancing adds prims
// whose USD prototype has expired when loading a payload. Such prims must not be tracked, and
// the exception must not escape, which would terminate Maya.
TEST(UnloadedPayloadBounds, throwingInputDataSource)
{
    const SdfPath rootPath("/root");
    const SdfPath unloadedPath("/root/unloaded");
    const SdfPath expiredPath("/root/expired");
    const SdfPath expiredParentChildPath("/root/expired/unloaded");

    const auto loaded = HdRetainedTypedSampledDataSource<bool>::New(true);
    const auto unloaded = HdRetainedTypedSampledDataSource<bool>::New(false);
    const auto throwing = ThrowingBoolDataSource::New();

    // Prims already in the input are tracked on construction.
    auto inputSceneIndex = HdRetainedSceneIndex::New();
    inputSceneIndex->AddPrims({ { rootPath, HdPrimTypeTokens->mesh, primSource(loaded) },
                                { expiredPath, TfToken(), primSource(throwing) } });

    Fvp::UnloadedPayloadBoundsSceneIndexRefPtr sceneIndex;
    ASSERT_NO_THROW(
        sceneIndex = Fvp::UnloadedPayloadBoundsSceneIndex::New(
            inputSceneIndex,
            std::make_shared<TestWireframeColorInterface>(),
            [](const SdfPath&) { return true; },
            true));
    EXPECT_FALSE(hasBox(sceneIndex, expiredPath));

    // Prims added to the input: an expired prim, an unloaded prim whose parent has expired, and
    // a valid unloaded prim, which must still get its box.
    ASSERT_NO_THROW(inputSceneIndex->AddPrims(
        { { expiredPath, TfToken(), primSource(throwing) },
          { expiredParentChildPath, TfToken(), primSource(unloaded) },
          { unloadedPath, TfToken(), primSource(unloaded) } }));
    EXPECT_FALSE(hasBox(sceneIndex, expiredPath));
    EXPECT_FALSE(hasBox(sceneIndex, expiredParentChildPath));
    EXPECT_TRUE(hasBox(sceneIndex, unloadedPath));

    // A tracked prim re-added while it has expired loses its box.
    ASSERT_NO_THROW(inputSceneIndex->AddPrims({ { unloadedPath, TfToken(), primSource(throwing) } }));
    EXPECT_FALSE(hasBox(sceneIndex, unloadedPath));

    // Once the input is consistent again, re-adding the prim gives it back its box.
    ASSERT_NO_THROW(
        inputSceneIndex->AddPrims({ { unloadedPath, TfToken(), primSource(unloaded) } }));
    EXPECT_TRUE(hasBox(sceneIndex, unloadedPath));
}

// The bounding boxes of unloaded payloads are drawn by the secondary graphics pass, so
// they are not visible through the selected renderer's rprims. Inspect the secondary
// graphics pass scene index directly.
//
// Arguments: <USD prim path, e.g. "/A"> <expected number of bounding box prims>
TEST(UnloadedPayloadBounds, countBoundsPrims)
{
    auto [argc, argv] = getTestingArgs();
    ASSERT_EQ(argc, 2);
    const std::string usdPath(argv[0]);
    const long        expectedCount = std::strtol(argv[1], nullptr, 10);
    ASSERT_FALSE(usdPath.empty());

    const auto secondaryPassSceneIndex = GetSecondaryGraphicsPassSceneIndex();
    ASSERT_NE(secondaryPassSceneIndex, nullptr);

    const std::string suffix = usdPath + "/" + kBoundsName;
    FindPrimPredicate isBoundsPrim
        = [suffix](const HdSceneIndexBasePtr& sceneIndex, const SdfPath& primPath) -> bool {
        const std::string pathString = primPath.GetString();
        if (pathString.size() < suffix.size()
            || pathString.compare(pathString.size() - suffix.size(), suffix.size(), suffix) != 0) {
            return false;
        }
        return sceneIndex->GetPrim(primPath).primType == HdPrimTypeTokens->basisCurves;
    };

    const auto boundsPrims = SceneIndexInspector(secondaryPassSceneIndex).FindPrims(isBoundsPrim);
    ASSERT_EQ(static_cast<long>(boundsPrims.size()), expectedCount);
}
