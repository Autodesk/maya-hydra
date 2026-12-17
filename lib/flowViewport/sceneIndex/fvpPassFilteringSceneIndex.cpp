// Copyright 2025 Autodesk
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

#include "fvpPassFilteringSceneIndex.h"
#include "flowViewport/fvpUtils.h"
#include "flowViewport/tokens.h"

#include <pxr/imaging/hd/legacyDisplayStyleSchema.h>
#include <pxr/imaging/hd/materialBindingsSchema.h>
#include <pxr/imaging/hd/purposeSchema.h>
#include <pxr/imaging/hd/repr.h>
#include <pxr/imaging/hd/sceneIndexPrimView.h>
#include <pxr/imaging/hd/tokens.h>

#include <algorithm>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

// Check if the given SdfPath is prefixed by any of the paths in the vector.
bool isPrefixedBySdfPath(const SdfPath& pathToCheck, const SdfPathVector& paths)
{
    if (paths.empty()) {
        return false;
    }

    for (const auto& path : paths) {
        if (pathToCheck.HasPrefix(path)) {
            return true;
        }
    }

    return false;
}

bool isRprimType(const TfToken& primType)
{
    return std::find(HdRprimTypeTokens->allTokens.begin(), HdRprimTypeTokens->allTokens.end(), primType) != HdRprimTypeTokens->allTokens.end();
}

const HdDataSourceLocatorSet& _GetFilterAffectingLocators()
{
    static const HdDataSourceLocatorSet locators = {
        HdPurposeSchema::GetDefaultLocator(),
        HdMaterialBindingsSchema::GetDefaultLocator(),
        HdLegacyDisplayStyleSchema::GetDefaultLocator(),
    };
    return locators;
}

} // namespace

namespace FVP_NS_DEF {
    
PassFilteringSceneIndexRefPtr PassFilteringSceneIndex::New(
    const HdSceneIndexBaseRefPtr& inputSceneIndex,
    const Fvp::FramePassConstDataPtr& framePassData)
{
    // If we return TfCreateRefPtr directly, Clang will destroy the rvalue before
    // returning, which means we will return a null pointer. To avoid this, store 
    // the pointer in an lvalue first and return that.
    auto refPtr = TfCreateRefPtr(new PassFilteringSceneIndex(inputSceneIndex, framePassData));
    return refPtr;
}

PassFilteringSceneIndex::PassFilteringSceneIndex(
    HdSceneIndexBaseRefPtr const& inputSceneIndex,
    const Fvp::FramePassConstDataPtr& framePassData)
    : HdSingleInputFilteringSceneIndexBase(inputSceneIndex)
    , InputSceneIndexUtils(inputSceneIndex)
    , _framePassData(framePassData)
{
    for (const SdfPath& primPath : HdSceneIndexPrimView(GetInputSceneIndex())) {
        _UpdateFilteringStatus(primPath);
    }
}

bool PassFilteringSceneIndex::_IsFilteredOut(const PXR_NS::SdfPath& primPath) const
{
    const auto it = _filteredPrims.find(primPath);
    return it != _filteredPrims.end() && it->second;
}

void PassFilteringSceneIndex::_SetFilteredOut(const SdfPath& primPath, bool filteredOut)
{
    if (filteredOut) {
        _filteredPrims[primPath] = true;
        return;
    }
    const auto it = _filteredPrims.find(primPath);
    if (it != _filteredPrims.end()) {
        it->second = false;
    }
}

bool PassFilteringSceneIndex::_ShouldBeFilteredOut(const SdfPath& primPath) const
{
    // Clean version without logging
    if (!(_framePassData && _framePassData->_framePass) ) {
        return true; // Safety check, exclude if no pass name
    }

    if (primPath.IsAbsoluteRootPath()) {
        return false; // Always include root prims
    }

    // Fast checks that don't require GetPrim() - do these first for performance
    // Include paths: if specified and prim matches, definitely include it (workaround for special cases)
    if (!_framePassData->_includePaths.empty()
        && isPrefixedBySdfPath(primPath, _framePassData->_includePaths)) {
        return false; // Prim is in the include paths, it will be rendered
    }

    // Exclude paths: if specified and prim matches, definitely exclude it (workaround for special cases)
    if (!_framePassData->_excludePaths.empty()
        && isPrefixedBySdfPath(primPath, _framePassData->_excludePaths)) {
        return true; // Prim is in the exclude paths, it will be skipped
    }

    // Now do the expensive GetPrim() call only when necessary
    const HdSceneIndexBaseRefPtr& inputSceneIndex = GetInputSceneIndex();
    if (!inputSceneIndex) {
        return false; // No input scene index, include by default
    }

    HdSceneIndexPrim prim = inputSceneIndex->GetPrim(primPath);

    // A geomSubset is part of its parent rprim, so it follows the parent's filtering status.
    // Keeping it after its parent was filtered out makes the render index emulation mark the
    // missing parent rprim dirty each time the subset is dirtied, which fails a TF_VERIFY in
    // HdChangeTracker (HYDRA-2746).
    if (prim.primType == HdPrimTypeTokens->geomSubset) {
        return _IsFilteredOut(primPath.GetParentPath());
    }

    if (!isRprimType(prim.primType)) {
        if ((prim.primType == FvpGenerativeProceduralTokens->hydraGenerativeProcedural
             || prim.primType == FvpGenerativeProceduralTokens->resolvedHydraGenerativeProcedural) 
            && _generativeProceduralPaths.find(primPath) == _generativeProceduralPaths.end()) {
            _generativeProceduralPaths.insert(primPath);
        }

        if (prim.primType == HdPrimTypeTokens->material) {
            // With Hydra Generative Procedurals, the materials are still considered "unused" 
            // by this step because the geometry hasn't been expanded yet. This ensures
            // that materials that will be bound to procedural geometry are not filtered out.
            bool hasProceduralParent = false;
            if (!_generativeProceduralPaths.empty()) {
                SdfPath ancestorPath = primPath.GetParentPath();
                while (!ancestorPath.IsAbsoluteRootPath() && !hasProceduralParent
                       && !ancestorPath.IsEmpty()) {
                    if (_generativeProceduralPaths.count(ancestorPath) != 0) {
                        hasProceduralParent = true;
                    }
                    ancestorPath = ancestorPath.GetParentPath();
                }
            }
        
            if (!hasProceduralParent && _materialUseCounts.find(primPath) == _materialUseCounts.end()) {
                // Filter out unused materials
                return true;
            }
        }

        if (_framePassData->_removeLights && HdPrimTypeIsLight(prim.primType)) {
            return true; // Lights filtered out
        }

        return false; // Include non-Rprims by default
    }

    // Now apply the main filtering logic based on purpose render tags
    if (prim.dataSource) {
        const TfToken purposeRenderTag = GetPurposeRenderTag(prim.dataSource);//From fvpUtils
        if (!purposeRenderTag.IsEmpty()) {
            return (_framePassData->_includeRenderTags.find(purposeRenderTag)
                   == _framePassData->_includeRenderTags.end());
        } else {
            return !_framePassData->_supportPrimsWithNoPurposeRenderTag;
        }
    } else {
        // No data source
    }

    return false; // will be rendered.
}

HdSceneIndexObserver::AddedPrimEntries PassFilteringSceneIndex::_UpdateFilteringStatus(const PXR_NS::SdfPath& primPath, bool dirtied, bool resync)
{
    HdSceneIndexObserver::AddedPrimEntries updatedPrims;

    bool isFilteredOut = _IsFilteredOut(primPath);
    bool shouldBeFilteredOut = _ShouldBeFilteredOut(primPath);

    if (!isFilteredOut && shouldBeFilteredOut) {
        _SetFilteredOut(primPath, true);
        // The geomSubset children go first: removing a subset marks its parent rprim dirty in
        // the render index emulation, so the parent must still be there at that point.
        _UpdateGeomSubsetChildren(primPath, updatedPrims);
        updatedPrims.emplace_back(primPath, TfToken());
    } else if (isFilteredOut && !shouldBeFilteredOut) {
        _SetFilteredOut(primPath, false);
        // The parent goes first, for the same reason: adding a subset marks its parent dirty.
        updatedPrims.emplace_back(primPath, GetInputSceneIndex()->GetPrim(primPath).primType);
        _UpdateGeomSubsetChildren(primPath, updatedPrims);
    } else if (!isFilteredOut && !shouldBeFilteredOut && resync) {
        updatedPrims.emplace_back(primPath, GetInputSceneIndex()->GetPrim(primPath).primType);
    }

    bool updateMaterial = (isFilteredOut != shouldBeFilteredOut) || (!isFilteredOut && !shouldBeFilteredOut && dirtied);
    if (updateMaterial) {
        auto materialUpdates = _UpdateMaterialEntry(primPath);
        updatedPrims.insert(updatedPrims.end(), materialUpdates.begin(), materialUpdates.end());
    }

    return updatedPrims;
}

void PassFilteringSceneIndex::_UpdateGeomSubsetChildren(
    const SdfPath& primPath,
    HdSceneIndexObserver::AddedPrimEntries& updatedPrims)
{
    // Only runs when the filtering status of primPath changes, so the cost follows the number
    // of changed prims, not the scene size.
    const HdSceneIndexBaseRefPtr& inputSceneIndex = GetInputSceneIndex();
    for (const SdfPath& childPath : inputSceneIndex->GetChildPrimPaths(primPath)) {
        if (inputSceneIndex->GetPrim(childPath).primType != HdPrimTypeTokens->geomSubset) {
            continue;
        }
        const auto childUpdates = _UpdateFilteringStatus(childPath, false);
        updatedPrims.insert(updatedPrims.end(), childUpdates.begin(), childUpdates.end());
    }
}

HdSceneIndexObserver::AddedPrimEntries PassFilteringSceneIndex::_RemoveMaterialEntry(const PXR_NS::SdfPath& primPath)
{
    auto itMaterialPath = _primsToMaterialPaths.find(primPath);
    if (itMaterialPath != _primsToMaterialPaths.end()) {
        auto materialPath = itMaterialPath->second;
        _primsToMaterialPaths.erase(primPath);
        _materialUseCounts[materialPath]--;
        if (_materialUseCounts[materialPath] == 0) {
            _materialUseCounts.erase(materialPath);
            // If no one's using the material and we should filter it out, do so.
            if (_ShouldBeFilteredOut(materialPath)) {
                _SetFilteredOut(materialPath, true);
                return {{materialPath, TfToken()}};
            }
        }
    }

    return {};
}

HdSceneIndexObserver::AddedPrimEntries PassFilteringSceneIndex::_UpdateMaterialEntry(const PXR_NS::SdfPath& primPath)
{
    if (_IsFilteredOut(primPath)) {
        return _RemoveMaterialEntry(primPath);
    }
    HdSceneIndexPrim prim = GetInputSceneIndex()->GetPrim(primPath);
    if (!isRprimType(prim.primType)) {
        return _RemoveMaterialEntry(primPath);
    }
    auto materialPath = GetMaterialPath(prim.dataSource);
    if (materialPath.IsEmpty()) {
        return _RemoveMaterialEntry(primPath);
    }

    // Do some checks to see if the material needs to have displacement to be relevant
    bool requireDisplacement = prim.primType == HdPrimTypeTokens->basisCurves;
    // Check if it's a wireframe
    if (!requireDisplacement) {
        auto displayStyle = HdLegacyDisplayStyleSchema::GetFromParent(prim.dataSource);
        if (displayStyle.IsDefined() && displayStyle.GetReprSelector()) {
            auto reprSelector = displayStyle.GetReprSelector()->GetTypedValue(0);
            if (!reprSelector.empty()
                && (reprSelector[0] == HdReprTokens->wire || reprSelector[0] == HdReprTokens->refinedWire)) {
                requireDisplacement = true;
            }
        }
    }
    if (requireDisplacement && !MaterialHasDisplacement(GetInputSceneIndex()->GetPrim(materialPath))) {
        return _RemoveMaterialEntry(primPath);
    }

    auto prevMaterialPath = _primsToMaterialPaths.find(primPath);
    if (prevMaterialPath == _primsToMaterialPaths.end() || materialPath != prevMaterialPath->second) {
        auto updatedPrims = _RemoveMaterialEntry(primPath);
        // Add the new material entry
        _primsToMaterialPaths[primPath] = materialPath;
        _materialUseCounts[materialPath]++;
        if (_materialUseCounts[materialPath] == 1) {
            // If the material was previously filtered out, unfilter it
            if (_IsFilteredOut(materialPath)) {
                _SetFilteredOut(materialPath, false);
                updatedPrims.emplace_back(materialPath, HdPrimTypeTokens->material);
            }
        }
        return updatedPrims;
    }

    return {};
}

HdSceneIndexPrim PassFilteringSceneIndex::GetPrim(const SdfPath& primPath) const
{
    if (_IsFilteredOut(primPath)) {
        return {}; // Return empty prim
    }
    return GetInputSceneIndex()->GetPrim(primPath);
}

SdfPathVector PassFilteringSceneIndex::GetChildPrimPaths(const SdfPath& primPath) const
{
    // We only filter prims, not paths, so defer to the input scene index
    return GetInputSceneIndex()->GetChildPrimPaths(primPath);
}

void PassFilteringSceneIndex::DirtyPrimsFromPurposeRenderTag(const TfToken purposeRenderTag)
{
    auto& inputSceneIndex = GetInputSceneIndex();
    if (inputSceneIndex) {
        // Update the whole scene
        HdSceneIndexObserver::AddedPrimEntries updatedEntries;
        for (const SdfPath& primPath : HdSceneIndexPrimView(inputSceneIndex)) {
            auto updatedPrims = _UpdateFilteringStatus(primPath, false);
            updatedEntries.insert(updatedEntries.end(), updatedPrims.begin(), updatedPrims.end());
        }
        if (!updatedEntries.empty()) {
            _SendPrimsAdded(updatedEntries);
        }
    }
}

void PassFilteringSceneIndex::_PrimsAdded(
    const HdSceneIndexBase &sender,
    const HdSceneIndexObserver::AddedPrimEntries &entries)
{
    HdSceneIndexObserver::AddedPrimEntries addedEntries;
    
    for (const auto& addedEntry : entries) {
        auto updatedPrims = _UpdateFilteringStatus(addedEntry.primPath, true, true);
        addedEntries.insert(addedEntries.end(), updatedPrims.begin(), updatedPrims.end());
    }

    if (!addedEntries.empty()) {
        _SendPrimsAdded(addedEntries);
    }
}

void PassFilteringSceneIndex::_PrimsRemoved(
    const HdSceneIndexBase &sender,
    const HdSceneIndexObserver::RemovedPrimEntries &entries)
{
    // 1. Update the scene filtering
    HdSceneIndexObserver::AddedPrimEntries updatedEntries;

    // Each removed entry only visits its own subtree in our containers, so the
    // cost is proportional to the removed prims rather than to the scene size.
    for (const auto& removedEntry : entries) {
        const SdfPath& removedPath = removedEntry.primPath;

        // Remove material entries on the prim and its children. This is done before
        // erasing from _filteredPrims, as _RemoveMaterialEntry can filter out materials.
        for (auto it = _primsToMaterialPaths.lower_bound(removedPath);
             it != _primsToMaterialPaths.end() && it->first.HasPrefix(removedPath);) {
            // _RemoveMaterialEntry erases the current element, so advance first.
            const SdfPath primPath = (it++)->first;
            auto materialUpdates = _RemoveMaterialEntry(primPath);
            updatedEntries.insert(updatedEntries.end(), materialUpdates.begin(), materialUpdates.end());
        }

        // Remove the prim and its children from our filtered prims data
        if (removedPath.IsAbsoluteRootPath()) {
            _filteredPrims.clear();
        } else {
            _filteredPrims.erase(removedPath);
        }

        // Remove generative procedural entries on the prim and its children
        EraseSelfAndDescendants(removedPath, _generativeProceduralPaths);
    }
    if (!updatedEntries.empty()) {
        _SendPrimsAdded(updatedEntries);
    }

    // 2. Send out the prims removed notifications
    if (!entries.empty()) {
        _SendPrimsRemoved(entries);
    }
}

void PassFilteringSceneIndex::_PrimsDirtied(
    const HdSceneIndexBase &sender,
    const HdSceneIndexObserver::DirtiedPrimEntries &entries)
{
    const HdDataSourceLocatorSet& filterLocators = _GetFilterAffectingLocators();

    HdSceneIndexObserver::AddedPrimEntries addedEntries;
    HdSceneIndexObserver::DirtiedPrimEntries dirtiedEntries;
    dirtiedEntries.reserve(entries.size());

    for (const auto& entry : entries) {
        if (entry.dirtyLocators.Intersects(filterLocators)) {
            auto addedPrims = _UpdateFilteringStatus(entry.primPath);
            addedEntries.insert(addedEntries.end(), addedPrims.begin(), addedPrims.end());
        }
        if (!_IsFilteredOut(entry.primPath)) {
            dirtiedEntries.emplace_back(entry);
        }
    }

    if (!addedEntries.empty()) {
        _SendPrimsAdded(addedEntries);
    }
    if (!dirtiedEntries.empty()) {
        _SendPrimsDirtied(dirtiedEntries);
    }
}

} // namespace FVP_NS_DEF
