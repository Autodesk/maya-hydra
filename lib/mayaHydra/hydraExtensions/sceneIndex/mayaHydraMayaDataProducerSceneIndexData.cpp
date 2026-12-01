//
// Copyright 2023 Autodesk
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

/* MayaDataProducerSceneIndexData is storing information about a custom data producer scene index.
*  Since an instance of the MayaDataProducerSceneIndexData class can be shared between multiple viewports, we need ref counting.
*/

//Local headers
#include "mayaHydraMayaDataProducerSceneIndexData.h"
#include "mayaHydraLib/hydraUtils.h"
#include "mayaHydraLib/mayaUtils.h"

//Flow viewport
#include <flowViewport/selection/fvpDataProducersNodeHashCodeToSdfPathRegistry.h>

//maya headers
#include <maya/MObjectHandle.h>

PXR_NAMESPACE_USING_DIRECTIVE

MayaDataProducerSceneIndexData::MayaDataProducerSceneIndexData(const FVP_NS_DEF::DataProducerSceneIndexDataBase::CreationParameters& params) 
    : FVP_NS_DEF::DataProducerSceneIndexDataBase(params)
{
    if (_dccNode) {
        SetupDCCNode();
    }
    _CreateSceneIndexChainForDataProducerSceneIndex();
}

MayaDataProducerSceneIndexData::MayaDataProducerSceneIndexData(FVP_NS_DEF::DataProducerSceneIndexDataBase::CreationParametersForUsdStage& params) 
    : FVP_NS_DEF::DataProducerSceneIndexDataBase(params)
{
    if (_dccNode) {
        SetupDCCNode();
    }
    _CreateSceneIndexChainForUsdStageSceneIndex(params);
}

MayaDataProducerSceneIndexData::~MayaDataProducerSceneIndexData()
{
    _pathTracker.reset();
    if (0 != _dccNodeHashCode){
        //Remove the node from the registry
        FVP_NS::DataProducersNodeHashCodeToSdfPathRegistry::Instance().Remove(_dccNodeHashCode);
    }
}

void MayaDataProducerSceneIndexData::SetupDCCNode()
{ 
    if (_dccNode) {
        MObject* mObject = reinterpret_cast<MObject*>(_dccNode);
        MDagPath dagPath;
        MDagPath::getAPathTo(
            *mObject,
            dagPath); // Do this only once as it's costly and SetupUfeObservation needs it as well.
        dagPath.extendToShape();

        // Add the node and its SdfPath prefix to MhDataProducersMayaNodeToSdfPathRegistry
        if (! _prefix.IsEmpty()) {
            if (!dagPath.node().isNull()) {
                MObjectHandle hdl(dagPath.node());
                _dccNodeHashCode = hdl.hashCode();
                FVP_NS::DataProducersNodeHashCodeToSdfPathRegistry::Instance().Add(
                    _dccNodeHashCode, _prefix);
            }
        }

        SetupUfeObservation(dagPath);
    }
}

void MayaDataProducerSceneIndexData::SetupUfeObservation(const MDagPath& dagPath)
{
    // Track the shape node.  No path while Maya reads a file: the transform
    // and visibility are read once the file operation is over.
    const auto setPath = [this](const Ufe::Path& path) {
        if (path.empty()) {
            _path.reset();
        } else {
            _path = path;
        }
    };
    _pathTracker = std::make_unique<MAYAHYDRA_NS::MayaNodePathTracker>(dagPath.node(), setPath);
    setPath(_pathTracker->GetPath());

    // Note : while we currently use a query-based approach to update the transform and visibility,
    // we could also move to a UFE notifications-based approach if necessary. In this case, we would
    // setup the subject-observer relationships here.
    // For visibility changes, the observer would observe the Ufe::Object3d subject, receive
    // Ufe::VisibilityChanged notifications and call UpdateVisibility() if the received notification
    // is relevant (i.e. if the data producer's path starts with the notification's path).
    // For transform changes, the observer would observe a Ufe::Transform3dPathSubject created off
    // the UFE path of the node (_path), receive Ufe::Transform3dChanged notifications and call
    // UpdateTransform() if the received notification is relevant (i.e. if the data producer's path
    // starts with the notification's path).
}

bool MayaDataProducerSceneIndexData::UpdateVisibility()
{
    if (!_path.has_value()) {
        return false;
    }
    // Having a UFE path means we have an associated DCC node,
    // so we should also have a UsdImagingRootOverridesSceneIndex
    TF_AXIOM(_rootOverridesSceneIndex);

    bool      isVisible = true;
    Ufe::Path currPath = _path.value();
    while (isVisible && !currPath.empty()) {
        auto sceneItem = Ufe::Hierarchy::createItem(currPath);
        auto object3d = Ufe::Object3d::object3d(sceneItem);
        isVisible = isVisible && object3d != nullptr && object3d->visibility();
        currPath = currPath.pop();
    }
    if (_rootOverridesSceneIndex->GetRootVisibility() != isVisible) {
        _rootOverridesSceneIndex->SetRootVisibility(isVisible);
        return true;
    }
    return false;
}

bool MayaDataProducerSceneIndexData::UpdateTransform()
{
    if (!_path.has_value()) {
        return false;
    }
    // Having a UFE path means we have an associated DCC node,
    // so we should also have a UsdImagingRootOverridesSceneIndex
    TF_AXIOM(_rootOverridesSceneIndex);

    auto transform = Ufe::Transform3dRead::transform3dRead(Ufe::Hierarchy::createItem(_path.value()));
    if (!transform) {
        return false;
    }
    GfMatrix4d transformMatrix;
    std::memcpy(
        transformMatrix.GetArray(),
        transform->inclusiveMatrix().matrix.data(),
        sizeof(decltype(transformMatrix)::ScalarType) * transformMatrix.numRows * transformMatrix.numColumns);
    if (!GfIsClose(_rootOverridesSceneIndex->GetRootTransform(), transformMatrix, 1e-9)) {
        _rootOverridesSceneIndex->SetRootTransform(transformMatrix);
        return true;
    }
    return false;
}
