#
# Copyright 2023 Autodesk, Inc. All rights reserved.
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

from math import*
import maya.cmds as cmds
import maya.api.OpenMaya as om
import fixturesUtils
import mtohUtils
import mayaUtils
import rendererUtils
import maya.mel as mel
import os
import platform
import shutil
import tempfile
import unittest
from testUtils import PluginLoaded

class TestFootPrintNode(mtohUtils.MayaHydraBaseTestCase): #Subclassing mtohUtils.MayaHydraBaseTestCase to be able to call self.assertSnapshotClose
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    IMAGE_DIFF_FAIL_THRESHOLD = 0.01
    IMAGE_DIFF_FAIL_PERCENT = 0.1

    _requiredPlugins = ['mayaHydraCppTests']

    #This function is called before each test is launched
    def setUp(self):
        #call parent function first
        super(TestFootPrintNode, self).setUp()
        #modify light intensity for usd 24.11+
        self.modifyDefaultLightIntensityByUsdVersion()

    def tearDown(self):
        #is called after each test : finish by a File New command to check that it's not crashing when cleaning up everything'
        cmds.file(new=True, force=True)

    def setupScene(self):
        self.setTestRenderer()
        cmds.move(7.714, 5.786, 7.714, 'persp')
        cmds.refresh()

    # Create a MhFootPrint with .size keyed from 1.0 at frame 1 to 5.0 at frame 10.
    def _createKeyedSizeFootPrint(self):
        footPrintNodeName = cmds.createNode("MhFootPrint")
        cmds.select(clear=True)
        cmds.playbackOptions(minTime=1, maxTime=10)
        cmds.setAttr(footPrintNodeName + '.size', 1.0)
        cmds.setKeyframe(footPrintNodeName + '.size', time=1)
        cmds.currentTime(10, edit=True)
        cmds.setAttr(footPrintNodeName + '.size', 5.0)
        cmds.setKeyframe(footPrintNodeName + '.size', time=10)
        return footPrintNodeName

    #Test adding primitives
    def test_AddingPrimitives(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()
        
            #Create a mayaHydraFootPrintNode node which adds a dataProducerSceneIndex
            footPrintNodeName = cmds.createNode("MhFootPrint")
            cmds.select(clear=True)#Clear selection

            #Increase its size
            cmds.setAttr(footPrintNodeName + '.size', 5)
            cmds.refresh()
            self.assertSnapshotClose("add_NodeCreated.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Move the transform node, the added prims should move as well
            # Get the transform node of the mayaHydraFootPrintNode
            transformNode = cmds.listRelatives(footPrintNodeName, parent=True)[0]
            self.assertIsNotNone(transformNode)
            cmds.move(2, 0.5, -2, transformNode)
            cmds.refresh()
            self.assertSnapshotClose("add_NodeMoved.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)
        
            #Hide the transform node, this should hide the mayaHydraFootPrintNode node and the added prims as well.
            cmds.hide(transformNode)
            self.assertSnapshotClose("add_NodeHidden.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Unhide the transform node, this should unhide the mayaHydraFootPrintNode node and the added prims as well.
            cmds.showHidden(transformNode)
            self.assertSnapshotClose("add_NodeUnhidden.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Delete the shape node, this should hide the added prims as well
            cmds.delete(footPrintNodeName)
            self.assertSnapshotClose("add_NodeDeleted.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)
            
            #Undo the delete, the node should be visible again so do the added prims
            cmds.undo()
            self.assertSnapshotClose("add_NodeDeletedUndo.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Redo the delete, the added prims should be hidden
            cmds.redo()
            self.assertSnapshotClose("add_NodeDeletedRedo.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Undo the delete again, the added prims should be visible
            cmds.undo()
            self.assertSnapshotClose("add_NodeDeletedUndoAgain.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.move(-0.2, -0.5, 0, transformNode)
            cmds.refresh()
            self.assertSnapshotClose("add_NodeMovedAfterDeletionAndUndo.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Switch to VP2
            self.setViewport2Renderer()
            #Switch back to Hydra
            self.setTestRenderer()
            self.assertSnapshotClose("add_VP2AndThenBackToHydra.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

    #Test FootPrint grids parameters
    def test_FootPrintAttributes(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()
        
            #Create a mayaHydraFootPrintNode node which adds a dataProducerSceneIndex and a Filtering scene index
            footPrintNodeName = cmds.createNode("MhFootPrint")
            cmds.select(clear=True)#Clear selection
            cmds.refresh()
            self.assertSnapshotClose("footPrint_BeforeModifs.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Modify the attributes
            cmds.setAttr(footPrintNodeName + '.size', 3)
            cmds.setAttr(footPrintNodeName + '.color', 1.0, 1.0, 1.0, type="double3")
            cmds.refresh()
            self.assertSnapshotClose("footPrint_AfterModifs.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            # The bounding box scales with size (HYDRA-2773: the query goes
            # through MhFootPrint::boundingBox()).
            expected = [3.0 * v for v in (-0.17, 0.0, -0.7, 0.17, 0.0, 0.3)]
            for actual, exp in zip(cmds.exactWorldBoundingBox(footPrintNodeName), expected):
                self.assertAlmostEqual(actual, exp, places=5)

            #Switch to VP2
            self.setViewport2Renderer()
            #Switch back to Hydra
            self.setTestRenderer()
            self.assertSnapshotClose("footPrint_VP2AndThenBackToHydra.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

    # Step .size through several values (mimics AE slider scrub) and verify the
    # viewport updates at each step via targeted Hydra dirty locators.
    def test_sizeScrubUpdatesViewport(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()

            footPrintNodeName = cmds.createNode("MhFootPrint")
            cmds.select(clear=True)
            self.setBasicCam(0.5)

            cmds.setAttr(footPrintNodeName + '.size', 1.0)
            cmds.refresh()
            self.assertSnapshotClose("footPrint_sizeScrub_1.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.setAttr(footPrintNodeName + '.size', 2.0)
            cmds.refresh()
            self.assertSnapshotClose("footPrint_sizeScrub_2.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.setAttr(footPrintNodeName + '.size', 4.0)
            cmds.refresh()
            self.assertSnapshotClose("footPrint_sizeScrub_4.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

    # Keyed size must follow the timeline when scrubbing and reflect setAttr at the
    # current frame before a new key is set (regression for timeChanged sync and
    # fsNormal setAttr on driven plugs).
    def test_keyedSizeTimelineUpdatesViewport(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()
            self.setBasicCam(0.5)

            footPrintNodeName = self._createKeyedSizeFootPrint()

            cmds.currentTime(1, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeTimeline_frame1.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.currentTime(5, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeTimeline_frame5.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.currentTime(10, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeTimeline_frame10.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.currentTime(5, edit=True)
            cmds.setAttr(footPrintNodeName + '.size', 7.0)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeTimeline_frame5_setAttrNoKey.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

    # Keyed size must stay at the current-time value when another attribute changes.
    # Regression: changing color re-read size in the default MDG context (time 0),
    # updated cached state with the wrong scale, and marked dirty locators.
    def test_keyedSizePreservedWhenColorChanges(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()

            footPrintNodeName = cmds.createNode("MhFootPrint")
            cmds.select(clear=True)
            self.setBasicCam(0.5)

            cmds.setAttr(footPrintNodeName + '.size', 1.0)
            cmds.setKeyframe(footPrintNodeName + '.size', time=1)
            cmds.setAttr(footPrintNodeName + '.size', 8.0)
            cmds.setKeyframe(footPrintNodeName + '.size', time=10)

            cmds.currentTime(5, edit=True)
            cmds.setAttr(footPrintNodeName + '.color', 0.0, 0.0, 1.0, type="double3")
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSize_frame5_blue.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.setAttr(footPrintNodeName + '.color', 1.0, 0.0, 0.0, type="double3")
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSize_frame5_red.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.currentTime(1, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSize_frame1.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

    # Keyed size and color must both follow the timeline when scrubbing.
    def test_keyedSizeAndColorTimelineUpdatesViewport(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()

            footPrintNodeName = cmds.createNode("MhFootPrint")
            cmds.select(clear=True)
            self.setBasicCam(0.5)

            cmds.setAttr(footPrintNodeName + '.size', 1.0)
            cmds.setKeyframe(footPrintNodeName + '.size', time=1)
            cmds.currentTime(10, edit=True)
            cmds.setAttr(footPrintNodeName + '.size', 5.0)
            cmds.setKeyframe(footPrintNodeName + '.size', time=10)

            cmds.currentTime(1, edit=True)
            cmds.setAttr(footPrintNodeName + '.color', 0.0, 0.0, 1.0, type="double3")
            cmds.setKeyframe(footPrintNodeName + '.color', time=1)
            cmds.currentTime(10, edit=True)
            cmds.setAttr(footPrintNodeName + '.color', 1.0, 0.0, 0.0, type="double3")
            cmds.setKeyframe(footPrintNodeName + '.color', time=10)

            cmds.currentTime(1, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeColorTimeline_frame1.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.currentTime(5, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeColorTimeline_frame5.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.currentTime(10, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeColorTimeline_frame10.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

    # Keyed color must reflect setAttr at the current frame before a new key is set
    # (same regression class as test_keyedSizeTimelineUpdatesViewport, but for the
    # color plug instead of size).
    def test_keyedColorTimelineUpdatesViewport(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()

            footPrintNodeName = cmds.createNode("MhFootPrint")
            cmds.select(clear=True)
            self.setBasicCam(0.5)

            cmds.setAttr(footPrintNodeName + '.color', 0.0, 0.0, 1.0, type="double3")
            cmds.setKeyframe(footPrintNodeName + '.color', time=1)
            cmds.currentTime(10, edit=True)
            cmds.setAttr(footPrintNodeName + '.color', 1.0, 0.0, 0.0, type="double3")
            cmds.setKeyframe(footPrintNodeName + '.color', time=10)

            cmds.currentTime(5, edit=True)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedColorTimeline_frame5.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            cmds.setAttr(footPrintNodeName + '.color', 0.0, 1.0, 0.0, type="double3")
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedColorTimeline_frame5_setAttrNoKey.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

    # Regression: setting a key at the current frame, with the same value that
    # was just set via setAttr (no key yet at that frame), must not reset the
    # displayed size back to the value keyed at an earlier frame.
    #
    # Repro: key size=1.0 at frame 1. Move to frame 120 (no key there yet) and
    # setAttr size=5.0: the viewport correctly shows size 5 (manual override on
    # the driven plug, see syncHydraFromNodeFromAttributeSet). Then set a key
    # at frame 120 with that same size=5.0 value: the viewport must still show
    # size 5.
    #
    # Root cause (fixed): preEvaluation() was invoked for MDGContexts that are
    # not the actual current time (Maya recomputes anim curve tangents at
    # frame 1 while adding the new key at frame 120), and treated that as a
    # "current time changed to frame 1" event, overwriting the cached size
    # with the frame-1 value. preEvaluation() now ignores contexts whose time
    # doesn't match MAnimControl::currentTime().
    def test_keyedSizeThenAddKeyAtCurrentFrameDoesNotResetSize(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()
            self.setBasicCam(0.5)

            footPrintNodeName = cmds.createNode("MhFootPrint")
            cmds.select(clear=True)
            cmds.playbackOptions(minTime=1, maxTime=120)

            cmds.setAttr(footPrintNodeName + '.size', 1.0)
            cmds.setKeyframe(footPrintNodeName + '.size', time=1)

            cmds.currentTime(120, edit=True)
            cmds.setAttr(footPrintNodeName + '.size', 5.0)
            cmds.refresh()
            # setAttr alone (no key yet at frame 120) must show the overridden size.
            self.assertSnapshotClose(
                "footPrint_keyedSizeTimeline_frame10.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

            # Setting a key with the same value at the same frame must not change
            # what's displayed in the viewport.
            cmds.setKeyframe(footPrintNodeName + '.size', time=120)
            cmds.refresh()
            self.assertSnapshotClose(
                "footPrint_keyedSizeTimeline_frame10.png",
                self.IMAGE_DIFF_FAIL_THRESHOLD,
                self.IMAGE_DIFF_FAIL_PERCENT)

    #Test multiple nodes
    def test_MultipleNodes(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self.setupScene()
        
            #Create a mayaHydraFootPrintNode node which adds a dataProducerSceneIndex and a Filtering scene index
            footPrintNodeName1 = cmds.createNode("MhFootPrint", n="nodeShape1")
            
            #Modify the attributes
            cmds.setAttr(footPrintNodeName1 + '.size', 3)
            cmds.setAttr(footPrintNodeName1 + '.color', 1.0, 1.0, 1.0, type="double3")
            cmds.refresh()
            
            #Move the transform node, the added prims should move as well
            # Get the transform node of the mayaHydraFootPrintNode
            transformNode1 = cmds.listRelatives(footPrintNodeName1, parent=True)[0]
            self.assertIsNotNone(transformNode1)
            cmds.move(-2, 0, 0, transformNode1)
            cmds.refresh()
            
            #Create a mayaHydraFootPrintNode node which adds a dataProducerSceneIndex and a Filtering scene index
            footPrintNodeName2 = cmds.createNode("MhFootPrint", n="nodeShape2")

            cmds.setAttr(footPrintNodeName2 + '.size', 1.5)
            cmds.setAttr(footPrintNodeName2 + '.color', 0.0, 1.0, 0.0, type="double3")
            cmds.refresh()
            
            #Move the transform node, the added prims should move as well
            # Get the transform node of the mayaHydraFootPrintNode
            transformNode2 = cmds.listRelatives(footPrintNodeName2, parent=True)[0]
            self.assertIsNotNone(transformNode2)
            cmds.move(2, 0, -2, transformNode2)
            cmds.refresh()
            cmds.select(clear=True)#Clear selection

            self.assertSnapshotClose("multipleNodes_BeforeModifs.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Modify the color of node #2, it shouldn't change node's #1 color
            cmds.setAttr(footPrintNodeName2 + '.color', 1.0, 0.0, 0.0, type="double3")

            # Apply transform on node #2
            cmds.select(transformNode2)
            cmds.rotate(0, 45, 0)
            cmds.scale(4, 1, 1)
            cmds.refresh()
            cmds.select(clear=True)#Clear selection
            self.assertSnapshotClose("multipleNodes_AfterModifs.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Hide node #1
            cmds.hide(transformNode1)
            self.assertSnapshotClose("multipleNodes_Node1Hidden.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Unhide node #1
            cmds.showHidden(transformNode1)
            self.assertSnapshotClose("multipleNodes_Node1Unhidden.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Switch to VP2
            self.setViewport2Renderer()
            #Switch back to Hydra
            self.setTestRenderer()
            self.assertSnapshotClose("multipleNodes_VP2AndThenBackToHydra.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

    #Test multiple viewports
    def test_MultipleViewports(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            #switch to 4 views
            mel.eval('FourViewLayout')
            #Set focus on persp view
            cmds.setFocus ('modelPanel4') #Is the persp view
            #Set Hydra as the renderer
            self.setTestRenderer()
            modelPanel4 = cmds.playblast(activeEditor=1)
            rendererOverrideNameModPanel4 = cmds.modelEditor(modelPanel4, q=1,rendererOverrideName=1)
            self.assertTrue(
                rendererOverrideNameModPanel4
                == rendererUtils.getTestRendererOverrideName())

            #Set focus on model Panel 1 (it's an orthographic view : top) 
            cmds.setFocus ('modelPanel1')
            #Set Hydra as the renderer
            self.setTestRenderer()
            modelPanel1 = cmds.playblast(activeEditor=1)
            rendererOverrideNameModPanel1 = cmds.modelEditor(modelPanel1, q=1,rendererOverrideName=1)
            self.assertTrue(
                rendererOverrideNameModPanel1
                == rendererUtils.getTestRendererOverrideName())
            
            #Create a mayaHydraFootPrintNode node which adds a dataProducerSceneIndex and a Filtering scene index
            footPrintNodeName1 = cmds.createNode("MhFootPrint", n="nodeShape1")
            cmds.select(clear=True)#Clear selection

            cmds.setAttr(footPrintNodeName1 + '.size', 6)
            cmds.setAttr(footPrintNodeName1 + '.color', 0.0, 1.0, 0.0, type="double3")
            cmds.refresh()
            
            cmds.setFocus ('modelPanel4')
            self.assertSnapshotClose("multipleViewports_viewPanel4.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)
            cmds.setFocus ('modelPanel1')
            self.assertSnapshotClose("multipleViewports_viewPanel1.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

            #Switch to VP2
            cmds.setFocus ('modelPanel4')
            self.setViewport2Renderer()
            self.assertSnapshotClose("multipleViewports_VP2_modPan4.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)
            cmds.setFocus ('modelPanel1')
            self.setViewport2Renderer()
            self.assertSnapshotClose("multipleViewports_VP2_modPan3.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)
            
            #Switch back to Hydra
            cmds.setFocus ('modelPanel4')
            self.setTestRenderer()
            self.assertSnapshotClose("multipleViewports_VP2AndThenBackToHydra_modPan4.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)
            cmds.setFocus ('modelPanel1')
            self.setTestRenderer()
            self.assertSnapshotClose("multipleViewports_VP2AndThenBackToHydra_modPan3.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT)

    #Test loading a scene
    def test_Load(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            testFile = mayaUtils.openTestScene( 
                "testFootPrintNode",
                "testFootPrintNodeSaved.ma")
            cmds.refresh()
            imageVersion = "usd_2411+" if self._usdVersion >= (0, 24, 11) else ""
            self.assertSnapshotClose("loadingFootPrintScene.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT, imageVersion)

    # Test selection highlighting.  When the footprint node is selected, only
    # its two Hydra scene index prims (heel and sole) should have a
    # selection highlight, and no other prim.
    @unittest.skipIf(platform.system() == "Darwin", "HYDRA-1127 : refinedWire not working on OSX")
    def test_selectionHighlight(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            # Create a footprint node.  It will be selected.
            cmds.createNode('MhFootPrint')
            cmds.refresh()
            self.setBasicCam(0.5)
            imageVersion = "usd2508+" if self._usdVersion >= (0, 25, 8) else ""
            self.assertSnapshotClose("selectionHighlight.png", self.IMAGE_DIFF_FAIL_THRESHOLD, self.IMAGE_DIFF_FAIL_PERCENT, imageVersion)

    # Test picking.  Once picked, the footprint node must appear in the global
    # selection.
    def test_picking(self):
        with PluginLoaded('mayaHydraFootPrintNode'):

            cmds.createNode('MhFootPrint')

            cmds.refresh()

            cmds.mayaHydraCppTest('|transform1|MhFootPrint1', f="TestUsdPicking.pickPrim")

            self.assertEqual(['MhFootPrint1'], cmds.ls(sl=True))

    # Check that each footprint shape has its own path mapper, for selection
    # highlighting (the fallback mapper does not count).
    def _assertMapped(self, shapePaths):
        for path in shapePaths:
            cmds.mayaHydraCppTest(path, f='TestPathMapperRegistry.hasMapper')

    # Check that the sole and heel prims of the footprint shape follow the
    # world translation of its Maya transform.  Non-negative values only, as
    # the C++ test command would parse a leading minus as a flag.
    def _assertFootPrintTranslation(self, shapePath, translation):
        cmds.refresh()
        cmds.mayaHydraCppTest(
            shapePath, *[str(float(v)) for v in translation],
            f='TestPathMapperRegistry.mappedChildrenWorldTranslation')

    def _footPrintShapePaths(self):
        return sorted(cmds.ls(type='MhFootPrint', long=True))

    # Copy and paste a footprint (Ctrl+C, Ctrl+V) (HYDRA-1734).  While the
    # paste import runs, the pasted node is added to the model with the
    # original's DAG path, then Maya renames and groups it without a UFE
    # notification.
    def test_copyPaste(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            cmds.createNode('MhFootPrint')
            cmds.refresh()
            original = '|transform1|MhFootPrint1'

            cmds.select('MhFootPrint1', replace=True)
            mel.eval('cutCopyPaste "copy"')
            mel.eval('cutCopyPaste "paste"')
            cmds.refresh()
            shapePaths = self._footPrintShapePaths()
            self.assertEqual(2, len(shapePaths))
            self.assertIn(original, shapePaths)
            pasted = [p for p in shapePaths if p != original][0]
            self.assertTrue(pasted.endswith('|pasted__transform1|pasted__MhFootPrint1'), pasted)
            self._assertMapped(shapePaths)

            # Each footprint follows its own transform.
            cmds.move(5, 0, 0, pasted.rsplit('|', 1)[0], absolute=True)
            cmds.move(0, 0, 3, 'transform1', absolute=True)
            self._assertFootPrintTranslation(pasted, (5, 0, 0))
            self._assertFootPrintTranslation(original, (0, 0, 3))

    # Rename, reparent and duplicate a footprint: its path mapper must follow
    # the new UFE path, including when an ancestor changes.
    def test_renameAndReparent(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            cmds.createNode('MhFootPrint')
            cmds.refresh()

            def check(expectedPaths):
                self.assertEqual(expectedPaths, self._footPrintShapePaths())
                self._assertMapped(expectedPaths)

            cmds.rename('MhFootPrint1', 'renamedShape')
            cmds.group('transform1', name='footGroup')
            cmds.rename('footGroup', 'renamedGroup')
            check(['|renamedGroup|transform1|renamedShape'])

            # Maya notifies this reparent before the DAG changes.
            cmds.parent('transform1', world=True)
            check(['|transform1|renamedShape'])

            cmds.undo()
            check(['|renamedGroup|transform1|renamedShape'])

            # The duplicate is added to the model under a temporary name,
            # then renamed.
            cmds.duplicate('renamedGroup')
            check(['|renamedGroup1|transform1|renamedShape',
                   '|renamedGroup|transform1|renamedShape'])

    # Check that the footprint shape is selected, mapped and highlighted.
    def _assertHighlighted(self, shapePath):
        self.assertEqual([shapePath], cmds.ls(selection=True, long=True))
        cmds.refresh()
        cmds.mayaHydraCppTest(shapePath, f='TestPathMapperRegistry.mappedFullySelected')

    # Reparent a DAG node without changing the selection, unlike the parent
    # and group commands.
    def _reparent(self, child, parent=None):
        sel = om.MSelectionList()
        sel.add(child)
        if parent:
            sel.add(parent)
        modifier = om.MDagModifier()
        modifier.reparentNode(sel.getDependNode(0),
                              sel.getDependNode(1) if parent else om.MObject.kNullObj)
        modifier.doIt()

    # A selected footprint stays highlighted when its path changes, and a
    # pasted footprint is highlighted when selected.
    def test_selectionAfterPathChange(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            cmds.createNode('MhFootPrint')
            cmds.group(empty=True, name='footGroup')
            cmds.select('MhFootPrint1', replace=True)
            self._assertHighlighted('|transform1|MhFootPrint1')

            cmds.rename('MhFootPrint1', 'renamedShape')
            self._assertHighlighted('|transform1|renamedShape')

            self._reparent('transform1', 'footGroup')
            self._assertHighlighted('|footGroup|transform1|renamedShape')

            cmds.rename('footGroup', 'renamedGroup')
            self._assertHighlighted('|renamedGroup|transform1|renamedShape')

            self._reparent('|renamedGroup|transform1')
            self._assertHighlighted('|transform1|renamedShape')

            # Paste while the original is selected.
            original = '|transform1|renamedShape'
            mel.eval('cutCopyPaste "copy"')
            mel.eval('cutCopyPaste "paste"')
            pasted = [p for p in self._footPrintShapePaths() if p != original]
            self.assertEqual(1, len(pasted), self._footPrintShapePaths())
            cmds.select(pasted[0], replace=True)
            self._assertHighlighted(pasted[0])
            cmds.select(original, replace=True)
            self._assertHighlighted(original)

    # Reference a file holding a footprint.  Maya adds the referenced node to
    # the model with its path before the namespace is applied, then renames it
    # without a UFE notification or a file import.  Each footprint must be
    # mapped on its final path and follow its own transform, with and without
    # a name clash with a node of the scene.
    def test_reference(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            tmpDir = tempfile.mkdtemp(prefix='testFootPrintNode_')
            try:
                srcFile = os.path.join(tmpDir, 'footPrint.ma')
                cmds.createNode('MhFootPrint')
                cmds.file(rename=srcFile)
                cmds.file(save=True, type='mayaAscii', force=True)
                cmds.file(new=True, force=True)

                # No clash: the scene has no node of that name.
                cmds.file(srcFile, reference=True, namespace='refA')
                refA = '|refA:transform1|refA:MhFootPrint1'
                cmds.refresh()
                self.assertEqual([refA], self._footPrintShapePaths())
                self._assertMapped([refA])

                # Clash: the referenced node is first added with the path of
                # the scene's footprint.
                cmds.createNode('MhFootPrint')
                local = '|transform1|MhFootPrint1'
                cmds.file(srcFile, reference=True, namespace='refB')
                refB = '|refB:transform1|refB:MhFootPrint1'
                cmds.refresh()
                shapePaths = [refA, refB, local]
                self.assertEqual(sorted(shapePaths), self._footPrintShapePaths())
                self._assertMapped(shapePaths)

                # Each footprint follows its own transform.
                cmds.move(5, 0, 0, 'refA:transform1', absolute=True)
                cmds.move(0, 0, 3, 'refB:transform1', absolute=True)
                cmds.move(0, 2, 0, 'transform1', absolute=True)
                self._assertFootPrintTranslation(refA, (5, 0, 0))
                self._assertFootPrintTranslation(refB, (0, 0, 3))
                self._assertFootPrintTranslation(local, (0, 2, 0))
            finally:
                cmds.file(new=True, force=True)
                shutil.rmtree(tmpDir, ignore_errors=True)

    # Node names must match testFootPrintNotifications.cpp.
    def _setupNotificationsScene(self, displayAppearance):
        self.setupScene()
        cmds.modelEditor(self.activeEditor, edit=True,
                         displayAppearance=displayAppearance, wireframeOnShaded=False)
        cmds.polyCube(name="footPrintNotifCube")
        cmds.createNode("MhFootPrint", name="footPrintNotifShape")
        cmds.select(clear=True)
        cmds.refresh(force=True)

    def test_shadedSelectionNotifications(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self._setupNotificationsScene('smoothShaded')
            if self.selectionHighlightMode() == mtohUtils.SELECTION_HIGHLIGHT_MODE_LEGACY:
                cmds.mayaHydraCppTest(f="FootPrintNotifications.legacyShadedSelectionSendsOneColorDirtyPerChange")
            else:
                cmds.mayaHydraCppTest(f="FootPrintNotifications.shadedSelectionWithoutLegacyHighlightSendsNoColorDirty")

    def test_shadedSelectionNotificationsHighlightDisabled(self):
        with PluginLoaded('mayaHydraFootPrintNode'):
            self._setupNotificationsScene('smoothShaded')
            wasDisabled = cmds.getAttr(mtohUtils.FORCE_DISABLE_SELECTION_HIGHLIGHT_ATTR)
            try:
                self.setForceDisableSelectionHighlight(True)
                cmds.mayaHydraCppTest(f="FootPrintNotifications.shadedSelectionWithoutLegacyHighlightSendsNoColorDirty")
            finally:
                self.setForceDisableSelectionHighlight(wasDisabled)

    def _testPerPrimWireframeColorNotifications(self, displayAppearance):
        with PluginLoaded('mayaHydraFootPrintNode'):
            # The display appearance survives a new scene, so restore it for the next tests.
            try:
                self._setupNotificationsScene(displayAppearance)
                cmds.mayaHydraCppTest(f="FootPrintNotifications.wireframeNonLeadDeselectDirtiesWireframeColor")
            finally:
                cmds.modelEditor(self.activeEditor, edit=True, displayAppearance='smoothShaded')

    def test_wireframeSelectionNotifications(self):
        self._testPerPrimWireframeColorNotifications('wireframe')

    def test_boundingBoxSelectionNotifications(self):
        self._testPerPrimWireframeColorNotifications('boundingBox')

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
