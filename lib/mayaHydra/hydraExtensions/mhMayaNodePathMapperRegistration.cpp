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
#include "mhMayaNodePathMapperRegistration.h"

#include <flowViewport/selection/fvpPathMapperRegistry.h>
#include <flowViewport/selection/fvpPrefixPathMapper.h>

#include <ufeExtensions/Global.h>

#include <pxr/base/tf/diagnostic.h>

#include <maya/MDagPath.h>
#include <maya/MSceneMessage.h>
#include <maya/MStatus.h>

#include <ufe/pathString.h>
#include <ufe/scene.h>
#include <ufe/sceneNotification.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace {

using MayaHydra::MayaNodePathMapperRegistration;

// Resynchronizes the registration when the node or one of its ancestors is
// renamed or reparented.
class PathChangeObserver : public Ufe::Observer
{
public:
    explicit PathChangeObserver(MayaNodePathMapperRegistration& registration)
        : _registration(registration)
    {
    }

private:
    void operator()(const Ufe::Notification& notification) override
    {
        const auto& sceneChanged = notification.staticCast<Ufe::SceneChanged>();
        if (Ufe::SceneChanged::SceneCompositeNotification == sceneChanged.opType()) {
            const auto& composite = notification.staticCast<Ufe::SceneCompositeNotification>();
            for (const auto& op : composite) {
                _HandleOp(op);
            }
        } else {
            _HandleOp(sceneChanged);
        }
    }

    void _HandleOp(const Ufe::SceneCompositeNotification::Op& op)
    {
        if (op.opType != Ufe::SceneChanged::ObjectPathChange
            || (op.subOpType != Ufe::ObjectPathChange::ObjectRename
                && op.subOpType != Ufe::ObjectPathChange::ObjectReparent)) {
            return;
        }
        // op.path is the path before the change, op.item the item after it.
        if (op.item) {
            _registration.PathChanged(op.path, op.item->path());
        }
    }

    MayaNodePathMapperRegistration& _registration;
};

void afterImportCb(void* clientData)
{
    auto* registration = static_cast<MayaNodePathMapperRegistration*>(clientData);
    registration->Sync();
    if (!registration->IsRegistered()) {
        TF_WARN(
            "No selection highlighting for %s: its UFE path is already mapped.",
            Ufe::PathString::string(registration->GetAppPath()).c_str());
    }
}

} // namespace

namespace MAYAHYDRA_NS_DEF {

MayaNodePathMapperRegistration::MayaNodePathMapperRegistration(
    const MObject& dagNode,
    const SdfPath& sceneIndexPathPrefix)
    : _node(dagNode)
    , _sceneIndexPathPrefix(sceneIndexPathPrefix)
    , _sceneObserver(std::make_shared<PathChangeObserver>(*this))
{
    Ufe::Scene::instance().addObserver(_sceneObserver);
    MStatus status;
    _afterImportCbId = MSceneMessage::addCallback(MSceneMessage::kAfterImport, afterImportCb, this, &status);
    CHECK_MSTATUS(status);

    // May fail while Maya imports the node: retried on the events above.
    Sync();
}

MayaNodePathMapperRegistration::~MayaNodePathMapperRegistration()
{
    if (_afterImportCbId) {
        CHECK_MSTATUS(MMessage::removeCallback(_afterImportCbId));
    }
    Ufe::Scene::instance().removeObserver(_sceneObserver);
    _Unregister();
}

void MayaNodePathMapperRegistration::Sync()
{
    if (!_node.isValid() || !_node.isAlive()) {
        return;
    }
    MDagPath dagPath;
    if (MDagPath::getAPathTo(_node.object(), dagPath) != MS::kSuccess) {
        return;
    }
    _SetAppPath(Ufe::Path(UfeExtensions::dagPathToUfePathSegment(dagPath)));
}

void MayaNodePathMapperRegistration::PathChanged(
    const Ufe::Path& oldPrefix,
    const Ufe::Path& newPrefix)
{
    if (_appPath.empty() || !_appPath.startsWith(oldPrefix)) {
        return;
    }
    _SetAppPath(_appPath.reparent(oldPrefix, newPrefix));
}

void MayaNodePathMapperRegistration::_SetAppPath(const Ufe::Path& appPath)
{
    if (_registered && appPath == _appPath) {
        return;
    }

    _Unregister();
    _appPath = appPath;
    // The prefix path mapper holds the application path prefix, so a new
    // path needs a new mapper.
    _registered = Fvp::PathMapperRegistry::Instance().Register(
        _appPath, std::make_shared<Fvp::PrefixPathMapper>(_appPath, _sceneIndexPathPrefix));
}

void MayaNodePathMapperRegistration::_Unregister()
{
    if (_registered) {
        TF_VERIFY(Fvp::PathMapperRegistry::Instance().Unregister(_appPath));
        _registered = false;
    }
}

} // namespace MAYAHYDRA_NS_DEF
