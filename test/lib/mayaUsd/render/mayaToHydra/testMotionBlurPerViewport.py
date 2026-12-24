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
import maya.mel as mel

import fixturesUtils
import imageDiffUtils
import mtohUtils
import rendererUtils

class TestMotionBlurPerViewport(mtohUtils.MayaHydraBaseTestCase):
    '''Motion blur is turned on per viewport (modelEditor -motionBlur).'''

    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    # Same image: all but a few pixels match closely.
    SAME_FAIL = 0.05
    SAME_FAIL_PERCENT = 0.5

    def setUp(self):
        super(TestMotionBlurPerViewport, self).setUp()
        if rendererUtils.getTestRenderer() != rendererUtils.TEST_RENDERER_FLASH:
            self.skipTest("Needs Flash, the renderer whose motion blur these tests check")
        self.override = rendererUtils.getRendererOverrideName(rendererUtils.TEST_RENDERER_FLASH)
        supportsProc = self.override + "SupportsMotionBlur"
        if "procedure" not in mel.eval('whatIs "%s"' % supportsProc) \
                or not mel.eval(supportsProc + "()"):
            self.skipTest("This Flash doesn't support motion blur")
        try:
            cmds.modelEditor(self.activeEditor, query=True, motionBlur=True)
        except TypeError:
            self.skipTest("This Maya has no per-viewport motion blur")
        self.twoPanes = False

    def tearDown(self):
        cmds.modelEditor(self.activeEditor, edit=True, motionBlur=False)
        if self.twoPanes:
            cmds.modelEditor(self.activeEditor, edit=True, activeView=True)
            cmds.paneLayout("viewPanes", edit=True, configuration="single")
            cmds.paneLayout("viewPanes", edit=True,
                            setPane=[(self.activeEditor.split("|")[-1], 1)])
        super(TestMotionBlurPerViewport, self).tearDown()

    def makeMovingCubeScene(self):
        '''A cube moving fast across the view of persp, at mid-animation.'''
        cube = cmds.polyCube(width=2, height=2, depth=2)[0]
        cmds.setKeyframe(cube, attribute="translateX", time=1, value=-10)
        cmds.setKeyframe(cube, attribute="translateX", time=24, value=10)
        cmds.keyTangent(cube, inTangentType="linear", outTangentType="linear")
        cmds.currentTime(12)
        cmds.setAttr("persp.translate", 0, 0, 12, type="double3")
        cmds.setAttr("persp.rotate", 0, 0, 0, type="double3")
        cmds.modelEditor(self.activeEditor, edit=True, camera="persp", motionBlur=False)
        # No selection highlight: the cube alone.
        cmds.select(clear=True)

    def addOtherViewport(self, camera=None):
        '''Shows a second viewport next to the test one, in the main window, drawn by Flash.
        Uses a fresh camera with the same view by default, or shares `camera` when passed.'''
        testPanel = self.activeEditor.split("|")[-1]
        other = next(p for p in cmds.getPanel(type="modelPanel") if p != testPanel)
        if camera is None:
            camera = cmds.camera()[0]
            cmds.setAttr(camera + ".translate", 0, 0, 12, type="double3")
            cmds.setAttr(camera + ".rotate", 0, 0, 0, type="double3")
        self.twoPanes = True
        cmds.paneLayout("viewPanes", edit=True, configuration="vertical2")
        cmds.paneLayout("viewPanes", edit=True, setPane=[(testPanel, 1), (other, 2)])
        cmds.modelEditor(other, edit=True, camera=camera)
        mtohUtils.setRenderer(other, self.override)
        cmds.modelEditor(other, edit=True, motionBlur=False)
        cmds.refresh(force=True)
        return other

    def stepToFrame(self):
        # Motion is sampled when the cube's transform changes: step to the frame, as playback
        # does, so the motion blur just turned on or off applies.
        cmds.currentTime(11)
        cmds.refresh(force=True)
        cmds.currentTime(12)
        cmds.refresh(force=True)

    def capture(self, editor, name):
        '''Saves what the viewport draws on screen, without a playblast, which Flash doesn't
        support yet.'''
        cmds.modelEditor(editor, edit=True, activeView=True)
        base = os.path.join(self.getSnapshotDir(), name)
        os.makedirs(os.path.dirname(base), exist_ok=True)
        cmds.refresh(currentView=True, fileExtension="png", filename=base)
        for path in (base + ".png", base):
            if os.path.isfile(path):
                return path
        self.fail("refresh -filename wrote no image for " + name)

    def compare(self, image1, image2):
        return imageDiffUtils.compareImagePair(
            image1, image2, self.SAME_FAIL, self.SAME_FAIL_PERCENT, passReturnCodes=(0, 1))

    def assertSame(self, image1, image2, message):
        result = self.compare(image1, image2)
        self.assertTrue(result.passed, message + "\n" + (result.message or ""))

    def assertDifferent(self, image1, image2, message):
        self.assertFalse(self.compare(image1, image2).passed, message)

    def setMotionBlur(self, testOn, otherOn, other, active=None):
        cmds.modelEditor(self.activeEditor, edit=True, motionBlur=testOn)
        cmds.modelEditor(other, edit=True, motionBlur=otherOn)
        if active is not None:
            cmds.modelEditor(active, edit=True, activeView=True)
        self.stepToFrame()

    # What: a viewport with motion blur off doesn't blur while another one has it on.
    # How: two Flash viewports through two cameras with the same view, on a fast moving cube.
    # Capture each with motion blur off in both, then on in one of them, then in the other one.
    # Expect: each viewport blurs only while it is active with its own motion blur on.
    def test_viewportWithoutMotionBlurStaysSharp(self):
        self.makeMovingCubeScene()
        other = self.addOtherViewport()

        self.setMotionBlur(False, False, other, active=self.activeEditor)
        testSharp = self.capture(self.activeEditor, "testSharp")
        otherSharp = self.capture(other, "otherSharp")

        self.setMotionBlur(True, False, other, active=self.activeEditor)
        testOn = self.capture(self.activeEditor, "testOn")
        otherOff = self.capture(other, "otherOff")
        self.assertDifferent(testSharp, testOn, "Turning motion blur on didn't blur the cube")
        self.assertSame(otherSharp, otherOff,
                        "The viewport with motion blur off blurs while another viewport has it on")

        self.setMotionBlur(False, True, other, active=other)
        otherOn = self.capture(other, "otherOn")
        testOff = self.capture(self.activeEditor, "testOff")
        self.assertDifferent(otherSharp, otherOn, "Turning motion blur on didn't blur the cube")
        self.assertSame(testSharp, testOff,
                        "The viewport with motion blur off blurs while another viewport has it on")

    # What: two viewports sharing the same camera still keep motion blur independent.
    # How: both viewports look through persp; turn motion blur on in only one of them.
    # Expect: the active viewport with motion blur on blurs, the one with motion blur off stays sharp.
    def test_sharedCameraStaysSharpWithoutMotionBlur(self):
        self.makeMovingCubeScene()
        other = self.addOtherViewport(camera="persp")

        self.setMotionBlur(False, False, other, active=self.activeEditor)
        testSharp = self.capture(self.activeEditor, "sharedTestSharp")
        otherSharp = self.capture(other, "sharedOtherSharp")

        self.setMotionBlur(True, False, other, active=self.activeEditor)
        testOn = self.capture(self.activeEditor, "sharedTestOn")
        otherOff = self.capture(other, "sharedOtherOff")
        self.assertDifferent(testSharp, testOn, "Turning motion blur on didn't blur the cube")
        self.assertSame(otherSharp, otherOff,
                        "Viewport with motion blur off blurred while sharing camera with blurred viewport")

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
