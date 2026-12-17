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
import maya.cmds as cmds

import fixturesUtils
import mayaUsd
import mayaUsd_createStageWithNewLayer
import mtohUtils
import rendererUtils

from pxr import Gf, Tf, UsdGeom, Vt

# Text of the HdChangeTracker verification reported when an rprim that is not in
# the render index is marked dirty.
_MISSING_RPRIM_CHECK_TEXT = '_rprimState'

class TestPassFilteringGeomSubsets(mtohUtils.MayaHydraBaseTestCase):
    '''The geomSubsets of a mesh filtered out of a frame pass must be filtered
    out with it (HYDRA-2746).

    In wireframe, meshes move to the secondary graphics render tag, so the frame
    passes that do not draw that tag filter them out. The render index emulation
    used by Storm marks the parent rprim of a geomSubset dirty when the subset is
    dirtied, added or removed. A subset left in a pass after its mesh was
    filtered out made Hydra mark a missing rprim dirty, which fails a
    verification in HdChangeTracker.
    '''
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    # The emulation is only used by Storm.
    _setTestRenderer = False

    _STORM_PLUGIN = rendererUtils.getRendererPluginName(
        rendererUtils.TEST_RENDERER_STORM)

    def setUp(self):
        super(TestPassFilteringGeomSubsets, self).setUp()
        self.setHdStormRenderer()

    def _setDisplayAppearanceAndGetErrors(self, appearance):
        '''Set the viewport display appearance, and return the missing rprim
        verification errors it reported.'''
        # Errors posted while a mark is active are held instead of reported.
        mark = Tf.Error.Mark()
        mark.SetMark()
        try:
            cmds.modelEditor(self.activeEditor, edit=True, displayAppearance=appearance)
            cmds.refresh(force=True)
            errors = [e.commentary for e in mark.GetErrors()]
        finally:
            mark.Clear()

        for e in errors:
            if _MISSING_RPRIM_CHECK_TEXT not in e:
                print('Error not checked by this test: ' + e)
        return [e for e in errors if _MISSING_RPRIM_CHECK_TEXT in e]

    def test_wireframeWithGeomSubset(self):
        # A two-face mesh with a geomSubset holding its first face.
        proxyShape = mayaUsd_createStageWithNewLayer.createStageWithNewLayer()
        stage = mayaUsd.lib.GetPrim(proxyShape).GetStage()
        mesh = UsdGeom.Mesh.Define(stage, '/quad')
        mesh.CreatePointsAttr(Vt.Vec3fArray([
            Gf.Vec3f(0, 0, 0), Gf.Vec3f(1, 0, 0), Gf.Vec3f(2, 0, 0),
            Gf.Vec3f(0, 1, 0), Gf.Vec3f(1, 1, 0), Gf.Vec3f(2, 1, 0)]))
        mesh.CreateFaceVertexCountsAttr(Vt.IntArray([4, 4]))
        mesh.CreateFaceVertexIndicesAttr(Vt.IntArray([0, 1, 4, 3, 1, 2, 5, 4]))
        subset = UsdGeom.Subset.Define(stage, '/quad/subset')
        subset.CreateElementTypeAttr(UsdGeom.Tokens.face)
        subset.CreateIndicesAttr(Vt.IntArray([0]))
        cmds.refresh(force=True)

        rprims = cmds.mayaHydra(renderer=self._STORM_PLUGIN, listRenderIndex=True) or []
        self.assertTrue([r for r in rprims if r.endswith('/quad')],
                        'Storm did not draw the mesh: %s' % rprims)

        # Entering wireframe filters the mesh out of some passes: its subset
        # must go first. Leaving it brings the mesh back: its subset must follow.
        self.assertEqual(self._setDisplayAppearanceAndGetErrors('wireframe'), [])
        self.assertEqual(self._setDisplayAppearanceAndGetErrors('smoothShaded'), [])

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
