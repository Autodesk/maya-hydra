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
# Interactive edits of light and camera parameters reach the Hydra viewport (HYDRA-2778).
#
# While an Attribute Editor slider is dragged, Maya sends a node-dirty message for the attribute
# at every step but sends attribute-changed only when the mouse is released. These tests drag a
# real Maya slider control (attrFieldSliderGrp, the control the Attribute Editor uses) with Qt
# mouse events, and compare viewport snapshots taken before the drag and while the mouse button
# is still held down.

import os
import sys

import maya.cmds as cmds
import maya.OpenMayaUI as omui

import fixturesUtils
import imageUtils
import mayaUtils
import mtohUtils


def _meanLuminance(imagePath):
    '''Mean Rec.709 luminance (0-255) of an image, sampled every 4th pixel.'''
    from PySide6.QtGui import QImage
    image = QImage(imagePath)
    total = 0.0
    count = 0
    for y in range(0, image.height(), 4):
        for x in range(0, image.width(), 4):
            c = image.pixelColor(x, y)
            total += 0.2126 * c.red() + 0.7152 * c.green() + 0.0722 * c.blue()
            count += 1
    return total / max(count, 1)


def _meanAbsDifference(imagePath1, imagePath2):
    '''Mean per-channel absolute difference (0-255) of two same-size images, every 2nd pixel.'''
    from PySide6.QtGui import QImage
    image1 = QImage(imagePath1)
    image2 = QImage(imagePath2)
    total = 0.0
    count = 0
    for y in range(0, image1.height(), 2):
        for x in range(0, image1.width(), 2):
            c1 = image1.pixelColor(x, y)
            c2 = image2.pixelColor(x, y)
            total += (abs(c1.red() - c2.red()) + abs(c1.green() - c2.green())
                      + abs(c1.blue() - c2.blue())) / 3.0
            count += 1
    return total / max(count, 1)


class TestInteractiveParamEdits(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    def setUp(self):
        super(TestInteractiveParamEdits, self).setUp()
        self._window = None

    def tearDown(self):
        if self._window and cmds.window(self._window, exists=True):
            cmds.deleteUI(self._window)
        super(TestInteractiveParamEdits, self).tearDown()

    # A ground plane and a cube lit by a single spot light pointing down; the spot pool covers
    # part of the ground so intensity, cone and penumbra changes show in the image.
    # useTestRenderer: render with the renderer selected for this CTest run instead of Storm. The
    # light tests use Storm, whose simple lights don't fall off with distance; camera exposure
    # works with both.
    def setupSpotLightScene(self, useTestRenderer=False):
        mayaUtils.openNewScene()
        cmds.polyPlane(name='ground', width=20, height=20)
        cube = cmds.polyCube(name='box', width=2, height=2, depth=2)[0]
        cmds.xform(cube, translation=(0, 1, 0))
        spot = cmds.spotLight(intensity=1.0, coneAngle=50, penumbra=0, dropOff=0)
        if cmds.nodeType(spot) == 'transform':
            spot = cmds.listRelatives(spot, shapes=True)[0]
        spotTransform = cmds.listRelatives(spot, parent=True)[0]
        cmds.xform(spotTransform, translation=(0, 10, 0), rotation=(-90, 0, 0))
        self.spotShape = spot

        if useTestRenderer:
            self.setTestRenderer()
        else:
            self.setHdStormRenderer()
        panel = mayaUtils.activeModelPanel()
        cmds.modelEditor(panel, edit=True, displayLights='all', displayAppearance='smoothShaded')
        self.setBasicCam(dist=18)
        cmds.select(clear=True)
        cmds.refresh()

    def snapshotPath(self, name):
        return os.path.join(self.getSnapshotDir(), name + '.png')

    def takeSnapshot(self, name):
        path = self.snapshotPath(name)
        imageUtils.snapshot(path, width=320, height=240)
        return path

    def dragSlider(self, plugName, minValue, maxValue, startValue, endValue, whileHeld):
        '''Drag an attrFieldSliderGrp connected to plugName from startValue to endValue with
        Qt mouse events, call whileHeld() before releasing the mouse button, then release.'''
        from PySide6 import QtCore, QtGui, QtWidgets
        from shiboken6 import wrapInstance

        self._window = cmds.window(widthHeight=(500, 80))
        cmds.columnLayout(adjustableColumn=True)
        control = cmds.attrFieldSliderGrp(attribute=plugName, min=minValue, max=maxValue)
        cmds.showWindow(self._window)
        QtWidgets.QApplication.processEvents()

        group = wrapInstance(int(omui.MQtUtil.findControl(control)), QtWidgets.QWidget)
        slider = group.findChild(QtWidgets.QSlider)
        self.assertIsNotNone(slider, 'No QSlider in the attrFieldSliderGrp')

        def send(kind, x, button, buttons):
            pos = QtCore.QPoint(int(x), slider.height() // 2)
            event = QtGui.QMouseEvent(
                kind, QtCore.QPointF(pos), QtCore.QPointF(slider.mapToGlobal(pos)),
                button, buttons, QtCore.Qt.NoModifier)
            QtWidgets.QApplication.sendEvent(slider, event)
            QtWidgets.QApplication.processEvents()

        def xOf(value):
            return slider.width() * (value - minValue) / (maxValue - minValue)

        steps = self._dragSteps
        send(QtCore.QEvent.MouseButtonPress, xOf(startValue),
             QtCore.Qt.LeftButton, QtCore.Qt.LeftButton)
        for i in range(1, steps + 1):
            value = startValue + (endValue - startValue) * i / steps
            send(QtCore.QEvent.MouseMove, xOf(value), QtCore.Qt.NoButton, QtCore.Qt.LeftButton)
        try:
            whileHeld()
        finally:
            send(QtCore.QEvent.MouseButtonRelease, xOf(endValue),
                 QtCore.Qt.LeftButton, QtCore.Qt.NoButton)
            cmds.deleteUI(self._window)
            self._window = None

    # Number of mouse moves in a scripted drag. A viewport that lags one step behind the mouse
    # is therefore off by 1/_dragSteps of the total change.
    _dragSteps = 10

    def renderAt(self, plugName, value, snapshotName):
        '''Set plugName with setAttr, which always shows the stored value in the viewport (it
        sends node-dirty and attribute-changed), and take a snapshot.'''
        cmds.setAttr(plugName, value)
        cmds.refresh()
        return self.takeSnapshot(snapshotName)

    def assertDragUpdatesViewport(self, plugName, minValue, maxValue, startValue, endValue,
                                  referencePlug=None, beforeReferences=None):
        '''Drag plugName's slider from startValue to endValue. The viewport during the drag
        (mouse button still held) must already show the value the attribute holds then, not the
        value of the previous mouse move, and must still show it after the release.

        The image is compared with a reference rendered through setAttr at the held value. The
        tolerance is 5% of the difference between that reference and an image rendered one
        drag step earlier: a correct viewport matches the reference exactly (difference
        0.000), and a viewport that lags behind the mouse is rejected.
        Comparing the drag with the release alone would pass when both show a stale value.

        referencePlug: the plug set to render the references when it isn't plugName, for a
        drag of a plug that drives another one (the references must not go through the
        driver). beforeReferences: called once before the references are rendered, for
        example to disconnect the driver.'''
        name = plugName.split('.')[-1]
        referencePlug = referencePlug or plugName
        step = (endValue - startValue) / float(self._dragSteps)
        before = self.takeSnapshot(name + 'Before')
        held = {}

        def whileHeld():
            # The drag must have changed the attribute, or the test proves nothing.
            value = cmds.getAttr(plugName)
            self.assertAlmostEqual(
                value, endValue, delta=0.1 * abs(endValue - startValue),
                msg='The scripted drag left %s at %s, expected about %s' % (
                    plugName, value, endValue))
            held['value'] = value
            held['path'] = self.takeSnapshot(name + 'DuringDrag')

        self.dragSlider(plugName, minValue, maxValue, startValue, endValue, whileHeld)
        after = self.takeSnapshot(name + 'AfterRelease')

        # Reference images, rendered through setAttr. The attribute is set one step back first so
        # that the reference is a real change.
        if beforeReferences:
            beforeReferences()
        oneStepBehind = self.renderAt(
            referencePlug, held['value'] - step, name + 'OneStepBehind')
        reference = self.renderAt(referencePlug, held['value'], name + 'Reference')

        # Sanity: the change is visible, so the comparisons below mean something.
        effect = _meanAbsDifference(before, reference)
        self.assertGreater(
            effect, 0.5,
            'Changing %s has no visible effect (mean difference %.3f)' % (plugName, effect))
        # Sanity: one drag step is visible too, or the test could not tell a lagging viewport
        # from a correct one.
        lag = _meanAbsDifference(oneStepBehind, reference)
        self.assertGreater(
            lag, 0.05,
            'One drag step of %s is not visible (mean difference %.3f): the test cannot detect '
            'a viewport that lags behind the mouse' % (plugName, lag))

        heldResidual = _meanAbsDifference(held['path'], reference)
        afterResidual = _meanAbsDifference(after, reference)
        sys.__stdout__.write(
            '%s: effect %.3f, one-step lag %.3f, during-drag vs reference %.3f, '
            'after-release vs reference %.3f\n' % (
                plugName, effect, lag, heldResidual, afterResidual))
        sys.__stdout__.flush()
        tolerance = 0.05 * lag
        self.assertLess(
            heldResidual, tolerance,
            'Viewport not up to date during the %s drag: it differs from the viewport rendered '
            'at the held value %s by %.3f (a viewport one step behind would differ by %.3f)' % (
                plugName, held['value'], heldResidual, lag))
        self.assertLess(
            afterResidual, tolerance,
            'Viewport not up to date after the %s drag: it differs from the viewport rendered '
            'at the held value %s by %.3f (a viewport one step behind would differ by %.3f)' % (
                plugName, held['value'], afterResidual, lag))

    # What: dragging the spot light Intensity slider should update the viewport during the drag,
    #       not only when the mouse is released (HYDRA-2778).
    # How: drag a slider control connected to intensity from 1 to 4; snapshot before, while the
    #      mouse button is held, and after release.
    # Expect: the image during the drag matches the image after release.
    def test_spotIntensityDrag(self):
        self.setupSpotLightScene()
        self.assertDragUpdatesViewport(self.spotShape + '.intensity', 0.0, 5.0, 1.0, 4.0)

    # What: dragging the spot light Cone Angle slider should update the viewport during the drag.
    # How: as test_spotIntensityDrag, for coneAngle 50 -> 90 degrees.
    # Expect: the image during the drag matches the image after release.
    def test_spotConeAngleDrag(self):
        self.setupSpotLightScene()
        self.assertDragUpdatesViewport(self.spotShape + '.coneAngle', 1.0, 179.0, 50.0, 90.0)

    # What: dragging the camera Exposure slider should update the viewport during the drag.
    #       Runs with the test renderer: Flash re-reads a camera as soon as it is dirtied, so it
    #       also checks that the dirty isn't sent before Maya has stored the dragged value.
    # How: as test_spotIntensityDrag, for the persp camera's exposure 0 -> 1.5.
    # Expect: the image during the drag matches the image after release.
    def test_cameraExposureDrag(self):
        if not mtohUtils.cameraExposureSupported():
            self.skipTest(mtohUtils.CAMERA_EXPOSURE_SKIP_REASON)
        self.setupSpotLightScene(useTestRenderer=True)
        # The default light: Flash's physical spot light is too dim at this distance.
        cmds.modelEditor(mayaUtils.activeModelPanel(), edit=True, displayLights='default')
        cameraShape = cmds.listRelatives('persp', shapes=True)[0]
        self.assertDragUpdatesViewport(cameraShape + '.exposure', -5.0, 5.0, 0.0, 1.5)

    # What: dragging a plug that DRIVES a camera parameter should update the viewport during the
    #       drag. Maya sends node-dirty to the driven plug before it stores the driver's new
    #       value, so a renderer that re-reads the camera as soon as it is dirtied (Flash) shows
    #       the previous step unless the dirty is deferred.
    # How: connect a multiplyDivide output (input2X = 1) to the persp camera's exposure, drag the
    #      slider of the multiplyDivide's input1X from 0 to 1.5, on the test renderer. The
    #      references are rendered by setting the exposure directly, with the connection removed.
    # Expect: the image during the drag and after the release shows the held value.
    def test_cameraExposureDrivenByNodeDrag(self):
        if not mtohUtils.cameraExposureSupported():
            self.skipTest(mtohUtils.CAMERA_EXPOSURE_SKIP_REASON)
        self.setupSpotLightScene(useTestRenderer=True)
        cmds.modelEditor(mayaUtils.activeModelPanel(), edit=True, displayLights='default')
        exposure = cmds.listRelatives('persp', shapes=True)[0] + '.exposure'
        driver = cmds.createNode('multiplyDivide')
        cmds.setAttr(driver + '.operation', 1)
        cmds.setAttr(driver + '.input1X', 0.0)
        cmds.setAttr(driver + '.input2X', 1.0)
        cmds.connectAttr(driver + '.outputX', exposure, force=True)
        cmds.refresh()
        self.assertDragUpdatesViewport(
            driver + '.input1X', -5.0, 5.0, 0.0, 1.5, referencePlug=exposure,
            beforeReferences=lambda: cmds.disconnectAttr(driver + '.outputX', exposure))

    # The spot light scene with a lambert on the ground and the cube, on the test renderer with
    # the default light. Returns the lambert.
    def setupMaterialScene(self):
        self.setupSpotLightScene(useTestRenderer=True)
        cmds.modelEditor(mayaUtils.activeModelPanel(), edit=True, displayLights='default')
        material = cmds.shadingNode('lambert', asShader=True, name='dragLambert')
        cmds.setAttr(material + '.color', 0.9, 0.6, 0.3, type='double3')
        cmds.select('ground', 'box')
        cmds.hyperShade(assign=material)
        cmds.select(clear=True)
        cmds.refresh()
        return material

    # What: dragging a material parameter slider should update the viewport during the drag.
    #       Flash re-reads a material as soon as it is dirtied, so this also checks that the
    #       dirty isn't sent before Maya has stored the dragged value.
    # How: as test_spotIntensityDrag, for a lambert's diffuse 0.2 -> 0.8, on the test renderer.
    # Expect: the image during the drag and after the release shows the held value.
    def test_materialDiffuseDrag(self):
        material = self.setupMaterialScene()
        cmds.setAttr(material + '.diffuse', 0.2)
        cmds.refresh()
        self.assertDragUpdatesViewport(material + '.diffuse', 0.0, 1.0, 0.2, 0.8)

    # What: dragging a plug that DRIVES a material parameter should update the viewport during
    #       the drag (same Maya message order as test_cameraExposureDrivenByNodeDrag).
    # How: connect a multiplyDivide output (input2X = 1) to the lambert's diffuse, drag the
    #      slider of the multiplyDivide's input1X from 0.2 to 0.8, on the test renderer. The
    #      references are rendered by setting diffuse directly, with the connection removed.
    # Expect: the image during the drag and after the release shows the held value.
    def test_materialDiffuseDrivenByNodeDrag(self):
        material = self.setupMaterialScene()
        diffuse = material + '.diffuse'
        driver = cmds.createNode('multiplyDivide')
        cmds.setAttr(driver + '.operation', 1)
        cmds.setAttr(driver + '.input1X', 0.2)
        cmds.setAttr(driver + '.input2X', 1.0)
        cmds.connectAttr(driver + '.outputX', diffuse, force=True)
        cmds.refresh()
        self.assertDragUpdatesViewport(
            driver + '.input1X', 0.0, 1.0, 0.2, 0.8, referencePlug=diffuse,
            beforeReferences=lambda: cmds.disconnectAttr(driver + '.outputX', diffuse))

    # What: one setAttr (no drag) on a node that DRIVES a material parameter should update the
    #       viewport. The shader gets node-dirty only, before the driver's value is stored, so a
    #       renderer that re-reads the material as soon as it is dirtied (Flash) kept the old
    #       value until something else dirtied the material.
    # How: connect a multiplyDivide output to the lambert's diffuse, set its input1X from 0.2 to
    #      0.8, refresh, snapshot; reference: diffuse set to 0.8 directly, with the connection
    #      removed.
    # Expect: the image matches the reference.
    def test_materialDiffuseDrivenBySetAttr(self):
        material = self.setupMaterialScene()
        diffuse = material + '.diffuse'
        driver = cmds.createNode('multiplyDivide')
        cmds.setAttr(driver + '.input1X', 0.2)
        cmds.setAttr(driver + '.input2X', 1.0)
        cmds.connectAttr(driver + '.outputX', diffuse, force=True)
        cmds.refresh()
        before = self.takeSnapshot('drivenSetAttrBefore')
        cmds.setAttr(driver + '.input1X', 0.8)
        cmds.refresh()
        after = self.takeSnapshot('drivenSetAttrAfter')
        cmds.disconnectAttr(driver + '.outputX', diffuse)
        reference = self.renderAt(diffuse, 0.8, 'drivenSetAttrReference')
        effect = _meanAbsDifference(before, reference)
        self.assertGreater(
            effect, 0.5, 'Changing diffuse has no visible effect (mean difference %.3f)' % effect)
        residual = _meanAbsDifference(after, reference)
        sys.__stdout__.write('driven diffuse setAttr: effect %.3f, after vs reference %.3f\n' % (
            effect, residual))
        sys.__stdout__.flush()
        self.assertLess(
            residual, 0.05 * effect,
            'Viewport not updated after setting the plug that drives diffuse: it differs from '
            'the reference by %.3f (the old value differs by %.3f)' % (residual, effect))

    # What: changing the spot light Penumbra Angle should update the viewport. It was never
    #       re-read: penumbraAngle was missing from the light adapter's parameter list.
    # How: snapshot, set penumbraAngle to 10 degrees with setAttr, snapshot.
    # Expect: the two images differ (the spot edge softens).
    def test_spotPenumbraAngleSet(self):
        self.setupSpotLightScene()
        before = self.takeSnapshot('penumbraBefore')
        cmds.setAttr(self.spotShape + '.penumbraAngle', 10.0)
        after = self.takeSnapshot('penumbraAfter')
        diff = _meanAbsDifference(before, after)
        self.assertGreater(
            diff, 0.2, 'Viewport not updated for penumbraAngle (mean difference %.3f)' % diff)


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
