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
// callbacks, and the trackers indexed by path.  Created with the first
// tracker, destroyed with the last one.
class MayaNodePathTracker::Hub
{
public:
    static Hub* Find() { return _Instance(); }

    static void Add(MayaNodePathTracker& tracker)
    {
        auto& instance = _Instance();
        if (!instance) {
            instance = new Hub;
        }
        instance->_trackers.insert(&tracker);
        instance->_Index(tracker);
        // Its path can be temporary if a file operation is in progress.
        instance->_pending.insert(&tracker);
    }

    static void Remove(MayaNodePathTracker& tracker)
    {
        auto& instance = _Instance();
        if (!instance) {
            return;
        }
        instance->_trackers.erase(&tracker);
        instance->_pending.erase(&tracker);
        instance->_Unindex(tracker, tracker._path);
        // Not while dispatching: the observer or callback running now
        // belongs to the hub.  The hub is then kept for the next tracker.
        if (instance->_trackers.empty() && instance->_dispatchDepth == 0) {
            delete instance;
            instance = nullptr;
        }
    }

    void Reindex(MayaNodePathTracker& tracker, const Ufe::Path& oldPath)
    {
        _Unindex(tracker, oldPath);
        _Index(tracker);
    }

    void SetPending(MayaNodePathTracker& tracker) { _pending.insert(&tracker); }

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
        Ufe::Scene::instance().removeObserver(_observer);
    }

private:
    class Observer : public Ufe::Observer
    {
    public:
        void operator()(const Ufe::Notification& notification) override
        {
            auto* hub = Hub::Find();
            if (!hub) {
                return;
            }
            const auto& sceneChanged = notification.staticCast<Ufe::SceneChanged>();
            ++hub->_dispatchDepth;
            if (Ufe::SceneChanged::SceneCompositeNotification == sceneChanged.opType()) {
                const auto& composite
                    = notification.staticCast<Ufe::SceneCompositeNotification>();
                for (const auto& op : composite) {
                    hub->_HandleOp(op);
                }
            } else {
                hub->_HandleOp(sceneChanged);
            }
            --hub->_dispatchDepth;
        }
    };

    Hub()
        : _observer(std::make_shared<Observer>())
    {
        Ufe::Scene::instance().addObserver(_observer);

        // The file operations during which Maya adds nodes to the model with
        // a temporary DAG path.
        for (const auto message : std::initializer_list<MSceneMessage::Message> {
                 MSceneMessage::kAfterImport,
                 MSceneMessage::kAfterCreateReference,
                 MSceneMessage::kAfterLoadReference,
                 MSceneMessage::kAfterImportReference,
                 MSceneMessage::kAfterOpen }) {
            MStatus    status;
            const auto id
                = MSceneMessage::addCallback(message, &Hub::_FileOperationDoneCb, nullptr, &status);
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

    // A plain bool: no static destructor (see _Instance()).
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

    // A plain pointer, on purpose: the hub must not have a static
    // destructor.  At exit, the statics of this library are destroyed before
    // those of flowViewport, which can still hold data producers, and so
    // trackers.  The hub is deleted with its last tracker.
    static Hub*& _Instance()
    {
        static Hub* instance = nullptr;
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
        const std::string                 key = _Key(oldPrefix);
        std::vector<MayaNodePathTracker*> certain;
        std::vector<MayaNodePathTracker*> uncertain;
        for (auto it = _byPath.lower_bound(key);
             it != _byPath.end() && it->first.compare(0, key.size(), key) == 0;
             ++it) {
            auto* tracker = it->second;
            if (tracker->_path.startsWith(oldPrefix)) {
                (tracker->_uncertain ? uncertain : certain).push_back(tracker);
            }
        }
        // Certain trackers first, so that they vacate their old path before an
        // uncertain tracker, which can be stale on it, resynchronizes.
        for (auto* tracker : certain) {
            if (_IsAlive(tracker)) {
                tracker->_SetPath(tracker->_path.reparent(oldPrefix, newPrefix), false);
            }
        }
        // An uncertain path may not be the node's own: do not follow the
        // notification.
        for (auto* tracker : uncertain) {
            if (_IsAlive(tracker)) {
                tracker->_Resync(true);
            }
        }
    }

    static void _FileOperationDoneCb(void* /* clientData */)
    {
        auto* hub = Find();
        if (!hub) {
            return;
        }
        ++hub->_dispatchDepth;
        hub->_FileOperationDone();
        --hub->_dispatchDepth;
    }

    void _FileOperationDone()
    {
        // Uncertain trackers mark themselves pending again.
        std::vector<MayaNodePathTracker*> certain;
        std::vector<MayaNodePathTracker*> uncertain;
        for (auto* tracker : _pending) {
            (tracker->_uncertain ? uncertain : certain).push_back(tracker);
        }
        _pending.clear();
        for (auto* tracker : certain) {
            if (_IsAlive(tracker)) {
                tracker->_Resync(false);
            }
        }
        for (auto* tracker : uncertain) {
            if (_IsAlive(tracker)) {
                tracker->_Resync(true);
                if (_IsAlive(tracker) && tracker->_uncertain) {
                    _pending.insert(tracker);
                }
            }
        }
    }

    Ufe::Observer::Ptr       _observer;
    std::vector<MCallbackId> _callbackIds;

    std::unordered_set<MayaNodePathTracker*>         _trackers;
    std::multimap<std::string, MayaNodePathTracker*> _byPath;
    // Created since the previous file operation, or uncertain.
    std::unordered_set<MayaNodePathTracker*> _pending;
    int                                      _dispatchDepth { 0 };
};

MayaNodePathTracker::MayaNodePathTracker(const MObject& dagNode, PathChangedFn pathChanged)
    : _node(dagNode)
    , _pathChanged(std::move(pathChanged))
    , _path(_ReadDagPath())
{
    Hub::Add(*this);
}

MayaNodePathTracker::~MayaNodePathTracker() { Hub::Remove(*this); }

void MayaNodePathTracker::SetUncertain(bool uncertain)
{
    _uncertain = uncertain;
    if (uncertain) {
        if (auto* hub = Hub::Find()) {
            hub->SetPending(*this);
        }
    }
}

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

void MayaNodePathTracker::_Resync(bool force)
{
    const auto dagPath = _ReadDagPath();
    _SetPath(dagPath.empty() ? _path : dagPath, force);
}

void MayaNodePathTracker::_SetPath(const Ufe::Path& path, bool force)
{
    if (path == _path) {
        if (force && _pathChanged) {
            _pathChanged(_path);
        }
        return;
    }
    const Ufe::Path oldPath = _path;
    _path = path;
    if (auto* hub = Hub::Find()) {
        hub->Reindex(*this, oldPath);
    }
    if (_pathChanged) {
        _pathChanged(_path);
    }
}

} // namespace MAYAHYDRA_NS_DEF
