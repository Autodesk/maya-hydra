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
# Renders an aiVolume reading an OpenVDB file through the aiVolume adapter.
#
import maya.cmds as cmds
import fixturesUtils
import mtohUtils
import testUtils


class TestAiVolumeRender(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__
    _requiredPlugins = ['mtoa']

    IMAGE_DIFF_FAIL_THRESHOLD = 0.05
    IMAGE_DIFF_FAIL_PERCENT = 1

    def _setEnum(self, plug, fieldName):
        node, attr = plug.split('.', 1)
        fields = cmds.attributeQuery(attr, node=node, listEnum=True)[0].split(':')
        cmds.setAttr(plug, [f.lower() for f in fields].index(fieldName))

    def _createScene(self):
        xform = cmds.createNode('transform', name='volume1')
        shape = cmds.createNode('aiVolume', name='volumeShape1', parent=xform)
        # The sample is Z-up.
        cmds.setAttr(xform + '.rotateX', -90)
        vdbFile = testUtils.getTestScene('testAiVolumeRender', 'densityAndHeat.vdb')
        cmds.setAttr(shape + '.filename', vdbFile.replace('\\', '/'), type='string')
        cmds.setAttr(shape + '.grids', 'density heat', type='string')

        shader = cmds.shadingNode('aiStandardVolume', asShader=True, name='volumeShader1')
        cmds.setAttr(shader + '.density', 2.0)
        cmds.setAttr(shader + '.scatterColor', 0.9, 0.9, 0.9, type='double3')
        self._setEnum(shader + '.emissionMode', 'none')
        shadingGroup = cmds.sets(
            renderable=True, noSurfaceShader=True, empty=True, name='volumeShader1SG')
        cmds.connectAttr(shader + '.outColor', shadingGroup + '.volumeShader', force=True)
        cmds.sets(shape, edit=True, forceElement=shadingGroup)

        # The plume spans about 16 x 30 x 16 units once upright, centered near (0, 13, 0).
        cmds.viewPlace('persp', eye=(35, 30, 45), lookAt=(0, 13, 0))
        return shape, shader

    # What: the renderer draws the volume from the OpenVDB file with its aiStandardVolume.
    # How: render the density grid lit, then switch the shader to emit from the heat grid.
    # Expect: both images match their baselines; the second shows the heat emission.
    def test_densityAndHeat(self):
        shape, shader = self._createScene()
        self.setTestRenderer()
        cmds.refresh()
        self.assertSnapshotClose(
            'density.png', self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT,
            self.macOSFlashImageVersion())

        self._setEnum(shader + '.emissionMode', 'channel')
        cmds.setAttr(shader + '.emissionChannel', 'heat', type='string')
        cmds.setAttr(shader + '.emission', 1.0)
        cmds.setAttr(shader + '.emissionColor', 1.0, 0.4, 0.1, type='double3')
        cmds.refresh()
        self.assertSnapshotClose(
            'heatEmission.png', self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT,
            self.macOSFlashImageVersion())


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
