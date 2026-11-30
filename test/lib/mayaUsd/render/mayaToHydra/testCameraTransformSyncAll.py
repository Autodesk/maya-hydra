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
import os

import maya.cmds as cmds

import fixturesUtils
import mtohUtils
import rendererUtils

from pxr import Tf

# Text of the verification, added in OpenUSD 26.05, that reports a scene index
# invalidation sent while the render index syncs
# (HdSceneIndexAdapterSceneDelegate::PrimsDirtied). The CMakeLists registers this
# test only from that version on.
_SYNCALL_CHECK_TEXT = 'IsSyncAllInProgress'

class TestCameraTransformSyncAll(mtohUtils.MayaHydraBaseTestCase):
    '''Opening a scene with Storm already active must not dirty the camera
    prims while Hydra syncs them (HYDRA-2738).

    A hidden camera whose parent transform is computed by the dependency graph
    (a constraint or an animation curve) has a world matrix that nothing
    evaluates after the open: the hidden camera is not drawn. The first sync
    reads the camera's transform, so Maya evaluates the matrix and fires the
    camera adapter's world-matrix-modified callback inside the sync. That
    callback used to dirty the camera prim, which OpenUSD reports as an
    unsafe scene index invalidation.
    '''
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    # The test activates Storm itself: the error was only seen with Storm
    # active before the scene is opened.
    _setTestRenderer = False

    _STORM_OVERRIDE = rendererUtils.getRendererOverrideName(
        rendererUtils.TEST_RENDERER_STORM)
    _STORM_PLUGIN = rendererUtils.getRendererPluginName(
        rendererUtils.TEST_RENDERER_STORM)

    def setUp(self):
        super(TestCameraTransformSyncAll, self).setUp()
        self.setHdStormRenderer()
        self._setAllModelPanelsToStorm()

    def _setAllModelPanelsToStorm(self):
        '''Put every model panel on Storm, as switching the viewport renderer
        from the UI does. setHdStormRenderer() switches only the active one.'''
        for panel in cmds.getPanel(type='modelPanel') or []:
            cmds.modelEditor(panel, edit=True, rendererOverrideName=self._STORM_OVERRIDE)
        cmds.refresh(force=True)

    def _assertAllModelPanelsOnStorm(self, when):
        panels = cmds.getPanel(type='modelPanel') or []
        self.assertTrue(panels, when + ': no model panel')
        notStorm = [(p, cmds.modelEditor(p, query=True, rendererOverrideName=True))
                    for p in panels
                    if cmds.modelEditor(p, query=True, rendererOverrideName=True)
                    != self._STORM_OVERRIDE]
        self.assertEqual(notStorm, [], when + ': model panels not on Storm')

    def _makeHiddenCameraUnder(self, parent):
        camera = cmds.rename(cmds.camera()[0], 'rigCam')
        camera = cmds.parent(camera, parent)[0]
        cmds.setAttr(camera + '.visibility', False)
        return camera

    def _assertOpenDoesNotDirtyDuringSync(self, fileName):
        '''Save the current scene, open it again with Storm active, and check
        that no scene index invalidation was sent during the sync.'''
        cmds.polyCube(name='target_cube', width=4, height=4, depth=4)
        self._assertAllModelPanelsOnStorm('before saving')
        scenePath = os.path.join(self._testDir, fileName)
        cmds.file(rename=scenePath)
        cmds.file(save=True, type='mayaAscii', force=True)

        cmds.file(new=True, force=True)
        self._setAllModelPanelsToStorm()
        self._assertAllModelPanelsOnStorm('before the open')

        # Errors posted while a mark is active are held instead of reported.
        mark = Tf.Error.Mark()
        mark.SetMark()
        try:
            cmds.file(scenePath, open=True, force=True)
            cmds.refresh(force=True)
            errors = [e.commentary for e in mark.GetErrors()]
        finally:
            mark.Clear()

        for e in errors:
            if _SYNCALL_CHECK_TEXT not in e:
                print('Error during the open, not checked by this test: ' + e)

        # The open must have been drawn by Storm, on every panel.
        self._assertAllModelPanelsOnStorm('after the open')
        stormRprims = cmds.mayaHydra(renderer=self._STORM_PLUGIN, listRenderIndex=True) or []
        self.assertTrue([r for r in stormRprims if 'target_cube' in r],
                        'Storm did not draw the opened scene: %s' % stormRprims)

        self.assertEqual([e for e in errors if _SYNCALL_CHECK_TEXT in e], [])

    def test_hiddenCameraUnderConstrainedParent(self):
        driver = cmds.spaceLocator(name='head_drv')[0]
        cmds.xform(driver, translation=(3.0, 15.0, 2.0), rotation=(0.0, 30.0, 0.0))
        attach = cmds.group(empty=True, name='cam_attach')
        self._makeHiddenCameraUnder(attach)
        cmds.parentConstraint(driver, attach, maintainOffset=False)
        self._assertOpenDoesNotDirtyDuringSync('hiddenCameraUnderConstrainedParent.ma')

    def test_hiddenCameraUnderAnimatedParent(self):
        attach = cmds.group(empty=True, name='cam_attach')
        self._makeHiddenCameraUnder(attach)
        cmds.setKeyframe(attach, attribute='translateX', time=1, value=0.0)
        cmds.setKeyframe(attach, attribute='translateX', time=10, value=10.0)
        cmds.currentTime(5)
        self._assertOpenDoesNotDirtyDuringSync('hiddenCameraUnderAnimatedParent.ma')

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
