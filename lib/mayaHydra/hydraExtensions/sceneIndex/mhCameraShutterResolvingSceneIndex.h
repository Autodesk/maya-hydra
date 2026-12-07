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

#ifndef MAYA_HYDRA_CAMERA_SHUTTER_RESOLVING_SCENE_INDEX_H
#define MAYA_HYDRA_CAMERA_SHUTTER_RESOLVING_SCENE_INDEX_H

#include "mayaHydraLib/api.h"

#include <flowViewport/sceneIndex/fvpSceneIndexUtils.h>

#include <pxr/imaging/hd/filteringSceneIndex.h>
#include <pxr/usd/sdf/path.h>

#include <map>
#include <string>

namespace MAYAHYDRA_NS_DEF {

class MhCameraShutterResolvingSceneIndex;
typedef PXR_NS::TfRefPtr<MhCameraShutterResolvingSceneIndex>
    MhCameraShutterResolvingSceneIndexRefPtr;

/// \class MhCameraShutterResolvingSceneIndex
///
/// Resolves the motion blur shutter of each camera prim (HdCameraSchema shutterOpen and
/// shutterClose), after the Maya and USD scenes are merged.
///
class MhCameraShutterResolvingSceneIndex
    : public PXR_NS::HdSingleInputFilteringSceneIndexBase
    , public Fvp::InputSceneIndexUtils<MhCameraShutterResolvingSceneIndex>
{
public:
    using PXR_NS::HdSingleInputFilteringSceneIndexBase::_GetInputSceneIndex;

    MAYAHYDRALIB_API
    static MhCameraShutterResolvingSceneIndexRefPtr
    New(const PXR_NS::HdSceneIndexBaseRefPtr& inputSceneIndex);

    // Check if motion blur is turned on/off for a given viewport (panel).
    MAYAHYDRALIB_API
    void SetViewportCamera(const std::string& viewport, const PXR_NS::SdfPath& camera);

    /// Whether some viewport blurs the given camera.
    MAYAHYDRALIB_API
    bool IsMotionBlurred(const PXR_NS::SdfPath& camera) const;

    MAYAHYDRALIB_API
    PXR_NS::HdSceneIndexPrim GetPrim(const PXR_NS::SdfPath& primPath) const override;

    PXR_NS::SdfPathVector GetChildPrimPaths(const PXR_NS::SdfPath& primPath) const override
    {
        return GetInputSceneIndex()->GetChildPrimPaths(primPath);
    }

    ~MhCameraShutterResolvingSceneIndex() override = default;

protected:
    void _PrimsAdded(
        const PXR_NS::HdSceneIndexBase&                       sender,
        const PXR_NS::HdSceneIndexObserver::AddedPrimEntries& entries) override;

    void _PrimsRemoved(
        const PXR_NS::HdSceneIndexBase&                         sender,
        const PXR_NS::HdSceneIndexObserver::RemovedPrimEntries& entries) override;

    void _PrimsDirtied(
        const PXR_NS::HdSceneIndexBase&                         sender,
        const PXR_NS::HdSceneIndexObserver::DirtiedPrimEntries& entries) override;

private:
    MhCameraShutterResolvingSceneIndex(const PXR_NS::HdSceneIndexBaseRefPtr& inputSceneIndex);

    // Every camera prim that currently exists in the scene. Used for dirtying.
    PXR_NS::SdfPathSet _cameraPaths;

    // Which camera each viewport blurs.
    std::map<std::string, PXR_NS::SdfPath> _viewportCameras;
};

} // namespace MAYAHYDRA_NS_DEF

#endif // MAYA_HYDRA_CAMERA_SHUTTER_RESOLVING_SCENE_INDEX_H
