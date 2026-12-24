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
# Python wrapper for testHydraSchemaRobustness.cpp. Loads mayaHydraCppTests and runs the
# HydraSchemaRobustness GTest suite via mayaHydraCppTest (no scene setup required).
#
import maya.cmds as cmds
import fixturesUtils
import mtohUtils
from testUtils import PluginLoaded


class TestHydraSchemaRobustness(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    # What: Flow Viewport code reading Hydra schemas with absent fields, empty
    #       arrays or out of range indices.
    # How:  Run the full HydraSchemaRobustness GTest suite via mayaHydraCppTest.
    # Expect: all test cases in the suite pass, without crashing Maya.
    def test_hydraSchemaRobustness(self):
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="HydraSchemaRobustness.*")


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
