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
import maya.api.OpenMayaUI as omui
import maya.cmds as cmds
import maya.mel as mel
import fixturesUtils
import mtohUtils
import rendererUtils
from testUtils import PluginLoaded


class TestCameraPrimvars(mtohUtils.MayaHydraBaseTestCase):
    _file = __file__

    # Create a minimal camera scene for the C++ primvars tests.
    # Adds a non-param custom attribute and stores the camera shape for C++ lookup.
    def setupScene(self):
        cmds.file(new=True, force=True)
        # Create a camera and get its shape
        camera_transform, camera_shape = cmds.camera()
        camera_shape = cmds.ls(camera_shape, long=True)[0]

        # Add a custom attribute (non-param) for NonParamAttrTriggersOnlyPrimvarDirty test
        cmds.addAttr(camera_shape, longName="testCustomAttr", attributeType="float", defaultValue=0.0)

        self.setTestRenderer()
        cmds.optionVar(stringValue=("mhCameraShape", camera_shape))
        cmds.refresh()

    # What: non-param custom attribute changes should dirty primvars only.
    # How: build the scene, then run the C++ test that edits testCustomAttr.
    # Expect: a primvars-only dirty notice (no camera schema).
    def test_nonParamAttrTriggersOnlyPrimvarDirty(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.NonParamAttrTriggersOnlyPrimvarDirty")

    # What: focalLength updates should not produce duplicate primvars notices.
    # How: build the scene, then run the C++ test that edits focalLength.
    # Expect: exactly one primvars dirty entry for the camera.
    def test_focalLengthUpdateNoDuplicatePrimvarsDirty(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.FocalLengthUpdateNoDuplicatePrimvarsDirty")

    # What: a camera param change must not be announced before the new value can be read.
    # How: build the scene, then run the C++ test that reads the camera synchronously from a
    # scene index observer while a focalLength change is announced.
    # Expect: every read during the notification returns the new focal length.
    def test_paramValueIsReadableWhenDirtied(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ParamValueIsReadableWhenDirtied")

    # What: param attribute list must match the attributes read by GetCameraParamValue.
    # How: build the scene, then run the C++ consistency test.
    # Expect: all attributes used by GetCameraParamValue are in the param list.
    def test_paramAttributesMatchGetLogic(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ParamAttributesMatchGetLogic")

    # What: depth-of-field attributes must reach the camera prim's schema fields.
    # How: build the scene, then run the C++ test that toggles depthOfField and
    # edits focusDistance and fStop.
    # Expect: focusDistance and fStop round-trip while DOF is on, and fStop
    # reports 0 once DOF is turned off.
    def test_depthOfFieldSchemaFieldsRoundTrip(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.DepthOfFieldSchemaFieldsRoundTrip")

    # What: an orthographic camera must publish its square film and shake on the camera prim.
    # How: build the scene, then run the C++ test that makes the camera orthographic and edits
    # orthographicWidth and shake.
    # Expect: orthographic projection, apertures equal to orthographicWidth, offsets equal to
    # the shake, and orthographicWidth changes reach the prim.
    def test_orthographicSchemaFields(self):
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.OrthographicSchemaFields")

    # What: the default exposure must not scale the image.
    # How: build the scene, then run the C++ test that reads linearExposureScale.
    # Expect: linearExposureScale is 1.0.
    def test_exposureDefaultIsNoScale(self):
        if not mtohUtils.cameraExposureSupported():
            self.skipTest(mtohUtils.CAMERA_EXPOSURE_SKIP_REASON)
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ExposureDefaultIsNoScale")

    # What: setting exposure must reach the camera prim and notify Hydra.
    # How: build the scene, then run the C++ test that sets exposure.
    # Expect: linearExposureScale is 2^exposure, and its locator is dirtied.
    def test_exposureSetAttrUpdatesLinearExposureScale(self):
        if not mtohUtils.cameraExposureSupported():
            self.skipTest(mtohUtils.CAMERA_EXPOSURE_SKIP_REASON)
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ExposureSetAttrUpdatesLinearExposureScale")

    # What: keyed exposure must follow the current frame.
    # How: build the scene, then run the C++ test that keys exposure and changes frames.
    # Expect: linearExposureScale matches the keyed value at each frame.
    def test_exposureKeyedFollowsCurrentFrame(self):
        if not mtohUtils.cameraExposureSupported():
            self.skipTest(mtohUtils.CAMERA_EXPOSURE_SKIP_REASON)
        self.setupScene()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ExposureKeyedFollowsCurrentFrame")

    # What: exposure on one camera must not affect another camera.
    # How: add a second camera, then run the C++ test that sets exposure on the first.
    # Expect: only the first camera's linearExposureScale changes.
    def test_exposureIsPerCamera(self):
        if not mtohUtils.cameraExposureSupported():
            self.skipTest(mtohUtils.CAMERA_EXPOSURE_SKIP_REASON)
        self.setupScene()
        _, secondCameraShape = cmds.camera()
        secondCameraShape = cmds.ls(secondCameraShape, long=True)[0]
        cmds.optionVar(stringValue=("mhSecondCameraShape", secondCameraShape))
        cmds.refresh()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ExposureIsPerCamera")

    # What: a Maya camera must publish the same linearExposureScale as a USD camera
    # with the same exposure.
    # How: add a USD camera with exposure 1, then run the C++ test that sets exposure 1
    # on the Maya camera.
    # Expect: both camera prims report 2.0.
    def test_exposureMatchesUsdCamera(self):
        if not mtohUtils.cameraExposureSupported():
            self.skipTest(mtohUtils.CAMERA_EXPOSURE_SKIP_REASON)
        import mayaUsd.ufe
        import mayaUsd_createStageWithNewLayer
        from pxr import UsdGeom

        self.setupScene()
        usdCameraName = "usdExposureCam"
        stagePath = mayaUsd_createStageWithNewLayer.createStageWithNewLayer()
        stage = mayaUsd.ufe.getStage(stagePath)
        usdCamera = UsdGeom.Camera.Define(stage, "/" + usdCameraName)
        usdCamera.CreateExposureAttr(1.0)
        cmds.optionVar(stringValue=("mhUsdCameraPrimName", usdCameraName))
        cmds.refresh()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ExposureMatchesUsdCamera")


    # What: MayaViewportSceneIndex gives each camera the shutter it is drawn with.
    # How: make two Maya cameras, with the test panel looking through persp and motion blur
    # off, then run the C++ test that sets which camera each of two made-up viewports blurs.
    # Expect: 0 / 0 for a camera that does not blur, else the global shutter -0.5 / 0.5.
    def test_shutterPerViewport(self):
        # Without the per-viewport toggle (Maya > 2027) the global shutter defaults to
        # 0 / 0, not the -0.5 / 0.5 this test expects.
        if not hasattr(omui.M3dView, "motionBlur"):
            self.skipTest("This Maya has no per-viewport motion blur")
        cmds.file(new=True, force=True)
        self.setTestRenderer()
        for index in (1, 2):
            _, cameraShape = cmds.camera(name="shutterCam%d" % index)
            cameraShape = cmds.ls(cameraShape, long=True)[0]
            cmds.optionVar(stringValue=("mhShutterCamera%dShape" % index, cameraShape))
        cmds.refresh()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ShutterPerViewport")

    def setupMotionBlurPanel(self, cameraShape):
        """Draws the active panel with Flash through cameraShape, for the tests that turn its
        motion blur on. Skips when this Maya or this build cannot blur."""
        flashOverride = rendererUtils.getRendererOverrideName(rendererUtils.TEST_RENDERER_FLASH)
        supportsProc = flashOverride + "SupportsMotionBlur"
        if "procedure" not in mel.eval('whatIs "%s"' % supportsProc) \
                or not mel.eval(supportsProc + "()"):
            self.skipTest("No renderer with motion blur in this build")
        editor = cmds.playblast(activeEditor=1)
        try:
            cmds.modelEditor(editor, query=True, motionBlur=True)
        except TypeError:
            self.skipTest("This Maya has no per-viewport motion blur")
        mtohUtils.setRenderer(editor, flashOverride)
        cmds.modelEditor(editor, edit=True, camera=cameraShape, motionBlur=False)
        cmds.optionVar(stringValue=("mhShutterPanel", editor))
        cmds.refresh(force=True)

    # What: a Maya camera's shutter is the global shutter while a panel looking through it has
    # motion blur on, and 0 / 0 otherwise.
    # How: build the scene, draw the panel with Flash through the camera, then run the C++ test
    # that turns the panel's motion blur on and off and changes mtohMotionSampleStart/End.
    # Expect: the camera prim's shutterOpen/shutterClose follow.
    def test_shutterFollowsPanelMotionBlur(self):
        self.setupScene()
        self.setupMotionBlurPanel(cmds.optionVar(query="mhCameraShape"))
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.ShutterFollowsPanelMotionBlur")

    # What: a USD camera doesn't blur unless a panel with motion blur on looks through it, even
    # if it authors a shutter.
    # How: add two USD cameras, one with shutter:open/close authored, then run the C++ test that
    # turns motion blur on in a panel looking through the Maya camera.
    # Expect: both USD cameras read 0 / 0.
    def test_usdCamerasNotViewedHaveNoShutter(self):
        import mayaUsd.ufe
        import mayaUsd_createStageWithNewLayer
        from pxr import UsdGeom

        self.setupScene()
        self.setupMotionBlurPanel(cmds.optionVar(query="mhCameraShape"))
        stagePath = mayaUsd_createStageWithNewLayer.createStageWithNewLayer()
        stage = mayaUsd.ufe.getStage(stagePath)
        UsdGeom.Camera.Define(stage, "/usdShutterCam")
        authoredCamera = UsdGeom.Camera.Define(stage, "/usdAuthoredShutterCam")
        authoredCamera.CreateShutterOpenAttr(0.1)
        authoredCamera.CreateShutterCloseAttr(0.3)
        cmds.optionVar(stringValue=("mhShutterUsdCameraPrimName", "usdShutterCam"))
        cmds.optionVar(stringValue=("mhAuthoredShutterUsdCameraPrimName", "usdAuthoredShutterCam"))
        cmds.refresh()
        with PluginLoaded('mayaHydraCppTests'):
            cmds.mayaHydraCppTest(f="CameraPrimvars.UsdCamerasNotViewedHaveNoShutter")

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
