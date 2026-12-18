# Copyright 2020 Luma Pictures
# Copyright 2023 Autodesk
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
import unittest

import maya.api.OpenMayaUI as omui
import maya.cmds as cmds
import maya.mel as mel

import fixturesUtils
import mtohUtils
import rendererUtils

STORM_RENDERER = rendererUtils.getRendererPluginName(rendererUtils.TEST_RENDERER_STORM)
STORM_OVERRIDE = rendererUtils.getRendererOverrideName(rendererUtils.TEST_RENDERER_STORM)

class TestCommand(unittest.TestCase):
    _file = __file__
    _has_embree = None

    @classmethod
    def setUpClass(cls):
        loaded = cmds.loadPlugin('mayaHydra', quiet=True)
        if loaded != ['mayaHydra']:
            raise RuntimeError('mayaHydra plugin load failed.')

    @classmethod
    def has_embree(cls):
        import pxr.Plug
        if cls._has_embree is None:
            plug_reg = pxr.Plug.Registry()
            cls._has_embree = bool(plug_reg.GetPluginWithName('hdEmbree'))
        return cls._has_embree

    def test_invalidFlag(self):
        self.assertRaises(TypeError, cmds.mayaHydra, nonExistantFlag=1)

    def test_listRenderers(self):
        renderers = cmds.mayaHydra(listRenderers=1)
        self.assertEqual(renderers, cmds.mayaHydra(lr=1))
        self.assertIn(STORM_RENDERER, renderers)
        if self.has_embree():
            self.assertIn("HdEmbreeRendererPlugin", renderers)

    def test_listActiveRenderers(self):
        activeRenderers = cmds.mayaHydra(listActiveRenderers=1)
        self.assertEqual(activeRenderers, cmds.mayaHydra(lar=1))
        self.assertEqual(activeRenderers, [])

        activeEditor = cmds.playblast(ae=1)
        mtohUtils.setRenderer(activeEditor, STORM_OVERRIDE)
        cmds.refresh(f=1)

        activeRenderers = cmds.mayaHydra(listActiveRenderers=1)
        self.assertEqual(activeRenderers, cmds.mayaHydra(lar=1))
        self.assertEqual(activeRenderers, [STORM_RENDERER])

        if self.has_embree():
            mtohUtils.setRenderer(
                activeEditor, "mtohRenderOverride_HdEmbreeRendererPlugin")
            cmds.refresh(f=1)

            activeRenderers = cmds.mayaHydra(listActiveRenderers=1)
            self.assertEqual(activeRenderers, cmds.mayaHydra(lar=1))
            self.assertEqual(activeRenderers, ["HdEmbreeRendererPlugin"])

        mtohUtils.setRenderer(activeEditor, "")
        cmds.refresh(f=1)

        activeRenderers = cmds.mayaHydra(listActiveRenderers=1)
        self.assertEqual(activeRenderers, cmds.mayaHydra(lar=1))
        self.assertEqual(activeRenderers, [])

    def test_getRendererDisplayName(self):
        # needs at least one arg
        self.assertRaises(RuntimeError, mel.eval,
                          "mayaHydra -getRendererDisplayName")

        displayName = cmds.mayaHydra(renderer=STORM_RENDERER,
                                getRendererDisplayName=True)
        self.assertEqual(displayName, cmds.mayaHydra(r=STORM_RENDERER, gn=True))
        self.assertEqual(displayName, "Storm")

        if self.has_embree():
            displayName = cmds.mayaHydra(renderer="HdEmbreeRendererPlugin",
                                    getRendererDisplayName=True)
            self.assertEqual(displayName, cmds.mayaHydra(r="HdEmbreeRendererPlugin",
                                                    gn=True))
            self.assertEqual(displayName, "Embree")

    def test_createRenderGlobals(self):
        for flag in ("createRenderGlobals", "crg"):
            cmds.file(f=1, new=1)
            self.assertFalse(cmds.objExists(
                "defaultRenderGlobals.mtohMotionSampleStart"))
            cmds.mayaHydra(**{flag: 1})
            self.assertTrue(cmds.objExists(
                "defaultRenderGlobals.mtohMotionSampleStart"))
            # The global motion blur shutter defaults to half a frame on each side
            # when viewports have their own motion blur toggle. Without it the shutter
            # alone turns motion blur on, so it defaults to closed.
            defaultShutterValue = 0.5 if hasattr(omui.M3dView, "motionBlur") else 0.0
            self.assertAlmostEqual(cmds.getAttr(
                "defaultRenderGlobals.mtohMotionSampleStart"), -defaultShutterValue)
            self.assertAlmostEqual(cmds.getAttr(
                "defaultRenderGlobals.mtohMotionSampleEnd"), defaultShutterValue)

    # What: each Hydra render override tells Maya whether its viewports can turn on motion blur.
    # How: look up the <overrideName>SupportsMotionBlur MEL proc that Maya's modelEditor checks.
    # Expect: the proc exists and returns 0 or 1.
    def test_supportsMotionBlurProc(self):
        procName = STORM_OVERRIDE + "SupportsMotionBlur"
        self.assertIn("procedure", mel.eval('whatIs "%s"' % procName))
        # Storm declares motionBlurSupport = false.
        self.assertEqual(mel.eval(procName + "()"), 0)

    @unittest.skip("Waiting for Flash to report motion blur support")
    def test_flashSupportsMotionBlur(self):
        flashOverride = rendererUtils.getRendererOverrideName(rendererUtils.TEST_RENDERER_FLASH)
        procName = flashOverride + "SupportsMotionBlur"
        if "procedure" not in mel.eval('whatIs "%s"' % procName):
            self.skipTest("HdFlash isn't available in this build")
        # Flash declares motionBlurSupport = true in GetSceneIndexInputArgs().
        self.assertEqual(mel.eval(procName + "()"), 1)
        self.assertEqual(mel.eval("mtohRenderOverride_AnySupportsMotionBlur()"), 1)

    def _shutterGroupsInOptionBox(self, override):
        '''Opens the option box of override and returns, for each global shutter attribute shown
        in it, the label of the group that holds it.'''
        window = override + "OptionsWindow"
        if cmds.window(window, exists=True):
            cmds.deleteUI(window)
        mel.eval(override + "OptionBox()")
        return self._shutterGroupsInWindow(window)

    def _shutterGroupsInWindow(self, window):
        '''Returns, for each global shutter attribute shown in window, the label of the group
        that holds it, then deletes window.'''
        try:
            groups = {}
            for layout in cmds.lsUI(controlLayouts=True, long=True) or []:
                if not layout.startswith(window + "|"):
                    continue
                try:
                    attr = cmds.attrControlGrp(layout, query=True, attribute=True)
                except RuntimeError:
                    continue
                attr = attr.split(".")[-1] if attr else ""
                if attr not in ("mtohMotionSampleStart", "mtohMotionSampleEnd"):
                    continue
                parts = layout.split("|")
                for i in range(len(parts) - 1, 0, -1):
                    parent = "|".join(parts[:i])
                    if cmds.frameLayout(parent, exists=True):
                        groups[attr] = cmds.frameLayout(parent, query=True, label=True)
                        break
            return groups
        finally:
            cmds.deleteUI(window)

    @unittest.skip("Waiting for Flash to report motion blur support")
    def test_globalShutterPlacement(self):
        if cmds.about(batch=True):
            self.skipTest("The option box needs the UI")
        # Storm doesn't support motion blur: no shutter in its option box.
        self.assertEqual(self._shutterGroupsInOptionBox(STORM_OVERRIDE), {})

        # A renderer that supports motion blur shows it in "All renderers".
        expected = {"mtohMotionSampleStart": "All renderers", "mtohMotionSampleEnd": "All renderers"}
        window = cmds.window("mtohTestGlobalOptionsWindow")
        cmds.columnLayout()
        mel.eval("mtohRenderOverride_GlobalOptions(1, 0)")
        self.assertEqual(self._shutterGroupsInWindow(window), expected)

        flashOverride = rendererUtils.getRendererOverrideName(rendererUtils.TEST_RENDERER_FLASH)
        if "procedure" not in mel.eval('whatIs "%sOptionBox"' % flashOverride):
            return
        # Flash too, and its motion blur and depth of field settings are in separate, expanded
        # groups.
        self.assertEqual(self._shutterGroupsInOptionBox(flashOverride), expected)
        window = flashOverride + "OptionsWindow"
        mel.eval(flashOverride + "OptionBox()")
        try:
            groups = {}
            for layout in cmds.lsUI(controlLayouts=True, long=True) or []:
                if layout.startswith(window + "|") and cmds.frameLayout(layout, exists=True):
                    groups[cmds.frameLayout(layout, query=True, label=True)] = cmds.frameLayout(
                        layout, query=True, collapse=True)
        finally:
            cmds.deleteUI(window)
        self.assertNotIn("Motion blur and depth of field", groups)
        self.assertIs(groups.get("Motion blur"), False)
        self.assertIs(groups.get("Depth of field"), False)

    def test_versionInfo(self):
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(majorVersion=True), 0)
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(mjv=True), 0)
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(minorVersion=True), 0)
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(mnv=True), 0)
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(patchVersion=True), 0)
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(pv=True), 0)

    def test_buildInfo(self):
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(buildNumber=True), 0)
        self.assertGreaterEqual(cmds.mayaHydraBuildInfo(bn=True), 0)
        self.assertNotEqual(cmds.mayaHydraBuildInfo(gitCommit=True), '')
        self.assertNotEqual(cmds.mayaHydraBuildInfo(gc=True), '')
        self.assertNotEqual(cmds.mayaHydraBuildInfo(gitBranch=True), '')
        self.assertNotEqual(cmds.mayaHydraBuildInfo(gb=True), '')
        self.assertNotEqual(cmds.mayaHydraBuildInfo(buildDate=True), '')
        self.assertNotEqual(cmds.mayaHydraBuildInfo(bd=True), '')
        self.assertNotEqual(cmds.mayaHydraBuildInfo(cutIdentifier=True), "DEVBLD")

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
