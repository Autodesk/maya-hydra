//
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

//Local headers
#include "fvpLightsManagementSceneIndex.h"

#include <flowViewport/selection/fvpPathMapperRegistry.h>

//USD/Hydra headers
#include <pxr/imaging/hd/tokens.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/overlayContainerDataSource.h>
#include <pxr/imaging/hd/containerDataSourceEditor.h>
#include <pxr/imaging/hd/sceneIndexPrimView.h>
#include <pxr/imaging/hd/light.h>
#include <pxr/imaging/hd/version.h>
#if HD_API_VERSION >= 115
#include <pxr/imaging/hd/geomSubsetSchema.h>
#endif
#include <pxr/imaging/hd/lightSchema.h>
#include <pxr/imaging/hd/selectionSchema.h>
#include <pxr/imaging/hd/selectionsSchema.h>
#include <pxr/imaging/glf/simpleLight.h>
#include <pxr/imaging/hdx/simpleLightTask.h>
#include <pxr/usd/usdLux/tokens.h>

//std
#include <array>


PXR_NAMESPACE_USING_DIRECTIVE

namespace {

// Helper function to extract a value from a light data source.
template <typename T>
T _GetLightData(const HdContainerDataSourceHandle& primDataSource, const TfToken& name)
{
    if (auto lightSchema = HdLightSchema::GetFromParent(primDataSource)) {
        if (auto dataSource
            = HdTypedSampledDataSource<T>::Cast(lightSchema.GetContainer()->Get(name))) {
            return dataSource->GetTypedValue(0.0f);
        }
    }

    return {};
}

void _DisableLight(HdSceneIndexPrim& prim)
{
    HdContainerDataSourceEditor editor(prim.dataSource);

    const bool isSimpleLight = prim.primType == HdPrimTypeTokens->simpleLight;

    if (isSimpleLight) {
        // A simple light contains in its params a GlfSimpleLight which needs to be disabled
        // by setting its diffuse, specular and ambient to 0
        GlfSimpleLight simpleLight
            = _GetLightData<GlfSimpleLight>(prim.dataSource, HdTokens->params);
        simpleLight.SetDiffuse(GfVec4f(0.0f));
        simpleLight.SetSpecular(GfVec4f(0.0f));
        simpleLight.SetAmbient(GfVec4f(0.0f));
        editor.Set(
            HdLightSchema::GetDefaultLocator().Append(HdTokens->params),
            HdRetainedTypedSampledDataSource<GlfSimpleLight>::New(simpleLight));
    } else {
        // We don't set the intensity to 0 as for domelights this makes the geometry disappear
        static const std::array<TfToken, 3> lightTokens
            = { HdLightTokens->ambient, HdLightTokens->diffuse, HdLightTokens->specular };
        for (const auto& token : lightTokens) {
            editor.Set(
                HdLightSchema::GetDefaultLocator().Append(token),
                HdRetainedTypedSampledDataSource<float>::New(0.0f));
        }
    }

    prim.dataSource = editor.Finish();
}

// Reads a light value through the HdSampledDataSource base rather than the typed
// interface. Light data sources are free to serve their values untyped (the Maya
// light data sources do so for 'params' and 'shadowParams'), in which case a
// HdTypedSampledDataSource cast silently fails.
template <typename T>
bool _GetLightValue(const HdContainerDataSourceHandle& primDataSource, const TfToken& name, T& value)
{
    if (auto lightSchema = HdLightSchema::GetFromParent(primDataSource)) {
        if (auto dataSource = HdSampledDataSource::Cast(lightSchema.GetContainer()->Get(name))) {
            const VtValue v = dataSource->GetValue(0.0f);
            if (v.IsHolding<T>()) {
                value = v.UncheckedGet<T>();
                return true;
            }
        }
    }

    return false;
}

void _DisableShadows(HdSceneIndexPrim& prim)
{
    HdContainerDataSourceEditor editor(prim.dataSource);
    const HdDataSourceLocator   lightLocator = HdLightSchema::GetDefaultLocator();

    if (prim.primType == HdPrimTypeTokens->simpleLight) {
        // Storm takes shadow casting from the GlfSimpleLight and the HdxShadowParams,
        // not from the shadow enable tokens below.
        GlfSimpleLight simpleLight;
        if (_GetLightValue(prim.dataSource, HdTokens->params, simpleLight)) {
            simpleLight.SetHasShadow(false);
            editor.Set(
                lightLocator.Append(HdTokens->params),
                HdRetainedTypedSampledDataSource<GlfSimpleLight>::New(simpleLight));
        }

        HdxShadowParams shadowParams;
        if (_GetLightValue(prim.dataSource, HdLightTokens->shadowParams, shadowParams)) {
            shadowParams.enabled = false;
            editor.Set(
                lightLocator.Append(HdLightTokens->shadowParams),
                HdRetainedTypedSampledDataSource<HdxShadowParams>::New(shadowParams));
        }
    }

    // Typed lights are queried by name, and delegates disagree on the spelling, so
    // override every variant the light adapters answer.
    static const std::array<TfToken, 3> shadowEnableTokens
        = { HdLightTokens->shadowEnable,
            HdLightTokens->hasShadow,
            UsdLuxTokens->inputsShadowEnable };
    for (const auto& token : shadowEnableTokens) {
        editor.Set(
            lightLocator.Append(token), HdRetainedTypedSampledDataSource<bool>::New(false));
    }

    prim.dataSource = editor.Finish();
}

bool _IsPrimOrAncestorSelected(const SdfPath& primPath,  const HdSceneIndexPrim& prim, const HdSceneIndexBaseRefPtr& sceneIndex)
{
    TF_AXIOM(sceneIndex);

    if (prim.dataSource){
        HdSelectionsSchema selectionsSchema = HdSelectionsSchema::GetFromParent(prim.dataSource);
        if (selectionsSchema.IsDefined()) {
            for (size_t selectionId = 0;
                 selectionId < selectionsSchema.GetNumElements(); ++selectionId) {
                if (
#if HD_API_VERSION >= 115
                    !selectionsSchema.GetElement(selectionId).GetGeomSubset()
#else
                    selectionsSchema.GetElement(selectionId).GetFullySelected()
#endif
                    && !selectionsSchema.GetElement(selectionId).GetNestedInstanceIndices()) {
                    return true;//Is selected
                }
            }
        }
    }

    //Recurse with parent path
    const SdfPath parentPath = primPath.GetParentPath();
    if (parentPath != SdfPath::AbsoluteRootPath()) {
        return _IsPrimOrAncestorSelected(parentPath, sceneIndex->GetPrim(parentPath), sceneIndex);
    }

    return false;
}

// The paths at or under prefix. Not SdfPathFindPrefixedRange(): its std::lower_bound is linear on
// set iterators, std::set::lower_bound is logarithmic.
std::pair<std::set<SdfPath>::const_iterator, std::set<SdfPath>::const_iterator>
_FindPrefixedRange(const std::set<SdfPath>& paths, const SdfPath& prefix)
{
    const auto first = paths.lower_bound(prefix);
    auto       last = first;
    while (last != paths.end() && last->HasPrefix(prefix)) {
        ++last;
    }
    return { first, last };
}

} // end of anonymous namespace

/// This is a filtering scene index that manages lights primitives

namespace FVP_NS_DEF {

LightsManagementSceneIndex::LightsManagementSceneIndex(const HdSceneIndexBaseRefPtr& inputSceneIndex, const SdfPath& defaultLightPath) 
    : ParentClass(inputSceneIndex), 
    InputSceneIndexUtils(inputSceneIndex)
    ,_defaultLightPath(defaultLightPath)
{
    for (const SdfPath& path : HdSceneIndexPrimView(inputSceneIndex)) {
        if (HdPrimTypeIsLight(inputSceneIndex->GetPrim(path).primType)) {
            _lightPaths.insert(path);
        }
    }
}

void LightsManagementSceneIndex::SetLightingMode(LightingMode lightingMode) 
{ 
    if (_lightingMode == lightingMode){
        return;
    }

    _lightingMode = lightingMode;
    _DirtyAllLightsPrims();
}

void LightsManagementSceneIndex::SetShadowsEnabled(bool shadowsEnabled)
{
    if (_shadowsEnabled == shadowsEnabled){
        return;
    }

    _shadowsEnabled = shadowsEnabled;
    _DirtyAllLightsPrims();
}

void LightsManagementSceneIndex::_DirtyAllLightsPrims()
{
    HdSceneIndexObserver::DirtiedPrimEntries entries;
    entries.reserve(_lightPaths.size());
    for (const SdfPath& path : _lightPaths) {
        entries.push_back({ path, HdLightSchema::GetDefaultLocator() });
    }
    _SendPrimsDirtied(entries);
}

bool LightsManagementSceneIndex::_IsDefaultLight(const SdfPath& primPath)const
{
    return primPath == _defaultLightPath;
}

HdSceneIndexPrim LightsManagementSceneIndex::GetPrim(const SdfPath& primPath) const
{
    auto prim = GetInputSceneIndex()->GetPrim(primPath);
    auto primType = prim.primType;

    if (!HdPrimTypeIsLight(primType)) {
        return prim; // Return any non-light primitive
    }

    // This is a light
    switch (_lightingMode) {
        case LightingMode::kNoLighting: 
            _DisableLight(prim); 
            break;

        case LightingMode::kSceneLighting:
            //Disable non active lights from maya native data
            if (_disabledLightsPrims.find(primPath) != _disabledLightsPrims.end()) {
                _DisableLight(prim);
            }
            break;

        case LightingMode::kDefaultLighting:
            if (!_IsDefaultLight(primPath)) {
                _DisableLight(prim);
            }
            break;

        case LightingMode::kSelectedLightsOnly: {
            const bool shouldBeUsedForLigthing
                = _IsPrimOrAncestorSelected(primPath, prim, GetInputSceneIndex());
            if (! shouldBeUsedForLigthing) {
                _DisableLight(prim);
            }
            break;
        }
    }

    // The global shadow toggle applies on top of the lighting mode.
    if (!_shadowsEnabled) {
        _DisableShadows(prim);
    }

    return prim;
}

void LightsManagementSceneIndex::_PrimsAdded(
    const HdSceneIndexBase&                       sender,
    const HdSceneIndexObserver::AddedPrimEntries& entries)
{
    // A prim can be re-added with a different type.
    for (const auto& entry : entries) {
        if (HdPrimTypeIsLight(entry.primType)) {
            _lightPaths.insert(entry.primPath);
        } else {
            _lightPaths.erase(entry.primPath);
        }
    }

    if (!_IsObserved()) {
        return;
    }
    _SendPrimsAdded(entries);
}

void LightsManagementSceneIndex::_PrimsRemoved(
    const HdSceneIndexBase&                         sender,
    const HdSceneIndexObserver::RemovedPrimEntries& entries)
{
    // A removed entry removes its whole subtree.
    for (const auto& entry : entries) {
        const auto [first, last] = _FindPrefixedRange(_lightPaths, entry.primPath);
        _lightPaths.erase(first, last);
    }

    if (!_IsObserved()) {
        return;
    }
    _SendPrimsRemoved(entries);
}

void LightsManagementSceneIndex::_PrimsDirtied(
    const HdSceneIndexBase&                         sender,
    const HdSceneIndexObserver::DirtiedPrimEntries& entries)
{
    if (!_IsObserved()) {
        return;
    }

    _SendPrimsDirtied(entries);

    if (_lightingMode != LightingMode::kSelectedLightsOnly) {
        return;
    }

    // A selections dirty maps to no dirty bits on a light, so the lights whose enabled state
    // depends on that selection (the prim or its descendants) must be dirtied explicitly.
    static const HdDataSourceLocator selectionsLocator = HdSelectionsSchema::GetDefaultLocator();
    HdSceneIndexObserver::DirtiedPrimEntries lightEntries;
    for (const auto& entry : entries) {
        if (!entry.dirtyLocators.Intersects(selectionsLocator)) {
            continue;
        }
        const auto [first, last] = _FindPrefixedRange(_lightPaths, entry.primPath);
        for (auto it = first; it != last; ++it) {
            lightEntries.push_back({ *it, HdLightSchema::GetDefaultLocator() });
        }
    }
    if (!lightEntries.empty()) {
        _SendPrimsDirtied(lightEntries);
    }
}

void LightsManagementSceneIndex::SetDisabledLightsPrims(
    const std::set<PXR_NS::SdfPath>& disabledLightsPrims)
{
    if (_disabledLightsPrims != disabledLightsPrims) {
        _disabledLightsPrims = disabledLightsPrims;
        _DirtyAllLightsPrims();
    }
}


}//end of namespace FVP_NS_DEF
