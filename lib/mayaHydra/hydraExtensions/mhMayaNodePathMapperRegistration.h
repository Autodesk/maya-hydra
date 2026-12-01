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

#include <pxr/usd/sdf/path.h>

#include <maya/MMessage.h>
#include <maya/MObject.h>
#include <maya/MObjectHandle.h>

#include <ufe/observer.h>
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
/// the node is added to the model, so it follows the node:
/// - On rename or reparent of the node or of an ancestor (UFE scene
///   notifications), e.g. rename, group, parent, undo / redo of those, and the
///   renames that complete a duplicate.
/// - After a file import, from the node's DAG path.  While Maya imports
///   nodes, e.g. on paste, a node can be added to the model with the DAG path
///   of another node, then renamed without a UFE notification.
///
/// A failed registration, e.g. because the path is temporarily that of
/// another node, is retried on these events: it is not an error.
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

    //! The UFE path last read from the node, registered or not.
    const Ufe::Path& GetAppPath() const { return _appPath; }

    //! True if the path mapper is registered for GetAppPath().
    bool IsRegistered() const { return _registered; }

    //! Read the node's current UFE path from its DAG path, and register the
    //! path mapper for it if it is not registered for that path yet.
    MAYAHYDRALIB_API
    void Sync();

    //! The UFE path oldPrefix, the node's or an ancestor's, is now newPrefix:
    //! move the registration if GetAppPath() is at or under oldPrefix.  The
    //! new path comes from the notification, not from the DAG, as Maya can
    //! notify a reparent before the DAG changes, e.g. on "parent -world".
    MAYAHYDRALIB_API
    void PathChanged(const Ufe::Path& oldPrefix, const Ufe::Path& newPrefix);

private:
    void _SetAppPath(const Ufe::Path& appPath);
    void _Unregister();

    const MObjectHandle   _node;
    const PXR_NS::SdfPath _sceneIndexPathPrefix;
    Ufe::Path             _appPath;
    bool                  _registered { false };
    Ufe::Observer::Ptr    _sceneObserver;
    MCallbackId           _afterImportCbId { 0 };
};

} // namespace MAYAHYDRA_NS_DEF

#endif // MH_MAYA_NODE_PATH_MAPPER_REGISTRATION_H
