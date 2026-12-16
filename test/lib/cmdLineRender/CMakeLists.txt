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

set(TEST_OUTPUT_ROOT ${CMAKE_BINARY_DIR}/test/Temporary)

# The command line render tests come in per-renderer variants that share the
# same body but differ in a couple of arguments (resolution, image name).  Each
# variant is emitted by calling a small _mayaHydra_add_*_variant() function once
# per renderer, guarded by the platform conditional that variant needs.  The two
# helpers below derive everything else from the renderer "folder" name so the
# call sites only pass what genuinely varies.

# Map a renderer folder name (storm/arnold/prman) to its Hydra plugin and the
# CamelCase suffix used in scene file stems and test names.  This is an explicit
# map rather than string(TOUPPER ...) because PRMan's suffix is irregular
# (PRMan, not Prman).
function(_mayaHydra_renderer_for_folder folder out_renderer out_suffix)
    if(folder STREQUAL "storm")
        set(${out_renderer} HdStormRendererPlugin PARENT_SCOPE)
        set(${out_suffix} Storm PARENT_SCOPE)
    elseif(folder STREQUAL "arnold")
        set(${out_renderer} HdArnoldRendererPlugin PARENT_SCOPE)
        set(${out_suffix} Arnold PARENT_SCOPE)
    elseif(folder STREQUAL "prman")
        set(${out_renderer} HdPrmanLoaderRendererPlugin PARENT_SCOPE)
        set(${out_suffix} PRMan PARENT_SCOPE)
    else()
        message(FATAL_ERROR "Unknown renderer folder: ${folder}")
    endif()
endfunction()

# Tag prman and arnold tests with the ctest label of the plugin they depend on
# ("prman", "mtoa") so a pipeline can select or deselect each group in one place
# via tests-to-run.json, which build.py turns into e.g. "ctest -L prman" /
# "-LE mtoa".  This is a group-selection handle, not a check for whether the
# plugin is installed.  Storm ships with USD and is a baseline part of the
# suite, so it gets an empty label.  Deriving the label here with a single
# conditional (instead of carrying an extra column through parallel lists) is
# what lets us avoid the "CMake list() drops empty elements" placeholder.
function(_mayaHydra_dep_label_for_folder folder out_label)
    if(folder STREQUAL "prman")
        set(${out_label} "|depOnPlugins:prman" PARENT_SCOPE)
    elseif(folder STREQUAL "arnold")
        set(${out_label} "|depOnPlugins:mtoa" PARENT_SCOPE)
    else()
        set(${out_label} "" PARENT_SCOPE)
    endif()
endfunction()

# Command line render unit test scripts, launched with Render.exe.
# Unit test can be disabled with ctest labels.
# Adding labels to the unit test follows this convention:
# myTestFile.ma|depOnPlugins:lookdev,mtoa,newPlugin|skipOnPlatform:[osx,win,lin]
# See accompanying README.md for currently supported list of label mapping.
# only single platform exclusion is supported currently.
# For specifying exclusion based on plugin dependency, look at: test_to_run.json
set(STORM_RENDER_SCENES
    basic/sphere.ma
)

# Texturing production tests. Scene + baseline live under texturing/<folder>/.
set(_tex_scene_stems
    mayaSphereMayaMaterial
    mayaSphereMaterialX
    usdSphereMaterialX
    usdSphereUsdMaterial
)

function(_mayaHydra_add_texturing_variant folder res_arg)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    _mayaHydra_dep_label_for_folder(${folder} dep_label)

    foreach(stem ${_tex_scene_stems})
        set(scene "texturing/${folder}/${stem}${suffix}.ma")
        cmake_path(GET scene STEM sceneFileNameNoExt)
        mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
            COPY_SCENE
            RENDERER ${renderer}
            RENDERED_IMAGE_SUBDIR projects/default/images
            RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
            RENDERER_ARGS "${res_arg} -im ${sceneFileNameNoExt}"
        )
    endforeach()
endfunction()

if(IS_WINDOWS)
    _mayaHydra_add_texturing_variant(storm "-x 960 -y 540")
endif()

_mayaHydra_add_texturing_variant(arnold "-x 160 -y 120")

if(IS_WINDOWS)
    _mayaHydra_add_texturing_variant(prman "-x 160 -y 120")
endif()

# On macOS with HdStorm renders diverge slightly from the baseline in lighting
# falloff regions.
set(_hdStorm_fail_arg "")
if(IS_MACOSX)
    set(_hdStorm_fail_arg FAIL 0.02 FAILPERCENT 6)
endif()

foreach(scene ${STORM_RENDER_SCENES})
    cmake_path(GET scene STEM sceneFileNameNoExt)
    mayaHydra_add_cmd_line_render_test(${scene}
        COPY_SCENE
        RENDERER HdStormRendererPlugin
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        ${_hdStorm_fail_arg}
        RENDERER_ARGS "-x 960 -y 540 -im ${sceneFileNameNoExt}"
    )
endforeach()

# Render settings production tests. Scene + baseline live under renderSettings/<folder>/.
# output_format is the -of value for the OutputFormat test, and therefore the
# extension of its baseline image.
function(_mayaHydra_add_render_settings_variant folder res_arg new_image_name output_format)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    _mayaHydra_dep_label_for_folder(${folder} dep_label)

    set(animcube_scene "renderSettings/${folder}/AnimCubeRenderSettings.ma")
    set(singlecam_scene "renderSettings/${folder}/AnimCubeRenderSettingsSingleCam.ma")

    set(scene "renderSettings/${folder}/${folder}Resolution.ma")
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        COPY_SCENE
        RENDERER ${renderer}
        RENDERER_ARGS "${res_arg} -im ${folder}Resolution"
    )

    set(scene "renderSettings/${folder}/${folder}RenderDir.ma")
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        COPY_SCENE
        RENDERER ${renderer}
        RENDERED_IMAGE_SUBDIR projects/default/images/aSubDirectory
        RENDERER_ARGS "${res_arg} -im ${folder}RenderDir"
    )

    set(scene "renderSettings/${folder}/${folder}ImageName.ma")
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        COPY_SCENE
        RENDERER ${renderer}
        RENDERED_IMAGE_NAME ${new_image_name}
        RENDERER_ARGS "${res_arg} -im ${new_image_name}"
    )

    set(scene "renderSettings/${folder}/${folder}OutputFormat.ma")
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        COPY_SCENE
        RENDERER ${renderer}
        IMAGE_EXTENSION ${output_format}
        RENDERER_ARGS "${res_arg} -im ${folder}OutputFormat -of ${output_format}"
    )

    if(folder STREQUAL "storm")
        # No crop region: full 64x64 reference render of the same scene used by the
        # stormCropRegion / stormCropRegion1x1 tests.  Acts as the uncropped
        # baseline so a regression that breaks `-reg` would still need to keep this
        # test green (i.e. cropped and uncropped renders cannot accidentally
        # converge).
        mayaHydra_add_cmd_line_render_test(renderSettings/storm/stormNoCrop.ma
            COPY_SCENE
            RENDERER HdStormRendererPlugin
            RENDERER_ARGS "-x 64 -y 64 -im stormNoCrop"
        )
        # Crop region: render only the inner 32x32 of a 64x64 image.  Bounds are
        # inclusive on all four sides, so [16, 47] x [16, 47] selects 32 pixels.
        mayaHydra_add_cmd_line_render_test(renderSettings/storm/stormCropRegion.ma
            COPY_SCENE
            RENDERER HdStormRendererPlugin
            RENDERER_ARGS "-x 64 -y 64 -reg 16 47 16 47 -im stormCropRegion"
        )
        # Single-pixel crop region: only pixel (32, 32) is rendered, every other
        # pixel is the AOV clear/black value.  Exercises the inclusive-bound math
        # in mayaHydra.renderSettings.crop._toDataWindowNDC for a 1x1 region.
        mayaHydra_add_cmd_line_render_test(renderSettings/storm/stormCropRegion1x1.ma
            COPY_SCENE
            RENDERER HdStormRendererPlugin
            RENDERER_ARGS "-x 64 -y 64 -reg 32 32 32 32 -im stormCropRegion1x1"
        )
    else()
        set(scene "renderSettings/${folder}/${folder}CropRegion.ma")
        cmake_path(GET scene STEM sceneFileNameNoExt)
        mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
            RENDERER ${renderer}
            RENDERER_ARGS "-x 160 -y 120 -reg 32 95 30 89 -im ${sceneFileNameNoExt}"
            FAIL 0.5
        )
    endif()

    if(NOT folder STREQUAL "storm")
        set(multi_fail_arg "")
        if(NOT folder STREQUAL "storm")
            set(multi_fail_arg FAIL 0.05)
        endif()
        mayaHydra_add_cmd_line_render_multi_image_test(${animcube_scene}${dep_label}
            RENDERER ${renderer}
            EXPECTED_IMAGES_DIR renderSettings/${folder}/images
            IMAGE_EXTENSION png
            TEST_NAME_SUFFIX ${suffix}
            ${multi_fail_arg}
        )
        mayaHydra_add_cmd_line_render_multi_image_test(${animcube_scene}${dep_label}
            RENDERER ${renderer}
            EXPECTED_IMAGES_DIR renderSettings/${folder}/images/stepFrames
            IMAGE_EXTENSION png
            TEST_NAME_SUFFIX ${suffix}Step
            ${multi_fail_arg}
            RENDERER_ARGS "-b 2"
        )
    endif()

    # Test frame range (5-9).
    mayaHydra_add_cmd_line_render_multi_image_test(${animcube_scene}${dep_label}
        RENDERER ${renderer}
        EXPECTED_IMAGES_DIR renderSettings/${folder}/images/frames5to9
        IMAGE_EXTENSION png
        TEST_NAME_SUFFIX ${suffix}Frames5to9
        RENDERER_ARGS "-s 5 -e 9"
    )

    # Frame set or frame range rendering is not renderer-specific, so can be
    # tested with a single renderer.
    if(folder STREQUAL "arnold")
        # Test frames set (1, 3, 5-8, 9, 11-14).
        mayaHydra_add_cmd_line_render_multi_image_test(${animcube_scene}${dep_label}
            RENDERER ${renderer}
            EXPECTED_IMAGES_DIR renderSettings/${folder}/images/framesSet
            IMAGE_EXTENSION png
            TEST_NAME_SUFFIX ${suffix}FramesSet
            RENDERER_ARGS "-frames \"1, 3, 5-8, 9, 11-14\""
        )

        # With step.  The step is applied at each range, so frames 1, 3, 5,
        # 7, 9, 11 and 13 will be rendered.
        mayaHydra_add_cmd_line_render_multi_image_test(${animcube_scene}${dep_label}
            RENDERER ${renderer}
            EXPECTED_IMAGES_DIR renderSettings/${folder}/images/framesSetStep
            IMAGE_EXTENSION png
            TEST_NAME_SUFFIX ${suffix}FramesSetStep
            RENDERER_ARGS "-frames \"1, 3, 5-8, 9, 11-14\" -b 2"
        )

        # Invalid frame set: the 8-5 range ends before it starts, which
        # mayaHydra.renderSettings.frames._parseFrames() rejects, so Render
        # exits non-zero and renderSettingsMultiImageTest.py returns 1.
        # WILL_FAIL turns that non-zero exit into a pass.  The baseline
        # directory is only supplied because the helper requires an existing
        # one; image comparison is never reached.  Excluded on macOS, where
        # bin/Render is a wrapper script that does not propagate the real
        # exit code (see the registeredRenderRenderers comment below).
        if(NOT IS_MACOSX)
            cmake_path(GET animcube_scene STEM animcube_stem)
            mayaHydra_add_cmd_line_render_multi_image_test(${animcube_scene}${dep_label}
                RENDERER ${renderer}
                EXPECTED_IMAGES_DIR renderSettings/${folder}/images/framesSet
                IMAGE_EXTENSION png
                TEST_NAME_SUFFIX ${suffix}FramesSetInvalid
                RENDERER_ARGS "-frames \"1, 3, 8-5, 9, 11-14\""
            )
            set_tests_properties("${animcube_stem}_${suffix}FramesSetInvalid"
                PROPERTIES WILL_FAIL TRUE)
        endif()
    endif()

    set(singlecam_fail_arg FAIL 0.05)
    if(folder STREQUAL "storm")
        set(singlecam_fail_arg "")
    endif()
    # Hydra v2 render settings rendering needs an absolute -rd path for
    # predictable rendered image location.  HdStorm uses Hydra v1
    # render settings, for which MayaHydra resolves relative paths.
    cmake_path(GET singlecam_scene STEM singlecam_stem)
    set(singlecam_renderdir "images/aSubDirectory")
    if(NOT folder STREQUAL "storm")
        set(singlecam_renderdir
            "${TEST_OUTPUT_ROOT}/${singlecam_stem}_${suffix}RenderDir/projects/default/images/aSubDirectory")
    endif()
    mayaHydra_add_cmd_line_render_multi_image_test(${singlecam_scene}${dep_label}
        RENDERER ${renderer}
        EXPECTED_IMAGES_DIR renderSettings/${folder}/images/singleCam_frames5to9
        RENDERED_IMAGE_SUBDIR projects/default/images/aSubDirectory
        IMAGE_EXTENSION png
        TEST_NAME_SUFFIX ${suffix}RenderDir
        ${singlecam_fail_arg}
        RENDERER_ARGS "-rd \"${singlecam_renderdir}\""
    )

    # Test -im with an animated scene.
    mayaHydra_add_cmd_line_render_multi_image_test(${singlecam_scene}${dep_label}
        RENDERER ${renderer}
        EXPECTED_IMAGES_DIR renderSettings/${folder}/images/imageNameAnimated
        IMAGE_EXTENSION png
        TEST_NAME_SUFFIX ${suffix}ImageNameAnimated
        ${singlecam_fail_arg}
        RENDERER_ARGS "-s 5 -e 7 -im ${new_image_name}"
    )

    # Frame number resolution in render product names).  Token expansion
    # in productName requires Hydra v2 render settings (Arnold env or PRMan production
    # render env).  Storm uses Hydra v1 here and does not resolve # tokens, so it is
    # intentionally excluded (the pre-HYDRA-2460 test was Arnold-only for the same reason).
    set(_add_frame_nb_resolution FALSE)
    if(folder STREQUAL "arnold")
        set(_add_frame_nb_resolution TRUE)
    elseif(folder STREQUAL "prman" AND IS_WINDOWS)
        set(_add_frame_nb_resolution TRUE)
    endif()

    if(_add_frame_nb_resolution)
        set(frame_nb_scene "renderSettings/${folder}/frameNbResolution.ma")
        # Arnold renders frames 9 to 11, whose baselines cover the #, ## and ###
        # padding widths across the one to two digit frame number boundary.
        # PRMan renders frame 9 only.
        set(frame_nb_range "-s 9 -e 9")
        if(folder STREQUAL "arnold")
            set(frame_nb_range "-s 9 -e 11")
        endif()
        mayaHydra_add_cmd_line_render_multi_image_test(${frame_nb_scene}${dep_label}
            RENDERER ${renderer}
            EXPECTED_IMAGES_DIR renderSettings/${folder}/images/frameNbResolution
            IMAGE_EXTENSION png
            TEST_NAME_SUFFIX ${suffix}
            FAIL 0.05
            RENDERER_ARGS "${frame_nb_range}"
        )
    endif()
endfunction()

_mayaHydra_add_render_settings_variant(storm "-x 720 -y 480" aNewStormImageName jpg)
_mayaHydra_add_render_settings_variant(arnold "-x 720 -y 128" aNewArnoldImageName jpg)
if(IS_WINDOWS)
    _mayaHydra_add_render_settings_variant(prman "-x 720 -y 128" aNewPRManImageName exr)
endif()

# Test that HdArnold can render a basic render pass.
mayaHydra_add_cmd_line_render_test(renderSettings/arnold/arnoldSimpleRenderPass.ma|depOnPlugins:mtoa
    COPY_SCENE
    RENDERER HdArnoldRendererPlugin
    RENDERED_IMAGE_SUBDIR projects/default/images
    RENDERER_ARGS "-x 160 -y 120"
)

# Test that HdArnold renders when the RenderVar prim name is not a Hydra AOV
# name (HYDRA-2742).
mayaHydra_add_cmd_line_render_test(renderSettings/arnold/arnoldRenderVarPrimName.ma
    COPY_SCENE
    RENDERER HdArnoldRendererPlugin
    RENDERER_ARGS "-x 720 -y 128 -im arnoldRenderVarPrimName"
)

set(ARNOLD_MAYABATCH_RENDER_SCENES
    basic/renderCurrentFrame.ma|depOnPlugins:mtoa
    basic/renderFrame.ma|depOnPlugins:mtoa
)

foreach(scene ${ARNOLD_MAYABATCH_RENDER_SCENES})
    mayaHydra_add_mayabatch_render_test(${scene}
        COPY_SCENE
    )
endforeach()

# Render.exe/CTest coverage for renderer resolution precedence around the
# USD currentRenderer attribute.  No-flag resolution (Render.exe without
# -renderer) is covered by testCurrentRendererSelection.py instead: without an
# explicit -renderer flag, no renderDesc/*.xml <melheader> runs, so plugin
# loading for that path is a Maya product concern, not something we bootstrap
# from defaultRenderGlobals in a scene file.
#
# renderCurrentFrame_UsdCurrentRendererStorm.ma bakes
# UsdDefaultRenderDescription.currentRenderer to "HdStormRendererPlugin"
# directly in the scene file (rather than setting it at runtime, as the
# Python test does), so pure Render.exe/CTest invocations can exercise the
# explicit-flag cases below.
set(scene basic/renderCurrentFrame_UsdCurrentRendererStorm.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)

# Sanity check: explicit -renderer matches the scene's baked-in
# currentRenderer attribute (Storm, Hydra V1 render settings). Baseline is the
# scene's own renderCurrentFrame_UsdCurrentRendererStorm.png (also used by
# test_UsdCurrentRendererStormIsHonored).
mayaHydra_add_cmd_line_render_test(${scene}
    COPY_SCENE
    RENDERED_IMAGE_SUBDIR projects/default/images
    RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
    RENDERER HdStormRendererPlugin
    RENDERER_ARGS "-rd ../images -im ${sceneFileNameNoExt}"
)

# Override check: explicit -renderer HdArnoldRendererPlugin must win over the
# scene's baked-in currentRenderer=HdStormRendererPlugin attribute (HdArnold uses
# Hydra V2 render settings by default; same as testCurrentRendererSelection.py).
# Baseline is a copy of renderCurrentFrame_UsdCurrentRendererHonored.png: same
# scene geometry/lighting, same renderer, so identical expected pixels.
mayaHydra_add_cmd_line_render_test(${scene}|depOnPlugins:mtoa
    COPY_SCENE
    RENDERER HdArnoldRendererPlugin
    RENDERED_IMAGE_SUBDIR projects/default/images
    RENDERED_IMAGE_NAME ${sceneFileNameNoExt}_ArnoldOverridesStorm
    RENDERER_ARGS "-im ${sceneFileNameNoExt}_ArnoldOverridesStorm"
    TEST_NAME_SUFFIX ArnoldOverridesStorm
)

# Test a render using the fallback USD resolution settings
set(scene basic/sphereFallbackResolution.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)
mayaHydra_add_cmd_line_render_test(${scene}
    COPY_SCENE
    RENDERED_IMAGE_SUBDIR projects/default/images
    RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
    RENDERER HdStormRendererPlugin
    RENDERER_ARGS "-im ${sceneFileNameNoExt}"
)

# Test a render using a different camera than that from the fallback
# USD resolution settings: Maya camera.
set(scene basic/mayaCamera.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)
mayaHydra_add_cmd_line_render_test(${scene}
    COPY_SCENE
    RENDERED_IMAGE_SUBDIR projects/default/images
    RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
    RENDERER HdStormRendererPlugin
    TEST_NAME_SUFFIX Storm
    ${_hdStorm_fail_arg}
    RENDERER_ARGS "-x 960 -y 540 -cam \"|camera1\" -im ${sceneFileNameNoExt}"
)

# Test a render using a different camera than that from the fallback
# USD resolution settings: USD camera.
set(scene basic/usdCamera.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)
foreach(folder storm arnold)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    _mayaHydra_dep_label_for_folder(${folder} dep_label)
    set(_usdCamera_fail_arg "")
    if(folder STREQUAL "storm")
        set(_usdCamera_fail_arg ${_hdStorm_fail_arg})
    endif()
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        COPY_SCENE
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        RENDERER ${renderer}
        TEST_NAME_SUFFIX ${suffix}
        ${_usdCamera_fail_arg}
        RENDERER_ARGS "-x 960 -y 540 -cam \"|stage1|stageShape1,/camera1\" -im ${sceneFileNameNoExt}"
    )
endforeach()

# Animated rig render.  As frame number resolution is only available for
# Hydra v2 render settings renderers, HdStorm is excluded here.
set(scene basic/basicAnimRig.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)
foreach(folder arnold)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    _mayaHydra_dep_label_for_folder(${folder} dep_label)
    mayaHydra_add_cmd_line_render_multi_image_test(${scene}${dep_label}
        IMAGE_EXTENSION png
        EXPECTED_IMAGES_DIR basic/${folder}/images/basicAnimRig
        RENDERER ${renderer}
        TEST_NAME_SUFFIX ${suffix}
        RENDERER_ARGS "-x 960 -y 540 -s 1 -e 10 -cam \"|camera1_group|camera1\""
    )
endforeach()

# Session layer renders.  Tests are:
# - override UsdDefaultRenderDescription stage.  This does not require a
#   -sessionLayerStage argument.
# - override MayaUsdProxyShape stage.  This requires a -sessionLayerStage
#   argument to specify the stage onto which the session layer must be applied.
# - illegal path to session layer.  This should produce an error and fail.
# - illegal UFE path to MayaUsdProxyShape stage.  This should produce an error
#   and fail.
set(scene sessionLayer/defaultRenderDescriptionRenderSettings.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)
foreach(folder arnold)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    _mayaHydra_dep_label_for_folder(${folder} dep_label)
    # Default output resolution is (2048, 1080), session layer override
    # sets (720, 480).
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        COPY_SCENE
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        RENDERER ${renderer}
        TEST_NAME_SUFFIX ${suffix}
        RENDERER_ARGS "-sessionLayer \"${CMAKE_CURRENT_SOURCE_DIR}/scenes/sessionLayer/defaultRenderDescriptionSessionLayer.usda\" -sessionLayerStage UsdDefaultRenderDescription -im ${sceneFileNameNoExt}"
    )
endforeach()

set(scene sessionLayer/proxyShapeRenderSettings.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)
foreach(folder arnold)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    _mayaHydra_dep_label_for_folder(${folder} dep_label)
    # proxyShapeRenderSettings.usda specifies the output resolution to be
    # (1920, 1080), session layer override in proxyShape sets (720, 480).
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        COPY_SCENE
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        RENDERER ${renderer}
        TEST_NAME_SUFFIX ${suffix}
        RENDERER_ARGS "-sessionLayer \"${CMAKE_CURRENT_SOURCE_DIR}/scenes/sessionLayer/proxyShapeSessionLayer.usda\" -sessionLayerStage \"|renderSettings|renderSettingsShape\" -im ${sceneFileNameNoExt}"
    )
endforeach()

# Both tests below expect Render to exit non-zero, which WILL_FAIL turns into
# a pass.  Excluded on macOS, where bin/Render is a wrapper script that does
# not propagate the real exit code (see the framesSetInvalid comment above).
if(NOT IS_MACOSX)
    # Path to session layer invalid: expect failure.
    mayaHydra_add_cmd_line_render_test(${scene}|depOnPlugins:mtoa
        COPY_SCENE
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        RENDERER HdArnoldRendererPlugin
        TEST_NAME_SUFFIX failNoSessionLayer
        RENDERER_ARGS "-sessionLayer failNoSessionLayer.usda -sessionLayerStage \"|renderSettings|renderSettingsShape\" -im ${sceneFileNameNoExt}"
    )
    set_tests_properties("${sceneFileNameNoExt}_failNoSessionLayer"
        PROPERTIES WILL_FAIL TRUE)

    # Session layer stage invalid: expect failure.
    mayaHydra_add_cmd_line_render_test(${scene}|depOnPlugins:mtoa
        COPY_SCENE
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        RENDERER HdArnoldRendererPlugin
        TEST_NAME_SUFFIX failNoSessionLayerStage
        RENDERER_ARGS "-sessionLayer \"${CMAKE_CURRENT_SOURCE_DIR}/scenes/sessionLayer/proxyShapeSessionLayer.usda\" -sessionLayerStage \"|fail|no|session|layer|stage\" -im ${sceneFileNameNoExt}"
    )
    set_tests_properties("${sceneFileNameNoExt}_failNoSessionLayerStage"
        PROPERTIES WILL_FAIL TRUE)
endif()

# -activeRenderDescription selects the render settings prim to render.
# twoRenderSettings.usda has MainRender (1920, 1080), the scene's active render
# description, and OverrideRender (720, 480).
set(scene activeRenderDescription/twoRenderSettings.ma)
cmake_path(GET scene STEM sceneFileNameNoExt)
foreach(folder arnold)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    mayaHydra_add_cmd_line_render_test(${scene}
        COPY_SCENE
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        RENDERER ${renderer}
        TEST_NAME_SUFFIX ${suffix}
        RENDERER_ARGS "-activeRenderDescription \"|renderSettings|renderSettingsShape,/Render/OverrideRender\" -im ${sceneFileNameNoExt}"
    )
endforeach()

# PRMan production rendering tests (Windows only).  Hydra V2 render settings and
# isolated RenderMan config are applied automatically in cmake/test.cmake when
# RENDERER is HdPrmanLoaderRendererPlugin.
if(IS_WINDOWS)
    # Test -cam with USD camera in PRMan (Hydra V1 render settings, same path as Storm).
    set(scene basic/usdCamera.ma)
    cmake_path(GET scene STEM sceneFileNameNoExt)
    mayaHydra_add_cmd_line_render_test(${scene}|depOnPlugins:prman
        COPY_SCENE
        RENDERER HdPrmanLoaderRendererPlugin
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        TEST_NAME_SUFFIX PRMan
        RENDERER_ARGS "-x 960 -y 540 -cam \"|stage1|stageShape1,/camera1\" -im ${sceneFileNameNoExt}"
    )
    # Override the default Hydra V2 env set by _mayaHydra_append_prman_production_render_env.
    set_property(TEST "usdCamera_PRMan" APPEND PROPERTY ENVIRONMENT
        "HD_PRMAN_RENDER_SETTINGS_DRIVE_RENDER_PASS=")

    # Hydra V2: PRMan reads USD RenderVar prims directly and requires "Ci".
    set(scene basic/usdCamera_PRMan_v2_rs.ma)
    cmake_path(GET scene STEM sceneFileNameNoExt)
    mayaHydra_add_cmd_line_render_test(${scene}|depOnPlugins:prman
        COPY_SCENE
        RENDERER HdPrmanLoaderRendererPlugin
        RENDERED_IMAGE_SUBDIR projects/default/images
        RENDERED_IMAGE_NAME ${sceneFileNameNoExt}
        RENDERER_ARGS "-x 960 -y 540 -cam \"|stage1|stageShape1,/camera1\" -im ${sceneFileNameNoExt}"
        ENV
            "TF_DEBUG=MAYAHYDRAPLUGIN_BATCHRENDER_RENDER_SETTINGS"
    )

endif()

# Test that USD render settings stored in a MayaUsdProxyShape node produce no
# path mapper warnings errors.  Launches Render and checks for success,
# no image comparison.
set(_usdProxyShapeRenderSettings_dir
    "${TEST_OUTPUT_ROOT}/usdProxyShapeRenderSettings/projects/default/images")
function(_add_usdProxyShapeRenderSettings_test test_name renderer output_subdir test_labels scene_rel_path)
    set(SCENE_PATH
        "${CMAKE_CURRENT_SOURCE_DIR}/scenes/${scene_rel_path}")
    set(_output_dir "${TEST_OUTPUT_ROOT}/${output_subdir}/projects/default/images")

    if(WIN32)
        add_test(
            NAME "${test_name}"
            COMMAND PowerShell -Command
                "& \"${RENDER_EXECUTABLE}\" -renderer \"${renderer}\" -rd \"${_output_dir}\" \"${SCENE_PATH}\"; exit \$LASTEXITCODE"
        )
    else()
        add_test(
            NAME "${test_name}"
            COMMAND ${RENDER_EXECUTABLE} -renderer ${renderer} -rd "${_output_dir}" "${SCENE_PATH}"
        )
    endif()

    _mayaHydra_setup_test_common_path_vars()
    list(APPEND ALL_PATH_VARS MAYA_RENDER_DESC_PATH)
    _mayaHydra_setup_test_common_defaults("${test_name}")
    mayaHydra_parse_test_label_groups(parsed_labels "${test_labels}")
    _mayaHydra_test_uses_prman(_uses_prman "${renderer}" "${parsed_labels}")
    if(_uses_prman)
        _mayaHydra_setup_test_plugins()
    else()
        _mayaHydra_setup_test_plugins(EXCLUDE_PRMAN)
    endif()
    list(APPEND MAYAHYDRA_VARNAME_MAYA_RENDER_DESC_PATH
         "${CMAKE_INSTALL_PREFIX}/renderDesc")
    list(APPEND MAYAHYDRA_VARNAME_PYTHONPATH "${MAYA_HYDRA_DIR}/scripts")
    _mayaHydra_setup_test_USD_paths()
    _mayaHydra_setup_test_finalize_env("${test_name}")

    if("${renderer}" STREQUAL "HdPrmanLoaderRendererPlugin")
        _mayaHydra_append_prman_production_render_env("${test_name}")
    endif()

    set_property(TEST "${test_name}" APPEND PROPERTY ENVIRONMENT
        "MAYA_IGNORE_DIALOGS=1")
    # Set TF_VERIFY to generate a TF_FATAL_ERROR.
    # PathMapperRegistry::UfePathToPrimSelections() use TF_VERIFY to check
    # for path mapper failures, so this will cause the test to fail.
    set_property(TEST "${test_name}" APPEND PROPERTY ENVIRONMENT
        "TF_FATAL_VERIFY=1")
    set_property(TEST "${test_name}" APPEND PROPERTY LABELS cmdLineRender)
    apply_labels_to_test("${parsed_labels}" ${test_name})

endfunction()
_add_usdProxyShapeRenderSettings_test(
    usdProxyShapeRenderSettings
    HdArnoldRendererPlugin
    usdProxyShapeRenderSettings
    "depOnPlugins:mtoa"
    "renderSettings/arnold/usdProxyShapeRenderSettings.ma")
if(IS_WINDOWS)
    _add_usdProxyShapeRenderSettings_test(
        usdProxyShapeRenderSettingsPRMan
        HdPrmanLoaderRendererPlugin
        usdProxyShapeRenderSettingsPRMan
        "depOnPlugins:prman"
        "renderSettings/prman/usdProxyShapeRenderSettings.ma")
endif()

# Test relative path resolution for Maya scene files.
# Scenes may be transferred across different environments (e.g., render farms),
# so the `-proj` argument is used to define the project root for resolving asset paths.
# This ensures that relative paths are correctly remapped at load time.
#
# Example of an absolute path embedded in a .ma file:
#   setAttr ".ftn" -type "string" "/nonExistentPath//UVChecker.png";
# The test verifies that such paths can be resolved relative to the specified project.
# The prefix is a leading slash rather than a Windows drive letter so that the
# path is absolute on all three platforms: MFileObject only treats "D:/..." as
# rooted on Windows, and an unresolved *relative* path goes through a different
# branch of Maya's resolution than the unresolved *absolute* path this test is
# about.
#
# Scene and baseline image live under relativePathTest/<renderer>/.
# Stage UVChecker.png within each test's temporary Maya project so it can be
# resolved via the workspace root when using `-proj`.
#
# The staging directory must be spelled "sourceimages", all lowercase: Maya's
# file rule is named "sourceImages" but maps to a lowercase directory
# (workspace -fr "sourceImages" "sourceimages"), so a camelCase directory
# resolves only on case-insensitive filesystems and fails on Linux.
#
# Expected test directory layout:
# .../test/Temporary/<sceneStem>/projects/default   <- what -proj points at
# |__ images/<sceneStem>.png
# |__ sourceimages/UVChecker.png
function(_mayaHydra_add_relpath_variant folder)
    _mayaHydra_renderer_for_folder(${folder} renderer suffix)
    _mayaHydra_dep_label_for_folder(${folder} dep_label)
    set(scene_stem "mayaSphereMayaMaterial${suffix}RelativePath")

    set(proj_dir "${TEST_OUTPUT_ROOT}/${scene_stem}/projects/default")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/scenes/texturing/storm/UVChecker.png"
        "${proj_dir}/sourceimages/UVChecker.png"
        COPYONLY
    )

    set(scene relativePathTest/${folder}/${scene_stem}.ma)
    cmake_path(GET scene STEM sceneFileNameNoExt)
    mayaHydra_add_cmd_line_render_test(${scene}${dep_label}
        RENDERER ${renderer}
        # Must specify:
        # - The resolution, otherwise the USD default render settings 2048x1080
        #   will be used
        # - The image name, otherwise the USD default render settings
        #   ./default.png will be used, which places the rendered output in the
        #   source tree in the Maya scene file directory, with image name
        #   "default.png".
        RENDERER_ARGS "-x 160 -y 120 -proj \"${proj_dir}\" -im ${sceneFileNameNoExt}"
    )
endfunction()

_mayaHydra_add_relpath_variant(arnold)

# Same relative path resolution as above, but for the texture of an
# aiSkyDomeLight rendered with HdStorm.  The aiSkyDomeLight node type comes from
# MtoA, hence the mtoa dependency label.
set(_domeRelPath_stem domeLightStormRelativePath)
set(_domeRelPath_proj "${TEST_OUTPUT_ROOT}/${_domeRelPath_stem}/projects/default")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/scenes/texturing/storm/UVChecker.png"
    "${_domeRelPath_proj}/sourceimages/UVChecker.png"
    COPYONLY
)
mayaHydra_add_cmd_line_render_test(relativePathTest/storm/${_domeRelPath_stem}.ma|depOnPlugins:mtoa
    RENDERER HdStormRendererPlugin
    ${_hdStorm_fail_arg}
    RENDERER_ARGS "-x 160 -y 120 -proj \"${_domeRelPath_proj}\" -im ${_domeRelPath_stem}"
)

if(IS_WINDOWS)
    _mayaHydra_add_relpath_variant(prman)

    # PRMan tests disabled until HYDRA-2711 is fixed.
    mayaHydra_parse_test_label_groups(prman_disabled_labels "disabled:HYDRA-2711")
    foreach(test_name
            prmanResolution
            prmanRenderDir
            prmanImageName
            prmanOutputFormat
            mayaSphereMaterialXPRMan
            mayaSphereMayaMaterialPRMan
            mayaSphereMayaMaterialPRManRelativePath
            usdCamera_PRMan
            usdCamera_PRMan_v2_rs
            usdSphereMaterialXPRMan)
        apply_labels_to_test("${prman_disabled_labels}" ${test_name})
    endforeach()
endif()

if(IS_MACOSX)
    # On macOS, Maya.app/Contents/bin/Render is not a binary, but rather a
    # shell script wrapper that incorrectly does not return the exit code
    # of the real executable Contents/MacOS/Render.  The wrapper is 
    # Apps/UtilityApps/Render_mac.sh, installed under the name Render into bin.
    set(_registeredRenderRenderers_exit_code 0)
else()
    # Render -listRenderers returns 200 (Maya convention for this flag).
    set(_registeredRenderRenderers_exit_code 200)
endif()

add_test(
  NAME registeredRenderRenderers
  COMMAND ${Python3_EXECUTABLE}
          ${CMAKE_CURRENT_SOURCE_DIR}/registeredRenderRenderers.py
          ${RENDER_EXECUTABLE}
          -listRenderers
          ${_registeredRenderRenderers_exit_code}
)

set(RENDER_DESC_PATH "${CMAKE_INSTALL_PREFIX}/renderDesc")
# HdArnoldRendererPluginRenderer.xml is at the root of the MtoA install.
# mtoa.mod would add it to MAYA_RENDER_DESC_PATH, but this test does not
# load MtoA as a module, so add it explicitly.  The Windows separator must be
# escaped, otherwise the ENVIRONMENT property splits the value in two.
if(DEFINED MTOA_LOCATION)
    if(IS_WINDOWS)
        string(APPEND RENDER_DESC_PATH "\;${MTOA_LOCATION}")
    else()
        string(APPEND RENDER_DESC_PATH ":${MTOA_LOCATION}")
    endif()
endif()

set_tests_properties(
  registeredRenderRenderers
  PROPERTIES
    LABELS      "cmdLineRender"
    ENVIRONMENT "MAYA_RENDER_DESC_PATH=${RENDER_DESC_PATH}")

# Must follow the set_tests_properties() above, which overwrites LABELS while
# apply_labels_to_test() appends to it.  The test expects HdArnoldRendererPlugin
# to be listed, so it depends on MtoA.
mayaHydra_parse_test_label_groups(parsed_labels "depOnPlugins:mtoa")
apply_labels_to_test("${parsed_labels}" registeredRenderRenderers)

# Production rendering tests that require a Maya executable (mayabatch).
# cmdLineRender is only registered for Maya > 2026 (see test/lib/CMakeLists.txt)
# because Hydra production rendering is not supported on Maya 2026.
set(MAYABATCH_TEST_SCRIPT_FILES
    testRenderingColorSpaceResolving.py|depOnPlugins:mtoa
    testActiveRenderDescriptionSceneGlobals.py|depOnPlugins:mtoa
    testActiveRenderDescriptionFlag.py|depOnPlugins:mtoa
    testCurrentRendererSelection.py|depOnPlugins:mtoa
)


list(APPEND MAYABATCH_TEST_SCRIPT_FILES
    registeredMayaRenderers.py
)

# Important: All tests in MAYABATCH_TEST_SCRIPT_FILES_TEST_MODE MUST release
# the batch renderer by calling cmds.mayaHydraTesting(releaseBatchRenderer=True).
# The batchRenderer object destruction is deferred so tests can inspect the hydra scene index tree.
# See the example in testActiveRenderDescriptionSceneGlobals.py
set(MAYABATCH_TEST_SCRIPT_FILES_TEST_MODE
    testRenderingColorSpaceResolving.py
    testActiveRenderDescriptionSceneGlobals.py
)

foreach(script ${MAYABATCH_TEST_SCRIPT_FILES})    
    get_testfile_and_labels(all_labels test_filename ${script})
    list(APPEND all_labels "cmdLineRender")
    mayaUsd_get_unittest_target(target ${test_filename})

    set(test_env "DISPLAY=:0" "PYTHONPATH=${MAYA_HYDRA_DIR}/scripts")
    if(test_filename IN_LIST MAYABATCH_TEST_SCRIPT_FILES_TEST_MODE)
        list(APPEND test_env "MAYA_HYDRA_BATCH_RENDER_TEST_MODE=1")
    endif()

    mayaUsd_add_test(${target}
        PYTHON_SCRIPT ${test_filename}
        ENV ${test_env}
    )

    # Add a ctest label to these tests for easy filtering.
    apply_labels_to_test("${all_labels}" ${target})

endforeach()

# Run as interactive test rather than under mayabatch. On Windows, commandPort is disabled
# in batch mode, so batchRender (called by mayaBatchRender()) cannot receive progress from the
# child render process and fails without starting it. Interactive mode behaves the same on
# all platforms.
set(INTERACTIVE_TEST_SCRIPT_FILES_RENDER_SETUP
    testCancelBatchRender.py|depOnPlugins:mtoa
)

foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_RENDER_SETUP})
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaUsd_get_unittest_target(target ${test_filename})
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "MAYA_RENDER_DESC_PATH=${CMAKE_INSTALL_PREFIX}/renderDesc"
    )
    apply_labels_to_test("${all_labels}" ${target})
endforeach()

# Hydra scene index dump tests.  Render with the -hsd flag to produce a text
# dump of the Hydra scene index, then compare the dump against an expected
# baseline using compareTextFiles.py.  Using a Python script rather than fc (or
# fc /W) on Windows / diff on UNIX to normalize line ending differences, for
# robustness.
#
# compare_lines is the number of leading lines of the dump to compare; see the
# call sites below for why only the head of the dump is compared.  test_labels
# holds "|"-separated tag groups, as on a test script file name.
function(_add_scene_index_dump_test test_name scene_file renderer_args dump_file expected_file compare_lines test_labels)
    set(SCENE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/scenes/${scene_file}")
    set(COMPARE_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/compareTextFiles.py")

    if(WIN32)
        set(CMD PowerShell)
        set(RM_ARGS "Remove-Item \"${dump_file}\" -Force -ErrorAction SilentlyContinue")
        set(RENDER_ARGS "& \"${RENDER_EXECUTABLE}\" -renderer \"HdArnoldRendererPlugin\" ${renderer_args} \"${SCENE_PATH}\"")
        set(COMPARE_ARGS "& \"${Python3_EXECUTABLE}\" \"${COMPARE_SCRIPT}\" \"${dump_file}\" \"${expected_file}\" --lines ${compare_lines}")
        set(CMD_ARGS -Command "${RM_ARGS} \; ${RENDER_ARGS} \; if (\$LASTEXITCODE -eq 0) { ${COMPARE_ARGS} } \; exit \$LASTEXITCODE")
    else()
        set(CMD /bin/sh)
        set(RENDER_ARGS "\"${RENDER_EXECUTABLE}\" -renderer HdArnoldRendererPlugin ${renderer_args} \"${SCENE_PATH}\"")
        set(COMPARE_ARGS "\"${Python3_EXECUTABLE}\" \"${COMPARE_SCRIPT}\" \"${dump_file}\" \"${expected_file}\" --lines ${compare_lines}")
        # Escaped ';', as in mayaHydra_add_cmd_line_render_test(): an unescaped
        # one splits CMD_ARGS, leaving 'sh -c' to run only the rm and exit 0.
        set(CMD_ARGS -c "rm -f \"${dump_file}\" \; ${RENDER_ARGS} && ${COMPARE_ARGS}")
    endif()

    add_test(
        NAME "${test_name}"
        COMMAND ${CMD} ${CMD_ARGS}
    )

    _mayaHydra_setup_test_common_path_vars()
    list(APPEND ALL_PATH_VARS MAYA_RENDER_DESC_PATH)
    _mayaHydra_setup_test_common_defaults("${test_name}")
    # Always renders with HdArnold, so only the labels can call for PRMan.
    mayaHydra_parse_test_label_groups(parsed_labels "${test_labels}")
    _mayaHydra_test_uses_prman(_uses_prman "" "${parsed_labels}")
    if(_uses_prman)
        _mayaHydra_setup_test_plugins()
    else()
        _mayaHydra_setup_test_plugins(EXCLUDE_PRMAN)
    endif()
    list(APPEND MAYAHYDRA_VARNAME_MAYA_RENDER_DESC_PATH
         "${CMAKE_INSTALL_PREFIX}/renderDesc")
    list(APPEND MAYAHYDRA_VARNAME_PYTHONPATH "${MAYA_HYDRA_DIR}/scripts")
    _mayaHydra_setup_test_USD_paths()
    _mayaHydra_setup_test_finalize_env("${test_name}")

    set_property(TEST "${test_name}" APPEND PROPERTY ENVIRONMENT
        "MAYA_IGNORE_DIALOGS=1")
    set_property(TEST "${test_name}" APPEND PROPERTY LABELS cmdLineRender)
    apply_labels_to_test("${parsed_labels}" ${test_name})
endfunction()

# Smoke tests for the -hsd / -hsi flags: check that a scene index dump was
# produced and that its top-level hierarchy is as expected.  They are
# deliberately NOT detailed scene tests.  Whole dump comparison is too fragile
# across different machines and architectures (additional elements, difference
# in printed format, order differences), so each test compares only the leading
# lines passed as the last argument below.  Full dump is kept as reference.
set(_terminal_dump_file
    "${TEST_OUTPUT_ROOT}/terminalSceneIndexDump/sceneIndexDump.txt")
set(render_dir ${TEST_OUTPUT_ROOT}/terminalSceneIndexDump/projects/default/images)
_add_scene_index_dump_test(
    terminalSceneIndexDump
    texturing/arnold/mayaSphereMayaMaterialArnold.ma
    "-x 160 -y 120 -hsd \"${_terminal_dump_file}\" -rd \"${render_dir}\""
    "${_terminal_dump_file}"
    "${CMAKE_CURRENT_SOURCE_DIR}/expected/terminalSceneIndexDump.txt"
    11 # Compare first 11 lines
    "depOnPlugins:mtoa" # Always renders with HdArnold
)

set(_mayaHydra_dump_file
    "${TEST_OUTPUT_ROOT}/mayaHydraSceneIndexDump/sceneIndexDump.txt")
set(render_dir ${TEST_OUTPUT_ROOT}/mayaHydraSceneIndexDump/projects/default/images)
_add_scene_index_dump_test(
    mayaHydraSceneIndexDump
    texturing/arnold/mayaSphereMayaMaterialArnold.ma
    "-x 160 -y 120 -hsd \"${_mayaHydra_dump_file}\" -hsi MayaHydraSceneIndex -rd \"${render_dir}\""
    "${_mayaHydra_dump_file}"
    "${CMAKE_CURRENT_SOURCE_DIR}/expected/mayaHydraSceneIndexDump.txt"
    4 # Compare first 4 lines
    "depOnPlugins:mtoa" # Always renders with HdArnold
)

# C++ unit tests
add_subdirectory(cpp)
