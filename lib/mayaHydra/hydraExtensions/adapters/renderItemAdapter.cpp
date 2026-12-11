//
// Copyright 2023 Autodesk, Inc. All rights reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//   http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//

#include "renderItemAdapter.h"

#include <mayaHydraLib/adapters/adapterDebugCodes.h>
#include <mayaHydraLib/adapters/adapterRegistry.h>
#include <mayaHydraLib/adapters/mayaAttrs.h>
#include <mayaHydraLib/adapters/tokens.h>
#include <mayaHydraLib/adapters/renderItemTopologyUtil.h>
#include <mayaHydraLib/sceneIndex/mayaHydraSceneIndex.h>
#include <mayaHydraLib/mayaUtils.h>
#include <mayaHydraLib/profilingUtils.h>

#include <pxr/base/tf/registryManager.h>
#include <pxr/base/tf/getenv.h>
#include <pxr/base/tf/type.h>
#include <pxr/imaging/hd/tokens.h>
#include <pxr/usd/usdGeom/tokens.h>

#include <maya/MAnimControl.h>
#include <maya/MDGContextGuard.h>
#include <maya/MFn.h>
#include <maya/MFnDagNode.h>
#include <maya/MNodeMessage.h>

#include <algorithm>
#include <cstring>

PXR_NAMESPACE_OPEN_SCOPE
// Bring the MayaHydra namespace into scope.
// The following code currently lives inside the pxr namespace, but it would make more sense to 
// have it inside the MayaHydra namespace. This using statement allows us to use MayaHydra symbols
// from within the pxr namespace as if we were in the MayaHydra namespace.
// Remove this once the code has been moved to the MayaHydra namespace.
using namespace MayaHydra;

namespace {

unsigned int
_GetPositionVertexCount(MGeometry* geom, int vertexBufferCount)
{
    if (!geom || vertexBufferCount <= 0) {
        return 0;
    }
    for (int vbIdx = 0; vbIdx < vertexBufferCount; ++vbIdx) {
        MVertexBuffer* mvb = geom->vertexBuffer(vbIdx);
        if (!mvb) {
            continue;
        }
        if (mvb->descriptor().semantic() == MGeometry::Semantic::kPosition) {
            return mvb->vertexCount();
        }
    }
    return 0;
}

// Copies the first `count` elements of a float vertex stream into `out`, keeping only the
// first VecT::dimension components of each element. The stream layout is dictated by the
// shader's geometry requirements, so it may carry more components than Hydra expects
// (e.g. 4-component tangents with the bitangent sign in w), and may be interleaved or padded.
template <typename VecT>
void
_CopyFloatStream(MVertexBuffer* mvb, size_t count, VtArray<VecT>& out)
{
    out.clear();
    if (count == 0) {
        return;
    }
    const MVertexBufferDescriptor& desc = mvb->descriptor();
    constexpr int numComponents = static_cast<int>(VecT::dimension);
    if (desc.dataType() != MGeometry::kFloat || desc.dimension() < numComponents
        || desc.offset() < 0 || desc.stride() < 0
        || (desc.stride() > 0 && desc.stride() < numComponents)) {
        return;
    }
    // offset() and stride() are counted in dataType units, not bytes. A zero stride means
    // tightly packed. The MVertexBufferDescriptor docs only guarantee them inside
    // MPxShaderOverride::draw(), but VP2 fills them for the render item geometry handed to us,
    // and the GPU sharing path publishes the same values as the layout consumers bind with
    // (_GetExtLayout in gpuRenderItemAdapter.cpp). map() is taken to return the start of the
    // buffer, as the GPU path's byteOffset assumes, so the offset is applied here. A negative
    // value is rejected above.
    const size_t offset = static_cast<size_t>(desc.offset());
    const size_t stride = static_cast<size_t>(desc.stride() > 0 ? desc.stride() : desc.dimension());
    const auto* data = static_cast<const float*>(mvb->map());
    if (TF_VERIFY(data)) {
        data += offset;
        if (stride == static_cast<size_t>(numComponents)) {
            const auto* elements = reinterpret_cast<const VecT*>(data);
            out.assign(elements, elements + count);
        } else {
            out.resize(count);
            for (size_t i = 0; i < count; ++i) {
                out[i] = VecT(data + i * stride);
            }
        }
    }
    mvb->unmap();
}

void
_EmitRenderItemTopologyDirtyLocators(
    Fvp::DirtyNotifier& notifier,
    MHWRender::MGeometry::Primitive primitive)
{
    switch (primitive) {
    case MHWRender::MGeometry::Primitive::kTriangles:
    case MHWRender::MGeometry::Primitive::kTriangleStrip:
        notifier.dirtyMeshTopology();
        break;
    case MHWRender::MGeometry::Primitive::kLines:
    case MHWRender::MGeometry::Primitive::kLineStrip:
        notifier.dirtyBasisCurvesTopology();
        break;
    default:
        break;
    }
}

} // namespace

/*
 * MayaHydraRenderItemAdapter is used to translate from a render item to hydra.
 * This is where we translate from Maya shapes (such as meshes) to hydra using their vertex and
 * index buffers, look for "MVertexBuffer" and "MIndexBuffer" in this file to get more information.
 */
MayaHydraRenderItemAdapter::MayaHydraRenderItemAdapter(
    const MDagPath&       dagPath,
    const SdfPath&        slowId,
    int                   fastId,
    MayaHydraSceneIndex*  mayaHydraSceneIndex,
    const MRenderItem&    ri,
    TfToken              purposeRenderTag)
    : MayaHydraAdapter(dagPath.node(), slowId, mayaHydraSceneIndex)
    , _dagPath(dagPath)
    , _primitive(ri.primitive())
    , _name(ri.name())
    , _fastId(fastId)
    , _purposeRenderTag(purposeRenderTag)
#ifdef MAYA_HAS_RENDER_ITEM_CULL_MODE_API
    , _cullMode(ri.cullMode())
#endif
{
    // Maya builds the image plane as a fixed quad in the XY plane, with a +Z normal.
    const bool isTriangles = _primitive == MHWRender::MGeometry::Primitive::kTriangles
        || _primitive == MHWRender::MGeometry::Primitive::kTriangleStrip;
    if (isTriangles && dagPath.node().hasFn(MFn::kImagePlane)) {
        _constantNormal = GfVec3f(0.0f, 0.0f, 1.0f);
    }
}

MayaHydraRenderItemAdapter::~MayaHydraRenderItemAdapter() { _RemoveRprim(); }

void MayaHydraRenderItemAdapter::Populate()
{
    _InsertRprim(this);
}

TfToken MayaHydraRenderItemAdapter::GetRenderTag() const
{
    return _purposeRenderTag;
}

void MayaHydraRenderItemAdapter::UpdateTransform(const MRenderItem& ri)
{
    MMatrix matrix;
    if (ri.getMatrix(matrix) == MStatus::kSuccess) {
        // Velocity mode: keys derived when read, from the matrix history; no DG
        // evaluation here. See GetOpenTransform.
        if (UseVelocityMotionSamples()) {
            _SetTransform(GetGfMatrixFromMaya(matrix));
            return;
        }

        const GfMatrix4d centre = GetGfMatrixFromMaya(matrix);

        // Motion samples off - the default: all keys are the centre, and the DAG
        // is not touched. Checked HERE, before building the DAG path and its
        // inclusive matrix, which were otherwise computed on every matrix change
        // only to be discarded by _QueueShutterCapture.
        if (!GetMayaHydraSceneIndex()->GetParams().motionSamplesEnabled()) {
            _QueueShutterCapture(centre, MDagPath(), centre);
            return;
        }

        // Evaluate mode. MRenderItem::getMatrix() is a Viewport 2.0 snapshot of the
        // current frame and does not re-evaluate under MDGContextGuard, so the
        // source DAG node's world transform is what is sampled, and its deltas
        // are applied to the item's matrix. Sampled in a batch - see
        // CaptureShutterSample.
        MDagPath dag = ri.sourceDagPath();
        if (!dag.isValid()) {
            dag = _dagPath;
        }
        _QueueShutterCapture(
            centre, dag, dag.isValid() ? GetGfMatrixFromMaya(dag.inclusiveMatrix()) : centre);
    }
}

void MayaHydraRenderItemAdapter::_QueueShutterCapture(
    const GfMatrix4d& centre,
    const MDagPath&   dag,
    const GfMatrix4d& centreDag)
{
    // All three keys equal until captured: "no motion", never a stale span.
    _transform[0] = centre;
    _transform[1] = centre;
    _transform[2] = centre;
    _shutterCapturePending = false;
    if (!GetMayaHydraSceneIndex()->GetParams().motionSamplesEnabled() || !dag.isValid()) {
        return;
    }
    _shutterDag            = dag;
    _shutterCentreDagInv   = centreDag.GetInverse();
    _shutterCapturePending = true;
}

void MayaHydraRenderItemAdapter::CaptureShutterSample(bool open)
{
    if (!_shutterCapturePending || !_shutterDag.isValid()) {
        return;
    }
    // Called inside the batch's MDGContextGuard for this shutter time.
    const GfMatrix4d keyDag = GetGfMatrixFromMaya(_shutterDag.inclusiveMatrix());
    _transform[open ? 2 : 1] = _transform[0] * _shutterCentreDagInv * keyDag;
}

bool MayaHydraRenderItemAdapter::UseVelocityMotionSamples()
{
    static const bool velocity = TfGetenv("MAYAHYDRA_MOTION_SAMPLING_MODE") == "velocity";
    return velocity;
}

void MayaHydraRenderItemAdapter::_SetTransform(const GfMatrix4d& matrix)
{
    // The outgoing matrix becomes the previous frame's when a new frame brings
    // a new one. Nothing is kept, and the clock is not even read, with motion
    // samples off.
    if (GetMayaHydraSceneIndex()->GetParams().motionSamplesEnabled()) {
        const double now = GetMayaHydraSceneIndex()->GetCurrentFrame();
        if (now != _xformFrame) {
            _prevTransform    = _transform[0];
            _prevXformFrame   = _xformFrame;
            _hasPrevTransform = _xformValid;
        }
        _xformFrame = now;
    } else {
        _hasPrevTransform = false;
    }

    // All three stored keys equal ("no motion"); _ShutterTransform derives the
    // shutter keys. An open key left at its identity initialiser once blurred
    // objects along a streak from the world origin.
    _transform[0] = matrix;
    _transform[1] = matrix;
    _transform[2] = matrix;
    _xformValid   = true;
}

GfMatrix4d MayaHydraRenderItemAdapter::_ShutterTransform(bool open) const
{
    const GfMatrix4d&    centre     = _transform[0];
    MayaHydraSceneIndex* sceneIndex = GetMayaHydraSceneIndex();
    if (!_hasPrevTransform || !sceneIndex || !sceneIndex->GetParams().motionSamplesEnabled()) {
        return centre;
    }
    // This frame's matrix, and a small forward step from the previous one: the
    // first frame, a scrub or a jump would turn the gap into a bogus velocity.
    // dF scales it to per-frame, so playback stepping several frames still
    // blurs by the right amount.
    // The frame from the scene index, not MAnimControl: this runs during Hydra
    // sync, on Storm's worker threads.
    const double dF = _xformFrame - _prevXformFrame;
    if (sceneIndex->GetCurrentFrame() != _xformFrame || !(dF > 1e-4 && dF <= 4.0 + 1e-4)) {
        return centre;
    }
    const GfInterval shutter = sceneIndex->GetCurrentTimeSamplingInterval();
    const double     offset  = open ? shutter.GetMin() : shutter.GetMax();

    // Linear in the matrix entries: exact for translation, a close
    // approximation for the small per-frame rotations motion blur spans.
    GfMatrix4d velocityPerFrame = centre - _prevTransform;
    velocityPerFrame *= (1.0 / dF);
    GfMatrix4d key = velocityPerFrame;
    key *= offset;
    key += centre;
    return key;
}

bool MayaHydraRenderItemAdapter::PublishedVelocityAt(double frame) const
{
    // Evaluate mode publishes real shutter keys, not a velocity: nothing to
    // retract. _hasPrevTransform is only set by a matrix change on a new frame.
    return UseVelocityMotionSamples() && _hasPrevTransform && _xformFrame == frame;
}

void MayaHydraRenderItemAdapter::DirtyStaleVelocity()
{
    MayaHydra::DirtyNotifier(this).dirtyTransform();
}

bool MayaHydraRenderItemAdapter::IsSupported() const
{
    switch (_primitive) {
    case MHWRender::MGeometry::Primitive::kTriangles:
    case MHWRender::MGeometry::Primitive::kTriangleStrip:
        return GetMayaHydraSceneIndex()->IsRprimTypeSupported(HdPrimTypeTokens->mesh);
    case MHWRender::MGeometry::Primitive::kLines:
    case MHWRender::MGeometry::Primitive::kLineStrip:
        return GetMayaHydraSceneIndex()->IsRprimTypeSupported(HdPrimTypeTokens->basisCurves);
    case MHWRender::MGeometry::Primitive::kPoints:
        return GetMayaHydraSceneIndex()->IsRprimTypeSupported(HdPrimTypeTokens->points);
    default: return false;
    }
}

void MayaHydraRenderItemAdapter::_InsertRprim(MayaHydraAdapter* adapter)
{
    switch (GetPrimitive()) {
    case MHWRender::MGeometry::Primitive::kTriangles:
    case MHWRender::MGeometry::Primitive::kTriangleStrip:
        GetMayaHydraSceneIndex()->InsertPrim(adapter, HdPrimTypeTokens->mesh, GetID());
        break;
    case MHWRender::MGeometry::Primitive::kLines:
    case MHWRender::MGeometry::Primitive::kLineStrip:
        GetMayaHydraSceneIndex()->InsertPrim(adapter, HdPrimTypeTokens->basisCurves, GetID());
        break;
    case MHWRender::MGeometry::Primitive::kPoints:
        GetMayaHydraSceneIndex()->InsertPrim(adapter, HdPrimTypeTokens->points, GetID());
        break;
    default:
        TF_RUNTIME_ERROR(
            "Unsupported render item primitive %d for item '%s' (prim '%s', id '%s').",
            static_cast<int>(GetPrimitive()),
            _name.asChar(),
            _dagPath.fullPathName().asChar(),
            GetID().GetText());
        break;
    }
    _isPopulated = true;
}

void MayaHydraRenderItemAdapter::_RemoveRprim()
{
    GetMayaHydraSceneIndex()->RemovePrim(GetID());
    _isPopulated = false;
}

void MayaHydraRenderItemAdapter::_ReinsertRprim()
{
    if (!_isPopulated) {
        return;
    }
    _RemoveRprim();
    _InsertRprim(this);
}

// We receive in that function the changes made in the Maya viewport between the last frame rendered
// and the current frame
void MayaHydraRenderItemAdapter::UpdateFromDelta(const UpdateFromDeltaData& data)
{
    MH_PROFILE_FUNCTION();

    if (_primitive != MHWRender::MGeometry::Primitive::kTriangles
        && _primitive != MHWRender::MGeometry::Primitive::kTriangleStrip
        && _primitive != MHWRender::MGeometry::Primitive::kLines
        && _primitive != MHWRender::MGeometry::Primitive::kLineStrip) {
        return;
    }

    // when positionsHaveBeenReset is true we need to recompute the geometry and topology as our
    // data has been cleared
    const bool positionsHaveBeenReset = _StoredStreamCount(UsdGeomTokens->points) == 0;
    using MVS = MDataServerOperation::MViewportScene;
    // const bool isNew = flags & MViewportScene::MVS_new;  //not used yet
    const bool visible          = data._flags & MVS::MVS_visible;
    const bool matrixChanged    = data._flags & MVS::MVS_changedMatrix;
          bool geomChanged      = (data._flags & MVS::MVS_changedGeometry) || positionsHaveBeenReset;//Non const as we may modify it later => Temp workaround for a bug in Maya MAYA-134200
    const bool topoChanged      = (data._flags & MVS::MVS_changedTopo) || positionsHaveBeenReset;
    const bool visibChanged     = data._flags & MVS::MVS_changedVisibility;
    const bool effectChanged    = data._flags & MVS::MVS_changedEffect;

    // Dirty notification policy for this function — see
    // doc/render_delegate_topology_vs_deformation.md for the full contract.
    //   Granularity: emit one locator per changed datum; never use the broad primvars locator
    //     for geometry edits — that would re-pull unchanged data in the render delegate.
    //   Topology: on genuine connectivity change emit topology locators only
    //     (mesh/topology or basisCurves/topology via _EmitRenderItemTopologyDirtyLocators).
    //     When Maya also sets MVS_changedGeometry alongside MVS_changedTopo, the separate
    //     geomChanged path may dirty granular primvars (points/st/tangents and optionally normals).
    //     The broad primvars locator is NOT emitted on the topology path — it would subsume
    //     granular locators and defeat the useMayaNormals skip.
    //     Topology locators are suppressed when Maya sets MVS_changedTopo alongside
    //     MVS_changedGeometry but both vertex count and index connectivity are unchanged
    //     (deformation-only). When connectivity changes with the same vertex count, topology
    //     locators are still emitted — but only when Maya set MVS_changedTopo, because the index
    //     buffer is not read on the geometry-only path (see the Indices block below). Detecting
    //     connectivity edits therefore relies on that flag, which Maya sets for genuine ones.
    //   Extent: dirty only when the bounding box actually changes. Maya has no bbox-changed
    //     flag, so we diff the freshly-read bbox against the stored _bounds before overwriting.
    //     Checked in the geomChanged||topoChanged block (before the vertex-count workaround below),
    //     separately from the per-primvar dirty block — this is intentional, not an oversight.
    //   Normals: skip dirtyNormals() when useMayaNormals is false — Hydra generates
    //     normals itself in that mode and a redundant notification would cause unnecessary work.
    //     The guard applies on the geomChanged path where granular primvar locators are emitted.
    //
    // Construct the notifier AFTER the early-exit guard above so an early return always leaves
    // the notifier empty on an early return.
    MayaHydra::DirtyNotifier notifier(this);

#ifdef MAYA_HAS_RENDER_ITEM_CULL_MODE_API
    MRenderItem::CullMode cullMode = data._ri.cullMode();
    if (cullMode != _cullMode) {
        //  MRenderItem uses CullNone to denote doubleSided
        if (IsDoubleSided(_cullMode) || IsDoubleSided(cullMode)) {
            notifier.dirtyDoubleSided();
        }
        notifier.dirtyCullStyle();
        _cullMode = cullMode;
    }
#endif

    if (data._wireframeColorDirty) {
        // Constant-interpolation displayColor (no vertex color set present on this render item).
        notifier.dirtyDisplayColor();
    }

    const bool hideOnPlayback = data._ri.isHideOnPlayback();
    if (hideOnPlayback != _isHideOnPlayback) {
        _isHideOnPlayback = hideOnPlayback;
        notifier.dirtyVisibility();
    }

    if (visibChanged) {
        _visible = visible;
        notifier.dirtyVisibility();
    }

    if (effectChanged) {
        notifier.dirtyMaterialBinding();
    }
    if (matrixChanged) {
        notifier.dirtyTransform();
    }
    // Hoisted so it is in scope for both the topology dirty block and the per-primvar
    // geomChanged block below. The static ensures the env var is read only once.
    static const bool useMayaNormals = MayaHydraSceneIndex::useMayaNormals();

    _BeginGeometryUpdate(geomChanged, topoChanged);

    // Extent is checked here, under geomChanged||topoChanged, so it is always evaluated when
    // positions or topology change — including the geomChanged case. The old code always dirtied
    // extent on geomChanged; the new code diffs the actual bbox first and only emits dirtyExtent()
    // when the value changed. This is intentional: if vertices moved without changing the bbox
    // (e.g. internal vertices shuffled), there is nothing for the render delegate to re-read.
    MGeometry* geom = nullptr;
    if (geomChanged || topoChanged) {
        geom = data._ri.geometry();
        auto bbox = data._ri.boundingBox();
        const MPoint& min = bbox.min();
        const MPoint& max = bbox.max();
        const GfRange3d newRange
            = _ResolveBounds(GfRange3d({ min.x, min.y, min.z }, { max.x, max.y, max.z }));
        if (newRange != _bounds.GetRange()) {
            notifier.dirtyExtent();
            _bounds.SetRange(newRange);
        }
        // Apply the world matrix
        MMatrix matrix;
        data._ri.getMatrix(matrix);
        _bounds.SetMatrix(GetGfMatrixFromMaya(matrix));
    }
    VtIntArray vertexIndices;
    VtIntArray vertexCounts;
        
    const int vertexBuffercount = geom ? geom->vertexBufferCount() : 0;
    const size_t storedPositionCountBeforeUpdate = _StoredStreamCount(UsdGeomTokens->points);
    const bool hadPositionsBeforeUpdate = storedPositionCountBeforeUpdate > 0;

    //Temp workaround for a bug in Maya MAYA-134200
    if ((!geomChanged && topoChanged) && vertexBuffercount) { 
        //With face components selection, we have topoChanged which is true but geomChanged is false, but this is wrong, the number of vertices may have changed.
        //We want to check here if we also need to update the geometry if the number of vertices is different from what is stored already
        for (int vbIdx = 0; (vbIdx < vertexBuffercount) && (!geomChanged); vbIdx++) {
            MVertexBuffer* mvb = geom->vertexBuffer(vbIdx);
            if (!mvb) {
                continue;
            }

            const MVertexBufferDescriptor& desc = mvb->descriptor();
            const auto                     semantic = desc.semantic();
            switch (semantic) {
            case MGeometry::Semantic::kPosition: {
                // Vertices
                MVertexBuffer*     verts = mvb;
                const unsigned int originalVertexCount = verts->vertexCount();
                const size_t storedVertexCount = _StoredStreamCount(UsdGeomTokens->points);
                if (storedVertexCount != originalVertexCount) {//Is it different ?
                    geomChanged = true;//this will stop the loop
                }
            } break;
            default: break;
            }
        }
    }

    // Per-stream dirty decisions, emitted after the geometry loop once the data
    // has actually been read (a dirty without a corresponding data update would
    // be a false promise to the render delegate).
    // (Vertex colors: add a flag here once the kColor read in _ReadVertexStream is wired in.)
    _StreamDirty dirty;

    // The semantics this geometry supplies, scanned once for the stream reads and for the end of
    // the update. Only meaningful when the geometry was fetched (geomChanged || topoChanged).
    // "present" is what VP2 actually supplied and stays const: _EndGeometryUpdate needs it so the
    // GPU adapter still withdraws a shared normals buffer that VP2 dropped. This one should be
    // used whenever the question is : "does the **incoming VP2** item have X stream".
    const StreamPresence present = _GetStreamPresence(geom, vertexBuffercount);
    // "published" is what this item will publish: present plus any synthesized streams. This one
    // should be used whenever the question is : "does the **outgoing Hydra** item have X stream".
    StreamPresence published = present;

    const bool isMesh = GetPrimitive() == MGeometry::Primitive::kTriangles
        || GetPrimitive() == MGeometry::Primitive::kTriangleStrip;

    // Presence is only known when the geometry was fetched: on any other update "present" is
    // empty, and must neither count as every stream disappearing nor reset what the last fetch saw.
    bool texcoordStreamsAppeared = false;
    bool texcoordStreamsDisappeared = false;
    if (geom) {
        texcoordStreamsAppeared = (present.texcoordStreams & ~_texcoordStreamBits) != 0;
        texcoordStreamsDisappeared = (_texcoordStreamBits & ~present.texcoordStreams) != 0;
        _texcoordStreamBits = present.texcoordStreams;
    }

    // Synthesized normals were not read from VP2, so for this purpose the real normals have not
    // been read yet and a real stream replacing them is picked up.
    const bool normalsStreamWasRead
        = _StoredStreamCount(UsdGeomTokens->normals) > 0 && !_normalsSynthesized;
    const bool streamAppeared
        = (isMesh && texcoordStreamsAppeared)
        || (isMesh && present.tangents
            && _StoredStreamCount(MayaHydraAdapterTokens->tangents) == 0)
        || (useMayaNormals && present.normals && !normalsStreamWasRead);

    // If VP2 has no normals stream, publish a constant normal when we have one. We set
    // "published.normals = true;" here so that any _ReadVertexStream afterwards
    // computes hydraOwnsNormals correctly in gpuRenderItemAdapter.cpp.
    const bool synthesizeNormals
        = geom && isMesh && useMayaNormals && present.positions && !present.normals && _ConstantNormal();
    if (synthesizeNormals) {
        published.normals = true;
    }

    // VP2 only supplies the streams the current shader requests, and a shader change can arrive
    // as a topology-only update: read the streams then too when one appeared, otherwise it stays
    // unadvertised until the next geometry change. Not on every topology-only update, which face
    // component selection also raises, as nothing else needs re-reading there.
    if ((geomChanged || (topoChanged && streamAppeared)) && vertexBuffercount) {
        //vertexBuffercount > 0 means geom is non null
        for (int vbIdx = 0; vbIdx < vertexBuffercount; vbIdx++) {
            MVertexBuffer* mvb = geom->vertexBuffer(vbIdx);
            if ( ! mvb) {
                continue;
            }
            _ReadVertexStream(mvb, topoChanged, useMayaNormals, published, dirty);
        }
    }

    // Synthesized normals: one constant value per shared point. The values never change, so only
    // a change of the point count dirties them. If or when VP2 supplies a real stream, _normals
    // is overwritten above and the synthesized flag drops.
    if (synthesizeNormals) {
        const size_t pointCount = _StoredStreamCount(UsdGeomTokens->points);
        const size_t normalsCount = _StoredStreamCount(UsdGeomTokens->normals);
        if (pointCount > 0 && (!_normalsSynthesized || normalsCount != pointCount)) {
            _normals = VtVec3fArray(pointCount, *_ConstantNormal());
            _normalsSynthesized = true;
            dirty.normals = true;
        }
    }
    else if (geom) {
        // Reset only when the geometry was fetched: otherwise normals presence/absence is unknown
        // and the flag stands.
        _normalsSynthesized = false;
    }

    // The reverse of streamAppeared above, as the adapter outlives shader reassignments: drop
    // the CPU copy of a stream the geometry no longer supplies, otherwise it stays advertised
    // with stale values. Uses "published" so synthesized normals are kept; the GPU withdraw in
    // _EndGeometryUpdate uses "present" (what VP2 actually supplied).
    if (geom) {
        const auto clearAbsent = [](bool isPresent, auto& values, bool& streamDirty) {
            if (!isPresent && !values.empty()) {
                values.clear();
                streamDirty = true;
            }
        };
        clearAbsent(published.normals, _normals, dirty.normals);
        clearAbsent(published.tangents, _tangents, dirty.tangents);
        if (texcoordStreamsDisappeared)
        {
            _ClearAbsentTexcoordStreams(geom, vertexBuffercount, dirty);
        }
    }

    _EndGeometryUpdate(present, geomChanged, topoChanged, useMayaNormals, dirty);

    if (dirty.positions) {
        notifier.dirtyPoints();
    }
    if (dirty.uvs) {
        notifier.dirtyUVs();
    }
    if (dirty.tangents) {
        notifier.dirtyTangents();
    }
    if (dirty.normals) {
        notifier.dirtyNormals();
    }
    for (const TfToken& name : dirty.customPrimvars) {
        notifier.dirtyPrimvar(name);
    }

    // Indices
    // Line strips do not make use of the index buffer, so we can skip this block.
    // See "Line strips indices are implicitly defined" comment.
    // Gated on topoChanged, never on geomChanged alone: mapping the index buffer, scanning it for
    // the highest referenced index and copying it into a VtIntArray on every deformation frame is
    // the HYDRA-2417 playback regression. Deformation leaves connectivity untouched, so on those
    // frames there is nothing here to recompute.
    if (topoChanged && vertexBuffercount
        && GetPrimitive() != MHWRender::MGeometry::Primitive::kLineStrip) {
        // Assume first stream contains the positions.
        MIndexBuffer* indices = geom->indexBuffer(0);
        if (indices) {
            int indexCount = indices->size();
            int* indicesData = (int*)indices->map();
            // USD spamming the "topology references only upto element" message is super
            // slow.  Scanning the index array to look for an incompletely used vertex
            // buffer is innefficient, but it's better than the spammy warning. Cause of
            // the incompletely used vertex buffer is unclear.  Maya scene data just is
            // that way sometimes.
            int maxIndex = 0;
            for (int i = 0; i < indexCount; i++) {
                if (indicesData[i] > maxIndex) {
                    maxIndex = indicesData[i];
                }
            }

            vertexIndices.assign(indicesData, indicesData + indexCount);

            if (maxIndex < (int64_t)_positions.size() - 1) {
                _positions.resize(maxIndex + 1);
            }
            const size_t numNormals = _normals.size();
            if (numNormals > 0 && (maxIndex < (int64_t)numNormals - 1)) {
                _normals.resize(maxIndex + 1);
            }
            const size_t numUvs = _uvs.size();
            if (numUvs > 0 && (maxIndex < (int64_t)numUvs - 1)) {
                _uvs.resize(maxIndex + 1);
            }
            const size_t numTangents = _tangents.size();
            if (numTangents > 0 && (maxIndex < (int64_t)numTangents - 1)) {
                _tangents.resize(maxIndex + 1);
            }
            for (auto& entry : _customStreams) {
                std::visit(
                    [maxIndex](auto& values) {
                        const size_t numValues = values.size();
                        if (numValues > 0 && (maxIndex < (int64_t)numValues - 1)) {
                            values.resize(maxIndex + 1);
                        }
                    },
                    entry.second);
            }

            switch (GetPrimitive()) {
            case MHWRender::MGeometry::Primitive::kTriangles:
                vertexCounts.resize(indexCount / 3);
                vertexCounts.assign(indexCount / 3, 3);
                break;
            case MHWRender::MGeometry::Primitive::kTriangleStrip: {
                // Convert triangle strip indices to individual triangles.
                // For N strip indices we get N-2 triangles, with alternating
                // winding to maintain consistent face orientation.
                if (indexCount >= 3) {
                    const int numTriangles = indexCount - 2;
                    vertexCounts.assign(numTriangles, 3);
                    VtIntArray expandedIndices;
                    expandedIndices.reserve(numTriangles * 3);
                    for (int i = 0; i < numTriangles; ++i) {
                        if (i % 2 == 0) {
                            expandedIndices.push_back(indicesData[i]);
                            expandedIndices.push_back(indicesData[i + 1]);
                            expandedIndices.push_back(indicesData[i + 2]);
                        } else {
                            expandedIndices.push_back(indicesData[i + 1]);
                            expandedIndices.push_back(indicesData[i]);
                            expandedIndices.push_back(indicesData[i + 2]);
                        }
                    }
                    vertexIndices = std::move(expandedIndices);
                } else {
                    vertexCounts.clear();
                    vertexIndices.clear();
                }
                break;
            }
            case MHWRender::MGeometry::Primitive::kLines:
                vertexCounts.resize(indexCount);
                vertexCounts.assign(indexCount / 2, 2);
                break;
            default:
                TF_RUNTIME_ERROR(
                    "Unsupported render item primitive %d for item '%s' (prim '%s', id '%s').",
                    static_cast<int>(GetPrimitive()),
                    _name.asChar(),
                    _dagPath.fullPathName().asChar(),
                    GetID().GetText());
                break;
            }
            indices->unmap();
        }
    }

    const bool hasPositionsAfterUpdate = _StoredStreamCount(UsdGeomTokens->points) > 0;

    // Topology dirty locators are decided after index buffers are read so we can diff connectivity,
    // not just vertex count, when Maya sets topoChanged alongside geomChanged (MAYA-134200).
    const bool emitTopologyLocators = RenderItemShouldEmitTopologyLocators(
        topoChanged,
        geomChanged,
        geom && vertexBuffercount > 0,
        !hadPositionsBeforeUpdate && !hasPositionsAfterUpdate,
        storedPositionCountBeforeUpdate,
        _GetPositionVertexCount(geom, vertexBuffercount),
        _topology.get(),
        GetPrimitive(),
        vertexIndices,
        vertexCounts);
    if (emitTopologyLocators) {
        _EmitRenderItemTopologyDirtyLocators(notifier, GetPrimitive());
    }

    // Mirrors the Indices block gate above: the cached _topology is rebuilt only when indices were
    // actually read. On a deformation frame the cached _topology is retained and stays correct,
    // because connectivity is unchanged.
    const bool indicesWereRead = topoChanged && vertexBuffercount > 0
        && GetPrimitive() != MHWRender::MGeometry::Primitive::kLineStrip;
    if (indicesWereRead && !vertexCounts.empty()
        && _TopologyNeedsRebuild(emitTopologyLocators, _topology != nullptr)) {
        switch (GetPrimitive()) {
        case MGeometry::Primitive::kTriangleStrip:
        case MGeometry::Primitive::kTriangles: {
            if (useMayaNormals) {
                _topology.reset(new HdMeshTopology(
                    PxOsdOpenSubdivTokens->none,
                    UsdGeomTokens->rightHanded,
                    vertexCounts,
                    vertexIndices));
            } else {
                _topology.reset(new HdMeshTopology(
                    (GetMayaHydraSceneIndex()->GetParams().displaySmoothMeshes
                     || GetDisplayStyle().refineLevel > 0)
                        ? PxOsdOpenSubdivTokens->catmullClark
                        : PxOsdOpenSubdivTokens->none,
                    UsdGeomTokens->rightHanded,
                    vertexCounts,
                    vertexIndices));
            }
            break;
        }
        case MGeometry::Primitive::kLines: {
            _topology.reset(new HdBasisCurvesTopology(
                HdTokens->linear,
                {},
                HdTokens->segmented,
                vertexCounts,
                vertexIndices));
            break;
        }
        default: break;
        }
    } else if (topoChanged) {
        switch (GetPrimitive()) {
        case MGeometry::Primitive::kTriangleStrip:
        case MGeometry::Primitive::kTriangles:
            if (vertexCounts.empty()) {
                _topology.reset();
            }
            break;
        case MGeometry::Primitive::kLines:
        case MGeometry::Primitive::kLineStrip: {
            TfToken curveTopoType(HdTokens->segmented);
            if (GetPrimitive() == MGeometry::Primitive::kLineStrip) {
                // Line strips indices are implicitly defined:
                // When using line strips, the GPU will draw a connected series of lines between the
                // vertices specified by the indices. When specifying indices for a line strip, you
                // only need to specify the order of the vertices that you want connected. This is
                // implicit in Hydra when specifying an empty index buffer.
                curveTopoType = HdTokens->nonperiodic;
                vertexCounts.assign(1, _StoredStreamCount(UsdGeomTokens->points));
                vertexIndices = VtIntArray();
            }
            _topology.reset(new HdBasisCurvesTopology(
                HdTokens->linear,
                // basis type is ignored, due to linear curve type
                {},
                curveTopoType,
                vertexCounts,
                vertexIndices));
            break;
        }
        default: break;
        }
    }
}

void MayaHydraRenderItemAdapter::_ReadVertexStream(
    MVertexBuffer*         mvb,
    bool                   topoChanged,
    bool                   useMayaNormals,
    const StreamPresence& /*present*/,
    _StreamDirty&          dirty)
{
    MH_PROFILE_FUNCTION();

    const MVertexBufferDescriptor& desc = mvb->descriptor();
    const auto semantic = desc.semantic();
    switch(semantic){

        case MGeometry::Semantic::kPosition: {
            //Vertices
            MVertexBuffer*verts = mvb;
            int                vertCount = 0;
            const unsigned int originalVertexCount = verts->vertexCount();
            if (topoChanged) {
                vertCount = originalVertexCount;
            } else {
                // Keep the previously-determined vertex count in case it was truncated.
                const size_t positionSize = _positions.size();
                if (positionSize > 0 && positionSize <= originalVertexCount) {
                    vertCount = positionSize;
                } else {
                    vertCount = originalVertexCount;
                }
            }

            // Not necessarily packed float3: a GPU item sends exactly the streams it cannot share
            // here, e.g. float4 or interleaved positions.
            _CopyFloatStream(verts, vertCount, _positions);
            dirty.positions = true;
        }
        break;
        case MGeometry::Semantic::kNormal: {
            //Normals
            if (useMayaNormals){
                MVertexBuffer* normals = mvb;
                int normalsCount = 0;
                const unsigned int originalNormalsCount = normals->vertexCount();
                if (topoChanged) {
                    normalsCount = originalNormalsCount;
                } else {
                    // Keep the previously-determined normals count in case it was truncated.
                    const size_t normalSize = _normals.size();
                    if (normalSize > 0 && normalSize <= originalNormalsCount) {
                        normalsCount = normalSize;
                    } else {
                        normalsCount = originalNormalsCount;
                    }
                }

                _CopyFloatStream(normals, normalsCount, _normals);
                dirty.normals = true;
            }
        }
        break;
        case MGeometry::Semantic::kTexture: {
            // Textures:
            if (_primitive == MGeometry::Primitive::kTriangles
                || _primitive == MGeometry::Primitive::kTriangleStrip) {
                const TfToken primvarName = _GetTexcoordPrimvarName(desc);

                int uvsCount = 0;
                const unsigned int originalUvsCount = mvb->vertexCount();
                if (topoChanged) {
                    uvsCount = originalUvsCount;
                } else {
                    // Keep the previously-determined uvs count in case it was truncated.
                    const size_t uvSize = _StoredTexcoordCount(primvarName);
                    if (uvSize > 0 && uvSize <= originalUvsCount) {
                        uvsCount = uvSize;
                    } else {
                        uvsCount = originalUvsCount;
                    }
                }

                if (primvarName == MayaHydraAdapterTokens->st) {
                    _CopyFloatStream(mvb, uvsCount, _uvs);
                    dirty.uvs = true;
                } else {
                    _CustomStream& stream = _customStreams[primvarName];
                    switch (desc.dimension()) {
                    case 2: _CopyFloatStream(mvb, uvsCount, stream.emplace<VtVec2fArray>()); break;
                    case 3: _CopyFloatStream(mvb, uvsCount, stream.emplace<VtVec3fArray>()); break;
                    case 4: _CopyFloatStream(mvb, uvsCount, stream.emplace<VtVec4fArray>()); break;
                    default: stream.emplace<VtVec2fArray>(); break;
                    }
                    dirty.customPrimvars.insert(primvarName);
                }
            }
        }
        break;
        case MHWRender::MGeometry::kTangent: {
            // Tangents
            if (_primitive == MGeometry::Primitive::kTriangles
                || _primitive == MGeometry::Primitive::kTriangleStrip) {
                int tangentsCount = 0;
                const unsigned int originalTangentsCount = mvb->vertexCount();
                if (topoChanged) {
                    tangentsCount = originalTangentsCount;
                } else {
                    // Keep the previously-determined tangents count in case it was truncated.
                    const size_t tangentSize = _tangents.size();
                    if (tangentSize > 0 && tangentSize <= originalTangentsCount) {
                        tangentsCount = tangentSize;
                    } else {
                        tangentsCount = originalTangentsCount;
                    }
                }

                _CopyFloatStream(mvb, tangentsCount, _tangents);
                dirty.tangents = true;
            }
        }
        break;
        case MGeometry::Semantic::kColor:
            // Vertex color sets (per-vertex displayColor) are not yet read from the
            // vertex buffer. When adding support: read the buffer here and store the
            // result, then uncomment notifier.dirtyVertexColors() in the geomChanged
            // block above so the render delegate is notified only once data is live.
        break;
        default:
        break;
    }
}

MayaHydraRenderItemAdapter::StreamPresence
MayaHydraRenderItemAdapter::_GetStreamPresence(MGeometry* geom, int vertexBufferCount)
{
    StreamPresence present;
    for (int vbIdx = 0; geom && vbIdx < vertexBufferCount; vbIdx++) {
        const MVertexBuffer* mvb = geom->vertexBuffer(vbIdx);
        if (!mvb) {
            continue;
        }
        switch (mvb->descriptor().semantic()) {
        case MGeometry::Semantic::kPosition: present.positions = true; break;
        case MGeometry::Semantic::kNormal: present.normals = true; break;
        case MGeometry::Semantic::kTexture: {
            present.texcoordStreams |= (uint64_t{1} << vbIdx);
        } break;
        case MGeometry::Semantic::kTangent: present.tangents = true; break;
        default: break;
        }
    }
    return present;
}

TfToken MayaHydraRenderItemAdapter::_GetTexcoordPrimvarName(const MVertexBufferDescriptor& desc)
{
    // This code should run as fast as possible as it can be executed within the animation update
    const MString name = desc.semanticName();
    const char* s = name.asChar();
    if (!s || s[0] == '\0' || std::strncmp(s, "uv", 2) == 0 || std::strncmp(s, "mayauv", 6) == 0) {
        return MayaHydraAdapterTokens->st;
    }
    return TfToken(s);
}

void MayaHydraRenderItemAdapter::_ClearAbsentTexcoordStreams(
    MGeometry*            geom,
    int                   vertexBufferCount,
    _StreamDirty&         dirty)
{
    // Collect present texcoord primvars
    TfTokenVector presentPrimvars;
    for (int vbIdx = 0; vbIdx < vertexBufferCount; vbIdx++) {
        const MVertexBuffer* mvb = geom->vertexBuffer(vbIdx);
        if (!mvb || mvb->descriptor().semantic() != MGeometry::Semantic::kTexture) {
            continue;
        }
        presentPrimvars.push_back(_GetTexcoordPrimvarName(mvb->descriptor()));
    }

    const auto isSupplied = [&presentPrimvars](const TfToken& name) {
        return std::find(presentPrimvars.begin(), presentPrimvars.end(), name)
            != presentPrimvars.end();
    };
    
    // Verify st
    if (!isSupplied(MayaHydraAdapterTokens->st)) {
        const bool withdrawn = _WithdrawStream(MayaHydraAdapterTokens->st);
        if (withdrawn || !_uvs.empty()) {
            _uvs.clear();
            dirty.uvs = true;
        }
    }

    // Verify custom streams
    for (auto it = _customStreams.begin(); it != _customStreams.end();) {
        if (!isSupplied(it->first)) {
            _WithdrawStream(it->first);
            dirty.customPrimvars.insert(it->first);
            it = _customStreams.erase(it);
        } else {
            ++it;
        }
    }
}

void MayaHydraRenderItemAdapter::_EndGeometryUpdate(
    const StreamPresence& /*present*/,
    bool                   geomChanged,
    bool                   /*topoChanged*/,
    bool                   useMayaNormals,
    _StreamDirty&          dirty)
{
    // Any geometry change dirties every stream, whether or not VP2 supplied it on this update.
    if (geomChanged) {
        dirty.positions = true;
        dirty.uvs = true;
        dirty.tangents = true;
        dirty.normals = useMayaNormals;
        for (const auto& entry : _customStreams) {
            dirty.customPrimvars.insert(entry.first);
        }
    }
}

HdMeshTopology MayaHydraRenderItemAdapter::GetMeshTopology()
{
    return _topology ? *static_cast<HdMeshTopology*>(_topology.get()) : HdMeshTopology();
}

HdBasisCurvesTopology MayaHydraRenderItemAdapter::GetBasisCurvesTopology()
{
    return _topology ? *static_cast<HdBasisCurvesTopology*>(_topology.get())
                     : HdBasisCurvesTopology();
}


VtValue MayaHydraRenderItemAdapter::Get(const TfToken& key)
{
    if (key == HdTokens->points) {
        return VtValue(_positions);
    }
    if (key == HdTokens->normals) {
        return VtValue(_normals);
    }
    if (key == MayaHydraAdapterTokens->tangents){
        return VtValue(_tangents);
    }
    if (key == MayaHydraAdapterTokens->st) {
        return VtValue(_uvs);
    }
    if (key == HdTokens->displayColor) {
        return VtValue(GfVec4f(
            _wireframeColor[0], _wireframeColor[1], _wireframeColor[2], _wireframeColor[3]));
    }
    const auto customStream = _customStreams.find(key);
    if (customStream != _customStreams.end()) {
        return std::visit([](const auto& values) { return VtValue(values); }, customStream->second);
    }

    // Let base class handle other keys
    return MayaHydraAdapter::Get(key);
}

// MRenderItem::boundingBox() is frequently empty while a scene is still loading, and an item
// whose vertex data is GPU-only has no CPU points to derive bounds from either. VP2 itself takes
// bounds from the source shape's MFnDagNode::boundingBox(), which Maya maintains in object space
// regardless of where the vertex data lives; this uses the same source.
GfRange3d MayaHydraRenderItemAdapter::_ObjectSpaceBoundsFromDagNode(const MDagPath& dagPath)
{
    GfRange3d range;
    MStatus   status;
    MFnDagNode dagNode(dagPath, &status);
    if (!status) {
        return range;
    }
    const MBoundingBox bb = dagNode.boundingBox(&status);
    if (!status) {
        return range;
    }
    const MPoint mn = bb.min();
    const MPoint mx = bb.max();
    // Reject an empty/inverted box; a flat shape (zero extent on one axis) is
    // still valid, so compare per-axis with min <= max.
    if (mn.x <= mx.x && mn.y <= mx.y && mn.z <= mx.z) {
        range = GfRange3d(GfVec3d(mn.x, mn.y, mn.z), GfVec3d(mx.x, mx.y, mx.z));
    }
    return range;
}

size_t MayaHydraRenderItemAdapter::_StoredStreamCount(const TfToken& primvar) const
{
    if (primvar == UsdGeomTokens->points) {
        return _positions.size();
    }
    if (primvar == UsdGeomTokens->normals) {
        return _normals.size();
    }
    if (primvar == MayaHydraAdapterTokens->st) {
        return _uvs.size();
    }
    if (primvar == MayaHydraAdapterTokens->tangents) {
        return _tangents.size();
    }
    return 0;
}

size_t MayaHydraRenderItemAdapter::_StoredTexcoordCount(const TfToken& primvar) const
{
    if (primvar == MayaHydraAdapterTokens->st) {
        return _uvs.size();
    }
    const auto customStream = _customStreams.find(primvar);
    if (customStream != _customStreams.end()) {
        return std::visit(
            [](const auto& values) { return values.size(); }, customStream->second);
    }
    return 0;
}

HdPrimvarDescriptorVector
MayaHydraRenderItemAdapter::GetPrimvarDescriptors(HdInterpolation interpolation)
{
    // Base descriptors
    HdPrimvarDescriptorVector descs = MayaHydraAdapter::GetPrimvarDescriptors(interpolation);

    // Local descriptors
    HdPrimvarDescriptorVector localDescs;
    if (interpolation == HdInterpolationVertex) {// Vertices
        // VP2 only fills the streams requested by the render item's shader (e.g. a MaterialX
        // standard_surface without textures requests no UVs). Only advertise optional streams
        // that hold data: an empty st is read as a degenerate texture coordinate instead of
        // being treated as missing. Do not require the count to match points: a stream shared
        // as a GPU buffer keeps VP2's full vertex count while a CPU fallback stream is truncated
        // to the highest index used, so the two can legitimately differ on one render item.
        const bool hasPoints = _StoredStreamCount(UsdGeomTokens->points) > 0;
        const auto hasStreamData = [this, hasPoints](const TfToken& primvar) {
            return hasPoints && _StoredStreamCount(primvar) > 0;
        };

        localDescs = {
            { UsdGeomTokens->points, interpolation, HdPrimvarRoleTokens->point }//Vertices
        };
        static const bool useMayaNormals = MayaHydraSceneIndex::useMayaNormals();
        if (useMayaNormals && hasStreamData(UsdGeomTokens->normals)) {
            localDescs.push_back(
                { UsdGeomTokens->normals, interpolation, HdPrimvarRoleTokens->normal }); //Normals
        }
        // Also use HdInterpolationVertex for UV/Tangent, same as Normal
        // The vertex buffers in MRenderItem was already expanded as per-face-vertex
        // E.g., A default Maya cube polygon mesh will give 24 face-vertices/normals/uvs/tangents vertex buffers
        // Note: the default cube doesn't give 36 face vertices as VP2 deduplicated them.
        if (_primitive == MGeometry::Primitive::kTriangles
            || _primitive == MGeometry::Primitive::kTriangleStrip) {
            if (hasStreamData(MayaHydraAdapterTokens->st)) {
                localDescs.push_back(
                    {MayaHydraAdapterTokens->st, interpolation, HdPrimvarRoleTokens->textureCoordinate}); //uvs
            }
            if (hasStreamData(MayaHydraAdapterTokens->tangents)) {
                localDescs.push_back(
                    {MayaHydraAdapterTokens->tangents, interpolation, HdPrimvarRoleTokens->textureCoordinate}); //tangents
            }
            if (hasPoints) {
                for (const auto& entry : _customStreams) {
                    localDescs.push_back({ entry.first, interpolation, HdPrimvarRoleTokens->none });
                }
            }
        }
    } else if (interpolation == HdInterpolationConstant) {
        switch(_primitive){
            case MGeometry::Primitive::kPoints: //Fall into
            case MGeometry::Primitive::kLines: //Fall into
            case MGeometry::Primitive::kLineStrip: //Fall into
            case MGeometry::Primitive::kAdjacentLines: //Fall into
            case MGeometry::Primitive::kAdjacentLineStrip:
            {
                localDescs = { { HdTokens->displayColor, interpolation, HdPrimvarRoleTokens->color } };//Use display color only for lines/points (avoid triangles)
            }
            break;
            default:
            break;
        }
    }

    // Combine descriptors
    descs.insert(descs.end(), localDescs.begin(), localDescs.end());
    return descs;
}

VtValue MayaHydraRenderItemAdapter::GetMaterialResource() { return {}; }

bool MayaHydraRenderItemAdapter::GetVisible()
{
    // Assuming that, if the playback is in the active view only
    // (MAnimControl::kPlaybackViewActive), we are called because we are in the active view
    if (_isHideOnPlayback && _isInPlayback) {
        return false;
    }

    if (!_wireframeSelectionHighlightEnabled) {
        return false;
    }

    return _visible;
}

void MayaHydraRenderItemAdapter::SetWireframeSelectionHighlightEnabled(bool enabled)
{
    if (_wireframeSelectionHighlightEnabled != enabled) {
        _wireframeSelectionHighlightEnabled = enabled;
        MayaHydra::DirtyNotifier(this).dirtyVisibility();
    }
}

void MayaHydraRenderItemAdapter::SetPlaybackState(bool isPlaybackRunning)
{
    // There was a change in the playblack state, it started or stopped running so update any
    // primitive that is dependent on this
    if (_isInPlayback != isPlaybackRunning) {
        _isInPlayback = isPlaybackRunning;
        if (_isHideOnPlayback) {
            MayaHydra::DirtyNotifier(this).dirtyVisibility();
        }
    }
}

HdCullStyle MayaHydraRenderItemAdapter::GetCullStyle() const
{
    if (_isArnoldSkyDomeLightTriangleShape) {
        return HdCullStyleFront;
    }
#ifdef MAYA_HAS_RENDER_ITEM_CULL_MODE_API
    switch (_cullMode) {
    case MRenderItem::CullNone: return HdCullStyleNothing;
    case MRenderItem::CullFront: return HdCullStyleFront;
    case MRenderItem::CullBack: return HdCullStyleBack;
    default: return HdCullStyleNothing;
    }
#else
    return HdCullStyleNothing;
#endif
}

bool MayaHydraRenderItemAdapter::Illuminated() const
{
    // Special case to recognize the Arnold skydome light
    if ((_isArnoldSkyDomeLightTriangleShape)) {
        return false; // Don't light the sky dome light shape
    }

    return (
        MHWRender::MGeometry::Primitive::kLines != _primitive
        && MHWRender::MGeometry::Primitive::kLineStrip != _primitive
        && MHWRender::MGeometry::Primitive::kPoints != _primitive);
}

void MayaHydraRenderItemAdapter::CreateCallbacks()
{
    MStatus status;
    auto obj = GetNode();
    auto attributesChanged = MNodeMessage::addAttributeChangedCallback(
        obj,
        +[](MNodeMessage::AttributeMessage msg, MPlug& plug, MPlug& otherPlug, void* clientData) {
            auto* adapter = reinterpret_cast<MayaHydraRenderItemAdapter*>(clientData);
            TF_UNUSED(otherPlug);
            if (!MayaHydraAdapter::AttributeMessageAffectsExtensionPrimvars(msg)) {
                return;
            }
            MObject node = adapter->GetNode();
            // Skip extension/dynamic primvars on camera/light render items to avoid duplicate
            // dirty notifications alongside the sprim updates.
            if (node.hasFn(MFn::kCamera) || node.hasFn(MFn::kLight)) {
                return;
            }
            // With MAYA_HYDRA_DEFER_ALL_DIRTIES, a setAttr sends this message once the value is
            // stored: send what the node-dirty callback below deferred. When nothing is deferred
            // (an attribute-changed message nested in this set already sent it, see
            // MayaHydraSceneIndex::FlushDeferredDirty), dirty for this plug now.
            if (MayaHydraSceneIndex::DeferAllDirties() && (msg & MNodeMessage::kAttributeSet)
                && adapter->GetMayaHydraSceneIndex()->FlushDeferredDirty(adapter->GetID())) {
                return;
            }
            adapter->MaybeMarkPrimvarDirtyForAttributeChange(plug);
        },
        reinterpret_cast<void*>(this),
        &status);

    if (status) {
        AddCallback(attributesChanged);
    }

    if (!MayaHydraSceneIndex::DeferAllDirties()) {
        return;
    }
    // Attribute-changed alone misses the value changes of extension and dynamic attributes that
    // only send node-dirty: Attribute Editor drag steps, keyed and driven plugs (HYDRA-2797).
    // Maya sends node-dirty before it stores the value, so the dirty is deferred to the
    // attribute-changed message of a setAttr or to the flush before the next draw.
    auto plugDirty = MNodeMessage::addNodeDirtyPlugCallback(
        obj,
        +[](MObject& node, MPlug& plug, void* clientData) {
            TF_UNUSED(node);
            auto*         adapter = reinterpret_cast<MayaHydraRenderItemAdapter*>(clientData);
            const MObject adapterNode = adapter->GetNode();
            if (adapterNode.hasFn(MFn::kCamera) || adapterNode.hasFn(MFn::kLight)) {
                return;
            }
            const MPlug topPlug = MayaHydra::GetTopPlug(plug);
            if (!MayaHydraAdapter::IsExtensionOrDynamicAttribute(topPlug)) {
                return;
            }
            const MayaHydraSceneIndex::DeferDirtyScope deferScope(*adapter->GetMayaHydraSceneIndex());
            adapter->MaybeMarkPrimvarDirtyForAttributeChange(topPlug);
        },
        reinterpret_cast<void*>(this),
        &status);
    if (status) {
        AddCallback(plugDirty);
    }
}

///////////////////////////////////////////////////////////////////////
// TF_REGISTRY
///////////////////////////////////////////////////////////////////////

TF_REGISTRY_FUNCTION(TfType)
{
    TfType::Define<MayaHydraRenderItemAdapter, TfType::Bases<MayaHydraAdapter>>();
}

TF_REGISTRY_FUNCTION_WITH_TAG(MayaHydraAdapterRegistry, renderItem) { }

PXR_NAMESPACE_CLOSE_SCOPE
