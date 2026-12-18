# Copyright 2024 Autodesk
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

import fixturesUtils
import imageUtils
import mtohUtils
import mayaUsd
import mayaUsd_createStageWithNewLayer
import maya.cmds as cmds
import maya.mel as mel
import usdUtils
from pxr import UsdGeom
import testUtils

def enableIsolateSelect(modelPanel):
    # Surprisingly
    # 
    # cmds.isolateSelect('modelPanel1', state=1)
    # 
    # is insufficient to turn on isolate selection in a viewport, and we must
    # use the MEL script used by the menu and Ctrl-1 hotkey.  This is because
    # the viewport uses the selectionConnection command to filter the selection
    # it receives and create its isolate selection, and the the
    # mainListConnection, lockMainConnection and unlockMainConnection flags of
    # the editor command to suspend changes to its selection connection.  See
    # the documentation for more details.
    cmds.setFocus(modelPanel)
    mel.eval("enableIsolateSelect %s 1" % modelPanel)
    
def disableIsolateSelect(modelPanel):
    cmds.setFocus(modelPanel)
    mel.eval("enableIsolateSelect %s 0" % modelPanel)

# This test is identical to the one in testIsolateSelect.py, except for
# disabled tests.  See HYDRA-1245.

class TestUsdNativeInstancingIsolateSelect(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    _requiredPlugins = ['mayaHydraCppTests', 'mayaHydraFlowViewportAPILocator']

    def setupScene(self):
        proxyShapePathStr = mayaUsd_createStageWithNewLayer.createStageWithNewLayer()
        stage = mayaUsd.lib.GetPrim(proxyShapePathStr).GetStage()

        stage.DefinePrim('/parent1', 'Xform')
        stage.DefinePrim('/parent2', 'Xform')
        
        cylinder1 = UsdGeom.Cylinder.Define(stage, "/parent1/cylinder1")
        cone1 = UsdGeom.Cone.Define(stage, "/parent2/cone1")
        sphere1 = UsdGeom.Sphere.Define(stage, "/parent2/sphere1")

        # Move objects around so that snapshot comparison is significant.

        # Move USD objects.  Can also use undoable Maya cmds.move(), but using
        # the USD APIs is simpler.
        cylinder1.AddTranslateOp().Set(value=(0, 2, 0))
        cone1.AddTranslateOp().Set(value=(2, 0, 0))
        sphere1.AddTranslateOp().Set(value=(-2, 0, 0))

        cmds.polyTorus()
        cmds.polySphere()
        cmds.move(2, 0, 0, r=True)
        cmds.polyCube()
        cmds.move(-2, 0, 0, r=True)
        cmds.polyCone()
        cmds.group('pSphere1', 'pCube1')
        cmds.move(0, 0, 2, r=True)
        cmds.group('pCone1')
        cmds.move(0, 0, 2, r=True)

        # Add a Hydra-only data producer.
        cmds.createNode("MhFlowViewportAPILocator")
        cmds.setAttr("MhFlowViewportAPILocator1.numCubesX", 2)
        cmds.setAttr("MhFlowViewportAPILocator1.numCubesY", 2)
        cmds.setAttr("MhFlowViewportAPILocator1.cubeHalfSize", 0.25)
        cmds.setAttr("MhFlowViewportAPILocator1.cubesDeltaTrans", 1, 1, 1)

        cmds.move(0, 0, 4, "transform1", r=True)

        cmds.refresh()

        return  ['|pTorus1', 
                 '|pTorus1|pTorusShape1', 
                 '|stage1|stageShape1,/parent1',
                 '|stage1|stageShape1,/parent1/cylinder1',
                 '|stage1|stageShape1,/parent2',
                 '|stage1|stageShape1,/parent2/cone1',
                 '|stage1|stageShape1,/parent2/sphere1',
                 '|group1',
                 '|group1|pSphere1',
                 '|group1|pSphere1|pSphereShape1',
                 '|group1|pCube1',
                 '|group1|pCube1|pCubeShape1',
                 '|group2',
                 '|group2|pCone1',
                 '|group2|pCone1|pConeShape1']

    def setupMultiStageScene(self):
        scene = self.setupScene()

        proxyShapePathStr = mayaUsd_createStageWithNewLayer.createStageWithNewLayer()
        stage = mayaUsd.lib.GetPrim(proxyShapePathStr).GetStage()

        stage.DefinePrim('/parent1', 'Xform')
        stage.DefinePrim('/parent2', 'Xform')
        
        UsdGeom.Cylinder.Define(stage, "/parent1/cylinder1")
        UsdGeom.Cone.Define(stage, "/parent2/cone1")
        UsdGeom.Sphere.Define(stage, "/parent2/sphere1")

        scene.extend([
            '|stage2|stageShape2,/parent1',
            '|stage2|stageShape2,/parent1/cylinder1',
            '|stage2|stageShape2,/parent2',
            '|stage2|stageShape2,/parent2/cone1',
            '|stage2|stageShape2,/parent2/sphere1'])
        return scene

    def assertVisible(self, visible):
        for v in visible:
            self.trace("Testing %s for visibility\n" % v)
            cmds.mayaHydraCppTest(v, f="TestHydraPrim.isVisible")

    def assertNotVisible(self, notVisible):
        for nv in notVisible:
            self.trace("Testing %s for invisibility\n" % nv)
            cmds.mayaHydraCppTest(nv, f="TestHydraPrim.notVisible")

    def assertVisibility(self, visible, notVisible):
        self.assertVisible(visible)
        self.assertNotVisible(notVisible)

    def assertIsolateSelect(self, modelPanel, visible, scene):
        cmds.select(*visible)
        cmds.isolateSelect(modelPanel, loadSelected=True)

        notVisible = scene.copy()

        for p in visible:
            notVisible.remove(p)

        cmds.refresh()

        self.assertVisibility(visible, notVisible)

    def _test_isolateSelectSingleViewport(self):
        scene = self.setupScene()

        # The default viewport is in the following panel.
        modelPanel = 'modelPanel4'

        cmds.select(clear=True)
        enableIsolateSelect(modelPanel)

        #============================================================
        # Add
        #============================================================

        # Add a single object to the isolate selection.  Only that object,
        # its ancestors, and its descendants are visible.
        cmds.mayaHydraCppTest(modelPanel, "|pTorus1", f="TestIsolateSelection.add")

        visible = ['|pTorus1', '|pTorus1|pTorusShape1']
        notVisible = scene.copy()
        for v in visible:
            notVisible.remove(v)

        self.assertVisibility(visible, notVisible)

        # Add a USD object to the isolate selection.
        cmds.mayaHydraCppTest(modelPanel, '|stage1|stageShape1,/parent2', f="TestIsolateSelection.add")

        for p in ['|stage1|stageShape1,/parent2',
                  '|stage1|stageShape1,/parent2/cone1',
                  '|stage1|stageShape1,/parent2/sphere1']:
            visible.append(p)
            notVisible.remove(p)

        self.assertVisibility(visible, notVisible)

        #============================================================
        # Remove
        #============================================================

        # Remove the Maya object from the isolate selection.  Only the USD
        # isolate selected objects are visible.
        cmds.mayaHydraCppTest(modelPanel, "|pTorus1", f="TestIsolateSelection.remove")

        visible.clear()
        notVisible = scene.copy()

        for p in ['|stage1|stageShape1,/parent2',
                  '|stage1|stageShape1,/parent2/cone1',
                  '|stage1|stageShape1,/parent2/sphere1']:
            visible.append(p)
            notVisible.remove(p)

        self.assertVisibility(visible, notVisible)

        # Remove the USD isolate selected object.  The isolate selection
        # is empty, isolate selection is enabled, so nothing is now visible.
        cmds.mayaHydraCppTest(modelPanel, '|stage1|stageShape1,/parent2', f="TestIsolateSelection.remove")

        visible.clear()
        notVisible = scene.copy()

        self.assertVisibility(visible, notVisible)

        #============================================================
        # Clear
        #============================================================

        # Add an object back to the isolate selection.
        cmds.mayaHydraCppTest(modelPanel, '|stage1|stageShape1,/parent1/cylinder1', f="TestIsolateSelection.add")

        notVisible = scene.copy()
        visible.clear()

        for p in ['|stage1|stageShape1,/parent1',
                  '|stage1|stageShape1,/parent1/cylinder1']:
            visible.append(p)
            notVisible.remove(p)

        self.assertVisibility(visible, notVisible)

        # Clear the isolate selection.
        cmds.mayaHydraCppTest(modelPanel, f="TestIsolateSelection.clear")

        visible.clear()
        notVisible = scene.copy()

        self.assertVisibility(visible, notVisible)

        #============================================================
        # Replace
        #============================================================

        # Add an object back to the isolate selection.
        cmds.mayaHydraCppTest(modelPanel, '|group2|pCone1', f="TestIsolateSelection.add")

        notVisible = scene.copy()
        visible.clear()

        for p in ['|group2', '|group2|pCone1', '|group2|pCone1|pConeShape1']:
            visible.append(p)
            notVisible.remove(p)

        self.assertVisibility(visible, notVisible)

        # Replace this isolate selection with a different one.
        cmds.mayaHydraCppTest(modelPanel, '|group1|pCube1', '|stage1|stageShape1,/parent2/cone1', f="TestIsolateSelection.replace")

        visible.clear()
        notVisible = scene.copy()

        for p in ['|group1', '|group1|pCube1', '|group1|pCube1|pCubeShape1',
                  '|stage1|stageShape1,/parent2',
                  '|stage1|stageShape1,/parent2/cone1']:
            visible.append(p)
            notVisible.remove(p)

        self.assertVisibility(visible, notVisible)

        # Disable the isolate selection to avoid affecting other tests.
        disableIsolateSelect(modelPanel)

    # A robust multi-viewport test would have tested scene index prim
    # visibility for each viewport, and demonstrated per-viewport visibility.
    # Unfortunately, tracing demonstrates that we can't obtain scene index prim
    # visibility in one viewport before a draw is performed in another
    # viewport.  Since visibility is according to the last viewport drawn, and
    # don't know of way to control order of viewport draw, this testing
    # strategy fails.
    #
    # Unfortunately performing image comparisons is also not possible, as at
    # time of writing playblast doesn't respect isolate select when using
    # MayaHydra in a multi-viewport setting.  Therefore, the following test is
    # weak and does not validate results.
    def _test_isolateSelectMultiViewport(self):
        scene = self.setupScene()
            
        # We start in single viewport mode.  Set an isolate selection there.
        cmds.select('|group1', '|stage1|stageShape1,/parent1/cylinder1')
        enableIsolateSelect("modelPanel4")

        notVisible = scene.copy()
        visible = ['|group1',
                   '|group1|pSphere1',
                   '|group1|pSphere1|pSphereShape1',
                   '|group1|pCube1',
                   '|group1|pCube1|pCubeShape1',
                   '|stage1|stageShape1,/parent1',
                   '|stage1|stageShape1,/parent1/cylinder1']
        for p in visible:
            notVisible.remove(p)

        cmds.refresh()

        self.assertVisibility(visible, notVisible)

        # Move the camera closer for a view where objects fill in more of the
        # viewport. FrameSelectedWithoutChildren() is good, but a manually
        # chosen camera position is better.
        cmds.setAttr("persp.translate", 4.9, 3.5, 5.7)
        cmds.select(clear=1)

        cmds.refresh()

        self.assertSnapshotClose("singleViewportIsolateSelectCylinder1.png", 0.1, 2)

        # Switch to four-up viewport mode.  Set the renderer in each new
        # viewport to be Hydra.  Viewport 4 is already set.
        cmds.FourViewLayout()
        visible = scene.copy()
        notVisible.clear()
        for i in range(1, 4):
            cmds.setFocus('modelPanel'+str(i))
            self.setTestRenderer()

        cmds.select('|pTorus1')

        enableIsolateSelect("modelPanel1")

        cmds.refresh()

        # As a final step disable the isolate selections to avoid affecting
        # other tests.
        for i in range(1, 5):
            disableIsolateSelect('modelPanel'+str(i))

    def _test_isolateSelectMultipleStages(self):
        scene = self.setupMultiStageScene()

        modelPanel = 'modelPanel4'

        cmds.select('|group1|pCube1', '|stage1|stageShape1,/parent2/cone1',
            '|stage2|stageShape2,/parent1/cylinder1')
        enableIsolateSelect(modelPanel)

        visible = ['|group1', '|group1|pCube1', '|group1|pCube1|pCubeShape1',
                   '|stage1|stageShape1,/parent2',
                   '|stage1|stageShape1,/parent2/cone1',
                   '|stage2|stageShape2,/parent1',
                   '|stage2|stageShape2,/parent1/cylinder1']
        notVisible = scene.copy()

        for p in visible:
            notVisible.remove(p)

        cmds.refresh()

        self.assertVisibility(visible, notVisible)

        # As a final step disable the isolate selection to avoid affecting
        # other tests.
        disableIsolateSelect(modelPanel)

    def test_isolateSelectNativeInstancing(self):

        # Read in a scene with native instancing.
        usdScenePath = testUtils.getTestScene('testUsdNativeInstances', 'instancedCubeHierarchies.usda')

        proxyShapePathStr = usdUtils.createStageFromFile(usdScenePath)

        stage = mayaUsd.lib.GetPrim(proxyShapePathStr).GetStage()

        # Add a non-instanced prim to the USD stage
        UsdGeom.Cylinder.Define(stage, "/cylinder1")

        # Add a Maya object.
        cmds.polySphere()
        cmds.move(0, 0, 2, r=True)

        cube1Path = '|instancedCubeHierarchies|instancedCubeHierarchiesShape,/cubeHierarchies/cubes_1'
        cube2Path = '|instancedCubeHierarchies|instancedCubeHierarchiesShape,/cubeHierarchies/cubes_2'
        cylinderPath = '|instancedCubeHierarchies|instancedCubeHierarchiesShape,/cylinder1'
        spherePath = '|pSphere1'

        scene = [cube1Path, cube2Path, cylinderPath, spherePath]

        cmds.select(clear=True)

        # Isolate select not turned on, everything visible.
        visible = scene
        notVisible = []

        cmds.refresh()

        self.assertVisibility(visible, notVisible)

        # Turn isolate select on, nothing selected, nothing visible.
        visible = []
        notVisible = scene

        modelPanel = 'modelPanel4'
        enableIsolateSelect(modelPanel)
        
        cmds.refresh()

        self.assertVisibility(visible, notVisible)

        # Select native instanced object, load it into isolate selection.
        self.assertIsolateSelect(modelPanel, [cube1Path], scene)

        # Select native instanced object and non-instanced USD object, load
        # them into isolate selection.
        self.assertIsolateSelect(modelPanel, [cube2Path, cylinderPath], scene)

        # Select native instanced object and Maya object, load them into
        # isolate selection.
        cmds.select(cube2Path, spherePath)
        # cmds.isolateSelect(modelPanel, loadSelected=True)
        # does not work: the viewport keeps the previously-selected Maya object
        # in the isolate selection.  The following command is called by the
        # toggleAutoLoad MEL script, which is called by the UI.
        cmds.editor(modelPanel, edit=True, updateMainConnection=True)

        visible = [cube2Path, spherePath]
        notVisible = scene.copy()

        for p in visible:
            notVisible.remove(p)

        cmds.refresh()

        self.assertVisibility(visible, notVisible)

        disableIsolateSelect(modelPanel)

    def test_isolateSelectExcludedInstancersNotDrawn(self):
        '''Instances whose instancer is excluded from the isolate selection
        must not be drawn.

        The visibility checks above read the instancer mask in the scene
        index, which can be right while the renderer still draws the
        instances.  This test compares what is drawn: isolating A1 must look
        like a scene where every other instance is hidden.  A1 and B1
        are the only instances of their prototype, C1 and C2 share one, so
        the instancers of B1 and of C1 / C2 are both excluded.
        '''
        proxyShapePathStr = mayaUsd_createStageWithNewLayer.createStageWithNewLayer()
        stage = mayaUsd.lib.GetPrim(proxyShapePathStr).GetStage()

        points = [(-0.5, -0.5, -0.5), (0.5, -0.5, -0.5), (0.5, 0.5, -0.5),
                  (-0.5, 0.5, -0.5), (-0.5, -0.5, 0.5), (0.5, -0.5, 0.5),
                  (0.5, 0.5, 0.5), (-0.5, 0.5, 0.5)]
        indices = [0, 3, 2, 1, 4, 5, 6, 7, 0, 1, 5, 4,
                   2, 3, 7, 6, 1, 2, 6, 5, 0, 4, 7, 3]
        colors = {'A': (1, 0, 0), 'B': (0, 1, 0), 'C': (0, 0, 1)}
        stage.DefinePrim('/protos', 'Scope')
        for proto, color in colors.items():
            UsdGeom.Xform.Define(stage, '/protos/proto%s' % proto)
            mesh = UsdGeom.Mesh.Define(stage, '/protos/proto%s/geo' % proto)
            mesh.CreatePointsAttr(points)
            mesh.CreateFaceVertexCountsAttr([4] * 6)
            mesh.CreateFaceVertexIndicesAttr(indices)
            mesh.CreateDisplayColorAttr([color])
        UsdGeom.Imageable(stage.GetPrimAtPath('/protos')).MakeInvisible()

        instances = [('A1', 'A'), ('B1', 'B'), ('C1', 'C'), ('C2', 'C')]
        for i, (name, proto) in enumerate(instances):
            xform = UsdGeom.Xform.Define(stage, '/' + name)
            xform.AddTranslateOp().Set((i * 2.0, 0, 0))
            prim = xform.GetPrim()
            prim.GetReferences().AddInternalReference('/protos/proto' + proto)
            prim.SetInstanceable(True)

        cmds.refresh()
        cmds.viewFit(all=True)
        # Draw a few frames before isolating, as a user would. HdFlash first
        # loads geometry into a static pool that it rebuilds from the scene on
        # any edit, and seals it after two frames without new geometry; from
        # then on an edit only updates the prims it dirties. Isolating
        # before the seal would not test that path.
        for _ in range(5):
            cmds.refresh(force=True)

        # A1 stays selected while isolated, as after Show > Isolate Select >
        # View Selected: the reference below selects it too, so both images
        # draw its selection highlight.
        modelPanel = 'modelPanel4'
        a1Path = proxyShapePathStr + ',/A1'
        cmds.select(a1Path)
        enableIsolateSelect(modelPanel)
        cmds.refresh()

        snapshotDir = self.getSnapshotDir()
        isolatedImage = os.path.join(snapshotDir, 'isolateA1.png')
        imageUtils.snapshot(isolatedImage, width=400, height=300)

        # Hide the other instances rather than deactivate them: deactivating
        # native instances makes USD reassign the prototypes, and Hydra can
        # then draw A1 with a stale prototype.
        disableIsolateSelect(modelPanel)
        for name, _ in instances[1:]:
            UsdGeom.Imageable(stage.GetPrimAtPath('/' + name)).MakeInvisible()
        cmds.select(a1Path)
        cmds.refresh()

        referenceImage = os.path.join(snapshotDir, 'onlyA1Visible.png')
        imageUtils.snapshot(referenceImage, width=400, height=300)

        self.assertImagesClose(isolatedImage, referenceImage, 0.1, 0.5)

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
