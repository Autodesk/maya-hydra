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
# Vertex colors read by a LookdevX MaterialX material. Kept apart from testVertexColors.py
# because it needs LookdevX.
#

import os
import sys
import maya.api.OpenMaya as om
import maya.cmds as cmds
import fixturesUtils
import mtohUtils

# VP2 looks up the color set named after the geomcolor shader input (color_<index>) and
# zero-fills the stream when no set has that name.
COLOR_SET_NAME = "color_0"
MATERIAL_NAME = "vertexColorMaterial"

MTLX_DOCUMENT = """<?xml version="1.0"?>
<materialx version="1.39">
  <geomcolor name="vertexColorReader" type="color3">
    <input name="index" type="integer" value="0" />
  </geomcolor>
  <open_pbr_surface name="vertexColorShader" type="surfaceshader">
    <input name="base_color" type="color3" nodename="vertexColorReader" />
  </open_pbr_surface>
  <surfacematerial name="{material}" type="material">
    <input name="surfaceshader" type="surfaceshader" nodename="vertexColorShader" />
  </surfacematerial>
</materialx>
""".format(material=MATERIAL_NAME)

class TestVertexColorsMaterialX(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__
    _requiredPlugins = ['LookdevXMaya']

    IMAGE_DIFF_FAIL_THRESHOLD = 0.05
    # macOS GPUs can produce marginally more pixel variance than other platforms
    IMAGE_DIFF_FAIL_PERCENT = 1.5 if sys.platform == 'darwin' else 1.0

    def _createVertexColorSphere(self):
        '''A sphere with an RGB gradient, from the object space position, in the COLOR_SET_NAME color set.'''
        mesh = cmds.polySphere(name="vtxColorSphere", radius=1.0,
                               subdivisionsAxis=40, subdivisionsHeight=20)[0]
        # Vertex colors set through the API on a shape with history are lost on re-evaluation.
        cmds.delete(mesh, constructionHistory=True)
        shape = cmds.listRelatives(mesh, shapes=True, fullPath=True)[0]

        cmds.polyColorSet(shape, create=True, colorSet=COLOR_SET_NAME, representation="RGB")
        cmds.polyColorSet(shape, currentColorSet=True, colorSet=COLOR_SET_NAME)

        fnMesh = om.MFnMesh(om.MSelectionList().add(shape).getDagPath(0))
        colors = om.MColorArray()
        vertexIds = om.MIntArray()
        for i, p in enumerate(fnMesh.getPoints(om.MSpace.kObject)):
            colors.append(om.MColor((1.0 - (p.x + 1.0) * 0.5,
                                     1.0 - (p.y + 1.0) * 0.5,
                                     1.0 - (p.z + 1.0) * 0.5)))
            vertexIds.append(i)
        fnMesh.setVertexColors(colors, vertexIds)

        cmds.setAttr(shape + ".displayColors", True)
        return cmds.ls(mesh, long=True)[0]

    def _findMaterialPath(self, documentPath):
        '''The UFE path of MATERIAL_NAME in the document. The query returns name, path pairs.'''
        result = cmds.materialxAssign(query=True, listMaterials=True, sourcePath=documentPath) or []
        for name, path in zip(result[0::2], result[1::2]):
            if name == MATERIAL_NAME:
                return path
        self.fail("Material '%s' not found in %s (found: %s)"
                  % (MATERIAL_NAME, documentPath, result[0::2]))

    def test_VertexColorsMaterialX(self):
        """
        Paint an RGB gradient in the color_0 color set of a sphere with a LookdevX MaterialX
        material, whose OpenPBR base color comes from a geomcolor node. MayaHydra reads the
        geomcolor node from the vertexColor primvar, translated from the VP2 kColor vertex stream.
        """
        mesh = self._createVertexColorSphere()

        mtlxFile = os.path.join(self.getSnapshotDir(), "vertexColorMaterial.mtlx")
        with open(mtlxFile, "w") as f:
            f.write(MTLX_DOCUMENT)

        transform = cmds.createNode("transform", name="vertexColorStack")
        stack = cmds.createNode("materialxStack", name="vertexColorStackShape", parent=transform)
        stack = cmds.ls(stack, long=True)[0]
        documentPath = cmds.materialxDocument("vertexColorDoc", manager=stack, loadDoc=mtlxFile)
        self.assertTrue(documentPath, "Could not import %s into %s" % (mtlxFile, stack))
        materialPath = self._findMaterialPath(documentPath)

        # Assign through the selection, as the LookdevX UI does.
        cmds.select(mesh, replace=True)
        cmds.materialxAssign(edit=True, assign=True, sourcePath=materialPath)
        cmds.select(clear=True)

        self.setTestRenderer()
        self.setBasicCam(3)
        self.setMayaDefaultLightIntensity(3.0)

        cmds.modelEditor(self.activeEditor, edit=True,
                         displayAppearance="smoothShaded", displayTextures=True)
        cmds.refresh()

        self.assertSnapshotClose(
            "vertexColorsMaterialX.png",
            self.IMAGE_DIFF_FAIL_THRESHOLD,
            self.IMAGE_DIFF_FAIL_PERCENT
        )

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
