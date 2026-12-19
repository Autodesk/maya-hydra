# Interactive Unit test scripts (launched with maya.exe instead of mayapy.exe)
# Unit test can be disabled with ctest labels.
# Adding labels to the unit test follows this convention:
# testMyTestFile.py|depOnPlugins:lookdev,mtoa,newPlugin|skipOnPlatform:[osx,win,lin]
# See accompanying README.md for currently supported list of label mapping.
# only single platform exclusion is supported currently.
# For specifying exclusion based on plugin dependency, look at: test_to_run.json
# To disable a test only on a combination of conditions, which the groups above
# cannot express, use disabledOn: with conditions that must all hold and the
# issues tracking the work of re-enabling it, as in
# testMyTestFile.py|disabledOn:maya2027,osx:HYDRA-2709. See
# cmake/testConditions.cmake.
# To disable a test on every configuration, use disabled: with the issues
# tracking the work of re-enabling it, as in
# testMyTestFile.py|disabled:HYDRA-1940. Prefer this over commenting the test
# out, which hides it from ctest.
# Tests are run with the VP2 render delegate disabled, to ensure 
# that mayaHydra does not rely on computations made by VP2 for its use.

# MAYAHYDRA_TEST_RENDERER, the renderer these tests run against, is defined in
# cmake/test.cmake.

set(INTERACTIVE_TEST_SCRIPT_FILES
    testSceneStat.py|disabledOn:HdFlash:HYDRA-2670 # HYDRA-2670 : Scene statistics report 1 primitive instead of 3
    testImageDiffing.py
    testMtohCommand.py
    testMotionBlurPerViewport.py
    testBasicRender.py
    testDagChanges.py
    testMeshes.py|disabledOn:HdFlash:HYDRA-2665 # HYDRA-2665 : Inconsistent number of prims reported
    testNamespaces.py|disabledOn:HdFlash:HYDRA-2669 # HYDRA-2669 : Namespaced Maya object rprim count 2 != 1
    testVisibility.py
    testRendererSwitching.py
    testViewportRenderSettings.py
    testSelectPrimWithoutDataSource.py
    testSelectNonDagNodes.py
    testStageAddPrim.py
    testTransforms.py
    testSkinnedMeshCachedPlayback.py
    testRefinement.py|disabledOn:HdFlash:AGP-1034,AGP-1035|disabledOn:maya2027,lin:HYDRA-1893 # AGP-1034 & AGP-1035 : Cubic basisCurves and refinement not working in Flash
	testNewSceneWithStage.py
    testUsdStageInvalidateNativeInstances.py
    testMayaShadingModes.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    testMayaDisplayLayers.py
    testMayaIsolateSelect.py
    # Enabled on Maya 2027 Windows and Linux, disabled elsewhere.
    testMayaLights.py|disabledOn:maya2026:HYDRA-1940|disabledOn:mayaGt2027:HYDRA-1940|disabledOn:maya2027,osx:HYDRA-1940
    testUSDLights.py
    testInteractiveParamEdits.py
    testUsdAreaLightGizmos.py
    testUVandUDIM.py|disabled:HYDRA-2709,AGP-734 # This test fails everywhere as of 2026-11-05, but when AGP-734 is fixed convert to disabledOn:mayaLe2027:HYDRA-2709.
	testPurposeRenderTag.py

	#Tests that have a dependency on other plugins
	testMaterialXOnNative.py|depOnPlugins:lookdevx
	testMaterialXLiveUpdates.py|depOnPlugins:lookdevx
    testArnoldLights.py|depOnPlugins:mtoa
	testMayaLightingModes.py|depOnPlugins:mtoa|disabledOn:maya2027,osx:HYDRA-1727
    testLightingRenderDelegates.py|depOnPlugins:prman|disabledOn:osx:HYDRA-2209|disabledOn:HdFlash:HYDRA-2677|disabledOn:maya2026:HYDRA-2719,HYDRA-2209 # HYDRA-2209: re-enable on OSX | HYDRA-2677 : with HdFlash, Maya crash in IsStormRenderDelegate / FramePass::Initialize
	testBifrostGraphUpdate.py|depOnPlugins:bifrost
	#End of tests that have a dependency on other plugins
    testLookThrough.py
    testObjectTemplate.py
    testStandardSurface.py
    testOpenPBRSurface.py
    testFlowViewportAPI.py
    testStagePayloadsReferences.py
    testNurbsPrimitives.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    testCurveTools.py
    testPolygonPrimitives.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    testFootPrintNode.py
    testExternalShapeAdapter.py
    testBackgroundColor.py
    testGrid.py
    testUsdTextureToggle.py
    testUsdStageDefaultLighting.py
    testPassingNormalsOnMayaNative.py
    testCustomShadersNode.py
    testMayaDefaultMaterial.py
	testSceneModified.py
	testIsolateSelectWithGeomSubset.py
    testMayaReference.py
    testTexturedMode.py|disabledOn:maya2026,osx:HYDRA-2699 # HYDRA-2699 : occasional rendering artifacts on OSX build machines
    testSelectionColorPreferences.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    testUsdDeleteCamera.py
    testUsdIncludedPurposes.py
    testUsdInheritsSpecializes.py
    testPassFilteringGeomSubsets.py
	#Disabled tests on OSX
    testPointInstancingWireframeHighlight.py|disabledOn:osx:HYDRA-1127|disabledOn:usd2611:HYDRA-2757 # HYDRA-1127 : refinedWire not working on OSX | HYDRA-2757 : fails on USD 26.11
    testGeomSubsetsWireframeHighlight.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    testNativeInstancingWireframeHighlight.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    testMeshWireframeHighlight.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    testStageInstanceablePrimsSelHighlight.py|disabledOn:osx:HYDRA-1315 # HYDRA-1315 : Wire not showing on OSX
	testStageVariants.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
	testMayaDisplayModes.py|disabledOn:osx:HYDRA-1127|disabled:HYDRA-1660 # HYDRA-1127 : refinedWire not working on OSX
    testRenderRegion.py
    testCameraPrimFraming.py
    testConvergence.py
    testFramePasses.py
    testImagePlanes.py
	#CPP tests
    cpp/testColorPreferences.py
    cpp/testCppFramework.py
    cpp/testDataProducerExample.py
    cpp/testMayaHydraSceneIndex.py
    cpp/testMayaSceneFlattening.py
    cpp/testMayaUsdUfeItems.py
    cpp/testDataProducerMergingSceneIndex.py
    cpp/testUsdSelection.py
    cpp/testPathMapperRegistry.py
    cpp/testRenderDescriptionPathMapper.py # Skips itself without the hydraRender command
    cpp/testPickHandlerRegistry.py
    cpp/testSelectionSceneIndex.py
    cpp/testFlowViewportAPIViewportInformation.py
    cpp/testFlowViewportAPIAddPrims.py
    cpp/testUsdStageLayerMuting.py
    cpp/testFlowViewportAPIFilterPrims.py
    cpp/testSceneCorrectness.py
    cpp/testPrimInstancing.py
    cpp/testPicking.py|disabledOn:HdFlash:HYDRA-2671 # HYDRA-2671 : Picking finds 0 prims
    cpp/testUsdPointInstancePicking.py
    cpp/testUsdNativeInstancePicking.py
    cpp/testUsdNestedNativeInstancePicking.py
    cpp/testUsdPickKind.py
    cpp/testPickingTwoRenderOverrides.py # Skips itself unless both Storm and Flash are registered
    cpp/testPickingSharedFramePasses.py
    cpp/testNurbsSurfaces.py
    cpp/testGeomSubsetsPicking.py
    cpp/testSinglePicking.py
    cpp/testSceneIndexDirtying.py
    cpp/testFvpDirtyNotifier.py
    cpp/testMayaNodesAttributesDirtying.py|depOnPlugins:mtoa
    cpp/testLightPrimvars.py|depOnPlugins:mtoa
    cpp/testDataSourceNames.py
    cpp/testCustomDagNodeTranslation.py|depOnPlugins:mtoa
    cpp/testCameraPrimvars.py
    cpp/testRenderItemPrimvars.py|disabledOn:HdFlash:HYDRA-2675 # HYDRA-2675 : Maya crash (access violation) in UntexturedToTexturedAcquiresUVs
    cpp/testRenderItemPrimvarsMaterialX.py|depOnPlugins:lookdevx
    cpp/testUsdStageInvalidate.py
    cpp/testCamera.py
    cpp/testCameraFraming.py
    cpp/testMayaNodesAttributes.py|depOnPlugins:mtoa
    cpp/testUsdAnim.py
    cpp/testUsdStageFromFile.py
    cpp/testSceneGlobalsCurrentFrame.py
	#CPP tests disabled on OSX
    cpp/testWriteFile.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
    cpp/testMaterialBlocking.py
    cpp/testMaterialDirtying.py
    cpp/testPassFiltering.py
    cpp/testLegacyHighlightPassRouting.py
    cpp/testDeferredHighlightWireInit.py
    cpp/testRenderItemDirtyLocators.py
    cpp/testUnloadedPayloadBounds.py
)

# These two test files are identical, except for disabled tests.  See
# HYDRA-1245.
if (MAYA_HAS_VIEW_SELECTED_OBJECT_API)
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES
        testIsolateSelectWithUsdLighting.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
        cpp/testIsolateSelect.py
        cpp/testIsolateSelectSwitchToVP2.py
        cpp/testIsolateSelectMayaSelectionHighlighting.py
        cpp/testUsdNativeInstancingIsolateSelect.py
        cpp/testUsdPointInstancingIsolateSelect.py
        cpp/testUsdPointInstancingIsolateSelectBBox.py
        # HYDRA-2416: the hidden-objects sub-case drives the Hydra 2.0
        # dirty-locator notification path, which SIGSEGVs while HdArnold (mtoa)
        # is resident.  mtoa is auto-loaded by the runtime and cannot be
        # unloaded on Windows/macOS, so disable the test until HYDRA-2416 is
        # fixed.  The isolate-select behaviour itself passes (all visibility
        # assertions and snapshot comparisons succeed before the crash).
        testIsolateSelectPerShape.py|disabled:HYDRA-2416
        testIsolateSelectMultipleInstances.py|depOnPlugins:bifrost|disabledOn:HdFlash:HYDRA-2678|disabledOn:maya2026:HYDRA-2678 # HYDRA-2678 : cmds.select rejects USD instance paths
    )
endif()

# mtoa custom nodes/attributes not supported on Maya 2026 and earlier.
if(MAYA_APP_VERSION VERSION_GREATER 2026)
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES
        # HYDRA-2415: aiStandIn custom-node teardown crashes Maya with the
        # V2 locator-notification path while HdArnold is active (SIGSEGV / pure virtual).
        cpp/testArnoldCustomNodes.py|depOnPlugins:mtoa|disabled:HYDRA-2415
        cpp/testArnoldCustomAttributesMayaNodes.py|depOnPlugins:mtoa
        # HYDRA-2809: CI does not build Flash with OpenVDB yet, so Flash does not support volume
        # prims and the adapter publishes none. Storm supports them without OpenVDB.
        cpp/testAiVolumeAdapter.py|depOnPlugins:mtoa|disabledOn:HdFlash:HYDRA-2809
        # HYDRA-2809: CI does not build Flash with OpenVDB yet, and the test has no baselines.
        testAiVolumeRender.py|depOnPlugins:mtoa|disabled:HYDRA-2809
    )
endif()

# Camera exposure needs the cameraShape.exposure attribute (Maya versions > 2027) and
# HdCameraSchema::linearExposureScale (OpenUSD 25.05+).
if(MAYA_APP_VERSION VERSION_GREATER 2027 AND USD_VERSION VERSION_GREATER_EQUAL "0.25.05")
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES
        testCameraExposure.py|skipOnRenderer:HdStorm
    )
endif()

# OpenUSD 26.05 added the verification this test relies on: an unsafe scene index
# invalidation sent during SyncAll (HdSceneIndexAdapterSceneDelegate::PrimsDirtied).
if(USD_VERSION VERSION_GREATER_EQUAL "0.26.05")
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES
        testCameraTransformSyncAll.py
    )
endif()

#Add this test only if the MayaUsd_FOUND (so also MAYAUSDAPI_LIBRARY) has been found during compile time.
if(MayaUsd_FOUND)
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES testMayaUsdAPIUsage.py)
endif(MayaUsd_FOUND)

# Code coverage is not computed for the Hydra scene browser.
if (NOT CODE_COVERAGE)
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES testSceneBrowser.py)
endif()

# Interactive Unit test scripts for mesh adapter (launched with maya.exe instead of mayapy.exe)
# Test use of mesh adapter code for mesh support, using environment variable.
# As of 13-Jun-2023, if a test in this list is identical to a test in
# INTERACTIVE_TEST_SCRIPT_FILES, it cannot write to an output directory, because running
# both versions of the test in parallel will conflict.
set(INTERACTIVE_TEST_SCRIPT_FILES_MESH_ADAPTER
    testMeshes.py|disabledOn:HdFlash:HYDRA-2665 # HYDRA-2665 : Inconsistent number of prims reported
    testTransformMeshAdapter.py
    testMeshAdapterVisibility.py
    cpp/testMeshAdapterTransform.py|disabledOn:HdFlash:HYDRA-2666 # HYDRA-2666 : Dirtying is not received properly
    cpp/testMeshPrimvars.py
    cpp/testMeshDirtyLocators.py|disabledOn:HdFlash:HYDRA-2667 # HYDRA-2667 : visibility update not received properly
    cpp/testMeshGeomSubsets.py
    cpp/testMeshSubdivTags.py
)

# The following tests incorrectly depend on having the VP2 render delegate
# enabled.  We must fix this, to ensure that mayaHydra does not rely
# on computations made by VP2 for its use.  Entered as HYDRA-1961.
set(INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_VP2_RENDER_DELEGATE
	testViewportFilters.py|depOnPlugins:mtoa|disabledOn:HdFlash:HYDRA-2668 # HYDRA-2668 : Some objects are not filtered properly
    testFlowPluginsHierarchicalProperties.py|disabledOn:osx:HYDRA-2209 # HYDRA-2209: BasisCurvesLinearDomain fragment errors on OSX
    testBoundingBox.py
	#Disabled tests on OSX
	testDataProducerSelHighlight.py|disabledOn:osx:HYDRA-1127 # HYDRA-1127 : refinedWire not working on OSX
)

# Only registered when Maya has the render item override API. With it, they run
# whatever MAYAHYDRA_RENDER_ITEM_OVERRIDE says: both paths draw the same images.
if(MAYA_HAS_RENDER_ITEM_OVERRIDE_PRIVATE)
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES
        testSmoothCage.py
        testMapBorder.py
        testCulling.py
        testSmoothMaterials.py
    )
endif()

# Interactive unit test scripts for Hydra Generative Procedurals.
set(INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_GENERATIVE_PROCEDURAL
    cpp/testHydraGenerativeProcedural.py
)

# MAYAHYDRA_PIPELINE_OVERLAP is read once per process, so these scripts get their own
# registration.
set(INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_PIPELINE_OVERLAP
    testRenderThreadOverlap.py
)

# Interactive unit test scripts that run with the render item override off
# (MAYAHYDRA_RENDER_ITEM_OVERRIDE=0), on the stock render item path.
set(INTERACTIVE_TEST_SCRIPT_FILES_DISABLE_RENDER_ITEM_OVERRIDE
    testMayaComponentsPicking.py|disabledOn:osx:HYDRA-1882 # HYDRA-1882 : Crash in HdxOitResolveTask on OSX | HYDRA-2605 : Component overlays are not carried by the render item override
    testUnneededHighlightWire.py # A render item override carrier's wire is always translated, then hidden
    testCustomMaterial.py # Covers the custom vertex buffer to primvar translation of the stock render item path
    testVertexColors.py # Covers the kColor vertex stream to vertexColor primvar translation of the stock render item path
    testVertexColorsMaterialX.py|depOnPlugins:lookdevx # Covers the MaterialX geomcolor to vertexColor primvar translation
)

# Every interactive test runs in both selection highlighting modes: the primary
# run uses outline (the plugin default) and a _legacy counterpart uses the
# wireframe highlight. Per-mode reference images live in a "<mode>" subfolder and
# are only needed where the output differs (see MayaHydraBaseTestCase).
#
# MAYAHYDRA_OUTLINE_SUPPORTED: the plugin offers the Outline mode with the test
# renderer. Outline is unavailable on USD <= 24.11 (HgiGL corrupts the prim ids the
# outline shader samples), on macOS, and with renderers other than Storm and Flash
# (MtohRenderOverride::_RendererSupportsOutline()); there every run is legacy and
# there are no _legacy counterparts. Keep in sync with
# MAYAHYDRA_NO_OUTLINE_SELECTION_HIGHLIGHT (renderGlobals.cpp) and
# outlineSelectionHighlightSupported() (mtohUtils.py).
set(MAYAHYDRA_OUTLINE_TEST_RENDERERS HdStorm HdFlash)
if(USD_VERSION VERSION_GREATER "0.24.11" AND NOT IS_MACOSX
   AND MAYAHYDRA_TEST_RENDERER IN_LIST MAYAHYDRA_OUTLINE_TEST_RENDERERS)
    set(MAYAHYDRA_OUTLINE_SUPPORTED TRUE)
else()
    set(MAYAHYDRA_OUTLINE_SUPPORTED FALSE)
endif()

# Hover highlighting is Storm only (MtohRenderOverride::_OutlineHoverHighlightingEnabled()).
# It also needs Qt6: without it the plugin has no hover event filter, and the test
# imports PySide6 at module scope, so it cannot skip itself.
if(Qt6_FOUND AND MAYAHYDRA_OUTLINE_SUPPORTED AND MAYAHYDRA_TEST_RENDERER STREQUAL "HdStorm")
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES
        testOutlineHover.py|skipOnPlatform:osx # Outline selection highlighting is not available on macOS
        testOutlineHoverPickModes.py|skipOnPlatform:osx # Outline selection highlighting is not available on macOS
    )
endif()

# Also runs with MAYA_HYDRA_USE_MESH_ADAPTER=1, an opt-in path (the viewport default is render items).
# It is the only path where a Maya native mesh reaches Hydra with a refine level > 0 (Smooth Mesh
# Preview), so the outline must follow the refined surface there too.
# Run with both test renderers; Flash reference images are in each test's "flash" subfolder.
if(MAYAHYDRA_OUTLINE_SUPPORTED)
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES
        testOutlineRefinement.py|skipOnPlatform:osx # Outline selection highlighting is not available on macOS
        testOutlinePointInstances.py|skipOnPlatform:osx # Outline selection highlighting is not available on macOS
        testOutlineNativeInstances.py|skipOnPlatform:osx # Outline selection highlighting is not available on macOS
    )
    list(APPEND INTERACTIVE_TEST_SCRIPT_FILES_MESH_ADAPTER
        testOutlineRefinement.py|skipOnPlatform:osx # Outline selection highlighting is not available on macOS
    )
endif()

# Outline-only scripts: no _legacy counterpart, as legacy mode has nothing to cover.
set(NO_LEGACY_COUNTERPART_TEST_SCRIPT_FILES
    testOutlineHover.py
    testOutlineHoverPickModes.py
    testOutlineRefinement.py
    testOutlinePointInstances.py
    testOutlineNativeInstances.py
    # Their reference images are outline-mode images; a highlight wire would draw over
    # testMapBorder's border.
    testSmoothCage.py
    testMapBorder.py
    # Mode-independent: nothing is selected, so there is no highlight to differ.
    testCulling.py
    testSmoothMaterials.py
    testExternalShapeAdapter.py
    testCameraTransformSyncAll.py
    testPassFilteringGeomSubsets.py
    # Mode-independent: it only reads a render setting, nothing is drawn selected.
    testViewportRenderSettings.py
    testUnneededHighlightWire.py
)

# These scripts run only once, with their primary run forced to legacy, and get
# no _legacy counterpart. Either they cannot run in outline mode, or they have
# no selection and therefore do not depend on the selection highlighting mode,
# so a regular test and a _legacy test would cover the same thing.
set(OUTLINE_MODE_EXCLUDED_TEST_SCRIPT_FILES
    testGeomSubsetsWireframeHighlight.py # TODO: To support when implementing HYDRA-2458 (geometry subsets)
    # Legacy-only by design: these compare wireframe-highlight images. Point instances and native
    # instances in outline mode are covered by testOutlinePointInstances and
    # testOutlineNativeInstances.
    testNativeInstancingWireframeHighlight.py
    testPointInstancingWireframeHighlight.py
    testStageInstanceablePrimsSelHighlight.py
    # TODO: revisit with HYDRA-2457 (wireframe-on-shaded). Outline defers translating a selected
    # object's wireframe render item, so toggling wireframeOnShaded adds a prim instead of dirtying one.
    cpp/testSceneIndexDirtying.py
    # Legacy-only by design: checks the material binding of the legacy highlight prim.
    cpp/testMaterialBlocking.py
    # Legacy-only by design: checks pass routing of highlight prims that only exist in legacy
    # mode. The mode-independent pass-routing checks are in testPassFiltering.
    cpp/testLegacyHighlightPassRouting.py
    # This test does not exercise selection.
    testBoundingBox.py
    # Selection only changes the box's wireframe color and adds no outline, so the
    # outline and legacy modes render the same.
    cpp/testUnloadedPayloadBounds.py
)

# The ENV entry pinning a primary run's mode, empty when it can use the default.
function(mayaHydra_primary_mode_env out_var test_filename)
    if(MAYAHYDRA_OUTLINE_SUPPORTED AND
       NOT ${test_filename} IN_LIST OUTLINE_MODE_EXCLUDED_TEST_SCRIPT_FILES)
        set(${out_var} "" PARENT_SCOPE)
    else()
        set(${out_var} "MAYAHYDRA_SELECTION_HIGHLIGHT_MODE=legacy" PARENT_SCOPE)
    endif()
endfunction()

# Scripts converted to MAYA_HYDRA_SECONDARY_GRAPHICS_USE_ACTIVE_RENDERER=1. Tests are
# being converted incrementally; once all are converted, set the variable for every
# test and remove this list.
set(SECONDARY_GRAPHICS_USE_ACTIVE_RENDERER_TEST_SCRIPT_FILES
    testGeomSubsetsWireframeHighlight.py
    testStageInstanceablePrimsSelHighlight.py
    testPointInstancingWireframeHighlight.py
    testNativeInstancingWireframeHighlight.py
    testDataProducerSelHighlight.py
    testPolygonPrimitives.py
    testMayaComponentsPicking.py
    testIsolateSelectWithUsdLighting.py
    testFootPrintNode.py
)

# The ENV entry enabling secondary graphics on the active renderer, empty when the
# script has not been converted yet.
function(mayaHydra_secondary_graphics_env out_var test_filename)
    if(${test_filename} IN_LIST SECONDARY_GRAPHICS_USE_ACTIVE_RENDERER_TEST_SCRIPT_FILES)
        set(${out_var} "MAYA_HYDRA_SECONDARY_GRAPHICS_USE_ACTIVE_RENDERER=1" PARENT_SCOPE)
    else()
        set(${out_var} "" PARENT_SCOPE)
    endif()
endfunction()

# Use mesh adapter for mesh support instead of MRenderItem. using Interactive (Maya.exe with UI)
foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_MESH_ADAPTER})
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaHydra_primary_mode_env(mode_env ${test_filename})
    mayaHydra_secondary_graphics_env(secondary_env ${test_filename})
    mayaUsd_get_unittest_target(target ${test_filename})
    set(target "${target}_meshAdapter")
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "MAYA_HYDRA_USE_MESH_ADAPTER=1"
            "MAYAUSD_DISABLE_VP2_RENDER_DELEGATE=1"
            ${mode_env}
            ${secondary_env}
    )

    # Assign a CTest label to these tests for easy filtering.
    apply_labels_to_test("${all_labels}" ${target})

endforeach()

# Enable the render thread, using interactive Maya with UI.
foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_PIPELINE_OVERLAP})
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaHydra_primary_mode_env(mode_env ${test_filename})
    mayaUsd_get_unittest_target(target ${test_filename})
    set(target "${target}_overlap")
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "MAYAHYDRA_PIPELINE_OVERLAP=1"
            "MAYAUSD_DISABLE_VP2_RENDER_DELEGATE=1"
            ${mode_env}
    )

    # Assign a CTest label to these tests for easy filtering.
    apply_labels_to_test("${all_labels}" ${target})

endforeach()

# Leave VP2 render delegate enabled and use interactive Maya with UI.
foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_VP2_RENDER_DELEGATE})
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaHydra_primary_mode_env(mode_env ${test_filename})
    mayaHydra_secondary_graphics_env(secondary_env ${test_filename})
    mayaUsd_get_unittest_target(target ${test_filename})
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "MAYA_DEFAULT_SURFACE_SHADER=standardSurface"
            ${mode_env}
            ${secondary_env}
    )

    # Assign a CTest label to these tests for easy filtering.
    apply_labels_to_test("${all_labels}" ${target})

endforeach()

#  Test for Hydra Generative Procedurals using Interactive (Maya.exe with UI)
foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_GENERATIVE_PROCEDURAL})
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaHydra_primary_mode_env(mode_env ${test_filename})
    mayaHydra_secondary_graphics_env(secondary_env ${test_filename})
    mayaUsd_get_unittest_target(target ${test_filename})
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "HDGP_INCLUDE_DEFAULT_RESOLVER=1"
            ${mode_env}
            ${secondary_env}
    )

    # Assign a CTest label to these tests for easy filtering.
    apply_labels_to_test("${all_labels}" ${target})

endforeach()

# Use Maya.exe with UI, interactive tests.
foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES})    
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaHydra_primary_mode_env(mode_env ${test_filename})
    mayaHydra_secondary_graphics_env(secondary_env ${test_filename})
    mayaUsd_get_unittest_target(target ${test_filename})
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "MAYA_DEFAULT_SURFACE_SHADER=standardSurface"
            "MAYAUSD_DISABLE_VP2_RENDER_DELEGATE=1"
            ${mode_env}
            ${secondary_env}
    )

    # Add a ctest label to these tests for easy filtering.
    apply_labels_to_test("${all_labels}" ${target})

endforeach()

# Same as above, with the render item override off.
foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_DISABLE_RENDER_ITEM_OVERRIDE})
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaHydra_primary_mode_env(mode_env ${test_filename})
    mayaHydra_secondary_graphics_env(secondary_env ${test_filename})
    mayaUsd_get_unittest_target(target ${test_filename})
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "MAYA_DEFAULT_SURFACE_SHADER=standardSurface"
            "MAYAUSD_DISABLE_VP2_RENDER_DELEGATE=1"
            "MAYAHYDRA_RENDER_ITEM_OVERRIDE=0"
            ${mode_env}
            ${secondary_env}
    )

    # Add a ctest label to these tests for easy filtering.
    apply_labels_to_test("${all_labels}" ${target})

endforeach()

# Registers the legacy counterpart of an interactive test, unless its primary
# run is already legacy.
#   name_suffix - appended before "_legacy", to keep the target unique for
#                 scripts registered by more than one configuration.
#   ARGN        - the ENV entries of the configuration being mirrored.
function(mayaHydra_add_legacy_mode_test script name_suffix)
    if(NOT MAYAHYDRA_OUTLINE_SUPPORTED)
        return()
    endif()
    get_testfile_and_labels(all_labels test_filename ${script})
    if(${test_filename} IN_LIST OUTLINE_MODE_EXCLUDED_TEST_SCRIPT_FILES)
        return()
    endif()
    if(${test_filename} IN_LIST NO_LEGACY_COUNTERPART_TEST_SCRIPT_FILES)
        return()
    endif()
    mayaUsd_get_unittest_target(target ${test_filename})
    mayaHydra_secondary_graphics_env(secondary_env ${test_filename})
    set(target "${target}${name_suffix}_legacy")
    mayaUsd_add_test(${target}
        INTERACTIVE
        PYTHON_SCRIPT ${test_filename}
        ENV
            "MAYAHYDRA_SELECTION_HIGHLIGHT_MODE=legacy"
            ${secondary_env}
            ${ARGN}
    )
    apply_labels_to_test("${all_labels}" ${target})
endfunction()

foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES})
    mayaHydra_add_legacy_mode_test(${script} ""
        "MAYA_DEFAULT_SURFACE_SHADER=standardSurface"
        "MAYAUSD_DISABLE_VP2_RENDER_DELEGATE=1")
endforeach()

foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_MESH_ADAPTER})
    mayaHydra_add_legacy_mode_test(${script} "_meshAdapter"
        "MAYA_HYDRA_USE_MESH_ADAPTER=1"
        "MAYAUSD_DISABLE_VP2_RENDER_DELEGATE=1")
endforeach()

foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_VP2_RENDER_DELEGATE})
    mayaHydra_add_legacy_mode_test(${script} ""
        "MAYA_DEFAULT_SURFACE_SHADER=standardSurface")
endforeach()

foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_ENABLE_GENERATIVE_PROCEDURAL})
    mayaHydra_add_legacy_mode_test(${script} ""
        "HDGP_INCLUDE_DEFAULT_RESOLVER=1")
endforeach()

foreach(script ${INTERACTIVE_TEST_SCRIPT_FILES_DISABLE_RENDER_ITEM_OVERRIDE})
    mayaHydra_add_legacy_mode_test(${script} ""
        "MAYA_DEFAULT_SURFACE_SHADER=standardSurface"
        "MAYAUSD_DISABLE_VP2_RENDER_DELEGATE=1"
        "MAYAHYDRA_RENDER_ITEM_OVERRIDE=0")
endforeach()

# Standalone Python unit tests for pure test utilities. These exercise logic
# that does not need Maya (e.g. renderManUtils env/platform gating), so they run
# under mayapy via unittest without initializing a standalone Maya session.
set(PYTHON_UNIT_TEST_MODULES
    testRenderManUtils.py
    testImageDiffUtils.py
)
foreach(script ${PYTHON_UNIT_TEST_MODULES})
    get_testfile_and_labels(all_labels test_filename ${script})
    mayaUsd_get_unittest_target(target ${test_filename})
    mayaUsd_add_test(${target}
        PYTHON_SCRIPT "${MAYA_HYDRA_DIR}/test/testUtils/${test_filename}"
    )
    apply_labels_to_test("${all_labels}" ${target})
endforeach()

# C++ unit tests
add_subdirectory(cpp)

# Bake the test renderer into every test registered in this directory and in
# cpp/. Applied once here, after all tests exist, so individual mayaUsd_add_test
# calls don't each have to repeat it. The Python side reads this variable via
# rendererUtils.getTestRenderer().
foreach(test_dir ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/cpp)
    get_property(dir_tests DIRECTORY ${test_dir} PROPERTY TESTS)
    foreach(test_name ${dir_tests})
        set_property(TEST ${test_name} APPEND PROPERTY ENVIRONMENT
            "MAYAHYDRA_TEST_RENDERER=${MAYAHYDRA_TEST_RENDERER}")
    endforeach()
endforeach()
