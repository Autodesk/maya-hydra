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
// Unit tests for Fvp::TrimMeshForGeomSubset: trimming of mesh topology, points and normals
// to a faceSet geomSubset, including malformed topology. No Maya scene dependency.

#include <flowViewport/sceneIndex/wireframeHighlights/fvpBaseWhSi.h>

#if PXR_VERSION >= 2405

#include <pxr/base/gf/vec3f.h>
#include <pxr/imaging/hd/containerDataSourceEditor.h>
#include <pxr/imaging/hd/geomSubsetSchema.h>
#include <pxr/imaging/hd/meshSchema.h>
#include <pxr/imaging/hd/meshTopologySchema.h>
#include <pxr/imaging/hd/primvarSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>

#include <gtest/gtest.h>

#include <climits>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

const HdDataSourceLocator kFaceVertexCountsLocator
    = HdMeshTopologySchema::GetDefaultLocator().Append(HdMeshTopologySchemaTokens->faceVertexCounts);
const HdDataSourceLocator kFaceVertexIndicesLocator
    = HdMeshTopologySchema::GetDefaultLocator().Append(HdMeshTopologySchemaTokens->faceVertexIndices);
const HdDataSourceLocator kPointsValueLocator(
    HdPrimvarsSchemaTokens->primvars, HdPrimvarsSchemaTokens->points, HdPrimvarSchemaTokens->primvarValue);
const HdDataSourceLocator kNormalsValueLocator(
    HdPrimvarsSchemaTokens->primvars, HdPrimvarsSchemaTokens->normals, HdPrimvarSchemaTokens->primvarValue);
const HdDataSourceLocator kNormalsInterpolationLocator(
    HdPrimvarsSchemaTokens->primvars, HdPrimvarsSchemaTokens->normals, HdPrimvarSchemaTokens->interpolation);

// Two quads sharing an edge, over 6 points:
// 3 - 4 - 5
// | 0 | 1 |
// 0 - 1 - 2
const VtIntArray kCounts { 4, 4 };
const VtIntArray kIndices { 0, 1, 4, 3, 1, 2, 5, 4 };

VtArray<GfVec3f> MakeVec3fArray(size_t size)
{
    VtArray<GfVec3f> result(size);
    for (size_t i = 0; i < size; ++i) {
        result[i] = GfVec3f(static_cast<float>(i), 0.0f, 0.0f);
    }
    return result;
}

HdContainerDataSourceHandle MakeMesh(
    const VtIntArray&       counts,
    const VtIntArray&       indices,
    size_t                  numPoints,
    size_t                  numNormals = 0,
    const TfToken&          normalsInterpolation = HdPrimvarSchemaTokens->vertex)
{
    HdContainerDataSourceEditor editor;
    editor.Set(kFaceVertexCountsLocator, HdRetainedTypedSampledDataSource<VtIntArray>::New(counts));
    editor.Set(kFaceVertexIndicesLocator, HdRetainedTypedSampledDataSource<VtIntArray>::New(indices));
    editor.Set(kPointsValueLocator, HdRetainedTypedSampledDataSource<VtArray<GfVec3f>>::New(MakeVec3fArray(numPoints)));
    if (numNormals > 0) {
        editor.Set(kNormalsValueLocator, HdRetainedTypedSampledDataSource<VtArray<GfVec3f>>::New(MakeVec3fArray(numNormals)));
        editor.Set(kNormalsInterpolationLocator, HdRetainedTypedSampledDataSource<TfToken>::New(normalsInterpolation));
    }
    return editor.Finish();
}

HdContainerDataSourceHandle MakeFaceSet(const VtIntArray& faceIndices)
{
    HdContainerDataSourceHandle geomSubset = HdGeomSubsetSchema::BuildRetained(
        HdGeomSubsetSchema::BuildTypeDataSource(HdGeomSubsetSchemaTokens->typeFaceSet),
        HdRetainedTypedSampledDataSource<VtIntArray>::New(faceIndices));
#if HD_API_VERSION >= 71 // USD 24.08+
    return HdRetainedContainerDataSource::New(HdGeomSubsetSchema::GetSchemaToken(), geomSubset);
#else
    return geomSubset;
#endif
}

template <typename T>
T GetValue(const HdContainerDataSourceHandle& container, const HdDataSourceLocator& locator)
{
    auto dataSource = HdTypedSampledDataSource<T>::Cast(HdContainerDataSource::Get(container, locator));
    return dataSource ? dataSource->GetTypedValue(0) : T();
}

} // namespace

TEST(TrimMeshForGeomSubset, ValidSubsetTrims)
{
    const auto mesh = MakeMesh(kCounts, kIndices, 6);
    const auto result = Fvp::TrimMeshForGeomSubset(mesh, MakeFaceSet({ 0 }));
    ASSERT_NE(result, mesh);
    EXPECT_EQ(GetValue<VtIntArray>(result, kFaceVertexCountsLocator), VtIntArray({ 4 }));
    EXPECT_EQ(GetValue<VtIntArray>(result, kFaceVertexIndicesLocator), VtIntArray({ 0, 1, 4, 3 }));
    EXPECT_EQ(GetValue<VtArray<GfVec3f>>(result, kPointsValueLocator), MakeVec3fArray(5));
}

TEST(TrimMeshForGeomSubset, VertexIndexIntMaxRejected)
{
    const auto mesh = MakeMesh(kCounts, { 0, 1, INT_MAX, 3, 1, 2, 5, 4 }, 6);
    const auto result = Fvp::TrimMeshForGeomSubset(mesh, MakeFaceSet({ 0 }));
    EXPECT_EQ(result, mesh);
}

TEST(TrimMeshForGeomSubset, NegativeVertexIndexRejected)
{
    const auto mesh = MakeMesh(kCounts, { 0, 1, -5, 3, 1, 2, 5, 4 }, 6);
    const auto result = Fvp::TrimMeshForGeomSubset(mesh, MakeFaceSet({ 0 }));
    EXPECT_EQ(result, mesh);
}

TEST(TrimMeshForGeomSubset, VertexIndexBeyondPointsRejected)
{
    const auto mesh = MakeMesh(kCounts, { 0, 1, 100, 3, 1, 2, 5, 4 }, 6);
    const auto result = Fvp::TrimMeshForGeomSubset(mesh, MakeFaceSet({ 0 }));
    EXPECT_EQ(result, mesh);
}

TEST(TrimMeshForGeomSubset, FaceVaryingNormalsNotResized)
{
    const auto mesh = MakeMesh(kCounts, kIndices, 6, 8, HdPrimvarSchemaTokens->faceVarying);
    const auto result = Fvp::TrimMeshForGeomSubset(mesh, MakeFaceSet({ 0 }));
    ASSERT_NE(result, mesh);
    EXPECT_EQ(GetValue<VtArray<GfVec3f>>(result, kNormalsValueLocator), MakeVec3fArray(8));
}

TEST(TrimMeshForGeomSubset, VertexNormalsTrimmed)
{
    const auto mesh = MakeMesh(kCounts, kIndices, 6, 6, HdPrimvarSchemaTokens->vertex);
    const auto result = Fvp::TrimMeshForGeomSubset(mesh, MakeFaceSet({ 0 }));
    ASSERT_NE(result, mesh);
    EXPECT_EQ(GetValue<VtArray<GfVec3f>>(result, kNormalsValueLocator), MakeVec3fArray(5));
}

TEST(TrimMeshForGeomSubset, NormalsShorterThanPointsNotGrown)
{
    const auto mesh = MakeMesh(kCounts, kIndices, 6, 3, HdPrimvarSchemaTokens->vertex);
    const auto result = Fvp::TrimMeshForGeomSubset(mesh, MakeFaceSet({ 0 }));
    ASSERT_NE(result, mesh);
    EXPECT_EQ(GetValue<VtArray<GfVec3f>>(result, kNormalsValueLocator), MakeVec3fArray(3));
}

#endif // PXR_VERSION >= 2405
