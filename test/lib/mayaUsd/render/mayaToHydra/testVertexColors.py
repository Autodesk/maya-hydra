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

import sys
import maya.cmds as cmds
import fixturesUtils
import mtohUtils

class TestVertexColors(mtohUtils.MayaHydraBaseTestCase):
    # MayaHydraBaseTestCase.setUpClass requirement.
    _file = __file__

    IMAGE_DIFF_FAIL_THRESHOLD = 0.05
    # macOS GPUs can produce marginally more pixel variance than other platforms
    IMAGE_DIFF_FAIL_PERCENT = 1.5 if sys.platform == 'darwin' else 1.0

    def test_VertexColors(self):
        """
        Paint an RGB gradient as vertex colors on a sphere with a grey Lambert material.
        MayaHydra translates the VP2 kColor vertex stream to the vertexColor primvar,
        which overrides the Lambert diffuse color, as in VP2.
        """
        mesh = cmds.polySphere(name="vtxColorSphere", radius=1.0,
                               subdivisionsAxis=40, subdivisionsHeight=20)[0]

        # Vertex color stream: RGB gradient from the object space position.
        flat = cmds.xform(mesh + ".vtx[*]", query=True, translation=True, objectSpace=True)
        positions = [flat[i:i + 3] for i in range(0, len(flat), 3)]
        for i, (x, y, z) in enumerate(positions):
            cmds.polyColorPerVertex("{}.vtx[{}]".format(mesh, i),
                rgb=(1.0 - (x + 1.0) * 0.5, 1.0 - (y + 1.0) * 0.5, 1.0 - (z + 1.0) * 0.5),
                colorDisplayOption=True)

        # Lambert material.
        shader = cmds.shadingNode("lambert", asShader=True, name="vtxColorLambert")
        cmds.setAttr(shader + ".color", 0.5, 0.5, 0.5, type="double3")
        sg = cmds.sets(renderable=True, noSurfaceShader=True, empty=True, name=shader + "SG")
        cmds.connectAttr(shader + ".outColor", sg + ".surfaceShader")
        cmds.sets(mesh, edit=True, forceElement=sg)

        self.setTestRenderer()
        self.setBasicCam(3)
        cmds.select(clear=True)

        cmds.modelEditor(self.activeEditor, edit=True,
                         displayAppearance="smoothShaded", displayTextures=True)
        cmds.refresh()

        self.assertSnapshotClose(
            "vertexColors.png",
            self.IMAGE_DIFF_FAIL_THRESHOLD,
            self.IMAGE_DIFF_FAIL_PERCENT
        )

if __name__ == '__main__':
    fixturesUtils.runTests(globals())
