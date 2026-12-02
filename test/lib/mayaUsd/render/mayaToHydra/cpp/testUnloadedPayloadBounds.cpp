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
#include <pxr/imaging/hd/sceneIndexObserver.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/usdImaging/usdImaging/usdPrimInfoSchema.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>

PXR_NAMESPACE_USING_DIRECTIVE

using namespace MayaHydra;

namespace {
constexpr const char* kBoundsSuffix = "/__unloadedPayloadBounds";

class TestWireframeColorInterface : public Fvp::WireframeColorInterface
{
public:
    GfVec4f getWireframeColor(const SdfPath&) const override { return GfVec4f(1.0f); }
    GfVec4f getWireframeColor(const Fvp::PrimSelection&) const override { return GfVec4f(1.0f); }
};

// Set while the test input scene index notifies. UsdImaging can then be transiently
// inconsistent, e.g. native instancing adds prims whose data sources still reference an expired
// USD prototype, and throw UsdExpiredPrimAccessError when read.
bool inputNotifying = false;

// Sets inputNotifying for its lifetime.
struct InputNotifyingScope
{
    InputNotifyingScope() { inputNotifying = true; }
    ~InputNotifyingScope() { inputNotifying = false; }
};

// A bool data source that throws when read while the input notifies.
class NotificationGuardedBoolDataSource : public HdBoolDataSource
{
public:
    HD_DECLARE_DATASOURCE(NotificationGuardedBoolDataSource);

    VtValue GetValue(Time shutterOffset) override { return VtValue(GetTypedValue(shutterOffset)); }
    bool    GetTypedValue(Time) override
    {
        if (inputNotifying) {
            throw std::runtime_error("Input read while it notifies");
        }
        return _value;
    }
    bool GetContributingSampleTimesForInterval(Time, Time, std::vector<Time>*) override
    {
        return false;
    }

private:
    NotificationGuardedBoolDataSource(bool value)
        : _value(value)
    {
    }

    const bool _value;
};

HdContainerDataSourceHandle primSource(bool isLoaded)
{
    return HdRetainedContainerDataSource::New(
        UsdImagingUsdPrimInfoSchema::GetSchemaToken(),
        UsdImagingUsdPrimInfoSchema::Builder()
            .SetIsLoaded(NotificationGuardedBoolDataSource::New(isLoaded))
            .Build(),
        HdExtentSchema::GetSchemaToken(),
        HdExtentSchema::Builder()
            .SetMin(HdRetainedTypedSampledDataSource<GfVec3d>::New(GfVec3d(-1.0)))
            .SetMax(HdRetainedTypedSampledDataSource<GfVec3d>::New(GfVec3d(1.0)))
            .Build());
}

SdfPath boxPath(const SdfPath& primPath)
{
    return primPath.AppendChild(TfToken("__unloadedPayloadBounds"));
}

bool hasBox(const HdSceneIndexBaseRefPtr& sceneIndex, const SdfPath& primPath)
{
    const SdfPathVector children = sceneIndex->GetChildPrimPaths(primPath);
    return std::find(children.begin(), children.end(), boxPath(primPath)) != children.end();
}

// Records the paths of the notifications it receives.
class RecordingObserver : public HdSceneIndexObserver
{
public:
    void PrimsAdded(const HdSceneIndexBase&, const AddedPrimEntries& entries) override
    {
        for (const auto& entry : entries) {
            added.push_back(entry.primPath);
        }
    }
    void PrimsRemoved(const HdSceneIndexBase&, const RemovedPrimEntries& entries) override
    {
        for (const auto& entry : entries) {
            removed.push_back(entry.primPath);
        }
    }
    void PrimsDirtied(const HdSceneIndexBase&, const DirtiedPrimEntries& entries) override
    {
        for (const auto& entry : entries) {
            dirtied.push_back(entry.primPath);
        }
    }
    void PrimsRenamed(const HdSceneIndexBase& sender, const RenamedPrimEntries& entries) override
    {
        ConvertPrimsRenamedToRemovedAndAdded(sender, entries, this);
    }

    bool Added(const SdfPath& path) const { return contains(added, path); }
    bool Removed(const SdfPath& path) const { return contains(removed, path); }
    bool Dirtied(const SdfPath& path) const { return contains(dirtied, path); }
    void Clear()
    {
        added.clear();
        removed.clear();
        dirtied.clear();
    }

private:
    static bool contains(const SdfPathVector& paths, const SdfPath& path)
    {
        return std::find(paths.begin(), paths.end(), path) != paths.end();
    }

    SdfPathVector added;
    SdfPathVector removed;
    SdfPathVector dirtied;
};
} // namespace

// The input must not be read from its notifications, as it can then be inconsistent and throw,
// e.g. UsdImaging native instancing on loading a payload, which terminated Maya. The boxes are
// only added or removed by ApplyPendingUpdates(), once the input is done notifying.
TEST(UnloadedPayloadBounds, deferredInputReads)
{
    const SdfPath rootPath("/root");
    const SdfPath unloadedPath("/root/unloaded");
    const SdfPath removedPath("/root/removed");

    auto inputSceneIndex = HdRetainedSceneIndex::New();
    inputSceneIndex->AddPrims({ { rootPath, HdPrimTypeTokens->mesh, primSource(true) } });

    const auto sceneIndex = Fvp::UnloadedPayloadBoundsSceneIndex::New(
        inputSceneIndex,
        std::make_shared<TestWireframeColorInterface>(),
        [](const SdfPath&) { return true; },
        true);
    RecordingObserver observer;
    sceneIndex->AddObserver(HdSceneIndexObserverPtr(&observer));

    // An unloaded prim is added: its box only comes with the update.
    {
        InputNotifyingScope notifying;
        ASSERT_NO_THROW(inputSceneIndex->AddPrims(
            { { unloadedPath, HdPrimTypeTokens->mesh, primSource(false) } }));
    }
    EXPECT_FALSE(hasBox(sceneIndex, unloadedPath));
    EXPECT_FALSE(observer.Added(boxPath(unloadedPath)));
    sceneIndex->ApplyPendingUpdates();
    EXPECT_TRUE(hasBox(sceneIndex, unloadedPath));
    EXPECT_TRUE(observer.Added(boxPath(unloadedPath)));

    // Its extent is dirtied: the box is dirtied right away, and is kept by the update.
    observer.Clear();
    {
        InputNotifyingScope notifying;
        ASSERT_NO_THROW(
            inputSceneIndex->DirtyPrims({ { unloadedPath, HdExtentSchema::GetDefaultLocator() } }));
    }
    EXPECT_TRUE(observer.Dirtied(boxPath(unloadedPath)));
    sceneIndex->ApplyPendingUpdates();
    EXPECT_TRUE(hasBox(sceneIndex, unloadedPath));
    EXPECT_FALSE(observer.Added(boxPath(unloadedPath)));
    EXPECT_FALSE(observer.Removed(boxPath(unloadedPath)));

    // It is loaded: its box only goes away with the update.
    observer.Clear();
    {
        InputNotifyingScope notifying;
        ASSERT_NO_THROW(inputSceneIndex->AddPrims(
            { { unloadedPath, HdPrimTypeTokens->mesh, primSource(true) } }));
    }
    EXPECT_TRUE(hasBox(sceneIndex, unloadedPath));
    EXPECT_FALSE(observer.Removed(boxPath(unloadedPath)));
    sceneIndex->ApplyPendingUpdates();
    EXPECT_FALSE(hasBox(sceneIndex, unloadedPath));
    EXPECT_TRUE(observer.Removed(boxPath(unloadedPath)));

    // An unloaded prim added then removed before the update never gets a box.
    observer.Clear();
    {
        InputNotifyingScope notifying;
        ASSERT_NO_THROW(inputSceneIndex->AddPrims(
            { { removedPath, HdPrimTypeTokens->mesh, primSource(false) } }));
        ASSERT_NO_THROW(inputSceneIndex->RemovePrims({ { removedPath } }));
    }
    sceneIndex->ApplyPendingUpdates();
    EXPECT_FALSE(hasBox(sceneIndex, removedPath));
    EXPECT_FALSE(observer.Added(boxPath(removedPath)));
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

    const std::string suffix = usdPath + kBoundsSuffix;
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
