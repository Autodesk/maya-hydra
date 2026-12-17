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
import maya.cmds as cmds
import fixturesUtils
import mtohUtils
from testUtils import PluginLoaded

class TestTrimMeshForGeomSubset(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    def test_validSubsetTrims(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="TrimMeshForGeomSubset.ValidSubsetTrims")

    def test_vertexIndexIntMaxRejected(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="TrimMeshForGeomSubset.VertexIndexIntMaxRejected")

    def test_negativeVertexIndexRejected(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="TrimMeshForGeomSubset.NegativeVertexIndexRejected")

    def test_vertexIndexBeyondPointsRejected(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="TrimMeshForGeomSubset.VertexIndexBeyondPointsRejected")

    def test_faceVaryingNormalsNotResized(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="TrimMeshForGeomSubset.FaceVaryingNormalsNotResized")

    def test_vertexNormalsTrimmed(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="TrimMeshForGeomSubset.VertexNormalsTrimmed")

    def test_normalsShorterThanPointsNotGrown(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="TrimMeshForGeomSubset.NormalsShorterThanPointsNotGrown")

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
