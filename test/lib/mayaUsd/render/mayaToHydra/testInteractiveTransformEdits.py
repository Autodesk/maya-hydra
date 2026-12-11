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
# Transform and visibility edits of a light reach the Hydra viewport with the value Maya stores
# (HYDRA-2797, MAYA_HYDRA_DEFER_ALL_DIRTIES=1).
#
# Maya sends node-dirty for a transform plug BEFORE it stores the new value. A renderer that
# reads a prim as soon as it is dirtied (Flash) then shows the previous value unless the dirty is
# deferred until the value is stored. Storm reads at sync, so it passes either way.
#
# The reference images come from keyed time steps: a time change stores the time before it
# dirties the keyed plugs, so a keyed value reaches the viewport correctly with or without the
# deferral. A setAttr reference would go through the very path under test.

import maya.cmds as cmds

import fixturesUtils
import mayaUtils
import mtohUtils
import testInteractiveParamEdits

_meanAbsDifference = testInteractiveParamEdits._meanAbsDifference


class TestInteractiveTransformEdits(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    # Helpers shared with the HYDRA-2778 parameter edit tests. Assigned one by one rather than
    # inherited, so that this file doesn't run those tests again.
    snapshotPath = testInteractiveParamEdits.TestInteractiveParamEdits.snapshotPath
    takeSnapshot = testInteractiveParamEdits.TestInteractiveParamEdits.takeSnapshot
    dragSlider = testInteractiveParamEdits.TestInteractiveParamEdits.dragSlider
    _dragSteps = testInteractiveParamEdits.TestInteractiveParamEdits._dragSteps

    # The values set by the setAttr tests.
    _setValues = [0.0, 1.0, 2.0, 3.0, 4.0]

    def setUp(self):
        super(TestInteractiveTransformEdits, self).setUp()
        self._window = None

    def tearDown(self):
        if self._window and cmds.window(self._window, exists=True):
            cmds.deleteUI(self._window)
        super(TestInteractiveTransformEdits, self).tearDown()

    # A ground plane and a cube lit by a spot light pointing down, under the group 'lightGrp'.
    # The light is low and bright so that moving it changes the shading clearly with Flash,
    # which draws Maya spot lights as point lights with a physical falloff.
    def setupLightGroupScene(self):
        mayaUtils.openNewScene()
        cmds.polyPlane(name='ground', width=20, height=20)
        cube = cmds.polyCube(name='box', width=2, height=2, depth=2)[0]
        cmds.xform(cube, translation=(0, 1, 0))
        spot = cmds.spotLight(intensity=300, coneAngle=50, penumbra=0, dropOff=0)
        if cmds.nodeType(spot) == 'transform':
            spot = cmds.listRelatives(spot, shapes=True)[0]
        self.spotShape = spot
        self.spotTransform = cmds.listRelatives(spot, parent=True)[0]
        cmds.xform(self.spotTransform, translation=(0, 4, 0), rotation=(-90, 0, 0))
        self.lightGroup = cmds.group(self.spotTransform, name='lightGrp')

        self.setTestRenderer()
        panel = mayaUtils.activeModelPanel()
        cmds.modelEditor(panel, edit=True, displayLights='all', displayAppearance='smoothShaded')
        self.setBasicCam(dist=18)
        cmds.select(clear=True)
        cmds.refresh()

    def snap(self, name):
        cmds.refresh()
        return self.takeSnapshot(name)

    def keyTranslateX(self, node):
        '''Key node.translateX linearly from 0 at frame 1 to 10 at frame 11, so frame 1 + v holds
        the value v. The range is wider than the edits: a drag can end a little past its target.'''
        for frame, value in ((1, 0.0), (11, 10.0)):
            cmds.setKeyframe(node, attribute='translateX', time=frame, value=value,
                             inTangentType='linear', outTangentType='linear')

    def keyedReferences(self, node, values, prefix):
        '''Snapshots of node.translateX at each value, reached by a keyed time step. Removes the
        keys and restores translateX to 0 afterwards.'''
        self.keyTranslateX(node)
        references = {}
        for value in values:
            cmds.currentTime(1.0 + value)
            self.assertAlmostEqual(cmds.getAttr(node + '.translateX'), value, places=4)
            references[value] = self.snap('%s_keyed_%s' % (prefix, value))
        cmds.cutKey(node, attribute='translateX', clear=True)
        cmds.currentTime(1)
        cmds.setAttr(node + '.translateX', 0.0)
        cmds.refresh()
        return references

    def assertSetAttrUpdatesViewport(self, node):
        '''setAttr node.translateX through 1, 2, 3, 4, then back to 0: each image must match the
        keyed reference of the value just set, not that of the previous value.'''
        prefix = node + '_tx'
        references = self.keyedReferences(node, self._setValues, prefix)
        effect = _meanAbsDifference(references[0.0], references[4.0])
        self.assertGreater(
            effect, 0.5,
            'Moving %s has no visible effect (mean difference %.3f)' % (node, effect))

        previous = 0.0
        for value in [1.0, 2.0, 3.0, 4.0, 0.0]:
            cmds.setAttr(node + '.translateX', value)
            image = self.snap('%s_set_%s' % (prefix, value))
            residual = _meanAbsDifference(image, references[value])
            stale = _meanAbsDifference(references[value], references[previous])
            self.assertGreater(
                stale, 0.05,
                'The %s -> %s step of %s is not visible (mean difference %.3f): the test cannot '
                'detect a viewport that shows the previous value' % (previous, value, node, stale))
            self.assertLess(
                residual, 0.05 * stale,
                'Viewport not up to date after setAttr %s.translateX %s: it differs from the keyed '
                'reference by %.3f (one showing the previous value %s would differ by %.3f)' % (
                    node, value, residual, previous, stale))
            previous = value

    # What: a setAttr on the translateX of a light's parent group must move the Hydra light at
    #       once, not at the next edit.
    # How: setAttr lightGrp.translateX through 1, 2, 3, 4 and back to 0; compare each image with
    #      the image of the same value reached by a keyed time step.
    # Expect: each image matches its keyed reference.
    def test_lightParentTranslateSetAttr(self):
        self.setupLightGroupScene()
        self.assertSetAttrUpdatesViewport(self.lightGroup)

    # What: as test_lightParentTranslateSetAttr, on the light's own transform (the Move tool and
    #       the Channel Box edit it).
    # How: setAttr on the spot light transform's translateX, against keyed references.
    # Expect: each image matches its keyed reference.
    def test_lightTranslateSetAttr(self):
        self.setupLightGroupScene()
        self.assertSetAttrUpdatesViewport(self.spotTransform)

    # What: dragging the translateX slider of a light's parent group must update the viewport
    #       during the drag. Maya sends node-dirty at every drag step and attribute-changed only
    #       at release.
    # How: drag an attrFieldSliderGrp bound to lightGrp.translateX from 0 to 4 with Qt mouse
    #      events; snapshot while the button is held and after release; compare with keyed
    #      references at the held value and one drag step behind.
    # Expect: both images match the keyed reference at the held value.
    def test_lightParentTranslateDrag(self):
        self.setupLightGroupScene()
        plug = self.lightGroup + '.translateX'
        held = {}

        def whileHeld():
            held['value'] = cmds.getAttr(plug)
            held['path'] = self.takeSnapshot('lightGrpDuringDrag')

        self.dragSlider(plug, -5.0, 5.0, 0.0, 4.0, whileHeld)
        after = self.takeSnapshot('lightGrpAfterRelease')
        self.assertAlmostEqual(
            held['value'], 4.0, delta=0.4,
            msg='The scripted drag left %s at %s, expected about 4' % (plug, held['value']))

        step = 4.0 / self._dragSteps
        value = held['value']
        references = self.keyedReferences(self.lightGroup, [value - step, value], 'lightGrpDrag')
        stale = _meanAbsDifference(references[value - step], references[value])
        self.assertGreater(
            stale, 0.05,
            'One drag step of %s is not visible (mean difference %.3f): the test cannot detect a '
            'viewport that lags behind the mouse' % (plug, stale))
        for label, image in (('during', held['path']), ('after', after)):
            residual = _meanAbsDifference(image, references[value])
            self.assertLess(
                residual, 0.05 * stale,
                'Viewport not up to date %s the %s drag: it differs from the keyed reference at '
                '%s by %.3f (one drag step behind would differ by %.3f)' % (
                    label, plug, value, residual, stale))

    # What: a keyed visibility of a light's parent group must switch the Hydra light. A time
    #       change sends node-dirty only, no attribute-changed.
    # How: key lightGrp.visibility on at frame 1 and off at frame 2 (stepped); compare frames 2
    #      and 1 with the images of visibility set off and on by setAttr.
    # Expect: frame 2 matches the light-off image, frame 1 the light-on image.
    def test_lightParentKeyedVisibility(self):
        self.setupLightGroupScene()
        plug = self.lightGroup + '.visibility'
        cmds.setAttr(plug, False)
        lightOff = self.snap('lightGrpVisibilityOff')
        cmds.setAttr(plug, True)
        lightOn = self.snap('lightGrpVisibilityOn')
        effect = _meanAbsDifference(lightOn, lightOff)
        self.assertGreater(
            effect, 0.5,
            'Hiding the light has no visible effect (mean difference %.3f)' % effect)

        cmds.setKeyframe(self.lightGroup, attribute='visibility', time=1, value=1,
                         outTangentType='step')
        cmds.setKeyframe(self.lightGroup, attribute='visibility', time=2, value=0,
                         outTangentType='step')
        for frame, visible, reference in ((2, False, lightOff), (1, True, lightOn)):
            cmds.currentTime(frame)
            self.assertEqual(bool(cmds.getAttr(plug)), visible)
            residual = _meanAbsDifference(self.snap('lightGrpKeyedFrame%d' % frame), reference)
            self.assertLess(
                residual, 0.05 * effect,
                'Viewport not up to date at frame %d (keyed %s %s): it differs from the setAttr '
                'image by %.3f (the other visibility state differs by %.3f)' % (
                    frame, plug, visible, residual, effect))


if __name__ == '__main__':
    fixturesUtils.runTests(globals())
