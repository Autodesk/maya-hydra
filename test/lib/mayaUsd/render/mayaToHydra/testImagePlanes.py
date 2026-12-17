#
# Copyright 2026 Autodesk, Inc. All rights reserved.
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
import maya.mel as mel
import fixturesUtils
import mtohUtils
import mayaUtils


class TestImagePlanes(mtohUtils.MayaHydraBaseTestCase):
    _file = __file__

    IMAGE_DIFF_FAIL_THRESHOLD = 0.05
    IMAGE_DIFF_FAIL_PERCENT = 1

    # Maya's internal time unit is the tick: 6000 ticks per second.
    MAYA_TICKS_PER_SECOND = 6000.0

    def test_ImagePlanePlayback(self):
        mayaUtils.openTestScene(
            "testImagePlanes",
            "imagePlane.ma", useTestSettings=False)
        cmds.refresh()

        for frame in range(1, 11):
            cmds.currentTime(frame)
            self.assertSnapshotClose(
                "imagePlane_frame{}.png".format(frame),
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

    def test_ImageSequenceTimeConversionFactor(self):
        '''Turning on "Use Image Sequence" must keep the frame number in frames.

        Maya connects time1 to frameExtension through a new timeToUnitConversion
        node. As of 2026/12/07, Maya only stores that node's conversion factor in
        the normal-context datablock on its first normal-context read. The image
        plane material reads frameExtension in a timed context, and renderers
        that pull the material as soon as it is dirtied can do that read first.
        The factor then stays at 1.0 for good, and frameExtension becomes the time
        in ticks (for example 500 at frame 2, 24 fps) instead of the frame number.
        '''
        mayaUtils.openTestScene(
            "testImagePlanes",
            "imagePlane.ma", useTestSettings=False)
        cmds.currentTime(1)
        cmds.refresh()

        imagePlane = "imagePlaneShape1"
        frameExtension = imagePlane + ".frameExtension"

        # Turn the image sequence off then on, so that Maya creates a new
        # timeToUnitConversion node, like a user enabling it in the UI.
        cmds.setAttr(imagePlane + ".useFrameExtension", 0)
        cmds.refresh()
        self.assertFalse(cmds.listConnections(frameExtension, source=True, destination=False))

        cmds.setAttr(imagePlane + ".useFrameExtension", 1)
        conversionNodes = cmds.listConnections(
            frameExtension, source=True, destination=False, type="timeToUnitConversion")
        self.assertTrue(conversionNodes)

        # Don't read frameExtension or the conversion factor here: a
        # normal-context read stores the factor and would hide the bug. A time
        # change dirties the image plane material (timeChanged callback), and
        # the renderer pulls it from there.
        cmds.currentTime(2)
        cmds.refresh()

        fps = mel.eval("currentTimeUnitToFPS")
        self.assertAlmostEqual(
            cmds.getAttr(conversionNodes[0] + ".conversionFactor"),
            fps / self.MAYA_TICKS_PER_SECOND, places=6)
        self.assertEqual(cmds.getAttr(frameExtension), 2)

        cmds.currentTime(5)
        self.assertEqual(cmds.getAttr(frameExtension), 5)

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
