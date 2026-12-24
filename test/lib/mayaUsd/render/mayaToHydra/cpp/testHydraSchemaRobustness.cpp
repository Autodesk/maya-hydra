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
// Robustness of Flow Viewport code reading Hydra schemas. A schema can be
// defined (its container exists) while some of its fields are absent, in which
// case the field accessors return null data sources. Arrays can also be empty,
// and indices out of range. Each test builds such malformed data in memory and
// checks that the code under test neither crashes nor reads out of bounds.

#include <gtest/gtest.h>

#include <flowViewport/fvpUtils.h>
#include <flowViewport/fvpWireframeColorInterface.h>
#include <flowViewport/sceneIndex/fvpIsolateSelectSceneIndex.h>
#include <flowViewport/sceneIndex/wireframeHighlights/fvpBaseWhSi.h>
#include <flowViewport/sceneIndex/wireframeHighlights/fvpNiInstanceWhSi.h>
#include <flowViewport/sceneIndex/wireframeHighlights/fvpNiPrototypeWhSi.h>
#include <flowViewport/sceneIndex/wireframeHighlights/fvpPiInstancerWhSi.h>
#include <flowViewport/sceneIndex/wireframeHighlights/fvpPiPrototypeWhSi.h>
#include <flowViewport/selection/fvpSelection.h>

#include <pxr/imaging/hd/instanceIndicesSchema.h>
#include <pxr/imaging/hd/instanceSchema.h>
#include <pxr/imaging/hd/instancedBySchema.h>
#include <pxr/imaging/hd/instancerTopologySchema.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/meshTopologySchema.h>
#include <pxr/imaging/hd/primvarSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/retainedSceneIndex.h>
#include <pxr/imaging/hd/selectionSchema.h>
#include <pxr/imaging/hd/selectionsSchema.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/xformSchema.h>
#if PXR_VERSION >= 2405
#include <pxr/imaging/hd/geomSubsetSchema.h>
#endif

#include <algorithm>
#include <memory>
#include <set>
#include <utility>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const SdfPath kHighlightPrefix("/HighlightHierarchy");

template <typename T>
typename HdRetainedTypedSampledDataSource<T>::Handle Ds(const T& value)
{
    return HdRetainedTypedSampledDataSource<T>::New(value);
}

HdVectorDataSourceHandle Vec(std::vector<HdDataSourceBaseHandle> elements)
{
    return HdRetainedSmallVectorDataSource::New(elements.size(), elements.data());
}

HdContainerDataSourceHandle
Container(const std::vector<std::pair<TfToken, HdDataSourceBaseHandle>>& entries)
{
    std::vector<TfToken>                names;
    std::vector<HdDataSourceBaseHandle> values;
    for (const auto& entry : entries) {
        names.push_back(entry.first);
        values.push_back(entry.second);
    }
    return HdRetainedContainerDataSource::New(names.size(), names.data(), values.data());
}

GfMatrix4d Translation(double x)
{
    GfMatrix4d matrix(1.0);
    matrix.SetTranslate(GfVec3d(x, 0.0, 0.0));
    return matrix;
}

HdContainerDataSourceHandle XformDs(double x)
{
    return HdXformSchema::Builder().SetMatrix(Ds(Translation(x))).Build();
}

HdDataSourceBaseHandle FullSelection()
{
    return HdSelectionSchema::Builder().SetFullySelected(Ds(true)).Build();
}

HdDataSourceBaseHandle InstancesSelection(const HdVectorDataSourceHandle& nestedInstanceIndices)
{
    return HdSelectionSchema::Builder()
        .SetFullySelected(Ds(true))
        .SetNestedInstanceIndices(nestedInstanceIndices)
        .Build();
}

HdDataSourceBaseHandle
InstanceIndices(const SdfPath& instancer, int prototypeIndex, const VtIntArray& instanceIndices)
{
    return HdInstanceIndicesSchema::Builder()
        .SetInstancer(Ds(instancer))
        .SetPrototypeIndex(Ds(prototypeIndex))
        .SetInstanceIndices(Ds(instanceIndices))
        .Build();
}

class ConstantColorInterface : public Fvp::WireframeColorInterface
{
public:
    GfVec4f getWireframeColor(const SdfPath&) const override { return GfVec4f(1.0f); }
    GfVec4f getWireframeColor(const Fvp::PrimSelection&) const override { return GfVec4f(1.0f); }
};

std::shared_ptr<Fvp::WireframeColorInterface> ColorInterface()
{
    return std::make_shared<ConstantColorInterface>();
}

// Traverse the whole scene index, getting every prim, as a renderer would.
// Returns the traversed paths.
SdfPathVector TraverseAll(const HdSceneIndexBaseRefPtr& sceneIndex)
{
    SdfPathVector      traversed;
    std::set<SdfPath>  visited;
    std::vector<SdfPath> toVisit { SdfPath::AbsoluteRootPath() };
    while (!toVisit.empty()) {
        const SdfPath path = toVisit.back();
        toVisit.pop_back();
        if (!visited.insert(path).second) {
            continue;
        }
        traversed.push_back(path);
        (void)sceneIndex->GetPrim(path);
        for (const SdfPath& child : sceneIndex->GetChildPrimPaths(path)) {
            toVisit.push_back(child);
        }
    }
    return traversed;
}

// Paths of the selection highlight prims, i.e. below the highlight hierarchy prefix.
SdfPathVector HighlightPaths(const HdSceneIndexBaseRefPtr& sceneIndex)
{
    SdfPathVector highlightPaths;
    for (const SdfPath& path : TraverseAll(sceneIndex)) {
        if (path.HasPrefix(kHighlightPrefix) && path != kHighlightPrefix) {
            highlightPaths.push_back(path);
        }
    }
    return highlightPaths;
}

GfMatrix4d MatrixOf(const HdSceneIndexBaseRefPtr& sceneIndex, const SdfPath& path)
{
    HdSceneIndexPrim prim = sceneIndex->GetPrim(path);
    return Fvp::GetTypedValueOr(HdXformSchema::GetFromParent(prim.dataSource).GetMatrix(), GfMatrix4d(0.0));
}

// The Windows clang code coverage build crashes destroying an HdRetainedSceneIndex,
// so there a test's scene indices are leaked instead.
void LeakUnderCoverage(const std::vector<HdSceneIndexBaseRefPtr>& sceneIndices)
{
#ifdef CODE_COVERAGE_WORKAROUND
    for (const auto& sceneIndex : sceneIndices) {
        Fvp::leakSceneIndex(sceneIndex);
    }
#else
    (void)sceneIndices;
#endif
}

// A wireframe highlight scene index over a retained input scene index.
template <typename WhSiRefPtr>
struct HighlightScene
{
    HdRetainedSceneIndexRefPtr input;
    WhSiRefPtr                 whSi;

    ~HighlightScene() { LeakUnderCoverage({ input, whSi }); }
};

// The prims are added after the highlight scene index is created, so that it
// processes them through its added prims notification. Its constructor does
// not consider prims inside prototype hierarchies, nor instanced point instancers.
template <typename WhSi>
auto MakeHighlightScene(const HdRetainedSceneIndex::AddedPrimEntries& prims)
{
    auto input = HdRetainedSceneIndex::New();
    auto whSi = WhSi::New(input, kHighlightPrefix, ColorInterface());
    input->AddPrims(prims);
    return HighlightScene<decltype(whSi)> { input, whSi };
}

} // namespace

//------------------------------------------------------------------------------
// Shared helpers
//------------------------------------------------------------------------------

// What: GetTypedValueOr on null and non-null data sources.
// Expect: the fallback for null, the value otherwise.
TEST(HydraSchemaRobustness, getTypedValueOr)
{
    HdPathDataSourceHandle nullPath;
    EXPECT_EQ(Fvp::GetTypedValueOr(nullPath, SdfPath("/fallback")), SdfPath("/fallback"));

    HdPathDataSourceHandle path = Ds(SdfPath("/value"));
    EXPECT_EQ(Fvp::GetTypedValueOr(path, SdfPath("/fallback")), SdfPath("/value"));

    HdIntDataSourceHandle nullInt;
    EXPECT_EQ(Fvp::GetTypedValueOr(nullInt, 7), 7);
}

// What: GetTypedValueOrDefault on null and non-null data sources.
// Expect: a value-initialized value for null, the value otherwise.
TEST(HydraSchemaRobustness, getTypedValueOrDefault)
{
    HdPathDataSourceHandle nullPath;
    EXPECT_EQ(Fvp::GetTypedValueOrDefault(nullPath), SdfPath());

    HdPathDataSourceHandle path = Ds(SdfPath("/value"));
    EXPECT_EQ(Fvp::GetTypedValueOrDefault(path), SdfPath("/value"));

    HdIntDataSourceHandle nullInt;
    EXPECT_EQ(Fvp::GetTypedValueOrDefault(nullInt), 0);

    HdIntArrayDataSourceHandle nullIntArray;
    EXPECT_TRUE(Fvp::GetTypedValueOrDefault(nullIntArray).empty());
}

// What: GetElementOrNull with in-range, negative and past-the-end indices.
// Expect: a pointer to the element when in range, nullptr otherwise.
TEST(HydraSchemaRobustness, getElementOrNull)
{
    const VtIntArray array { 10, 20 };
    ASSERT_NE(Fvp::GetElementOrNull(array, 1), nullptr);
    EXPECT_EQ(*Fvp::GetElementOrNull(array, 1), 20);
    EXPECT_EQ(Fvp::GetElementOrNull(array, -1), nullptr);
    EXPECT_EQ(Fvp::GetElementOrNull(array, 2), nullptr);
    EXPECT_EQ(Fvp::GetElementOrNull(array, size_t(2)), nullptr);
    EXPECT_EQ(Fvp::GetElementOrNull(VtIntArray(), 0), nullptr);
}

//------------------------------------------------------------------------------
// TrimMeshForGeomSubset
//------------------------------------------------------------------------------

#if PXR_VERSION >= 2405
namespace {

// Two quads sharing an edge, with six points.
HdContainerDataSourceHandle MeshDs(bool withCounts = true, bool withIndices = true)
{
    HdMeshTopologySchema::Builder topology;
    if (withCounts) {
        topology.SetFaceVertexCounts(Ds(VtIntArray { 4, 4 }));
    }
    if (withIndices) {
        topology.SetFaceVertexIndices(Ds(VtIntArray { 0, 1, 2, 3, 2, 3, 4, 5 }));
    }
    return Container({
        { HdMeshSchema::GetSchemaToken(),
          HdMeshSchema::Builder().SetTopology(topology.Build()).Build() },
        { HdPrimvarsSchema::GetSchemaToken(),
          Container({ { HdPrimvarsSchemaTokens->points,
                        Container({ { HdPrimvarSchemaTokens->primvarValue,
                                      Ds(VtVec3fArray(6, GfVec3f(0.0f))) } }) } }) },
    });
}

// Face set selecting the second quad.
HdContainerDataSourceHandle GeomSubsetDs(bool withType = true, bool withIndices = true)
{
    HdGeomSubsetSchema::Builder geomSubset;
    if (withType) {
        geomSubset.SetType(Ds(HdGeomSubsetSchemaTokens->typeFaceSet));
    }
    if (withIndices) {
        geomSubset.SetIndices(Ds(VtIntArray { 1 }));
    }
#if HD_API_VERSION >= 71 // USD 24.08+
    return Container({ { HdGeomSubsetSchema::GetSchemaToken(), geomSubset.Build() } });
#else
    return geomSubset.Build();
#endif
}

} // namespace

// What: trimming a valid mesh to a valid face set.
// Expect: a new data source whose topology only has the selected face. This
//         validates the data used by the malformed cases below.
TEST(HydraSchemaRobustness, trimMeshValid)
{
    const auto meshDs = MeshDs();
    const auto trimmed = Fvp::TrimMeshForGeomSubset(meshDs, GeomSubsetDs());
    ASSERT_NE(trimmed, meshDs);
    const auto topology = HdMeshSchema::GetFromParent(trimmed).GetTopology();
    EXPECT_EQ(Fvp::GetTypedValueOrDefault(topology.GetFaceVertexCounts()), VtIntArray({ 4 }));
}

// What: geomSubset schema without its type field.
// Expect: the mesh is returned unchanged.
TEST(HydraSchemaRobustness, trimMeshGeomSubsetMissingType)
{
    const auto meshDs = MeshDs();
    EXPECT_EQ(Fvp::TrimMeshForGeomSubset(meshDs, GeomSubsetDs(false, true)), meshDs);
}

// What: geomSubset schema without its indices field.
// Expect: the mesh is returned unchanged.
TEST(HydraSchemaRobustness, trimMeshGeomSubsetMissingIndices)
{
    const auto meshDs = MeshDs();
    EXPECT_EQ(Fvp::TrimMeshForGeomSubset(meshDs, GeomSubsetDs(true, false)), meshDs);
}

// What: mesh topology without faceVertexCounts.
// Expect: the mesh is returned unchanged.
TEST(HydraSchemaRobustness, trimMeshTopologyMissingFaceVertexCounts)
{
    const auto meshDs = MeshDs(false, true);
    EXPECT_EQ(Fvp::TrimMeshForGeomSubset(meshDs, GeomSubsetDs()), meshDs);
}

// What: mesh topology without faceVertexIndices.
// Expect: the mesh is returned unchanged.
TEST(HydraSchemaRobustness, trimMeshTopologyMissingFaceVertexIndices)
{
    const auto meshDs = MeshDs(true, false);
    EXPECT_EQ(Fvp::TrimMeshForGeomSubset(meshDs, GeomSubsetDs()), meshDs);
}
#endif

//------------------------------------------------------------------------------
// Instancing-related paths collection (BaseWhSi), through PiInstancerWhSi
//------------------------------------------------------------------------------

// What: a fully selected point instancer whose instancerTopology has no prototypes.
// Expect: no crash; the instancer still gets its highlight.
TEST(HydraSchemaRobustness, instancingPathsMissingPrototypes)
{
    auto scene = MakeHighlightScene<Fvp::PiInstancerWhSi>(
        { { SdfPath("/instancer"),
            HdPrimTypeTokens->instancer,
            Container({
                { HdInstancerTopologySchema::GetSchemaToken(),
                  HdInstancerTopologySchema::Builder().SetInstanceIndices(Vec({})).Build() },
                { HdSelectionsSchema::GetSchemaToken(), Vec({ FullSelection() }) },
            }) } });
    EXPECT_FALSE(HighlightPaths(scene.whSi).empty());
}

// What: a fully selected, instanced point instancer whose instancedBy has no paths.
// Expect: no crash; the instancer still gets its highlight.
TEST(HydraSchemaRobustness, instancingPathsMissingInstancedByPaths)
{
    auto scene = MakeHighlightScene<Fvp::PiInstancerWhSi>(
        { { SdfPath("/instancer"),
            HdPrimTypeTokens->instancer,
            Container({
                { HdInstancerTopologySchema::GetSchemaToken(),
                  HdInstancerTopologySchema::Builder()
                      .SetPrototypes(Ds(VtArray<SdfPath>()))
                      .SetInstanceIndices(Vec({}))
                      .Build() },
                { HdInstancedBySchema::GetSchemaToken(), HdInstancedBySchema::Builder().Build() },
                { HdSelectionsSchema::GetSchemaToken(), Vec({ FullSelection() }) },
            }) } });
    EXPECT_FALSE(HighlightPaths(scene.whSi).empty());
}

//------------------------------------------------------------------------------
// ConvertHydraToFvpSelection
//------------------------------------------------------------------------------

namespace {

Fvp::PrimSelection ConvertNested(const HdDataSourceBaseHandle& nestedEntry)
{
    HdSelectionSchema selection(
        HdContainerDataSource::Cast(InstancesSelection(Vec({ nestedEntry }))));
    return Fvp::ConvertHydraToFvpSelection(SdfPath("/instancer"), selection);
}

} // namespace

// What: a nested instance indices entry without an instancer.
// Expect: the entry is skipped.
TEST(HydraSchemaRobustness, convertSelectionMissingInstancer)
{
    const auto primSelection = ConvertNested(HdInstanceIndicesSchema::Builder()
                                                 .SetPrototypeIndex(Ds(0))
                                                 .SetInstanceIndices(Ds(VtIntArray { 0 }))
                                                 .Build());
    EXPECT_TRUE(primSelection.nestedInstanceIndices.empty());
}

// What: a nested instance indices entry without a prototype index.
// Expect: the prototype index defaults to 0.
TEST(HydraSchemaRobustness, convertSelectionMissingPrototypeIndex)
{
    const auto primSelection = ConvertNested(HdInstanceIndicesSchema::Builder()
                                                 .SetInstancer(Ds(SdfPath("/instancer")))
                                                 .SetInstanceIndices(Ds(VtIntArray { 2 }))
                                                 .Build());
    ASSERT_EQ(primSelection.nestedInstanceIndices.size(), 1u);
    EXPECT_EQ(primSelection.nestedInstanceIndices[0].prototypeIndex, 0);
    EXPECT_EQ(primSelection.nestedInstanceIndices[0].instanceIndices, std::vector<int>({ 2 }));
}

// What: a nested instance indices entry without instance indices.
// Expect: the entry has no instance indices.
TEST(HydraSchemaRobustness, convertSelectionMissingInstanceIndices)
{
    const auto primSelection = ConvertNested(HdInstanceIndicesSchema::Builder()
                                                 .SetInstancer(Ds(SdfPath("/instancer")))
                                                 .SetPrototypeIndex(Ds(1))
                                                 .Build());
    ASSERT_EQ(primSelection.nestedInstanceIndices.size(), 1u);
    EXPECT_EQ(primSelection.nestedInstanceIndices[0].prototypeIndex, 1);
    EXPECT_TRUE(primSelection.nestedInstanceIndices[0].instanceIndices.empty());
}

// What: a nested instance indices entry that is not a container.
// Expect: the entry is skipped.
TEST(HydraSchemaRobustness, convertSelectionNullEntry)
{
    EXPECT_TRUE(ConvertNested(Ds(0)).nestedInstanceIndices.empty());
}

//------------------------------------------------------------------------------
// NiInstanceWhSi
//------------------------------------------------------------------------------

namespace {

const SdfPath kNiInstancePath("/instance");
const SdfPath kNiInstancerPath("/instancer");
const SdfPath kNiPrototypePath("/prototype");

// A fully selected native instance of /prototype, drawn by /instancer.
HdRetainedSceneIndex::AddedPrimEntries NativeInstanceScene(
    const HdContainerDataSourceHandle& instanceSchema,
    const HdContainerDataSourceHandle& instancerTopologySchema)
{
    return {
        { kNiInstancePath,
          TfToken(),
          Container({
              { HdInstanceSchema::GetSchemaToken(), instanceSchema },
              { HdXformSchema::GetSchemaToken(), XformDs(5.0) },
              { HdSelectionsSchema::GetSchemaToken(), Vec({ FullSelection() }) },
          }) },
        { kNiInstancerPath,
          HdPrimTypeTokens->instancer,
          Container({ { HdInstancerTopologySchema::GetSchemaToken(), instancerTopologySchema } }) },
        { kNiPrototypePath,
          HdPrimTypeTokens->mesh,
          Container({
              { HdXformSchema::GetSchemaToken(), XformDs(1.0) },
              { HdInstancedBySchema::GetSchemaToken(),
                HdInstancedBySchema::Builder()
                    .SetPaths(Ds(VtArray<SdfPath> { kNiInstancerPath }))
                    .Build() },
          }) },
    };
}

HdContainerDataSourceHandle ValidInstanceSchema()
{
    return HdInstanceSchema::Builder()
        .SetInstancer(Ds(kNiInstancerPath))
        .SetPrototypeIndex(Ds(0))
        .SetInstanceIndex(Ds(0))
        .Build();
}

HdContainerDataSourceHandle ValidNativeInstancerTopology()
{
    return HdInstancerTopologySchema::Builder()
        .SetPrototypes(Ds(VtArray<SdfPath> { kNiPrototypePath }))
        .SetInstanceLocations(Ds(VtArray<SdfPath> { kNiInstancePath }))
        .Build();
}

void ExpectNoNativeInstanceHighlight(const HdRetainedSceneIndex::AddedPrimEntries& prims)
{
    auto scene = MakeHighlightScene<Fvp::NiInstanceWhSi>(prims);
    EXPECT_TRUE(HighlightPaths(scene.whSi).empty());
}

} // namespace

// What: a valid, fully selected native instance.
// Expect: a highlight of the prototype, transformed by the instance. This
//         validates the data used by the malformed cases below.
TEST(HydraSchemaRobustness, niInstanceValid)
{
    auto scene = MakeHighlightScene<Fvp::NiInstanceWhSi>(
        NativeInstanceScene(ValidInstanceSchema(), ValidNativeInstancerTopology()));
    const SdfPath highlightPath = kHighlightPrefix.AppendChild(TfToken("instance"))
                                      .AppendChild(TfToken("Highlight_"))
                                      .AppendChild(TfToken("prototype"));
    const auto highlightPaths = HighlightPaths(scene.whSi);
    EXPECT_NE(std::find(highlightPaths.begin(), highlightPaths.end(), highlightPath), highlightPaths.end());
    EXPECT_EQ(MatrixOf(scene.whSi, highlightPath), Translation(6.0));
}

// What: an instance schema without an instancer.
// Expect: no highlight.
TEST(HydraSchemaRobustness, niInstanceMissingInstancer)
{
    ExpectNoNativeInstanceHighlight(NativeInstanceScene(
        HdInstanceSchema::Builder().SetPrototypeIndex(Ds(0)).SetInstanceIndex(Ds(0)).Build(),
        ValidNativeInstancerTopology()));
}

// What: an instance schema without a prototype index.
// Expect: no highlight.
TEST(HydraSchemaRobustness, niInstanceMissingPrototypeIndex)
{
    ExpectNoNativeInstanceHighlight(NativeInstanceScene(
        HdInstanceSchema::Builder().SetInstancer(Ds(kNiInstancerPath)).SetInstanceIndex(Ds(0)).Build(),
        ValidNativeInstancerTopology()));
}

// What: an instancer topology without prototypes.
// Expect: no highlight.
TEST(HydraSchemaRobustness, niInstanceInstancerMissingPrototypes)
{
    ExpectNoNativeInstanceHighlight(NativeInstanceScene(
        ValidInstanceSchema(),
        HdInstancerTopologySchema::Builder()
            .SetInstanceLocations(Ds(VtArray<SdfPath> { kNiInstancePath }))
            .Build()));
}

// What: an instance whose prototype index is past the instancer's prototypes.
// Expect: no highlight.
TEST(HydraSchemaRobustness, niInstancePrototypeIndexOutOfRange)
{
    ExpectNoNativeInstanceHighlight(NativeInstanceScene(
        HdInstanceSchema::Builder()
            .SetInstancer(Ds(kNiInstancerPath))
            .SetPrototypeIndex(Ds(1000000))
            .SetInstanceIndex(Ds(0))
            .Build(),
        ValidNativeInstancerTopology()));
}

//------------------------------------------------------------------------------
// NiPrototypeWhSi and PiPrototypeWhSi
//------------------------------------------------------------------------------

namespace {

// A selected native prototype, /prototype, drawn by /instancer.
HdRetainedSceneIndex::AddedPrimEntries NativePrototypeScene(
    const HdContainerDataSourceHandle& prototypeInstancedBy,
    const HdDataSourceBaseHandle&      prototypeSelection,
    bool                               withPrototypeXform = true,
    bool                               withInstanceTransforms = true)
{
    std::vector<std::pair<TfToken, HdDataSourceBaseHandle>> prototypeEntries {
        { HdInstancedBySchema::GetSchemaToken(), prototypeInstancedBy },
        { HdSelectionsSchema::GetSchemaToken(), Vec({ prototypeSelection }) },
    };
    if (withPrototypeXform) {
        prototypeEntries.emplace_back(HdXformSchema::GetSchemaToken(), XformDs(1.0));
    }

    std::vector<std::pair<TfToken, HdDataSourceBaseHandle>> instancerEntries {
        { HdInstancerTopologySchema::GetSchemaToken(), ValidNativeInstancerTopology() },
    };
    if (withInstanceTransforms) {
        instancerEntries.emplace_back(
            HdPrimvarsSchema::GetSchemaToken(),
            Container({ { HdInstancerTokens->instanceTransforms,
                          HdPrimvarSchema::Builder()
                              .SetPrimvarValue(Ds(VtArray<GfMatrix4d> { Translation(5.0) }))
                              .Build() } }));
    }

    return {
        { kNiInstancerPath, HdPrimTypeTokens->instancer, Container(instancerEntries) },
        { kNiPrototypePath, HdPrimTypeTokens->mesh, Container(prototypeEntries) },
    };
}

HdContainerDataSourceHandle InstancedByNativeInstancer()
{
    return HdInstancedBySchema::Builder()
        .SetPaths(Ds(VtArray<SdfPath> { kNiInstancerPath }))
        .SetPrototypeRoots(Ds(VtArray<SdfPath> { kNiPrototypePath }))
        .Build();
}

HdDataSourceBaseHandle SelectionOfInstance(const VtIntArray& instanceIndices)
{
    return InstancesSelection(Vec({ InstanceIndices(kNiInstancerPath, 0, instanceIndices) }));
}

const SdfPath kNiPrototypeHighlightPath = kHighlightPrefix.AppendChild(TfToken("prototype"))
                                              .AppendChild(TfToken("Highlight_0"))
                                              .AppendChild(TfToken("prototype"));

// Returns the matrix of the prototype's highlight prim, after checking that the
// highlight exists.
GfMatrix4d NativePrototypeHighlightMatrix(const HdRetainedSceneIndex::AddedPrimEntries& prims)
{
    auto scene = MakeHighlightScene<Fvp::NiPrototypeWhSi>(prims);
    (void)TraverseAll(scene.whSi);
    HdSceneIndexPrim highlightPrim = scene.whSi->GetPrim(kNiPrototypeHighlightPath);
    EXPECT_TRUE(highlightPrim.dataSource);
    return MatrixOf(scene.whSi, kNiPrototypeHighlightPath);
}

void ExpectNoNativePrototypeHighlight(const HdContainerDataSourceHandle& prototypeInstancedBy)
{
    auto scene = MakeHighlightScene<Fvp::NiPrototypeWhSi>(
        NativePrototypeScene(prototypeInstancedBy, SelectionOfInstance({ 0 })));
    EXPECT_TRUE(HighlightPaths(scene.whSi).empty());
}

} // namespace

// What: a valid selected instance of a native prototype.
// Expect: the prototype highlight is transformed by the instance. This
//         validates the data used by the malformed cases below.
TEST(HydraSchemaRobustness, niPrototypeValid)
{
    EXPECT_EQ(
        NativePrototypeHighlightMatrix(
            NativePrototypeScene(InstancedByNativeInstancer(), SelectionOfInstance({ 0 }))),
        Translation(6.0));
}

// What: a prototype whose instancedBy has no paths.
// Expect: it is not considered a native prototype, so no highlight.
TEST(HydraSchemaRobustness, niPrototypeInstancedByMissingPaths)
{
    ExpectNoNativePrototypeHighlight(HdInstancedBySchema::Builder().Build());
}

// What: a prototype whose instancedBy paths are empty.
// Expect: it is not considered a native prototype, so no highlight.
TEST(HydraSchemaRobustness, niPrototypeInstancedByEmptyPaths)
{
    ExpectNoNativePrototypeHighlight(
        HdInstancedBySchema::Builder().SetPaths(Ds(VtArray<SdfPath>())).Build());
}

// What: a prototype selection without nested instance indices.
// Expect: the highlight keeps the prototype's own transform.
TEST(HydraSchemaRobustness, niPrototypeSelectionMissingNestedInstanceIndices)
{
    EXPECT_EQ(
        NativePrototypeHighlightMatrix(
            NativePrototypeScene(InstancedByNativeInstancer(), FullSelection())),
        Translation(1.0));
}

// What: a prototype selection whose instance indices are empty.
// Expect: the highlight keeps the prototype's own transform.
TEST(HydraSchemaRobustness, niPrototypeSelectionEmptyInstanceIndices)
{
    EXPECT_EQ(
        NativePrototypeHighlightMatrix(
            NativePrototypeScene(InstancedByNativeInstancer(), SelectionOfInstance({}))),
        Translation(1.0));
}

// What: a prototype selection whose instance index is past the instance transforms.
// Expect: the highlight keeps the prototype's own transform.
TEST(HydraSchemaRobustness, niPrototypeInstanceIndexOutOfRange)
{
    EXPECT_EQ(
        NativePrototypeHighlightMatrix(
            NativePrototypeScene(InstancedByNativeInstancer(), SelectionOfInstance({ 1000000 }))),
        Translation(1.0));
}

// What: an instancer without the instanceTransforms primvar.
// Expect: the highlight keeps the prototype's own transform.
TEST(HydraSchemaRobustness, niPrototypeInstancerMissingInstanceTransforms)
{
    EXPECT_EQ(
        NativePrototypeHighlightMatrix(NativePrototypeScene(
            InstancedByNativeInstancer(), SelectionOfInstance({ 0 }), true, false)),
        Translation(1.0));
}

// What: a prototype without a transform matrix.
// Expect: the prototype transform is taken as identity.
TEST(HydraSchemaRobustness, niPrototypeMissingMatrix)
{
    EXPECT_EQ(
        NativePrototypeHighlightMatrix(NativePrototypeScene(
            InstancedByNativeInstancer(), SelectionOfInstance({ 0 }), false, true)),
        Translation(5.0));
}

// What: a selected mesh whose instancedBy has no paths, or empty paths.
// Expect: it is not considered a point instance prototype, so no highlight.
TEST(HydraSchemaRobustness, piPrototypeInstancedByMissingOrEmptyPaths)
{
    for (const auto& instancedBy :
         { HdInstancedBySchema::Builder().Build(),
           HdInstancedBySchema::Builder().SetPaths(Ds(VtArray<SdfPath>())).Build() }) {
        auto scene = MakeHighlightScene<Fvp::PiPrototypeWhSi>(
            { { SdfPath("/prototype"),
                HdPrimTypeTokens->mesh,
                Container({
                    { HdInstancedBySchema::GetSchemaToken(), instancedBy },
                    { HdSelectionsSchema::GetSchemaToken(), Vec({ FullSelection() }) },
                }) } });
        EXPECT_TRUE(HighlightPaths(scene.whSi).empty());
    }
}

//------------------------------------------------------------------------------
// PiInstancerWhSi
//------------------------------------------------------------------------------

namespace {

const SdfPath kPiInstancerPath("/instancer");
const SdfPath kPiPrototypePath("/instancer/prototype");

// A point instancer with one instance of one prototype.
HdRetainedSceneIndex::AddedPrimEntries PointInstancerScene(
    const HdDataSourceBaseHandle&   selection,
    const HdVectorDataSourceHandle& topologyInstanceIndices,
    bool                            withMask)
{
    HdInstancerTopologySchema::Builder topology;
    topology.SetPrototypes(Ds(VtArray<SdfPath> { kPiPrototypePath }));
    topology.SetInstanceIndices(topologyInstanceIndices);
    if (withMask) {
        topology.SetMask(Ds(VtBoolArray()));
    }

    return {
        { kPiInstancerPath,
          HdPrimTypeTokens->instancer,
          Container({
              { HdInstancerTopologySchema::GetSchemaToken(), topology.Build() },
              { HdSelectionsSchema::GetSchemaToken(), Vec({ selection }) },
          }) },
        { kPiPrototypePath,
          HdPrimTypeTokens->mesh,
          Container({ { HdInstancedBySchema::GetSchemaToken(),
                        HdInstancedBySchema::Builder()
                            .SetPaths(Ds(VtArray<SdfPath> { kPiInstancerPath }))
                            .SetPrototypeRoots(Ds(VtArray<SdfPath> { kPiPrototypePath }))
                            .Build() } }) },
    };
}

HdVectorDataSourceHandle OneInstanceOfOnePrototype()
{
    return Vec({ Ds(VtIntArray { 0 }) });
}

} // namespace

// What: an instance selection on a point instancer whose topology has no mask.
// Expect: the lead highlight's mask shows only the selected instance.
TEST(HydraSchemaRobustness, piInstancerMissingMask)
{
    auto scene = MakeHighlightScene<Fvp::PiInstancerWhSi>(PointInstancerScene(
        InstancesSelection(Vec({ InstanceIndices(kPiInstancerPath, 0, { 0 }) })),
        OneInstanceOfOnePrototype(),
        false));
    (void)TraverseAll(scene.whSi);
    const SdfPath highlightInstancerPath = kHighlightPrefix.AppendChild(TfToken("instancer"))
                                               .AppendChild(TfToken("Highlight_Lead"))
                                               .AppendChild(TfToken("instancer"));
    HdSceneIndexPrim highlightInstancer = scene.whSi->GetPrim(highlightInstancerPath);
    const auto mask = Fvp::GetTypedValueOrDefault(
        HdInstancerTopologySchema::GetFromParent(highlightInstancer.dataSource).GetMask());
    EXPECT_EQ(mask, VtBoolArray({ true }));
}

// What: a selection whose nested instance indices has no elements.
// Expect: no crash, and no instance highlight.
TEST(HydraSchemaRobustness, piInstancerEmptyNestedInstanceIndices)
{
    auto scene = MakeHighlightScene<Fvp::PiInstancerWhSi>(
        PointInstancerScene(InstancesSelection(Vec({})), OneInstanceOfOnePrototype(), true));
    EXPECT_TRUE(HighlightPaths(scene.whSi).empty());
}

// What: a nested instance indices entry without instance indices.
// Expect: no crash, and no instance highlight.
TEST(HydraSchemaRobustness, piInstancerNestedEntryMissingInstanceIndices)
{
    auto scene = MakeHighlightScene<Fvp::PiInstancerWhSi>(PointInstancerScene(
        InstancesSelection(Vec({ HdInstanceIndicesSchema::Builder()
                                     .SetInstancer(Ds(kPiInstancerPath))
                                     .SetPrototypeIndex(Ds(0))
                                     .Build() })),
        OneInstanceOfOnePrototype(),
        true));
    EXPECT_TRUE(HighlightPaths(scene.whSi).empty());
}

// What: a fully selected point instancer whose topology instance indices has an
//       element of the wrong type.
// Expect: no crash; the element counts as no instances, and the instancer still
//         gets its highlight.
TEST(HydraSchemaRobustness, piInstancerTopologyInstanceIndicesWrongType)
{
    auto scene = MakeHighlightScene<Fvp::PiInstancerWhSi>(
        PointInstancerScene(FullSelection(), Vec({ Ds(0) }), true));
    EXPECT_FALSE(HighlightPaths(scene.whSi).empty());
}

//------------------------------------------------------------------------------
// IsolateSelectSceneIndex
//------------------------------------------------------------------------------

// What: isolate selecting a native instance whose instance schema has no instancer.
// Expect: no crash.
TEST(HydraSchemaRobustness, isolateSelectInstanceMissingInstancer)
{
    const SdfPath instancePath("/instance");
    auto input = HdRetainedSceneIndex::New();
    input->AddPrims({ { instancePath,
                        TfToken(),
                        Container({ { HdInstanceSchema::GetSchemaToken(),
                                      HdInstanceSchema::Builder()
                                          .SetPrototypeIndex(Ds(0))
                                          .SetInstanceIndex(Ds(0))
                                          .Build() } }) } });

    auto isolateSelectSi = Fvp::IsolateSelectSceneIndex::New("viewport", nullptr, input);
    auto isolateSelection = Fvp::Selection::New();
    isolateSelection->Add(Fvp::PrimSelection { instancePath });
    isolateSelectSi->SetViewport("viewport", isolateSelection);
    (void)TraverseAll(isolateSelectSi);
    LeakUnderCoverage({ input, isolateSelectSi });
}

// What: a point instancer excluded from the isolate selection, whose topology
//       instance indices has an element of the wrong type.
// Expect: no crash; the element counts as no instances.
TEST(HydraSchemaRobustness, isolateSelectInstanceIndicesWrongType)
{
    const SdfPath instancerPath("/instancer");
    auto input = HdRetainedSceneIndex::New();
    input->AddPrims({
        { instancerPath,
          HdPrimTypeTokens->instancer,
          Container({ { HdInstancerTopologySchema::GetSchemaToken(),
                        HdInstancerTopologySchema::Builder()
                            .SetInstanceIndices(Vec({ Ds(0), Ds(VtIntArray { 0, 1 }) }))
                            .Build() } }) },
        { SdfPath("/other"), HdPrimTypeTokens->mesh, Container({}) },
    });

    auto isolateSelection = Fvp::Selection::New();
    isolateSelection->Add(Fvp::PrimSelection { SdfPath("/other") });
    auto isolateSelectSi = Fvp::IsolateSelectSceneIndex::New("viewport", isolateSelection, input);
    HdSceneIndexPrim instancer = isolateSelectSi->GetPrim(instancerPath);
    const auto mask = Fvp::GetTypedValueOrDefault(
        HdInstancerTopologySchema::GetFromParent(instancer.dataSource).GetMask());
    EXPECT_EQ(mask, VtBoolArray(2, false));
    LeakUnderCoverage({ input, isolateSelectSi });
}
