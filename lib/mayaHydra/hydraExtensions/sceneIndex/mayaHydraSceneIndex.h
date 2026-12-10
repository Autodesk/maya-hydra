//
// Copyright 2023 Autodesk, Inc. All rights reserved.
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

#ifndef MAYAHYDRASCENEINDEX_H
#define MAYAHYDRASCENEINDEX_H

#include <mayaHydraLib/adapters/cameraAdapter.h>
#include <mayaHydraLib/adapters/customDagAdapter.h>
#include <mayaHydraLib/adapters/lightAdapter.h>
#include <mayaHydraLib/adapters/materialAdapter.h>
#include <mayaHydraLib/adapters/renderItemAdapter.h>
#include <mayaHydraLib/adapters/shapeAdapter.h>
#include <mayaHydraLib/api.h>
#include <mayaHydraLib/mayaHydraParams.h>
#include <mayaHydraLib/sceneIndex/mayaHydraMaterialDataSource.h>

#include <pxr/imaging/hd/changeTracker.h>
#include <pxr/imaging/hd/driver.h>
#include <pxr/imaging/hd/engine.h>
#include <pxr/imaging/hd/renderIndex.h>
#include <pxr/imaging/hd/rendererPlugin.h>
#include <pxr/imaging/hd/retainedSceneIndex.h>
#include <pxr/imaging/hdx/taskController.h>
#include <pxr/pxr.h>
#include <pxr/usd/sdf/path.h>

#include <maya/MDagPath.h>
#include <maya/MObject.h>
#include <ufe/ufe.h>

#include <flowViewport/selection/fvpPathMapperFwd.h>
#include <flowViewport/selection/fvpSelectionTypes.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

// Global scope, like its MUserData base: declared inside the pxr namespace
// below it would name a different type.
class MayaHydraRenderItemPayload;

UFE_NS_DEF { class Path; }

// Forward declaration so that qualified friend declaration is valid.
namespace MAYAHYDRA_NS_DEF { class BatchRenderer; }

PXR_NAMESPACE_OPEN_SCOPE

class Hgi;
class MayaHydraRenderItemOverrideAdapter;
struct MayaHydraFallbackPathMapperRegistration;

struct MayaHydraInitData
{
    MayaHydraInitData(
        HdRenderIndex& renderIndexIn,
        const SdfPath& delegateIDIn,
        TfToken        rendererNameIn,
        Hgi*           hgiIn = nullptr)
        : renderIndex(renderIndexIn)
        , delegateID(delegateIDIn)
        , rendererName(rendererNameIn)
        , hgi(hgiIn)
    {
    }

    HdRenderIndex& renderIndex;
    const SdfPath  delegateID;
    const TfToken  rendererName;
    /// The Hgi behind the render index's render delegate, owned by the render
    /// override. Required to share a GPU buffer with the renderer: the arena
    /// that wraps the buffer comes from this Hgi, and a consumer rejects a
    /// buffer minted by a different one, since its handle names an object on
    /// another device. Null means no sharing -- the CPU primvar path is used.
    Hgi* const     hgi;
};

class MayaHydraSceneIndex;
TF_DECLARE_WEAK_AND_REF_PTRS(MayaHydraSceneIndex);
/**
 * \brief MayaHydraSceneIndex is a scene index to produce the hydra scene from Maya native scene.
 */
class MAYAHYDRALIB_API MayaHydraSceneIndex : public HdRetainedSceneIndex
{
public:
    enum RebuildFlags : uint32_t
    {
        RebuildFlagPrim = 1 << 1,
        RebuildFlagCallbacks = 1 << 2,
    };
    template <typename T> using AdapterMap = std::unordered_map<SdfPath, T, SdfPath::Hash>;

    static MayaHydraSceneIndexRefPtr New(
        const MayaHydraInitData& initData,
        bool interactive) {
        return TfCreateRefPtr(new MayaHydraSceneIndex(initData, interactive));
    }

    ~MayaHydraSceneIndex();

    // The delegate ID of every instance, interactive or batch: the root of the Maya data in the
    // Hydra scene. Each render index has its own Maya data, so they can all use one root, and one
    // fallback path mapper maps Maya objects for all of them.
    static const SdfPath& GetMayaNativeRoot();

    // ------------------------------------------------------------------------
    // Maya Hydra scene producer implementations

    /// How the caller wants VP2's legacy selection-highlight wireframes handled for this update.
    struct RenderItemUpdateOptions
    {
        bool legacyMayaNativeHighlightEnabled = true;

        /// Whether the panel being drawn draws wireframes. Decides whether a highlight wire is
        /// visible.
        bool viewportDrawsWireframes = false;

        /// Whether any panel using this override draws wireframes. Decides whether a highlight
        /// wire is translated at all. A union across panels because render item prims are shared
        /// between panels, and Maya does not re-send a skipped wire.
        bool anyViewportDrawsWireframes = false;

        /// Reconsider, for this update only, the wires a previous update skipped.
        bool reconsiderSkippedHighlightWires = false;
    };

    // Method to update render item data translation. Code in this method should pertain
    // ONLY to render items, such that if there is no render item data to be translated,
    // this method should not need to be called.
    void UpdateRenderItems(
        const MDataServerOperation::MViewportScene& scene,
        const RenderItemUpdateOptions&              options);

    /// Re-evaluate the legacy selection-highlight treatment for every render item already translated.
    /// Needed because Maya does not re-send unchanged render items when the display style changes.
    void RefreshRenderItemLegacyHighlightTreatment(const RenderItemUpdateOptions& options);

    // Populate data from Maya
    void Populate();

    // Insert a primitive to hydra scene
    void InsertPrim(MayaHydraAdapter* adapter, const TfToken& typeId, const SdfPath& id);

    // Remove a primitive from hydra scene
    void RemovePrim(const SdfPath& id);

    // The scene index does not update the Hydra scene in real-time for every Maya operation.
    // Call this method to ensure the Hydra scene is fully up-to-date with the Maya scene.
    void FlushPendingUpdates();

    // ---- Deferred dirtying (HYDRA-2778) ----
    // Maya sends node-dirty for a plug set directly (setAttr, Attribute Editor slider) BEFORE it
    // stores the new value, and for a driven plug before the value that drives it is stored
    // (a set upstream plug; a time change is stored first). Observers may read a prim
    // synchronously when it is dirtied (Flash re-reads cameras, lights and materials in
    // _PrimsDirtied), which would publish the old value and make Maya evaluate its graph from
    // inside the dirty propagation. Inside a DeferDirtyScope, DirtyPrims() keeps the dirtied
    // locators per prim until FlushDeferredDirty(): from the attribute-changed callback that
    // follows a setAttr, or from FlushDeferredAdapterDirties() before the next render (Attribute
    // Editor drag steps send no attribute-changed until the mouse is released).

    /// While alive, DirtyPrims() keeps the dirtied locators instead of sending them.
    class DeferDirtyScope
    {
    public:
        explicit DeferDirtyScope(MayaHydraSceneIndex& sceneIndex)
            : _sceneIndex(sceneIndex)
        {
            ++_sceneIndex._deferDirtyDepth;
        }
        ~DeferDirtyScope() { --_sceneIndex._deferDirtyDepth; }
        DeferDirtyScope(const DeferDirtyScope&) = delete;
        DeferDirtyScope& operator=(const DeferDirtyScope&) = delete;

    private:
        MayaHydraSceneIndex& _sceneIndex;
    };

    /// Sends the locators deferred for prim \p id, if any. Returns false when nothing was
    /// deferred. An attribute-changed callback then has to dirty for its plug itself: when Maya
    /// sets a second attribute from inside a set (a spot light's useDepthMapShadows turns
    /// useRayTraceShadows off), the inner attribute-changed message comes first and sends what
    /// both node-dirty messages deferred, before the outer value is stored. The outer message
    /// must dirty again, or a reader that reads a prim as soon as it is dirtied keeps the value
    /// from before the outer set.
    bool FlushDeferredDirty(const SdfPath& id);

    /// Whether locators are deferred for prim \p id and not sent yet. Safe to call from the
    /// threads Hydra reads prims on.
    bool HasDeferredDirty(const SdfPath& id) const;

    /// Sends all the deferred locators in one notice. Called by FlushPendingUpdates() before a
    /// viewport render and by the batch renderer before each frame: nothing else sends them for
    /// the node-dirty of a keyed or driven plug.
    void FlushDeferredAdapterDirties();

    /// Keeps the locators inside a DeferDirtyScope, otherwise sends them and counts the notice,
    /// see GetDirtyNoticeCount().
    void DirtyPrims(const HdSceneIndexObserver::DirtiedPrimEntries& entries) override;

    /// Number of dirty notices sent so far. An adapter that keeps values read from Maya compares
    /// it with the count at the time of the read: a dirty notice tells observers to read again,
    /// so anything kept from before the notice must be read from Maya again.
    uint64_t GetDirtyNoticeCount() const { return _dirtyNoticeCount.load(std::memory_order_relaxed); }

    void                   SetParams(const MayaHydraParams& params);
    const MayaHydraParams& GetParams() const { return _params; }

    VtValue GetShadingStyle(const SdfPath& id);

    // Adapter operations
    void RemoveAdapter(const SdfPath& id);
    void RecreateAdapter(const SdfPath& id, const MObject& obj);
    void RecreateAdapterOnIdle(const SdfPath& id, const MObject& obj);
    void RebuildAdapterOnIdle(const SdfPath& id, uint32_t flags);

    template <typename AdapterType>
    const AdapterMap<std::shared_ptr<AdapterType>>& GetAdapterMap() const
    {
        if constexpr (std::is_same_v<AdapterType, MayaHydraLightAdapter>) {
            return _lightAdapters;
        } else if constexpr (std::is_same_v<AdapterType, MayaHydraCameraAdapter>) {
            return _cameraAdapters;
        } else if constexpr (std::is_same_v<AdapterType, MayaHydraShapeAdapter>) {
            return _shapeAdapters;
        } else if constexpr (std::is_same_v<AdapterType, MayaHydraRenderItemAdapter>) {
            return _renderItemsAdapters;
        } else if constexpr (std::is_same_v<AdapterType, MayaHydraMaterialAdapter>) {
            return _materialAdapters;
        } else {
            static_assert(!sizeof(AdapterType*), "Unsupported adapter type");
        }
    }

    template<typename AdapterType>
    AdapterType* FindAdapter(const SdfPath& id) const
    {
        auto adapterMap = GetAdapterMap<AdapterType>();
        auto* ptrToAdapterPtr = TfMapLookupPtr(adapterMap, id);
        if (ptrToAdapterPtr != nullptr) {
            auto adapterPtr = *ptrToAdapterPtr;
            return static_cast<AdapterType*>(adapterPtr.get());
        }
        return nullptr;
    }

    // Enable or disable shadows
    void SetShadowsEnabled(const bool enabled) { _shadowsEnabled = enabled; }

    // Update ShadowCollection for lights
    void UpdateLightsShadowCollection();

    // Dag Node operations
    void OnDagNodeAdded(const MObject& obj);
    void OnDagNodeRemoved(const MObject& obj);
    void AddNewInstance(const MDagPath& dag);
    void UpdateLightVisibility(const MDagPath& dag);

    bool    CreateMaterial(const SdfPath& id, const MObject& obj);
    void    MaterialTagChanged(const SdfPath& id);
    SdfPath GetMaterialId(const SdfPath& id);
    VtValue GetMaterialResource(const SdfPath& id);

    GfInterval GetCurrentTimeSamplingInterval() const;

    /// The current Maya frame, captured on the main thread at the start of
    /// UpdateRenderItems. For code reached during Hydra sync - velocity
    /// motion keys (GetOpenTransform, SamplePrimvar) run on Storm's worker
    /// threads, where MAnimControl must not be called.
    double GetCurrentFrame() const { return _currentFrame; }

    /// True once _Destroy() has started, and for the rest of this object's life: after an
    /// explicit _Destroy() the object may outlive its render index as an inert shell.
    /// Reentrant Maya callbacks during teardown must no-op (see ShouldSkipHydraUpdates());
    /// this is expected, not an error.
    bool IsTearingDown() const { return _isTearingDown; }

    /// Returns the non-owning render index pointer. Must not be called while tearing down;
    /// TF_VERIFY on violation. Callers that may run from Maya callbacks should guard with
    /// ShouldSkipHydraUpdates() first.
    HdRenderIndex* GetRenderIndexPtr();

    /// The Hgi behind the render delegate, or null when none was supplied.
    /// Non-owning; see MayaHydraInitData::hgi.
    Hgi* GetHgi() const { return _hgi; }

    /// True when the render index exists and has an attached render delegate. Returns false
    /// during teardown (expected). Several HdRenderIndex queries dereference _renderDelegate
    /// unconditionally.
    bool HasRenderDelegate() const;

    bool IsRprimTypeSupported(const TfToken& typeId) const;
    bool IsSprimTypeSupported(const TfToken& typeId) const;
    bool IsBprimTypeSupported(const TfToken& typeId) const;

    HdResourceRegistrySharedPtr GetResourceRegistry() const;

    /// Requires an attached render delegate; TF_VERIFY on violation. Callers must guard with
    /// ShouldSkipHydraUpdates() before calling (e.g. during file read or scene-index teardown).
    void RemoveInstancer(const SdfPath& id);

    SdfPath GetDelegateID(TfToken name);

    /// Dirty the cameras that moved. Maya's per-node world-matrix callbacks do not fire
    /// reliably under the Evaluation Manager during playback.
    void RefreshCamerasOnTimeChange();

    /// Scene index path of the camera prim for \p camPath, or an empty path if none is
    /// published.
    SdfPath GetCameraPrimPath(const MDagPath& camPath) const;

    HdMeshTopology GetMeshTopology(const SdfPath& id);

    HdBasisCurvesTopology GetBasisCurvesTopology(const SdfPath& id);

    SdfPath GetPrimPath(const MDagPath& dg, bool isSprim) const;

    SdfPath GetRprimPath() const { return _rprimPath; }

    bool IsHdSt() const { return _isHdSt; }

    // Maps a Maya object to its prims under GetMayaNativeRoot(). Instance independent.
    static Fvp::PrimSelections UfePathToPrimSelections(const Ufe::Path& appPath);

    // Common function to return templated sample types
    template <typename T, typename Getter>
    size_t SampleValues(size_t maxSampleCount, float* times, T* samples, Getter getValue)
    {
        if (ARCH_UNLIKELY(maxSampleCount == 0)) {
            return 0;
        }
        // Fast path 1 sample at current-frame
        if (maxSampleCount == 1
            || (!GetParams().motionSamplesEnabled() && GetParams().motionSampleStart == 0)) {
            times[0] = 0.0f;
            samples[0] = getValue();
            return 1;
        }

        const GfInterval shutter = GetCurrentTimeSamplingInterval();
        // Shutter for [-1, 1] (size 2) should have a step of 2 for 2 samples, and 1 for 3 samples
        // For sample size of 1 tStep is unused and we match USD and to provide t=shutterOpen
        // sample.
        const double tStep = maxSampleCount > 1 ? (shutter.GetSize() / (maxSampleCount - 1)) : 0;

        MayaHydra::DgAccessLock dgLock;

        const MTime  mayaTime = MAnimControl::currentTime();
        size_t       nSamples = 0;
        double       relTime = shutter.GetMin();

        for (size_t i = 0; i < maxSampleCount; ++i) {
            T sample;
            {
                MDGContextGuard guard(mayaTime + relTime);
                sample = getValue();
            }
            // We compare the sample to the previous in order to reduce sample count on output.
            // Goal is to reduce the amount of samples/keyframes the Hydra delegate has to absorb.
            if (!nSamples || sample != samples[nSamples - 1]) {
                samples[nSamples] = std::move(sample);
                times[nSamples] = relTime;
                ++nSamples;
            }
            relTime += tStep;
        }
        return nSamples;
    }

    /// Returns true when Maya (OGS) supplies pre-computed normals to Hydra via the vertex buffer,
    /// false when Hydra generates normals itself. Controlled by an environment variable.
    static bool useMayaNormals();

    /// Is using an environment variable to tell if we should use the mesh adapter instead of the
    /// render item adapter for Maya meshes or when we are using batch production rendering it should be always on
    bool useMeshAdapter();
    
    using LightDagPathMap = std::unordered_map<std::string, MDagPath>;
    LightDagPathMap GetGlobalLightPaths() const;

    /// Get all paths of all lighted prims
    void GetLightedPrimPaths(SdfPathVector& lightedPrimPaths);

    GfBBox3d GetBoundingBox() const;

    /// Set by the plugin when it registers (true) or withdraws (false) the render item
    /// override creator (adapters/renderItemOverrideCreator.h). Carriers exist only
    /// while it is registered, so every carrier branch keys on this. Main thread.
    static void SetRenderItemOverrideEnabled(bool enabled) { _renderItemOverrideEnabled = enabled; }
    static bool IsRenderItemOverrideEnabled() { return _renderItemOverrideEnabled; }

    /// Set while a render thread may be inside Hydra sync between render ops. Removals a
    /// Maya callback asks for are then queued and applied by the next UpdateRenderItems,
    /// which the render override runs behind its render thread interlock. Turning it off
    /// applies whatever is queued. Main thread.
    void SetDeferCallbackRemovals(bool defer);

private:

    MayaHydraSceneIndex(
        const MayaHydraInitData& initData,
        bool interactive);

    template <typename AdapterPtr, typename Map>
    AdapterPtr _CreateAdapter(
        const MDagPath&                                                         dag,
        const std::function<AdapterPtr(MayaHydraSceneIndex*, const MDagPath&)>& adapterCreator,
        Map&                                                                    adapterMap,
        bool                                                                    isSprim = false);
    MayaHydraLightAdapterPtr      CreateLightAdapter(const MDagPath& dagPath);
    MayaHydraCameraAdapterPtr     CreateCameraAdapter(const MDagPath& dagPath);
    MayaHydraShapeAdapterPtr      CreateShapeAdapter(const MDagPath& dagPath);
    /// Creates a custom adapter for plugin DAG nodes that have no registered
    /// adapter. Returns null for Maya built-in nodes and for plugin nodes that
    /// already provide their own Hydra data through the Flow Viewport data
    /// producer API (checked via DataProducersNodeHashCodeToSdfPathRegistry).
    MayaHydraCustomDagAdapterPtr CreateCustomAdapter(const MDagPath& dagPath);

    void InsertDag(const MDagPath& dag);

    // Utilities
    bool _GetRenderItem(int fastId, MayaHydraRenderItemAdapterPtr& adapter);
    void _AddPrimAncestors(const SdfPath& path);
    void _RemoveEmptyAncestors(const SdfPath& path);
    // Create the material(s) for a mesh and, when it has more than one shading
    // group, emit one HdGeomSubset (faceSet + material binding) per assignment so
    // per-face/multi-material meshes shade correctly. See the .cpp for details.
    //
    // polygonFaceOffsets maps the mesh's polygons onto the prim's published faces
    // when those are not the polygons themselves (a render item override carrier publishes
    // VP2's triangles); null means the faces ARE the polygons. Returns the number
    // of subsets inserted, named geomSubset_0 .. geomSubset_<n-1>.
    int _InsertGeomSubsetsForMesh(
        const MDagPath&   dag,
        const SdfPath&    meshPrimId,
        const VtIntArray* polygonFaceOffsets = nullptr);
    // Re-publish a carrier shaded prim's geomSubsets: remove the ones it had,
    // insert the current set.
    void _UpdateRenderItemOverrideGeomSubsets(
        const MayaHydraRenderItemPayload& customData,
        MayaHydraRenderItemOverrideAdapter&    carrier);
    void _AddRenderItem(const MayaHydraRenderItemAdapterPtr& ria);
    void _RemoveRenderItem(int fastId);

    // ---- Render item override carrier harvest -------------------------
    // Carrier render items arrive from Maya with their geometry already
    // translated (MayaHydraRenderItemPayload via MRenderItem custom data), so
    // they skip MGeometry translation: UpdateRenderItems serves each through a
    // MayaHydraRenderItemOverrideAdapter, from the payload.

    /// True when the render item override carrier path is active: the plugin has
    /// registered the creator (SetRenderItemOverrideEnabled). Off means we
    /// never pay a getCustomData() probe per render item on the stock path.
    static bool _RenderItemOverrideEnabled();
    static bool _renderItemOverrideEnabled;
    // Drop the carrier adapters (and so the prims) of a shape being deleted.
    void _RemoveCarriersOf(const MObject& obj);

    bool
    _GetRenderItemMaterial(const MRenderItem& ri, SdfPath& material, MObject& shadingEngineNode);
    SdfPath _GetRenderItemPrimPath(const MRenderItem& ri);
    SdfPath GetMaterialPath(const MObject& obj);
    friend class MtohRenderOverride;
    friend class MAYAHYDRA_NS_DEF::BatchRenderer;
    void _Destroy();

private:
    SdfPath         _ID;
    MayaHydraParams _params;

    HdRenderIndex* _renderIndex = nullptr;
    Hgi*           _hgi = nullptr;
    bool           _isTearingDown = false;

    // See GetCurrentFrame().
    double _currentFrame = 0.0;

    // See SetDeferCallbackRemovals(): render item fast ids whose removal waits for the next
    // UpdateRenderItems.
    bool             _deferCallbackRemovals = false;
    std::vector<int> _deferredRenderItemRemovals;
    void             _ApplyDeferredRenderItemRemovals();

    // Velocity motion samples (MAYAHYDRA_MOTION_SAMPLING_MODE=velocity): adapters
    // whose last published keys carry motion. A frame that brings an adapter no
    // new matrix / points sends it no notification, so Storm would keep those
    // keys - a streak on an object that stopped moving. UpdateRenderItems
    // re-dirties every entry that was not refreshed this frame, once, then drops
    // it. Keyed by pointer, held weakly: adapters are owned elsewhere.
    std::unordered_map<MayaHydraRenderItemAdapter*, std::weak_ptr<MayaHydraRenderItemAdapter>>
        _velocityBlurred;

    // Adapters
    AdapterMap<MayaHydraLightAdapterPtr>                   _lightAdapters;
    AdapterMap<MayaHydraCameraAdapterPtr>                  _cameraAdapters;
    AdapterMap<MayaHydraShapeAdapterPtr>                   _shapeAdapters;
    AdapterMap<MayaHydraRenderItemAdapterPtr>              _renderItemsAdapters;
    std::unordered_map<int, MayaHydraRenderItemAdapterPtr> _renderItemsAdaptersFast;
    // Fast ids of the selection highlight wires UpdateRenderItems skipped (not translated, so not
    // in _renderItemsAdaptersFast), to skip them again without classifying them on every delta.
    std::unordered_set<int>                                _skippedHighlightWires;
    AdapterMap<MayaHydraMaterialAdapterPtr>                _materialAdapters;
    AdapterMap<MayaHydraCustomDagAdapterPtr>              _customAdapters;
    std::vector<MCallbackId>                               _callbacks;
    std::vector<std::tuple<SdfPath, MObject>>              _adaptersToRecreate;
    std::vector<std::tuple<SdfPath, uint32_t>>             _adaptersToRebuild;

    std::vector<MObject> _addedNodes;
    using LightAdapterCreator
        = std::function<MayaHydraLightAdapterPtr(MayaHydraSceneIndex*, const MDagPath&)>;
    std::vector<std::pair<MObject, LightAdapterCreator>> _lightsToAdd;
    using CameraAdapterCreator
        = std::function<MayaHydraCameraAdapterPtr(MayaHydraSceneIndex*, const MDagPath&)>;
    std::vector<std::pair<MObject, CameraAdapterCreator>> _camerasToAdd;
    std::vector<MObject>                                  _customNodesToAdd;
    std::vector<SdfPath>                                  _materialTagsChanged;
    // Deferred dirtying state, see DeferDirtyScope. A map: many animated cameras, lights and
    // materials can be dirtied each frame, and a script can set values many times between two
    // renders, so a lookup must not depend on their number.
    // The map is guarded by the mutex: HasDeferredDirty() is called while Hydra reads prims, on
    // other threads than the Maya callbacks that fill it.
    int                _deferDirtyDepth { 0 };
    mutable std::mutex _deferredDirtyMutex;
    std::unordered_map<SdfPath, HdDataSourceLocatorSet, SdfPath::Hash> _deferredDirtyLocators;
    // Sends \p entries now and counts the notice, see GetDirtyNoticeCount().
    void _SendDirtyPrims(const HdSceneIndexObserver::DirtiedPrimEntries& entries);
    // See GetDirtyNoticeCount().
    std::atomic<uint64_t>                                 _dirtyNoticeCount { 0 };

    static SdfPath _fallbackMaterial;

    bool _shadowsEnabled = true;
    bool _renderCollectionChanged = false;
    bool _isHdSt = false;

    SdfPath _rprimPath;
    SdfPath _sprimPath;
    SdfPath _materialPath;

    // Shared by all instances: the fallback path mapper is unset with the last one.
    std::shared_ptr<MayaHydraFallbackPathMapperRegistration> _fallbackPathMapperRegistration;

    bool _interactive{true};
};

PXR_NAMESPACE_CLOSE_SCOPE

#endif // MAYAHYDRASCENEINDEX_H
