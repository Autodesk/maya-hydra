#
# Copyright 2020 Autodesk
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
cmake_minimum_required(VERSION 3.21..3.30)

project(maya-hydra)

#------------------------------------------------------------------------------
# options
#------------------------------------------------------------------------------
option(BUILD_TESTS "Build tests." ON)
option(BUILD_STRICT_MODE "Enforce all warnings as errors." ON)
option(BUILD_SHARED_LIBS "Build libraries as shared or static." ON)
option(CODE_COVERAGE "Build and collect code coverage info." OFF)

if (CODE_COVERAGE)
    message(STATUS "Code coverage enabled.")
endif()

if(APPLE)
    option(BUILD_UB2 "Build Universal Binary 2 (UB2) Intel64+arm64" OFF) # 
    option(BUILD_ARM64 "Build arm64 only" OFF)                          # Either arm or UB2 can be built, but not both.
endif()
option(CMAKE_WANT_MATERIALX_BUILD "Enable building with MaterialX (experimental)." OFF)

set(PXR_OVERRIDE_PLUGINPATH_NAME PXR_PLUGINPATH_NAME
    CACHE STRING "Name of env var USD searches to find plugins")
    
# Build-related information, expected to be passed in by the parent build.
set(MAYAHYDRA_BUILD_NUMBER 0 CACHE STRING "Build number.")
set(MAYAHYDRA_GIT_COMMIT "Unknown_Git_commit" CACHE STRING "Build commit.")
set(MAYAHYDRA_GIT_BRANCH "Unknown_Git_branch" CACHE STRING "Build branch.")

#------------------------------------------------------------------------------
# internal flags to control build
#------------------------------------------------------------------------------
# MAYAHYDRA_TO_USD_RELATIVE_PATH : Set this variable to any relative path from install
#                                  folder to USD location. If defined will set relative
#                                  rpaths for USD libraries.

#------------------------------------------------------------------------------
# global options
#------------------------------------------------------------------------------
# Avoid noisy install messages
set(CMAKE_INSTALL_MESSAGE "NEVER")

if(APPLE)
    # If both BUILD_UB2 and BUILD_ARM64 were specified, throw error.
    if(BUILD_UB2 AND BUILD_ARM64)
        message(FATAL_ERROR "BUILD_UB2 and BUILD_ARM64 are mutually exclusive, specify either one or neither.")
    endif()

    if(BUILD_UB2)
        message(STATUS "Building with Universal Binary 2")
        set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64")
        set(DEFAULT_OSX_DEPLOYMENT_TARGET 11.0)
    elseif(BUILD_ARM64)
        set(CMAKE_OSX_ARCHITECTURES "arm64")
        set(DEFAULT_OSX_DEPLOYMENT_TARGET 14.0)
    else()
        set(CMAKE_OSX_ARCHITECTURES "x86_64")
        set(DEFAULT_OSX_DEPLOYMENT_TARGET 10.14)
    endif()
    if(NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET ${DEFAULT_OSX_DEPLOYMENT_TARGET})
    endif()
endif()

set(CMAKE_MODULE_PATH
    ${CMAKE_MODULE_PATH}
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/modules
)

# Use RUNPATH instead of RPATH for all shared libs, executables and modules on Linux
if(${CMAKE_SYSTEM_NAME} MATCHES "Linux") # IS_LINUX not yet defined
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,--enable-new-dtags")
    set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,--enable-new-dtags")
    set(CMAKE_MODULE_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -Wl,--enable-new-dtags")
endif()

#------------------------------------------------------------------------------
# modules and definitions
#------------------------------------------------------------------------------
include(cmake/utils.cmake)
include(cmake/resolveUsdLocation.cmake)
find_package(Maya 2024 REQUIRED)

if(Maya_FOUND AND APPLE)
    if(BUILD_ARM64 AND NOT (MAYA_MACOSX_BUILT_WITH_ARM64 OR MAYA_MACOSX_BUILT_WITH_UB2))
        # When forcing arm64 only build, Maya can be either arm64 or UB2.
        message(FATAL_ERROR "Building MayaUsd with arm64, but Maya was NOT built with arm64 (or UB2)")
    elseif(BUILD_UB2 AND NOT MAYA_MACOSX_BUILT_WITH_UB2)
        message(FATAL_ERROR "Building MayaUsd with UB2, but Maya was NOT built with UB2")
    endif()
endif()

include(cmake/mayahydra_version.info)
set(MAYAHYDRA_VERSION "${MAYAHYDRA_MAJOR_VERSION}.${MAYAHYDRA_MINOR_VERSION}.${MAYAHYDRA_PATCH_LEVEL}")

include(cmake/flowViewport_version.info)
set(FLOWVIEWPORT_VERSION "${FLOWVIEWPORT_MAJOR_VERSION}.${FLOWVIEWPORT_MINOR_VERSION}.${FLOWVIEWPORT_PATCH_LEVEL}")

set(DEFAULT_PYTHON_3_VERSION 3.10)
if (MAYA_APP_VERSION VERSION_GREATER 2026)
    set(DEFAULT_PYTHON_3_VERSION 3.13)
elseif (MAYA_APP_VERSION VERSION_GREATER 2024)
    set(DEFAULT_PYTHON_3_VERSION 3.11)
endif()
if (NOT BUILD_WITH_PYTHON_3_VERSION)
    set(BUILD_WITH_PYTHON_3_VERSION ${DEFAULT_PYTHON_3_VERSION})
endif()
if (DEFINED PYTHON_INCLUDE_DIR AND DEFINED PYTHON_LIBRARIES AND DEFINED Python_EXECUTABLE)
    SET(PYTHON_INCLUDE_DIRS "${PYTHON_INCLUDE_DIR}")
    SET(PYTHONLIBS_FOUND TRUE)
    # Use the Python module to find the python lib.
    find_package(Python ${BUILD_WITH_PYTHON_3_VERSION} EXACT REQUIRED COMPONENTS Interpreter)
    if(NOT Python_Interpreter_FOUND)
        set(PYTHONLIBS_FOUND FALSE)
    endif()
endif()
if (NOT PYTHONLIBS_FOUND)
    include(cmake/python.cmake)
endif()
message(STATUS "Build mayaHydra with Python3 = " ${BUILD_WITH_PYTHON_3_VERSION})
message(STATUS "   PYTHON_INCLUDE_DIRS = ${PYTHON_INCLUDE_DIRS}")
message(STATUS "   PYTHON_LIBRARIES    = ${PYTHON_LIBRARIES}")
message(STATUS "   Python_EXECUTABLE   = ${Python_EXECUTABLE}")

# On macOS, use MayaUSD's OpenUSD runtime to avoid duplicate Tf registration.
mayaHydra_resolve_usd_location(
    MAYAHYDRA_RESOLVED_USD_LOCATION
    "${PXR_USD_LOCATION}"
    "${MAYAUSD_LOCATION}"
)

# Not REQUIRED: a USD package built without Vulkan exports no hgiVulkan.
find_package(Vulkan QUIET COMPONENTS shaderc_combined)
if (Vulkan_FOUND)
    message(STATUS "Found Vulkan from USD's hgiVulkan link interface")
else()
    message(STATUS "Vulkan not found. Build USD with Vulkan to enable Vulkan support.")
endif()

# Load CMake targets from the developer OpenUSD package. MayaUSD's runtime
# bundle intentionally omits pxrTargets.cmake and cannot configure consumers.
find_package(USD 0.22.11 REQUIRED)

if(NOT "${MAYAHYDRA_RESOLVED_USD_LOCATION}" STREQUAL "${PXR_USD_LOCATION}")
    message(STATUS
        "Using MayaUSD's bundled OpenUSD libraries: "
        "${MAYAHYDRA_RESOLVED_USD_LOCATION}")
    mayaHydra_retarget_usd_imported_libraries(
        "${MAYAHYDRA_RESOLVED_USD_LOCATION}"
    )

    # Downstream rpath and test setup must refer to the same libraries.
    set(
        PXR_USD_LOCATION
        "${MAYAHYDRA_RESOLVED_USD_LOCATION}"
        CACHE PATH
        "OpenUSD runtime installation used by MayaHydra"
        FORCE
    )
    # find_package(USD) (via cmake/modules/FindUSD.cmake) already set PXR_USD_LOCATION
    # as an ordinary (non-cache) variable pointing at the standalone USD install. An
    # ordinary variable shadows a cache entry of the same name in this scope, so the
    # CACHE ... FORCE above updates the cache but NOT what ${PXR_USD_LOCATION} resolves
    # to here. Unset the ordinary variable so subsequent reads (below, and in
    # cmake/test.cmake) fall through to the resolved cache value instead of the stale
    # standalone path.
    unset(PXR_USD_LOCATION)
    set(
        USD_LIBRARY_DIR
        "${PXR_USD_LOCATION}/lib"
        CACHE PATH
        "OpenUSD runtime library directory"
        FORCE
    )
endif()

if (CMAKE_WANT_MATERIALX_BUILD)
    # Requires at least USD 22.11 for hdMtlx module and USD must have been built with MaterialX:
    if(NOT TARGET hdMtlx)
        set(CMAKE_WANT_MATERIALX_BUILD OFF)
        message(WARNING "Disabling MaterialX VP2 rendering: it is not supported by this USD package.")
    endif()
endif()

# Avoid re-invoking OpenUSD's pxrConfig.cmake from subprojects (e.g., hydra-viewport-toolbox)
# which can lead to duplicate imported targets like TBB::tbb.
set(pxr_FOUND TRUE)

# Header-based feature detection must use USD_INCLUDE_DIR from find_package(USD),
# not PXR_USD_LOCATION. On macOS, PXR_USD_LOCATION is retargeted to MayaUSD's
# runtime bundle (libs only, no include/) so duplicate Tf registration is avoided.
set(CONFIGURABLE_DECIMAL_STREAMING_AVAILABLE FALSE)
set(_string_utils_header "${USD_INCLUDE_DIR}/pxr/base/tf/stringUtils.h")
if (USD_INCLUDE_DIR AND EXISTS "${_string_utils_header}")
    file(READ "${_string_utils_header}" STRING_UTILS_HEADER_CONTENTS)
    if (STRING_UTILS_HEADER_CONTENTS MATCHES "struct TfDecimalToStringConfig")
        set(CONFIGURABLE_DECIMAL_STREAMING_AVAILABLE TRUE)
    endif()
endif()

option(BUILD_MAYAHYDRALIB "Build the Maya-To-Hydra plugin and scene delegate." ON)

find_package(UFE REQUIRED)
if(UFE_FOUND)
    message(STATUS "Building with UFE ${UFE_VERSION}.")
else()
    message(STATUS "UFE not found.")
endif()

option(MAYAHYDRA_BUILD_HVT "Build the bundled hydra-viewport-toolbox submodule." ON)
set(HVT_LOCATION "" CACHE PATH "Install prefix of an external hydra-viewport-toolbox package, used when MAYAHYDRA_BUILD_HVT is OFF.")

if(MAYAHYDRA_BUILD_HVT)
    set(VIEWPORTTOOLBOX_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/lib/hydra-viewport-toolbox/include")
    set(VIEWPORTTOOLBOX_VIEWPORTTOOLBOX_LIB hvt)
else()
    # hvtConfig.cmake calls find_dependency(pxr), which ignores pxr_FOUND and would re-run
    # pxrConfig.cmake, redefining its imported targets (e.g. TBB::tbb). OpenUSD is already loaded,
    # so satisfy that call with an empty package config. file(CONFIGURE) keeps its timestamp stable,
    # otherwise every configure would mark the project out of date.
    set(_pxrAlreadyLoadedDir "${CMAKE_BINARY_DIR}/cmake/pxrAlreadyLoaded")
    file(CONFIGURE OUTPUT "${_pxrAlreadyLoadedDir}/pxrConfig.cmake" CONTENT "")
    set(pxr_DIR "${_pxrAlreadyLoadedDir}")
    find_package(hvt CONFIG REQUIRED HINTS "${HVT_LOCATION}")
    unset(pxr_DIR)
    unset(pxr_DIR CACHE)
    unset(_pxrAlreadyLoadedDir)
    # The hvt::hvt imported target carries its include directories and the HVT_SHARED define.
    set(VIEWPORTTOOLBOX_INCLUDE_DIR "")
    set(VIEWPORTTOOLBOX_VIEWPORTTOOLBOX_LIB hvt::hvt)
    get_target_property(_hvtIncludeDirs hvt::hvt INTERFACE_INCLUDE_DIRECTORIES)
    set(VIEWPORTTOOLBOX_RESOURCES_DIR "")
    foreach(_hvtIncludeDir IN LISTS _hvtIncludeDirs)
        if(IS_DIRECTORY "${_hvtIncludeDir}/hvt/resources")
            set(VIEWPORTTOOLBOX_RESOURCES_DIR "${_hvtIncludeDir}/hvt/resources")
            break()
        endif()
    endforeach()
    if(NOT VIEWPORTTOOLBOX_RESOURCES_DIR)
        message(FATAL_ERROR "The hydra-viewport-toolbox package in ${hvt_DIR} has no shader resources "
            "directory (hvt/resources) in its include directories: ${_hvtIncludeDirs}")
    endif()
    unset(_hvtIncludeDir)
    unset(_hvtIncludeDirs)
    message(STATUS "Building with external hydra-viewport-toolbox ${hvt_VERSION} from ${hvt_DIR}.")
endif()

find_package(MayaUsd)
if(MayaUsd_FOUND)
    message(STATUS "Building with MayaUsd.")
else()
    message(STATUS "MayaUsd not used to build.")
endif()

if(CMAKE_WANT_MATERIALX_BUILD AND MAYA_LIGHTAPI_VERSION LESS 2)
    set(CMAKE_WANT_MATERIALX_BUILD OFF)
    message(WARNING "Disabling MaterialX VP2 rendering: it is not supported by this version of Maya.")
endif()

if(TARGET hdMtlx)
    # MaterialX was built into USD. We need to know where to find MaterialX targets.
    find_package(MaterialX REQUIRED)
    if(TARGET MaterialXCore)
        message(STATUS "Found MaterialX")
    endif()
endif()

if(MAYA_APP_VERSION VERSION_GREATER 2024)
    # Look for Qt6 in the Maya devkit.
    # The Qt6 archive in the Maya devkit contains everything needed for the normal cmake find_package.
    set(CMAKE_PREFIX_PATH "${MAYA_DEVKIT_LOCATION}/Qt")
    set(WANT_QT_VERSION 6.5)
    find_package(Qt6 ${WANT_QT_VERSION} COMPONENTS Core Widgets QUIET)
    if (Qt6_FOUND)
        if (CODE_COVERAGE)
            set(BUILD_HDSB_PLUGIN FALSE)
            message(STATUS "Code coverage enabled, Hydra Scene Browser will not be built.")
        else()
            set(BUILD_HDSB_PLUGIN TRUE)
            message(STATUS "Found Qt ${Qt6_VERSION} in Maya devkit. Hydra Scene Browser will be built.")
        endif()
    else()
        message(WARNING "Could not find Qt ${WANT_QT_VERSION} in Maya devkit directory: ${MAYA_DEVKIT_LOCATION}. \
                        You must extract Qt.tar.gz. Hydra Scene Browser will not be built.")
    endif()
else()
    message(WARNING "Maya ${MAYA_APP_VERSION} does not contain Qt6 in its devkit. \
                    Hydra Scene Browser will not be built.")
endif()

#------------------------------------------------------------------------------
# compiler configuration
#------------------------------------------------------------------------------
include(cmake/compiler_config.cmake)

#------------------------------------------------------------------------------
# test
#------------------------------------------------------------------------------
if (BUILD_TESTS)
    include(cmake/googletest.cmake)
    include(cmake/test.cmake)
    fetch_googletest()
    enable_testing()
    add_test(
        NAME mayaHydra_resolveUsdLocation
        COMMAND ${CMAKE_COMMAND}
            -P "${CMAKE_SOURCE_DIR}/cmake/tests/testResolveUsdLocation.cmake"
    )
    add_test(
        NAME mayaHydra_disabledOnConditions
        COMMAND ${CMAKE_COMMAND}
            -P "${CMAKE_SOURCE_DIR}/cmake/tests/testDisabledOnConditions.cmake"
    )
    add_test(
        NAME mayaHydra_parseTestLabelGroups
        COMMAND ${CMAKE_COMMAND}
            -P "${CMAKE_SOURCE_DIR}/cmake/tests/testParseTestLabelGroups.cmake"
    )
    add_test(
        NAME mayaHydra_flowViewportTypedValueGuard
        COMMAND ${CMAKE_COMMAND}
            -P "${CMAKE_SOURCE_DIR}/cmake/tests/testFlowViewportTypedValueGuard.cmake"
    )
    add_subdirectory(test)
endif()

#------------------------------------------------------------------------------
# lib
#------------------------------------------------------------------------------
add_subdirectory(lib)

if(BUILD_HDSB_PLUGIN)
    add_subdirectory(lib/adskHydraSceneBrowser)
endif()

#------------------------------------------------------------------------------
# plugin
#------------------------------------------------------------------------------
if(BUILD_HDSB_PLUGIN)
    add_subdirectory(plugin/mayaHydraSceneBrowser)
    if (BUILD_TESTS)
        add_subdirectory(plugin/mayaHydraSceneBrowserTest)
    endif()
endif()

#------------------------------------------------------------------------------
# scripts
#------------------------------------------------------------------------------
add_subdirectory(scripts)

#------------------------------------------------------------------------------
# renderer descriptions
#------------------------------------------------------------------------------
if(MAYA_APP_VERSION VERSION_GREATER 2026)
    add_subdirectory(renderDesc)
endif()

#------------------------------------------------------------------------------
# install
#------------------------------------------------------------------------------
if (DEFINED MAYAHYDRA_TO_USD_RELATIVE_PATH)
    set(USD_INSTALL_LOCATION "${CMAKE_INSTALL_PREFIX}/${MAYAHYDRA_TO_USD_RELATIVE_PATH}")
else()
    set(USD_INSTALL_LOCATION ${PXR_USD_LOCATION})
endif()

#-----------------------------------------------------------------------------
# Maya module files
#-----------------------------------------------------------------------------
# USD python bindings - variable "PXR_USD_PYTHON_LOCATION" is used in mod files.
get_pxr_usd_python_module_location(PXR_USD_PYTHON_LOCATION)

if (IS_WINDOWS)
    configure_file("modules/mayaHydra_Win.mod.template" ${PROJECT_BINARY_DIR}/mayaHydra.mod)
else()
    configure_file("modules/mayaHydra.mod.template" ${PROJECT_BINARY_DIR}/mayaHydra.mod)
endif()

install(FILES ${PROJECT_BINARY_DIR}/mayaHydra.mod DESTINATION ${CMAKE_INSTALL_PREFIX})
