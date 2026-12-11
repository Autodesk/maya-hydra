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
# Transform dirties of a light, deferred to the flush before the next draw (HYDRA-2797,
# MAYA_HYDRA_DEFER_ALL_DIRTIES=1). Builds the scenes for testDeferredTransformDirties.cpp.
import maya.cmds as cmds
import fixturesUtils
import mtohUtils
from testUtils import PluginLoaded


class TestDeferredTransformDirties(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    # A spot light 'deferSpot' (shape 'deferSpotShape') under the group 'deferGrp'.
    def setupScene(self):
        cmds.file(new=True, force=True)
        shape = cmds.spotLight()
        if cmds.nodeType(shape) == 'transform':
            shape = cmds.listRelatives(shape, shapes=True)[0]
        # Rename the transform first: renaming it may rename its shape too.
        transform = cmds.rename(cmds.listRelatives(shape, parent=True)[0], 'deferSpot')
        shape = cmds.rename(cmds.listRelatives(transform, shapes=True)[0], 'deferSpotShape')
        self.assertEqual(shape, 'deferSpotShape')
        cmds.group(transform, name='deferGrp')
        self.setTestRenderer()
        cmds.refresh()

    # What: a setAttr on a light's parent group translate dirties the light once the value is
    #       stored.
    # How: build the scene, then run the C++ test that reads the light's xform in every notice.
    # Expect: the last read equals the Maya world translation.
    def test_parentSetAttrIsReadAfterStore(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="DeferredTransformDirties.ParentSetAttrIsReadAfterStore")

    # What: as test_parentSetAttrIsReadAfterStore, on the light's own transform.
    def test_ownSetAttrIsReadAfterStore(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="DeferredTransformDirties.OwnSetAttrIsReadAfterStore")

    # What: a light keyed on its parent's translate and its own intensity is dirtied once per frame.
    # How: key deferGrp.translateX and deferSpotShape.intensity over frames 1-10, then run the C++
    #      test that counts the light's dirty entries for one time step.
    # Expect: one entry with both the xform and the light locators.
    def test_keyedTransformAndIntensityDirtyLightOnce(self):
        self.setupScene()
        for node, attribute, values in (('deferGrp', 'translateX', (0.0, 9.0)),
                                        ('deferSpotShape', 'intensity', (1.0, 10.0))):
            for frame, value in zip((1, 10), values):
                cmds.setKeyframe(node, attribute=attribute, time=frame, value=value,
                                 inTangentType='linear', outTangentType='linear')
        cmds.currentTime(1)
        cmds.refresh()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="DeferredTransformDirties.KeyedTransformAndIntensityDirtyLightOnce")


    # What: in the default viewport (render items), a keyed dynamic attribute reaches its primvar
    #       at each time change.
    # How: key a dynamic double on a cube shape over frames 1-10, then run the C++ test that reads
    #      the primvar in every notice for one time step.
    # Expect: the last read gives the keyed value.
    def test_renderItemKeyedDynamicAttrIsReadAfterStore(self):
        cmds.file(new=True, force=True)
        transform = cmds.polyCube(name='deferAttrCube')[0]
        shape = cmds.listRelatives(transform, shapes=True)[0]
        cmds.addAttr(shape, longName='deferAttr', attributeType='double', defaultValue=0.0)
        for frame, value in ((1, 1.0), (10, 10.0)):
            cmds.setKeyframe(shape, attribute='deferAttr', time=frame, value=value,
                             inTangentType='linear', outTangentType='linear')
        self.setTestRenderer()
        cmds.currentTime(1)
        cmds.refresh()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(
                f="DeferredTransformDirties.RenderItemKeyedDynamicAttrIsReadAfterStore")


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
