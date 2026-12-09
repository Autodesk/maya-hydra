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
#include "mhMayaNodePathTracker.h"

#include <ufeExtensions/Global.h>

#include <maya/MDagPath.h>
#include <maya/MFileIO.h>
#include <maya/MMessage.h>
#include <maya/MSceneMessage.h>
#include <maya/MStatus.h>

#include <ufe/observer.h>
#include <ufe/pathString.h>
#include <ufe/scene.h>
#include <ufe/sceneNotification.h>

#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

namespace MAYAHYDRA_NS_DEF {

// State shared by all trackers: the UFE scene observer, the scene message
// callbacks, and the trackers indexed by path.  Owned by the trackers: created
// with the first one, destroyed with the last one.
class MayaNodePathTracker::Hub : public std::enable_shared_from_this<Hub>
{
public:
    // The current hub, or a new one.
    static std::shared_ptr<Hub> Acquire()
    {
        auto hub = _Instance().lock();
        if (!hub) {
            hub = std::shared_ptr<Hub>(new Hub);
            hub->_Connect();
            _Instance() = hub;
        }
        return hub;
    }

    void Add(MayaNodePathTracker& tracker)
    {
        _trackers.insert(&tracker);
        if (MFileIO::isReadingFile()) {
            // The node's DAG path can be temporary: read it after the file
            // operation.
            _pending.insert(&tracker);
            return;
        }
        // In case a file operation ended without the expected callback.
        _ReadPendingPaths();
        tracker._path = tracker._ReadDagPath();
        _Index(tracker);
    }

    void Remove(MayaNodePathTracker& tracker)
    {
        _trackers.erase(&tracker);
        _pending.erase(&tracker);
        _Unindex(tracker, tracker._path);
    }

    void Reindex(MayaNodePathTracker& tracker, const Ufe::Path& oldPath)
    {
        _Unindex(tracker, oldPath);
        _Index(tracker);
    }

    ~Hub()
    {
        // Once Maya exits, the last trackers can be destroyed by static
        // destructors, after Maya and UFE are torn down: leave the callbacks
        // and the observer to the process exit.
        if (_MayaExiting()) {
            return;
        }
        for (const auto id : _callbackIds) {
            CHECK_MSTATUS(MMessage::removeCallback(id));
        }
        if (_observer) {
            Ufe::Scene::instance().removeObserver(_observer);
        }
    }

private:
    class Observer : public Ufe::Observer
    {
    public:
        explicit Observer(const std::weak_ptr<Hub>& hub)
            : _hub(hub)
        {
        }

        void operator()(const Ufe::Notification& notification) override
        {
            // Keep the hub alive while it dispatches.
            const auto hub = _hub.lock();
            if (!hub) {
                return;
            }
            const auto& sceneChanged = notification.staticCast<Ufe::SceneChanged>();
            if (Ufe::SceneChanged::SceneCompositeNotification == sceneChanged.opType()) {
                const auto& composite
                    = notification.staticCast<Ufe::SceneCompositeNotification>();
                for (const auto& op : composite) {
                    hub->_HandleOp(op);
                }
            } else {
                hub->_HandleOp(sceneChanged);
            }
        }

    private:
        const std::weak_ptr<Hub> _hub;
    };

    Hub() = default;

    // Not in the constructor: needs weak_from_this().
    void _Connect()
    {
        _observer = std::make_shared<Observer>(weak_from_this());
        Ufe::Scene::instance().addObserver(_observer);

        // The file operations during which Maya adds nodes to the model with
        // a temporary DAG path.  Nested operations, e.g. the load of a nested
        // reference, also call them: the paths are read when Maya no longer
        // reads a file.
        for (const auto message : std::initializer_list<MSceneMessage::Message> {
                 MSceneMessage::kAfterImport,
                 MSceneMessage::kAfterCreateReference,
                 MSceneMessage::kAfterLoadReference,
                 MSceneMessage::kAfterOpen }) {
            MStatus    status;
            const auto id
                = MSceneMessage::addCallback(message, &Hub::_FileOperationDoneCb, this, &status);
            if (_Succeeded(status)) {
                _callbackIds.push_back(id);
            }
        }
        MStatus    status;
        const auto id = MSceneMessage::addCallback(
            MSceneMessage::kMayaExiting, &Hub::_MayaExitingCb, nullptr, &status);
        if (_Succeeded(status)) {
            _callbackIds.push_back(id);
        }
    }

    // A plain bool: no static destructor.
    static bool& _MayaExiting()
    {
        static bool exiting = false;
        return exiting;
    }

    static void _MayaExitingCb(void* /* clientData */) { _MayaExiting() = true; }

    // CHECK_MSTATUS, and return whether status is a success.
    static bool _Succeeded(const MStatus& status)
    {
        CHECK_MSTATUS(status);
        return status == MS::kSuccess;
    }

    // Only finds the current hub, for a new tracker: the trackers own it, and
    // nothing else uses this static.  At exit, the statics of this library
    // are destroyed before those of flowViewport, which can still hold data
    // producers, and so trackers.
    static std::weak_ptr<Hub>& _Instance()
    {
        static std::weak_ptr<Hub> instance;
        return instance;
    }

    static std::string _Key(const Ufe::Path& path) { return Ufe::PathString::string(path); }

    void _Index(MayaNodePathTracker& tracker)
    {
        if (!tracker._path.empty()) {
            _byPath.emplace(_Key(tracker._path), &tracker);
        }
    }

    void _Unindex(MayaNodePathTracker& tracker, const Ufe::Path& path)
    {
        if (path.empty()) {
            return;
        }
        const auto range = _byPath.equal_range(_Key(path));
        for (auto it = range.first; it != range.second; ++it) {
            if (it->second == &tracker) {
                _byPath.erase(it);
                return;
            }
        }
    }

    bool _IsAlive(MayaNodePathTracker* tracker) const { return _trackers.count(tracker) != 0; }

    void _HandleOp(const Ufe::SceneCompositeNotification::Op& op)
    {
        if (op.opType != Ufe::SceneChanged::ObjectPathChange
            || (op.subOpType != Ufe::ObjectPathChange::ObjectRename
                && op.subOpType != Ufe::ObjectPathChange::ObjectReparent)
            || !op.item) {
            return;
        }
        // op.path is the path before the change, op.item the item after it.
        _PathChanged(op.path, op.item->path());
    }

    void _PathChanged(const Ufe::Path& oldPrefix, const Ufe::Path& newPrefix)
    {
        if (oldPrefix.empty()) {
            return;
        }
        // The keys at or under oldPrefix share its string prefix.  The range
        // can also hold siblings with a longer name, e.g. |a1 for |a.
        // Trackers waiting for a file operation to end are not indexed.
        const std::string                 key = _Key(oldPrefix);
        std::vector<MayaNodePathTracker*> changed;
        for (auto it = _byPath.lower_bound(key);
             it != _byPath.end() && it->first.compare(0, key.size(), key) == 0;
             ++it) {
            if (it->second->_path.startsWith(oldPrefix)) {
                changed.push_back(it->second);
            }
        }
        for (auto* tracker : changed) {
            if (_IsAlive(tracker)) {
                tracker->_SetPath(tracker->_path.reparent(oldPrefix, newPrefix));
            }
        }
    }

    static void _FileOperationDoneCb(void* clientData)
    {
        // The callbacks are removed with the hub.  Keep it alive while it
        // dispatches.
        const auto hub = static_cast<Hub*>(clientData)->shared_from_this();
        if (!MFileIO::isReadingFile()) {
            hub->_ReadPendingPaths();
        }
    }

    // Read the paths of the trackers added during file operations.
    void _ReadPendingPaths()
    {
        if (_pending.empty()) {
            return;
        }
        std::vector<MayaNodePathTracker*> pending(_pending.begin(), _pending.end());
        _pending.clear();
        for (auto* tracker : pending) {
            if (_IsAlive(tracker)) {
                tracker->_SetPath(tracker->_ReadDagPath());
            }
        }
    }

    Ufe::Observer::Ptr       _observer;
    std::vector<MCallbackId> _callbackIds;

    std::unordered_set<MayaNodePathTracker*>         _trackers;
    std::multimap<std::string, MayaNodePathTracker*> _byPath;
    // Added during file operations, path not read yet.
    std::unordered_set<MayaNodePathTracker*> _pending;
};

MayaNodePathTracker::MayaNodePathTracker(const MObject& dagNode, PathChangedFn pathChanged)
    : _node(dagNode)
    , _pathChanged(std::move(pathChanged))
    , _hub(Hub::Acquire())
{
    _hub->Add(*this);
}

MayaNodePathTracker::~MayaNodePathTracker() { _hub->Remove(*this); }

Ufe::Path MayaNodePathTracker::_ReadDagPath() const
{
    if (!_node.isValid() || !_node.isAlive()) {
        return {};
    }
    MDagPath dagPath;
    if (MDagPath::getAPathTo(_node.object(), dagPath) != MS::kSuccess) {
        return {};
    }
    return Ufe::Path(UfeExtensions::dagPathToUfePathSegment(dagPath));
}

void MayaNodePathTracker::_SetPath(const Ufe::Path& path)
{
    if (path == _path) {
        return;
    }
    const Ufe::Path oldPath = _path;
    _path = path;
    _hub->Reindex(*this, oldPath);
    if (_pathChanged) {
        _pathChanged(_path);
    }
}

} // namespace MAYAHYDRA_NS_DEF
