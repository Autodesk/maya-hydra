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
# Python driver for the aiVolume adapter C++ tests (testAiVolumeAdapter.cpp).
#
import os
import tempfile

import maya.cmds as cmds
import fixturesUtils
import mtohUtils
from testUtils import PluginLoaded


class TestAiVolumeAdapter(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__
    _requiredPlugins = ['mtoa']

    def _createVolume(self):
        xform = cmds.createNode('transform', name='volume1')
        shape = cmds.createNode('aiVolume', name='volumeShape1', parent=xform)
        shape = cmds.ls(shape, long=True)[0]
        # The tests drive the frame themselves.
        for source in cmds.listConnections(
                shape + '.frame', source=True, destination=False, plugs=True) or []:
            cmds.disconnectAttr(source, shape + '.frame')
        return shape

    def _setSequence(self, shape, grids, frame):
        # The C++ tests only check the published file path: the files are never read.
        sequence = os.path.join(
            tempfile.gettempdir(), 'mayaHydraAiVolumeTest', 'smoke.####.vdb').replace('\\', '/')
        cmds.setAttr(shape + '.filename', sequence, type='string')
        cmds.setAttr(shape + '.grids', grids, type='string')
        cmds.setAttr(shape + '.frame', frame)

    # What: the volume binds one field prim per grid, reading the current frame's file, and
    #       follows grid, frame and time changes.
    # How: set a '#' frame sequence, grids and frame, then change the grids and frame, then drive
    #      the frame from time and change the current time.
    # Expect: the field prims match the grids, and their file the frame, after each change.
    def test_fields(self):
        shape = self._createVolume()
        self._setSequence(shape, 'density temperature', 7)
        cmds.refresh()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(
                shape, 'smoke.0007.vdb', 'density', 'temperature',
                f='AiVolumeAdapter.fields')

            cmds.setAttr(shape + '.grids', 'density vel.x', type='string')
            cmds.setAttr(shape + '.frame', 12)
            cmds.refresh()
            cmds.mayaHydraCppTest(
                shape, 'smoke.0012.vdb', 'density', 'vel.x',
                f='AiVolumeAdapter.fields')

            cmds.expression(string='volumeShape1.frame = frame;')
            cmds.currentTime(15)
            cmds.refresh()
            cmds.mayaHydraCppTest(
                shape, 'smoke.0015.vdb', 'density', 'vel.x',
                f='AiVolumeAdapter.fields')

    # What: an aiStandardVolume in the shading group's volumeShader becomes the volume's material,
    #       follows parameter edits, and goes away when the shader is removed.
    # How: assign an aiStandardVolume, change its density with setAttr, then drive it from a
    #      multiplyDivide and change that (node-dirty only, as during a slider drag), then
    #      disconnect the shader from the shading group.
    # Expect: the material carries the density after each edit, each edit dirties the material
    #         once, and no volume material remains once the shader is removed.
    def test_standardVolumeMaterial(self):
        shape = self._createVolume()
        self._setSequence(shape, 'density', 1)

        shader = cmds.shadingNode('aiStandardVolume', asShader=True, name='volumeShader1')
        cmds.setAttr(shader + '.density', 0.5)
        cmds.setAttr(shader + '.scatterColor', 0.2, 0.4, 0.6, type='double3')
        shadingGroup = cmds.sets(
            renderable=True, noSurfaceShader=True, empty=True, name='volumeShader1SG')
        cmds.connectAttr(shader + '.outColor', shadingGroup + '.volumeShader', force=True)
        cmds.sets(shape, edit=True, forceElement=shadingGroup)
        cmds.refresh()

        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(shape, '0.5', f='AiVolumeAdapter.standardVolumeMaterial')

            cmds.setAttr(shader + '.density', 2.0)
            cmds.refresh()
            cmds.mayaHydraCppTest(shape, '2.0', f='AiVolumeAdapter.standardVolumeMaterial')

            # A setAttr sends node-dirty, then attribute-changed: the material is dirtied once.
            cmds.mayaHydraCppTest(
                shape, shader + '.density', '1.5', f='AiVolumeAdapter.materialDirtiedOnce')
            cmds.mayaHydraCppTest(shape, '1.5', f='AiVolumeAdapter.standardVolumeMaterial')

            # A driven density gets node-dirty only, like an Attribute Editor slider drag.
            driver = cmds.createNode('multiplyDivide', name='densityDriver')
            cmds.connectAttr(driver + '.outputX', shader + '.density')
            cmds.refresh()
            # Maya sends node-dirty only to a clean plug: evaluate it first.
            cmds.getAttr(shader + '.density')
            cmds.mayaHydraCppTest(
                shape, driver + '.input1X', '3.0', f='AiVolumeAdapter.materialDirtiedOnce')
            cmds.mayaHydraCppTest(shape, '3.0', f='AiVolumeAdapter.standardVolumeMaterial')

            cmds.disconnectAttr(shader + '.outColor', shadingGroup + '.volumeShader')
            cmds.refresh()
            cmds.mayaHydraCppTest(shape, f='AiVolumeAdapter.noVolumeMaterial')


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
