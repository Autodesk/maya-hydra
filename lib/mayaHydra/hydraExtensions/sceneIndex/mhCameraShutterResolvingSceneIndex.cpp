//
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

#include "mhCameraShutterResolvingSceneIndex.h"

#include <pxr/imaging/hd/cameraSchema.h>
#include <pxr/imaging/hd/overlayContainerDataSource.h>
#include <pxr/imaging/hd/retainedDataSource.h>
#include <pxr/imaging/hd/sceneIndexPrimView.h>
#include <pxr/imaging/hd/tokens.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace MAYAHYDRA_NS_DEF {

namespace {

bool isCamera(const TfToken& primType) { return primType == HdPrimTypeTokens->camera; }

const HdDataSourceLocatorSet& shutterLocators()
{
    static const HdDataSourceLocatorSet locators {
        HdDataSourceLocator(HdCameraSchemaTokens->camera, HdCameraSchemaTokens->shutterOpen),
        HdDataSourceLocator(HdCameraSchemaTokens->camera, HdCameraSchemaTokens->shutterClose)
    };
    return locators;
}

} // namespace

MhCameraShutterResolvingSceneIndexRefPtr
MhCameraShutterResolvingSceneIndex::New(const HdSceneIndexBaseRefPtr& inputSceneIndex)
{
    return TfCreateRefPtr(new MhCameraShutterResolvingSceneIndex(inputSceneIndex));
}

MhCameraShutterResolvingSceneIndex::MhCameraShutterResolvingSceneIndex(
    const HdSceneIndexBaseRefPtr& inputSceneIndex)
    : HdSingleInputFilteringSceneIndexBase(inputSceneIndex)
    , InputSceneIndexUtils(inputSceneIndex)
{
    for (const SdfPath& primPath : HdSceneIndexPrimView(inputSceneIndex)) {
        if (isCamera(inputSceneIndex->GetPrim(primPath).primType)) {
            _cameraPaths.insert(primPath);
        }
    }
}

void MhCameraShutterResolvingSceneIndex::SetViewportCamera(
    const std::string& viewport,
    const SdfPath&     camera)
{
    const auto    it = _viewportCameras.find(viewport);
    const SdfPath oldCamera = (it != _viewportCameras.end()) ? it->second : SdfPath();
    if (oldCamera == camera) {
        // Nothing changed, viewport already blurs the camera.
        return;
    }
    // Whether some viewport blurred each camera before the change.
    const bool oldCameraWasBlurred = !oldCamera.IsEmpty();
    const bool newCameraWasBlurred = !camera.IsEmpty() && IsMotionBlurred(camera);

    if (camera.IsEmpty()) {
        _viewportCameras.erase(it);
    } else {
        _viewportCameras[viewport] = camera;
    }

    HdSceneIndexObserver::DirtiedPrimEntries dirtied;
    const auto dirty = [&](const SdfPath& cameraPath) {
        if (_cameraPaths.count(cameraPath)) {
            dirtied.emplace_back(cameraPath, shutterLocators());
        }
    };
    if (oldCameraWasBlurred && !IsMotionBlurred(oldCamera)) {
        dirty(oldCamera);
    }
    if (!camera.IsEmpty() && !newCameraWasBlurred) {
        dirty(camera);
    }
    if (!dirtied.empty()) {
        _SendPrimsDirtied(dirtied);
    }
}

bool MhCameraShutterResolvingSceneIndex::IsMotionBlurred(const SdfPath& camera) const
{
    for (const auto& viewportAndCamera : _viewportCameras) {
        if (viewportAndCamera.second == camera) {
            return true;
        }
    }
    return false;
}

HdSceneIndexPrim MhCameraShutterResolvingSceneIndex::GetPrim(const SdfPath& primPath) const
{
    HdSceneIndexPrim prim = GetInputSceneIndex()->GetPrim(primPath);
    if (!isCamera(prim.primType) || !prim.dataSource) {
        return prim;
    }

    if (IsMotionBlurred(primPath)) {
        // The shutter its producer gives.
        return prim;
    }

    // When camera motion blur is disabled, reset to 0.
    using DoubleDs = HdRetainedTypedSampledDataSource<double>;
    prim.dataSource = HdOverlayContainerDataSource::New(
        HdRetainedContainerDataSource::New(
            HdCameraSchemaTokens->camera,
            HdRetainedContainerDataSource::New(
                HdCameraSchemaTokens->shutterOpen,
                DoubleDs::New(0.0),
                HdCameraSchemaTokens->shutterClose,
                DoubleDs::New(0.0))),
        prim.dataSource);
    return prim;
}

void MhCameraShutterResolvingSceneIndex::_PrimsAdded(
    const HdSceneIndexBase&                       sender,
    const HdSceneIndexObserver::AddedPrimEntries& entries)
{
    for (const auto& entry : entries) {
        if (isCamera(entry.primType)) {
            _cameraPaths.insert(entry.primPath);
        } else {
            _cameraPaths.erase(entry.primPath);
        }
    }
    _SendPrimsAdded(entries);
}

void MhCameraShutterResolvingSceneIndex::_PrimsRemoved(
    const HdSceneIndexBase&                         sender,
    const HdSceneIndexObserver::RemovedPrimEntries& entries)
{
    for (const auto& entry : entries) {
        auto it = _cameraPaths.lower_bound(entry.primPath);
        while (it != _cameraPaths.end() && it->HasPrefix(entry.primPath)) {
            it = _cameraPaths.erase(it);
        }
    }
    _SendPrimsRemoved(entries);
}

void MhCameraShutterResolvingSceneIndex::_PrimsDirtied(
    const HdSceneIndexBase&                         sender,
    const HdSceneIndexObserver::DirtiedPrimEntries& entries)
{
    _SendPrimsDirtied(entries);
}

} // namespace MAYAHYDRA_NS_DEF
