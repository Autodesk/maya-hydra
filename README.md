# Hydra for Maya (Technology Preview)

The _Hydra for Maya_ project creates a Maya plugin that replaces the main Maya viewport with a Hydra viewer. _Hydra for Maya_ is developed and maintained by Autodesk. The project and this documentation are a work-in-progress and under active development. The contents of this repository are fully open source and open to contributions under the [Apache license](./doc/LICENSE.md)!

Hydra is the rendering API included with [Pixar's USD](http://openusd.org/).

## Motivation

The goal for _Hydra for Maya_ is to introduce Hydra as an open source viewport framework for Maya to extend the viewport render engine through Hydra render delegates. _Hydra for Maya_ uses the previous Maya to Hydra (MtoH) code, which is part of MayaUSD, as a foundation to build on. You can find more details on what changed from MtoH [here](./doc/mayaHydraDetails.md). 
With _Hydra for Maya_ we are fully leveraging the new [SceneIndex API (aka Hydra v2)](https://openusd.org/release/api/class_hd_scene_index_base.html#details) for more flexibility and customizability over the Hydra scene graph. Therefore the HdSceneDelegate is *not supported* by this plugin.

_Hydra for Maya_ is currently a Technology Preview; we are just laying the foundation and there is still work ahead. As the plugin evolves and the Hydra technology matures, you can expect changes to API and to face limitations.

## What's it good for?

This project allows you to use Hydra (the pluggable USD render ecosystem)
and Storm (the OpenGL renderer for Hydra, bundled with USD), as an
alternative to Viewport 2.0.

Using Hydra has big benefits for offline renderers: any renderer that
implements a Hydra render delegate can now have an interactive render viewport
in Maya, along with support for render proxies.

As an example, when paired with
[arnold-usd](https://github.com/Autodesk/arnold-usd) (Arnold's USD plugin +
render delegate), it provides an Arnold render of the viewport, where both maya
objects and USD objects (through proxies) can be modified interactively.

Dependent/third-party Hydra render delegates like these (distributed separately
from MayaUSD) are discovered through the `MAYA_PXR_PLUGINPATH_NAME` environment
variable rather than the standard `PXR_PLUGINPATH_NAME`, so that MayaUSD can run
its version-matching checks before registering them. See
[Building the mayaHydra.mll plugin](./doc/build.md) for details.

This could also be particularly useful for newer renderers, like Radeon
ProRender (which already has a
[render delegate](https://github.com/GPUOpen-LibrariesAndSDKs/RadeonProRenderUSD)),
or in-house renderers, as an easier means of implementing an interactive
render viewport.

What about HdStorm, Hydra's OpenGL renderer? Why would you want to use HdStorm
instead of "normal" Viewport 2.0, given that there are other methods for displaying
USD proxies in Viewport 2.0? Some potential reasons include: 

- Using HdStorm gives lighting and shading between Hydra-enabled applications:
  Maya, Katana, usdview, etc
- HdStorm is open source: you can add core features as you need them
- HdStorm is extensible: you can create plugins for custom objects, which then allows
  them to be displayed not just in Maya, but any Hydra-enabled application

## Supported Functionality
- Rendering of Maya geometry nodes and animation playback
- Full support of MaterialX with Storm
- Isolate select and object filtering (Show Menu) for Maya geometry, USD prims and any other Hydra prims
- Picking and selection highlighting of geo and geomsubset prims including prototypes and instances
- [Light weight interface](./doc/flowViewportToolkit.md) to integrate custom Scene Index Filter plugins
- Supported display modes: Bounding Box, Wireframe on shaded, Wireframe, Usd Default Material, Textured, All Lights

## Known Limitations

- Not supported when DirectX 11 is used as the rendering engine for Viewport 2.0:
  - No Hydra renderer will be listed in the Viewport Renderer menu when DirectX 11 rendering engine is used. To avoid this, you can change to use any OpenGL rendering engine via `Windows > Settings/Preferences > Preferences > Display > Viewport 2.0`.
- Limited Maya material support:
  - Maya Standard Surface materials are translated into the USD Preview Surface which has limitations in available parameters and does not match one to one (e.g. transparency and opacity)
  - Only direct texture inputs are supported for Maya materials. No other Hypershade nodes are supported (e.g. ramp or procedural textures)
- Hydra shading differs from Maya's Viewport 2.0
- Animation Ghosting has the wrong shading
- Backface Culling
- Following Maya node types are not rendered:
  - Bifrost
  - nParticles
  - Fluid
  - Blue Pencil
  - Maya's volume and ambient light
- Current limitations with USD:
  - Maya layers don't show effect
  - Not supported viewport display modes: Xray, Flat Shading
  - Gprims currently don't cast shadows in Storm
- Hydra Scene Browser: it might be necessary to select the top entry in the scene index chain to see live value updates

## Limitations with Storm
- Screen space effects like depth of field and motion blur or Hardware Fog are not supported
- Limited shadow quality of lights
- Long loading times and low viewport performance with MaterialX materials with Storm

## Detailed Documentation

+ [Contributing](./doc/CONTRIBUTING.md)
+ [Building the mayaHydra.mll plugin](./doc/build.md)
+ [Coding guidelines](./doc/codingGuidelines.md)
+ [License](./doc/LICENSE.md)
+ [Plugin documentation](./README_DOC.md)
+ [Flow viewport toolkit documentation](./doc/flowViewportToolkit.md)
