# Copyright 2026 Autodesk
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#
# Transform and visibility dirties of a DAG shape adapter, deferred to the flush before the next
# draw (HYDRA-2797, MAYA_HYDRA_DEFER_ALL_DIRTIES=1, with MAYA_HYDRA_USE_MESH_ADAPTER=1 so that a
# Maya mesh is translated by the mesh adapter). Builds the scene for the Mesh* tests of
# testDeferredTransformDirties.cpp.
import maya.cmds as cmds
import fixturesUtils
import mtohUtils
from testUtils import PluginLoaded


class TestDeferredShapeTransformDirties(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    # A cube 'deferCube' (shape 'deferCubeShape') under the group 'deferCubeGrp'.
    def setupScene(self):
        cmds.file(new=True, force=True)
        transform = cmds.polyCube(name='deferCube')[0]
        shape = cmds.rename(cmds.listRelatives(transform, shapes=True)[0], 'deferCubeShape')
        self.assertEqual(shape, 'deferCubeShape')
        cmds.group(transform, name='deferCubeGrp')
        self.setTestRenderer()
        cmds.refresh()

    # What: a setAttr on a mesh's parent group translate dirties the mesh once the value is
    #       stored.
    # How: build the scene, then run the C++ test that reads the mesh's xform in every notice.
    # Expect: the last read equals the Maya world translation.
    def test_meshParentSetAttrIsReadAfterStore(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="DeferredTransformDirties.MeshParentSetAttrIsReadAfterStore")

    # What: a setAttr on a mesh's parent group visibility dirties the mesh once the value is
    #       stored.
    # How: build the scene, then run the C++ test that reads the mesh's visibility in every notice.
    # Expect: the last read equals the value set.
    def test_meshParentVisibilitySetAttrIsReadAfterStore(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(
                f="DeferredTransformDirties.MeshParentVisibilitySetAttrIsReadAfterStore")


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
