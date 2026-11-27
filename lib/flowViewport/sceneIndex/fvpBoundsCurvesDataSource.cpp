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

#include "fvpBoundsCurvesDataSource.h"

#include "flowViewport/fvpPurposeRenderTagsForPasses.h"
#include "flowViewport/fvpUtils.h"

#include <pxr/base/tf/staticTokens.h>
#include <pxr/imaging/hd/basisCurvesSchema.h>
#include <pxr/imaging/hd/basisCurvesTopologySchema.h>
#include <pxr/imaging/hd/extentSchema.h>
#include <pxr/imaging/hd/instancedBySchema.h>
#include <pxr/imaging/hd/legacyDisplayStyleSchema.h>
#include <pxr/imaging/hd/primOriginSchema.h>
#include <pxr/imaging/hd/primvarsSchema.h>
#include <pxr/imaging/hd/purposeSchema.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/visibilitySchema.h>
#include <pxr/imaging/hd/xformSchema.h>

#include <cfloat>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

TfTokenVector _Concat(const TfTokenVector& a, const TfTokenVector& b)
{
    TfTokenVector result;
    result.reserve(a.size() + b.size());
    result.insert(result.end(), a.begin(), a.end());
    result.insert(result.end(), b.begin(), b.end());
    return result;
}

/// Base class for container data sources providing primvars.
///
/// Provides primvars common to bounding boxes display:
/// - displayColor (the wireframe color, only computed when read).
///
class _PrimvarsDataSource : public HdContainerDataSource
{
public:
    TfTokenVector GetNames() override { return { HdTokens->displayColor }; }

    HdDataSourceBaseHandle Get(const TfToken& name) override
    {
        if (name == HdTokens->displayColor) {
            const GfVec4f wireframeColor = _wireframeColorInterface->getWireframeColor(_colorPrimPath);
            return Fvp::PrimvarDataSource::New(
                HdRetainedTypedSampledDataSource<VtVec3fArray>::New(VtVec3fArray {
                    { wireframeColor[0], wireframeColor[1], wireframeColor[2] } }),
                HdPrimvarSchemaTokens->constant,
                HdPrimvarSchemaTokens->color);
        }
        return nullptr;
    }

protected:
    _PrimvarsDataSource(
        const HdContainerDataSourceHandle&                   primSource,
        const std::shared_ptr<Fvp::WireframeColorInterface>& wireframeColorInterface,
        const SdfPath&                                       colorPrimPath)
        : _primSource(primSource)
        , _wireframeColorInterface(wireframeColorInterface)
        , _colorPrimPath(colorPrimPath)
    {
    }

    HdContainerDataSourceHandle                   _primSource;
    std::shared_ptr<Fvp::WireframeColorInterface> _wireframeColorInterface;
    SdfPath                                       _colorPrimPath;
};

// For HdStorm: without this shading style, Storm lights curves and lines like surfaces, which
// adds ambient and specular terms and washes out the wireframe color. With it
// (HdStTokens->constantLighting), Storm draws them unlit, in the exact wireframe color.
// Other render delegates ignore it.
TF_DEFINE_PRIVATE_TOKENS(_tokens, (constantLighting));

/// Base class for prim data sources.
///
/// Provides:
/// - xform (from the given prim data source)
/// - purpose (secondary graphics)
/// - visibility (from the given prim data source)
/// - displayStyle (constant)
/// - instancedBy
/// - primOrigin (for selection picking to work on usd prims)
///
class _PrimDataSource : public HdContainerDataSource
{
public:
    TfTokenVector GetNames() override
    {
        return { HdXformSchemaTokens->xform,
                 HdPurposeSchemaTokens->purpose,
                 HdVisibilitySchemaTokens->visibility,
                 HdInstancedBySchemaTokens->instancedBy,
                 HdLegacyDisplayStyleSchemaTokens->displayStyle,
                 HdPrimOriginSchemaTokens->primOrigin };
    }

    HdDataSourceBaseHandle Get(const TfToken& name) override
    {
        if (name == HdXformSchemaTokens->xform || name == HdVisibilitySchemaTokens->visibility
            || name == HdInstancedBySchemaTokens->instancedBy
            || name == HdPrimOriginSchemaTokens->primOrigin) {
            if (_primSource) {
                return _primSource->Get(name);
            }
            return nullptr;
        }

        // Bounding boxes are drawn in the secondary graphics pass, whatever the display style.
        if (name == HdPurposeSchemaTokens->purpose) {
            static const HdDataSourceBaseHandle src
                = HdPurposeSchema::Builder()
                      .SetPurpose(HdRetainedTypedSampledDataSource<TfToken>::New(
                          Fvp::secondaryGraphicsRenderTagToken))
                      .Build();
            return src;
        }

        if (name == HdLegacyDisplayStyleSchemaTokens->displayStyle) {
            static const HdDataSourceBaseHandle src
                = HdLegacyDisplayStyleSchema::Builder()
                      .SetCullStyle(
                          HdRetainedTypedSampledDataSource<TfToken>::New(HdCullStyleTokens->nothing))
                      .SetShadingStyle(
                          HdRetainedTypedSampledDataSource<TfToken>::New(_tokens->constantLighting))
                      .Build();
            return src;
        }
        return nullptr;
    }

protected:
    _PrimDataSource(const HdContainerDataSourceHandle& primSource)
        : _primSource(primSource)
    {
    }

    HdContainerDataSourceHandle _primSource;
};

/// Data source for primvars:points:primvarValue
///
/// Computes 8 vertices of a box determined by extent of a given prim
/// data source.
///
class _BoundsPointsPrimvarValueDataSource final : public HdVec3fArrayDataSource
{
    inline static const GfVec3f _floatMaxVec3f { FLT_MAX };

public:
    HD_DECLARE_DATASOURCE(_BoundsPointsPrimvarValueDataSource);

    VtValue GetValue(Time shutterOffset) { return VtValue(GetTypedValue(shutterOffset)); }

    VtVec3fArray GetTypedValue(Time shutterOffset)
    {
        // Get extent from given prim source.
        HdExtentSchema extentSchema = HdExtentSchema::GetFromParent(_primSource);

        // Note: If the scene description doesn't provide the extents, Storm uses
        // the default constructed GfRange3d which is [FLT_MAX, -FLT_MAX],
        GfVec3f exts[2] = { GfVec3f(0.5f), GfVec3f(-0.5f) };
        if (HdVec3dDataSourceHandle src = extentSchema.GetMin()) {
            auto minExt = GfVec3f(src->GetTypedValue(shutterOffset));
            if (minExt != _floatMaxVec3f) {
                exts[0] = minExt;
            }
        }
        if (HdVec3dDataSourceHandle src = extentSchema.GetMax()) {
            auto maxExt = GfVec3f(src->GetTypedValue(shutterOffset));
            if (maxExt != -_floatMaxVec3f) {
                exts[1] = maxExt;
            }
        }

        /// Compute 8 points on box.
        VtVec3fArray pts(8);
        size_t       i = 0;
        for (size_t j0 = 0; j0 < 2; j0++) {
            for (size_t j1 = 0; j1 < 2; j1++) {
                for (size_t j2 = 0; j2 < 2; j2++) {
                    pts[i] = { exts[j0][0], exts[j1][1], exts[j2][2] };
                    ++i;
                }
            }
        }

        return pts;
    }

    bool GetContributingSampleTimesForInterval(
        Time               startTime,
        Time               endTime,
        std::vector<Time>* outSampleTimes)
    {
        HdExtentSchema extentSchema = HdExtentSchema::GetFromParent(_primSource);

        HdSampledDataSourceHandle srcs[] = { extentSchema.GetMin(), extentSchema.GetMax() };

        return HdGetMergedContributingSampleTimesForInterval(
            TfArraySize(srcs), srcs, startTime, endTime, outSampleTimes);
    }

private:
    _BoundsPointsPrimvarValueDataSource(const HdContainerDataSourceHandle& primSource)
        : _primSource(primSource)
    {
    }

    HdContainerDataSourceHandle _primSource;
};

/// Data source for primvars.
///
/// Provides (on top of the base class):
/// - points (using the above data source)
///
class _BoundsPrimvarsDataSource final : public _PrimvarsDataSource
{
public:
    HD_DECLARE_DATASOURCE(_BoundsPrimvarsDataSource)

    TfTokenVector GetNames() override
    {
        static const TfTokenVector result
            = _Concat(_PrimvarsDataSource::GetNames(), { HdPrimvarsSchemaTokens->points });
        return result;
    }

    HdDataSourceBaseHandle Get(const TfToken& name) override
    {
        if (name == HdPrimvarsSchemaTokens->points) {
            return Fvp::PrimvarDataSource::New(
                _BoundsPointsPrimvarValueDataSource::New(_primSource),
                HdPrimvarSchemaTokens->vertex,
                HdPrimvarSchemaTokens->point);
        }
        return _PrimvarsDataSource::Get(name);
    }

private:
    _BoundsPrimvarsDataSource(
        const HdContainerDataSourceHandle&                   primSource,
        const std::shared_ptr<Fvp::WireframeColorInterface>& wireframeColorInterface,
        const SdfPath&                                       colorPrimPath)
        : _PrimvarsDataSource(primSource, wireframeColorInterface, colorPrimPath)
    {
    }
};

HdContainerDataSourceHandle _ComputeBoundsTopology()
{
    // Segments: CCW bottom face starting at (-x, -y, -z)
    //           CCW top face starting at (-x, -y, z)
    //           CCW vertical edges, starting at (-x, -y)
    const VtIntArray curveIndices { /* bottom face */ 0, 4, 4, 6, 6, 2, 2, 0,
                                    /* top face */ 1,    5, 5, 7, 7, 3, 3, 1,
                                    /* edge pairs */ 0,  1, 4, 5, 6, 7, 2, 3 };
    const VtIntArray curveVertexCounts { static_cast<int>(curveIndices.size()) };

    return HdBasisCurvesTopologySchema::Builder()
        .SetCurveVertexCounts(HdRetainedTypedSampledDataSource<VtIntArray>::New(curveVertexCounts))
        .SetCurveIndices(HdRetainedTypedSampledDataSource<VtIntArray>::New(curveIndices))
        .SetBasis(HdRetainedTypedSampledDataSource<TfToken>::New(HdTokens->bezier))
        .SetType(HdRetainedTypedSampledDataSource<TfToken>::New(HdTokens->linear))
        .SetWrap(HdRetainedTypedSampledDataSource<TfToken>::New(HdTokens->segmented))
        .Build();
}

/// Prim data source.
///
/// Provides (on top of the base class):
/// - basisCurves (constant using above topology)
/// - primvars (using above data source)
/// - extent (from the original prim source)
///
class _BoundsPrimDataSource : public _PrimDataSource
{
public:
    HD_DECLARE_DATASOURCE(_BoundsPrimDataSource)

    TfTokenVector GetNames() override
    {
        static const TfTokenVector result = _Concat(
            _PrimDataSource::GetNames(),
            { HdBasisCurvesSchemaTokens->basisCurves,
              HdPrimvarsSchemaTokens->primvars,
              HdExtentSchemaTokens->extent });
        return result;
    }

    HdDataSourceBaseHandle Get(const TfToken& name) override
    {
        if (name == HdBasisCurvesSchemaTokens->basisCurves) {
            static const HdDataSourceBaseHandle basisCurvesSrc
                = HdBasisCurvesSchema::Builder().SetTopology(_ComputeBoundsTopology()).Build();
            return basisCurvesSrc;
        }
        if (name == HdPrimvarsSchemaTokens->primvars) {
            return _BoundsPrimvarsDataSource::New(_primSource, _wireframeColorInterface, _colorPrimPath);
        }
        if (name == HdExtentSchemaTokens->extent) {
            if (_primSource) {
                return _primSource->Get(name);
            }
            return nullptr;
        }

        return _PrimDataSource::Get(name);
    }

private:
    _BoundsPrimDataSource(
        const HdContainerDataSourceHandle&                   primSource,
        const std::shared_ptr<Fvp::WireframeColorInterface>& wireframeColorInterface,
        const SdfPath&                                       colorPrimPath)
        : _PrimDataSource(primSource)
        , _wireframeColorInterface(wireframeColorInterface)
        , _colorPrimPath(colorPrimPath)
    {
    }

    std::shared_ptr<Fvp::WireframeColorInterface> _wireframeColorInterface;
    SdfPath                                       _colorPrimPath;
};

} // namespace

namespace FVP_NS_DEF {

HdContainerDataSourceHandle CreateBoundsCurvesPrimDataSource(
    const HdContainerDataSourceHandle&              primSource,
    const std::shared_ptr<WireframeColorInterface>& wireframeColorInterface,
    const SdfPath&                                  colorPrimPath)
{
    return _BoundsPrimDataSource::New(primSource, wireframeColorInterface, colorPrimPath);
}

const HdDataSourceLocator& GetBoundsCurvesPointsLocator()
{
    static const HdDataSourceLocator locator
        = HdPrimvarsSchema::GetPointsLocator().Append(HdPrimvarSchemaTokens->primvarValue);
    return locator;
}

} // namespace FVP_NS_DEF
