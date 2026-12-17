# macOS Flash Baselines — FlowViewportAPITest

AGP-1068: on macOS, the Flash renderer blends translucent geometry differently
than it does on Windows and Linux. In the `multipleViewports_*` captures, geometry
and camera framing are identical, but the cube grids and the filtered sphere come
out with the wrong color and opacity compared to the shared `flash/` baseline.

These baselines capture that incorrect appearance so the test can run on macOS.
Regenerate them from `flash/` once AGP-1068 is fixed.

## Which images live here

Only `test_MultipleViewports` uses this folder. Every other image that
`testFlowViewportAPI` captures matches its shared baseline on macOS and is
deliberately absent, so it resolves to `flash/` or to the root
`FlowViewportAPITest/` folder.

## Adding an image here

The test selects this folder per image, by passing `self.macOSFlashImageVersion()`
as the `imageVersion` of the corresponding assert (see `mtohUtils.py`). Note that
`resolveRefImage` has no fallback to the parent folder: an image asserted with
this `imageVersion` but missing from this folder fails with a missing file error
rather than falling back to `FlowViewportAPITest/flash/`.
