# -----------------------------------------------------------------------------
# sources
# -----------------------------------------------------------------------------
target_sources(${TARGET_NAME}
    PRIVATE
        adapter.cpp
        adapterDebugCodes.cpp
        mhDirtyNotifier.cpp
        adapterRegistry.cpp
        aiGaussianSplatAdapter.cpp
        aiSkydomeLightAdapter.cpp
		aiAreaLightAdapter.cpp
        aiVolumeAdapter.cpp
        areaLightAdapter.cpp
        cameraAdapter.cpp
        dagAdapter.cpp
        customDagAdapter.cpp
        imagePlaneMaterialAdapter.cpp
        renderItemAdapter.cpp
        renderItemTopologyUtil.cpp
        directionalLightAdapter.cpp
        gaussianSplatPlyReader.cpp
        lightAdapter.cpp
        materialAdapter.cpp
        materialNetworkConverter.cpp
        mayaAttrs.cpp
        meshAdapter.cpp
        nurbsCurveAdapter.cpp
        pointLightAdapter.cpp
        shapeAdapter.cpp
        spotLightAdapter.cpp
        tokens.cpp
        shadowMatrixComputation.cpp
)

set(HEADERS
    adapter.h
    adapterDebugCodes.h
    mhDirtyNotifier.h
    adapterRegistry.h
    cameraAdapter.h
    meshAdapterTestUtils.h
    constantShadowMatrix.h
    dagAdapter.h
    customDagAdapter.h
    imagePlaneMaterialAdapter.h
    renderItemAdapter.h
    renderItemTopologyUtil.h
    lightAdapter.h
    materialAdapter.h
    materialNetworkConverter.h
    mayaAttrs.h
    shapeAdapter.h
    tokens.h
    shadowMatrixComputation.h
)

if (USD_HAS_GPU_BUFFER_SHARING)
    target_sources(${TARGET_NAME}
        PRIVATE
            gpuRenderItemAdapter.cpp
            mhExtGpuBufferBridge.cpp
            mhExtGpuBufferReadback.cpp
            mhExtGpuStreams.cpp
    )
    list(APPEND HEADERS
        gpuRenderItemAdapter.h
        mhExtGpuBufferBridge.h
        mhExtGpuStreams.h
    )
endif()

# The render item override carrier path: the payload type, its adapter, and the
# MPxRenderItemOverride that fills the payload (registered by the plugin).
target_sources(${TARGET_NAME}
    PRIVATE
        renderItemOverrideAdapter.cpp
        renderItemOverrideCreator.cpp
)
list(APPEND HEADERS
    renderItemOverrideAdapter.h
    renderItemOverrideCreator.h
    renderItemPayload.h
)

if (MAYA_HAS_RENDER_ITEM_CULL_MODE_API)
    target_compile_definitions(${TARGET_NAME}
        PRIVATE
            MAYA_HAS_RENDER_ITEM_CULL_MODE_API=1
    )
endif()

if (MAYA_HAS_MVS_CHANGED_WIREFRAME_COLOR_API)
    target_compile_definitions(${TARGET_NAME}
        PRIVATE
            MAYA_HAS_MVS_CHANGED_WIREFRAME_COLOR_API=1
    )
endif()

# -----------------------------------------------------------------------------
# promoted headers
# -----------------------------------------------------------------------------
mayaUsd_promoteHeaderList( 
    HEADERS
        ${HEADERS}
    BASEDIR
        ${TARGET_NAME}/adapters
)

# -----------------------------------------------------------------------------
# install
# -----------------------------------------------------------------------------
install(FILES ${HEADERS}
    DESTINATION 
        ${CMAKE_INSTALL_PREFIX}/include/mayaHydraLib/adapters
)
