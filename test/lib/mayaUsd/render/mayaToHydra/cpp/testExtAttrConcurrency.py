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

NUM_ATTRS = 64


class TestExtAttrConcurrency(mtohUtils.MayaHydraBaseTestCase):
    _file = __file__

    # Create a mesh with many dynamic attributes, exposed as constant primvars.
    # Returns the mesh shape long path.
    def setupScene(self):
        cmds.file(new=True, force=True)
        cmds.polyCube(name="extAttrCube")
        shape = cmds.ls("extAttrCubeShape", long=True)[0]
        for i in range(NUM_ATTRS):
            cmds.addAttr(shape, longName="mhTest_%d" % i, attributeType="double", defaultValue=0.0)
        self.setTestRenderer()
        cmds.refresh()
        return shape

    # What: parallel reads of extension/dynamic attribute primvars while their cache is rebuilt.
    # How: build the scene, then run the C++ test that dirties the cache each round and reads
    # primvar names and values from several threads.
    # Expect: every read returns the expected names and the values set for the round.
    def test_parallelPrimvarReadsAcrossRebuilds(self):
        shape = self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(
                shape, str(NUM_ATTRS), f="ExtAttrConcurrency.ParallelPrimvarReadsAcrossRebuilds")


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
