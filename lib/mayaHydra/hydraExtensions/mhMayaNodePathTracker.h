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
#ifndef MH_MAYA_NODE_PATH_TRACKER_H
#define MH_MAYA_NODE_PATH_TRACKER_H

#include <mayaHydraLib/api.h>

#include <maya/MObject.h>
#include <maya/MObjectHandle.h>

#include <ufe/path.h>

#include <functional>

namespace MAYAHYDRA_NS_DEF {

/// \class MayaNodePathTracker
///
/// Tracks the UFE path of a Maya DAG node, for the lifetime of the object.
/// The node's path can change in two ways:
/// - Rename or reparent of the node or of an ancestor, e.g. rename, group,
///   parent, undo / redo of those, and the renames that complete a duplicate.
///   The new path comes from the UFE scene notification, not from the DAG, as
///   Maya can notify a reparent before the DAG changes, e.g. on
///   "parent -world".
/// - File import (e.g. paste), reference create or load, file open.  While
///   Maya reads a file, it adds nodes to the model with a temporary DAG path:
///   the path of the node a pasted node was copied from, or the path before
///   the reference namespace is applied.  It then renames them without a UFE
///   notification.  After the file operation, the path of the nodes tracked
///   since the previous file operation is read again from the DAG.
///
/// All trackers share one UFE scene observer and one set of scene message
/// callbacks.  A path change visits only the trackers at or under the changed
/// path, and a file operation only the trackers created since the previous
/// one, so the cost does not grow with the number of tracked nodes.
///
/// An instanced node is tracked through one of its DAG paths only.
/// Main thread only.
///
class MayaNodePathTracker
{
public:
    //! Called with the new path when the tracked path changes, and on every
    //! resynchronization while the path is uncertain (see SetUncertain()).
    using PathChangedFn = std::function<void(const Ufe::Path& newPath)>;

    //! Track dagNode, from its current DAG path.  pathChanged is not called
    //! for this initial path: read it with GetPath().
    MAYAHYDRALIB_API
    MayaNodePathTracker(const MObject& dagNode, PathChangedFn pathChanged);

    MAYAHYDRALIB_API
    ~MayaNodePathTracker();

    MayaNodePathTracker(const MayaNodePathTracker&) = delete;
    MayaNodePathTracker& operator=(const MayaNodePathTracker&) = delete;

    //! The tracked path; empty if the node had no DAG path when last read.
    const Ufe::Path& GetPath() const { return _path; }

    //! An uncertain path may be wrong, e.g. a registration keyed by it
    //! failed because another node owns it.  While uncertain, the path is read
    //! again from the DAG, instead of following the notification, on the next
    //! path change at or above it, and after every file operation.
    MAYAHYDRALIB_API
    void SetUncertain(bool uncertain);

    bool IsUncertain() const { return _uncertain; }

private:
    class Hub;

    // The node's path from the DAG, empty if it has none.
    Ufe::Path _ReadDagPath() const;

    // Read the path from the DAG again, keeping the current one if the node
    // has no DAG path.  See _SetPath() for force.
    void _Resync(bool force);

    // Set the path and call _pathChanged if it changed, or if force is true.
    void _SetPath(const Ufe::Path& path, bool force);

    const MObjectHandle _node;
    const PathChangedFn _pathChanged;
    Ufe::Path           _path;
    bool                _uncertain { false };
};

} // namespace MAYAHYDRA_NS_DEF

#endif // MH_MAYA_NODE_PATH_TRACKER_H
