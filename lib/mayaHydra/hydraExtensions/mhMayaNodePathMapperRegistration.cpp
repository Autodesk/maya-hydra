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

#include <pxr/base/tf/diagnostic.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace MAYAHYDRA_NS_DEF {

MayaNodePathMapperRegistration::MayaNodePathMapperRegistration(
    const MObject& dagNode,
    const SdfPath& sceneIndexPathPrefix)
    : _sceneIndexPathPrefix(sceneIndexPathPrefix)
    , _tracker(dagNode, [this](const Ufe::Path& appPath) { _Register(appPath); })
{
    // May fail while Maya reads a file: retried when the path is read again.
    _Register(_tracker.GetPath());
}

MayaNodePathMapperRegistration::~MayaNodePathMapperRegistration() { _Unregister(); }

void MayaNodePathMapperRegistration::_Register(const Ufe::Path& appPath)
{
    if (_registered && appPath == _appPath) {
        return;
    }

    _Unregister();
    _appPath = appPath;
    // The prefix path mapper holds the application path prefix, so a new
    // path needs a new mapper.
    _registered = !_appPath.empty()
        && Fvp::PathMapperRegistry::Instance().Register(
            _appPath, std::make_shared<Fvp::PrefixPathMapper>(_appPath, _sceneIndexPathPrefix));
    _tracker.SetUncertain(!_registered);
}

void MayaNodePathMapperRegistration::_Unregister()
{
    if (_registered) {
        TF_VERIFY(Fvp::PathMapperRegistry::Instance().Unregister(_appPath));
        _registered = false;
    }
}

} // namespace MAYAHYDRA_NS_DEF
