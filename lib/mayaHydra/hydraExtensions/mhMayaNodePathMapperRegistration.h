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
#ifndef MH_MAYA_NODE_PATH_MAPPER_REGISTRATION_H
#define MH_MAYA_NODE_PATH_MAPPER_REGISTRATION_H

#include <mayaHydraLib/api.h>
#include <mayaHydraLib/mhMayaNodePathTracker.h>

#include <pxr/usd/sdf/path.h>

#include <maya/MObject.h>

#include <ufe/path.h>

#include <memory>

namespace MAYAHYDRA_NS_DEF {

/// \class MayaNodePathMapperRegistration
///
/// Maps the UFE path of a Maya DAG node to a scene index path prefix, for
/// selection highlighting, for the lifetime of the object.  Create it when the
/// node is added to the model, destroy it when the node is removed.
///
/// The registration is keyed by the node's UFE path, which can change after
/// the node is added to the model: it follows the path given by a
/// MayaNodePathTracker.
///
/// A failed registration, e.g. because the path is temporarily that of
/// another node while Maya reads a file, is not an error: the path is marked
/// uncertain and the registration is retried when the path is read again.
///
/// An instanced node is mapped through one of its DAG paths only.
/// Main thread only.
///
class MayaNodePathMapperRegistration
{
public:
    using Ptr = std::unique_ptr<MayaNodePathMapperRegistration>;

    //! Register a Fvp::PrefixPathMapper from the UFE path of dagNode to
    //! sceneIndexPathPrefix.
    MAYAHYDRALIB_API
    MayaNodePathMapperRegistration(const MObject& dagNode, const PXR_NS::SdfPath& sceneIndexPathPrefix);

    //! Unregister the path mapper.
    MAYAHYDRALIB_API
    ~MayaNodePathMapperRegistration();

    MayaNodePathMapperRegistration(const MayaNodePathMapperRegistration&) = delete;
    MayaNodePathMapperRegistration& operator=(const MayaNodePathMapperRegistration&) = delete;

    //! The UFE path of the last registration attempt, registered or not.
    const Ufe::Path& GetAppPath() const { return _appPath; }

    //! True if the path mapper is registered for GetAppPath().
    bool IsRegistered() const { return _registered; }

private:
    void _Register(const Ufe::Path& appPath);
    void _Unregister();

    const PXR_NS::SdfPath _sceneIndexPathPrefix;
    Ufe::Path             _appPath;
    bool                  _registered { false };
    // Last: its callback uses the members above.
    MayaNodePathTracker _tracker;
};

} // namespace MAYAHYDRA_NS_DEF

#endif // MH_MAYA_NODE_PATH_MAPPER_REGISTRATION_H
