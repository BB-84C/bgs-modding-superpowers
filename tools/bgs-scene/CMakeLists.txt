cmake_minimum_required(VERSION 3.27)
cmake_policy(SET CMP0091 NEW)
cmake_policy(SET CMP0141 NEW)
project(bgs_scene VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_EXTENSIONS OFF)
include(cmake/BgsSceneCore.cmake)
bgs_scene_add_core(bgs_scene_core)
# Managed Godot process leaf: CPU core only, no legacy renderer/WARP linkage.
# DXGI and D3D12 entry points are resolved from System32 at runtime with owner pins.
add_executable(bgs-scene-worker-native
    src/managed/main.cpp src/managed/arguments.cpp src/managed/io.cpp
    src/managed/environment.cpp src/managed/device.cpp src/managed/child.cpp
    include/bgs_scene/managed_native.hpp src/managed/internal.hpp
    src/managed/post_create.hpp src/managed/launch_support.hpp
    src/managed/child_launch.hpp src/managed/private_desktop.hpp)
target_link_libraries(bgs-scene-worker-native PRIVATE bgs_scene_core user32 userenv shell32 ole32 dxguid uuid)
target_compile_definitions(bgs-scene-worker-native PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
bgs_scene_native_settings(bgs-scene-worker-native)
add_library(bgs_scene_instances STATIC src/assets/instances.cpp)
target_link_libraries(bgs_scene_instances PUBLIC bgs_scene_core)
bgs_scene_native_settings(bgs_scene_instances)
add_library(bgs_scene_assets STATIC
    src/assets/asset.cpp src/assets/nif.cpp src/assets/classic.cpp src/assets/material.cpp src/assets/dds.cpp)
target_link_libraries(bgs_scene_assets PUBLIC bgs_scene_core)
bgs_scene_native_settings(bgs_scene_assets)
# Explicit CPU-only Skyrim terrain evidence leaf; not linked to the legacy renderer.
add_executable(bgs-scene-terrain src/cli/terrain_main.cpp)
target_link_libraries(bgs-scene-terrain PRIVATE bgs_scene_assets)
bgs_scene_native_settings(bgs-scene-terrain)
add_library(bgs_scene_starfield_material STATIC
    src/starfield_material/container.cpp src/starfield_material/typed.cpp
    src/starfield_material/empty_controller.cpp
    src/starfield_material/projection.cpp src/starfield_material/material.cpp src/starfield_material/base_map.cpp
    src/starfield_material/directory_metadata.cpp src/starfield_material/lit_surface.cpp)
target_link_libraries(bgs_scene_starfield_material PUBLIC bgs_scene_core)
bgs_scene_native_settings(bgs_scene_starfield_material)
add_library(bgs_scene_starfield_mesh STATIC src/starfield_mesh/mesh.cpp src/starfield_mesh/geometry.cpp
    src/starfield_mesh/graph.cpp src/starfield_mesh/membership.cpp)
target_link_libraries(bgs_scene_starfield_mesh PUBLIC bgs_scene_core)
bgs_scene_native_settings(bgs_scene_starfield_mesh)
add_library(bgs_scene_diagnostic_scene STATIC src/assets/diagnostic_scene.cpp)
target_link_libraries(bgs_scene_diagnostic_scene PUBLIC
    bgs_scene_core bgs_scene_assets bgs_scene_starfield_mesh bgs_scene_instances)
bgs_scene_native_settings(bgs_scene_diagnostic_scene)
add_library(bgs_scene_starfield_preview STATIC src/assets/starfield.cpp)
target_link_libraries(bgs_scene_starfield_preview PUBLIC
    bgs_scene_assets bgs_scene_starfield_material bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_starfield_preview)
add_library(bgs_scene_lit_object_limits STATIC src/assets/lit_object_limits.cpp)
target_link_libraries(bgs_scene_lit_object_limits PUBLIC bgs_scene_core)
bgs_scene_native_settings(bgs_scene_lit_object_limits)
add_library(bgs_scene_starfield_lit_preview STATIC src/assets/starfield_lit.cpp
    src/assets/lit_assembly_internal.cpp src/assets/starfield_lit_object.cpp)
target_link_libraries(bgs_scene_starfield_lit_preview PUBLIC
    bgs_scene_assets bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_starfield_lit_preview)
add_library(bgs_scene_lit_scene_request STATIC src/assets/lit_scene_request.cpp)
target_link_libraries(bgs_scene_lit_scene_request PUBLIC
    bgs_scene_core bgs_scene_instances bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_lit_scene_request)
add_library(bgs_scene_lit_scene STATIC src/assets/lit_scene.cpp
    src/assets/lit_scene_views.cpp src/assets/lit_scene_json.cpp src/export/lit_export_view.cpp
    src/export/non_starfield_scene.cpp)
target_link_libraries(bgs_scene_lit_scene PUBLIC
    bgs_scene_starfield_lit_preview bgs_scene_lit_scene_request bgs_scene_instances)
bgs_scene_native_settings(bgs_scene_lit_scene)
# G2A is a CPU-only leaf. Do not link the aggregate CLI or bgs_scene_render here.
add_library(bgs_scene_export STATIC src/export/scene_package.cpp src/export/missing_assets.cpp)
target_link_libraries(bgs_scene_export PUBLIC bgs_scene_lit_scene)
bgs_scene_native_settings(bgs_scene_export)
add_executable(bgs-scene-export src/cli/export_scene_main.cpp)
target_link_libraries(bgs-scene-export PRIVATE bgs_scene_export)
bgs_scene_native_settings(bgs-scene-export)
add_library(bgs_scene_render STATIC src/render/renderer.cpp src/render/png.cpp src/render/audit.cpp)
target_link_libraries(bgs_scene_render PUBLIC bgs_scene_core
    d3d11 dxgi d3dcompiler windowscodecs ole32 psapi user32)
bgs_scene_native_settings(bgs_scene_render)
add_executable(bgs-scene src/cli/main.cpp)
target_link_libraries(bgs-scene PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview bgs_scene_instances bgs_scene_diagnostic_scene
    bgs_scene_starfield_lit_preview bgs_scene_lit_scene)
bgs_scene_native_settings(bgs-scene)

option(BGS_SCENE_BUILD_TESTS "Build native core, asset and renderer mechanism tests" ON)
option(BGS_SCENE_BUILD_FO4_CSG "Build the standalone FO4 CSG range reader (requires zlib)" OFF)
option(BGS_SCENE_BUILD_STARFIELD_BTD "Build the standalone Starfield BTDB cell reader (requires zlib)" OFF)
set(BGS_SCENE_ZLIB_ROOT "" CACHE PATH "Optional zlib prefix (headers and library from the same install) for the BTDB/CSG targets")
if(BGS_SCENE_BUILD_FO4_CSG OR BGS_SCENE_BUILD_STARFIELD_BTD)
    # FindZLIB happily accepts a header-only match (a zlib.h from a toolchain that
    # ships no import library) and then fails on ZLIB_LIBRARY. Prefer explicit
    # prefixes: the cache variable, then a conda/venv prefix from the environment,
    # then the default search. Header and library must come from the same prefix.
    set(_bgs_zlib_hints "")
    if(BGS_SCENE_ZLIB_ROOT)
        list(APPEND _bgs_zlib_hints "${BGS_SCENE_ZLIB_ROOT}")
    endif()
    foreach(_bgs_env IN ITEMS CONDA_PREFIX CONDA_PREFIX_1 VIRTUAL_ENV)
        if(DEFINED ENV{${_bgs_env}} AND NOT "$ENV{${_bgs_env}}" STREQUAL "")
            list(APPEND _bgs_zlib_hints "$ENV{${_bgs_env}}" "$ENV{${_bgs_env}}/Library")
        endif()
    endforeach()
    if(_bgs_zlib_hints)
        # ZLIB_ROOT is the variable FindZLIB honours; try each hint on its own so
        # a partial header-only match cannot shadow a complete install.
        foreach(_bgs_hint IN LISTS _bgs_zlib_hints)
            if(ZLIB_FOUND)
                break()
            endif()
            unset(ZLIB_INCLUDE_DIR CACHE)
            unset(ZLIB_LIBRARY CACHE)
            unset(ZLIB_LIBRARY_RELEASE CACHE)
            unset(ZLIB_LIBRARY_DEBUG CACHE)
            set(ZLIB_ROOT "${_bgs_hint}")
            find_package(ZLIB 1.2.9 QUIET)
            if(ZLIB_FOUND)
                message(STATUS "bgs-scene: zlib ${ZLIB_VERSION_STRING} from ${ZLIB_ROOT} (${ZLIB_LIBRARY})")
            endif()
        endforeach()
        unset(ZLIB_ROOT)
    endif()
    if(NOT ZLIB_FOUND)
        unset(ZLIB_INCLUDE_DIR CACHE)
        unset(ZLIB_LIBRARY CACHE)
        unset(ZLIB_LIBRARY_RELEASE CACHE)
        unset(ZLIB_LIBRARY_DEBUG CACHE)
        find_package(ZLIB 1.2.9 QUIET)
        if(ZLIB_FOUND)
            message(STATUS "bgs-scene: zlib ${ZLIB_VERSION_STRING} at ${ZLIB_LIBRARY}")
        endif()
    endif()
    if(NOT ZLIB_FOUND)
        message(FATAL_ERROR
            "bgs-scene: the BTDB/CSG targets need an x64 zlib (>= 1.2.9) with BOTH headers and an import library from the same install. "
            "A header-only match is rejected. Reconfigure with one of:\n"
            "  -DZLIB_ROOT=<zlib-prefix>            (e.g. <conda-root>\\Library on a conda install)\n"
            "  -DBGS_SCENE_ZLIB_ROOT=<zlib-prefix>\n"
            "  -DCMAKE_PREFIX_PATH=<zlib-prefix>\n"
            "or activate the environment that provides it (CONDA_PREFIX / VIRTUAL_ENV is used as a hint automatically). "
            "Set BGS_SCENE_BUILD_STARFIELD_BTD/BGS_SCENE_BUILD_FO4_CSG=OFF to build without zlib.")
    endif()
endif()
if(BGS_SCENE_BUILD_STARFIELD_BTD)
    add_library(bgs_scene_starfield_btd STATIC src/assets/starfield_btd.cpp)
    target_link_libraries(bgs_scene_starfield_btd PUBLIC bgs_scene_core PRIVATE ZLIB::ZLIB)
    bgs_scene_native_settings(bgs_scene_starfield_btd)
    add_executable(bgs-scene-btd src/cli/starfield_btd_main.cpp)
    target_link_libraries(bgs-scene-btd PRIVATE bgs_scene_starfield_btd)
    bgs_scene_native_settings(bgs-scene-btd)
endif()
if(BGS_SCENE_BUILD_FO4_CSG)
    add_library(bgs_scene_fo4_csg STATIC src/assets/fo4_csg.cpp src/assets/fo4_precombined.cpp)
    target_link_libraries(bgs_scene_fo4_csg PUBLIC bgs_scene_core PRIVATE bgs_scene_assets ZLIB::ZLIB)
    bgs_scene_native_settings(bgs_scene_fo4_csg)
    add_executable(bgs-scene-csg src/cli/fo4_csg_main.cpp)
    target_link_libraries(bgs-scene-csg PRIVATE bgs_scene_fo4_csg)
    bgs_scene_native_settings(bgs-scene-csg)
endif()
if(BGS_SCENE_BUILD_TESTS)
    enable_testing()
    add_executable(bgs_scene_missing_assets_tests tests/assets/missing_assets_tests.cpp)
    target_link_libraries(bgs_scene_missing_assets_tests PRIVATE bgs_scene_export)
    bgs_scene_native_settings(bgs_scene_missing_assets_tests)
    add_test(NAME bgs_scene_missing_assets_tests COMMAND bgs_scene_missing_assets_tests)
    add_executable(bgs_scene_non_starfield_export_tests tests/assets/non_starfield_export_tests.cpp)
    target_link_libraries(bgs_scene_non_starfield_export_tests PRIVATE bgs_scene_lit_scene)
    bgs_scene_native_settings(bgs_scene_non_starfield_export_tests)
    add_test(NAME bgs_scene_non_starfield_export_tests COMMAND bgs_scene_non_starfield_export_tests)
    if(BGS_SCENE_BUILD_STARFIELD_BTD)
        add_executable(bgs_scene_starfield_btd_tests tests/assets/starfield_btd_tests.cpp)
        target_link_libraries(bgs_scene_starfield_btd_tests PRIVATE bgs_scene_starfield_btd ZLIB::ZLIB)
        bgs_scene_native_settings(bgs_scene_starfield_btd_tests)
        add_test(NAME bgs_scene_starfield_btd_tests COMMAND bgs_scene_starfield_btd_tests)
    endif()
    if(BGS_SCENE_BUILD_FO4_CSG)
        add_executable(bgs_scene_fo4_csg_tests tests/assets/fo4_csg_tests.cpp)
        target_link_libraries(bgs_scene_fo4_csg_tests PRIVATE bgs_scene_fo4_csg ZLIB::ZLIB)
        bgs_scene_native_settings(bgs_scene_fo4_csg_tests)
        add_test(NAME bgs_scene_fo4_csg_tests COMMAND bgs_scene_fo4_csg_tests)
    endif()
    add_executable(bgs_scene_skyrim_terrain_tests tests/assets/skyrim_terrain_tests.cpp)
    target_link_libraries(bgs_scene_skyrim_terrain_tests PRIVATE bgs_scene_assets)
    bgs_scene_native_settings(bgs_scene_skyrim_terrain_tests)
    add_test(NAME bgs_scene_skyrim_terrain_tests COMMAND bgs_scene_skyrim_terrain_tests)
    add_executable(bgs_scene_fo4_terrain_tests tests/assets/fo4_terrain_tests.cpp)
    target_link_libraries(bgs_scene_fo4_terrain_tests PRIVATE bgs_scene_assets)
    bgs_scene_native_settings(bgs_scene_fo4_terrain_tests)
    add_test(NAME bgs_scene_fo4_terrain_tests COMMAND bgs_scene_fo4_terrain_tests)
    add_executable(bgs_scene_fo4_object_lod_tests tests/assets/fo4_object_lod_tests.cpp)
    target_link_libraries(bgs_scene_fo4_object_lod_tests PRIVATE bgs_scene_assets)
    bgs_scene_native_settings(bgs_scene_fo4_object_lod_tests)
    add_test(NAME bgs_scene_fo4_object_lod_tests COMMAND bgs_scene_fo4_object_lod_tests)
    if(WIN32)
        # Explicit managed CPU targets. Tests OFF adds no dependency to product.
        add_executable(bgs-scene-managed-arguments-tests
            tests/managed/native/arguments_tests.cpp src/managed/arguments.cpp src/managed/io.cpp
            include/bgs_scene/managed_native.hpp src/managed/internal.hpp)
        target_link_libraries(bgs-scene-managed-arguments-tests PRIVATE bgs_scene_core user32 shell32)
        bgs_scene_native_settings(bgs-scene-managed-arguments-tests)
        add_test(NAME bgs-scene-managed-arguments-tests COMMAND bgs-scene-managed-arguments-tests)

        add_executable(bgs-scene-managed-launch-support-tests
            tests/managed/native/launch_support_tests.cpp
            src/managed/post_create.hpp src/managed/launch_support.hpp)
        target_include_directories(bgs-scene-managed-launch-support-tests PRIVATE src/managed)
        target_link_libraries(bgs-scene-managed-launch-support-tests PRIVATE bgs_scene_core)
        bgs_scene_native_settings(bgs-scene-managed-launch-support-tests)
        add_test(NAME bgs-scene-managed-launch-support-tests COMMAND bgs-scene-managed-launch-support-tests)

        # No device.cpp, child.cpp, main.cpp or graphics import library. The
        # actual CPU spawn/private-desktop code is shared through private headers.
        # Never register this process fixture in CTest: MAIN supplies permission,
        # owned paths and the externally retained Job explicitly.
        add_executable(bgs-scene-managed-environment-tests
            tests/managed/native/environment_tests.cpp
            src/managed/arguments.cpp src/managed/io.cpp src/managed/environment.cpp
            include/bgs_scene/managed_native.hpp src/managed/internal.hpp
            src/managed/post_create.hpp src/managed/launch_support.hpp
            src/managed/child_launch.hpp src/managed/private_desktop.hpp)
        target_include_directories(bgs-scene-managed-environment-tests PRIVATE src/managed)
        target_link_libraries(bgs-scene-managed-environment-tests PRIVATE bgs_scene_core user32 userenv shell32 ole32 uuid)
        target_compile_definitions(bgs-scene-managed-environment-tests PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
        bgs_scene_native_settings(bgs-scene-managed-environment-tests)
    endif()
    add_executable(bgs_scene_core_tests tests/core/core_tests.cpp)
    target_link_libraries(bgs_scene_core_tests PRIVATE bgs_scene_core)
    bgs_scene_native_settings(bgs_scene_core_tests)
    add_subdirectory(tests/integration)
    # A: retain the existing typed-double boundary; never pull the real mesh,
    # material or DDS parsers into this assembly-only executable.
    add_executable(bgs_scene_lit_export_retention_tests
        tests/assets/lit_export_retention_tests.cpp tests/integration/lit_assembly_support.cpp
        src/assets/starfield_lit.cpp src/assets/lit_assembly_internal.cpp
        src/assets/starfield_lit_object.cpp src/assets/lit_scene.cpp
        src/assets/lit_scene_views.cpp src/assets/lit_scene_json.cpp src/export/lit_export_view.cpp)
    target_compile_definitions(bgs_scene_lit_export_retention_tests PRIVATE asset_to_json=lit_assembly_base_json_double)
    target_link_libraries(bgs_scene_lit_export_retention_tests PRIVATE
        bgs_scene_core bgs_scene_instances bgs_scene_lit_scene_request bgs_scene_lit_object_limits)
    bgs_scene_native_settings(bgs_scene_lit_export_retention_tests)
    add_test(NAME bgs_scene_lit_export_retention_tests COMMAND bgs_scene_lit_export_retention_tests)
    # A follow-up: real wire/parser plus the separate-TU allocation observer;
    # do not mix with the assembly test's typed parser doubles above.
    add_executable(bgs_scene_export_mesh_admission_tests
        tests/starfield_mesh/export_admission_tests.cpp tests/instances/allocation_probe.cpp)
    target_link_libraries(bgs_scene_export_mesh_admission_tests PRIVATE bgs_scene_starfield_mesh bgs_scene_core)
    bgs_scene_native_settings(bgs_scene_export_mesh_admission_tests)
    set_property(TARGET bgs_scene_export_mesh_admission_tests PROPERTY INTERPROCEDURAL_OPTIMIZATION FALSE)
    target_compile_options(bgs_scene_export_mesh_admission_tests PRIVATE /GL-)
    set_target_properties(bgs_scene_export_mesh_admission_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
    add_test(NAME bgs_scene_export_mesh_admission_tests COMMAND bgs_scene_export_mesh_admission_tests)
    # B: hand-built scene ownership, REAL DDS codec and filesystem publication.
    # Compile the actual exporter TU with observation/counterfactual hooks only
    # in this executable. No parser doubles; the product library has no hooks.
    add_executable(bgs_scene_scene_package_tests tests/assets/scene_package_tests.cpp src/export/scene_package.cpp)
    target_compile_definitions(bgs_scene_scene_package_tests PRIVATE BGS_SCENE_PACKAGE_TEST_HOOKS=1)
    target_link_libraries(bgs_scene_scene_package_tests PRIVATE bgs_scene_lit_scene)
    bgs_scene_native_settings(bgs_scene_scene_package_tests)
    set(BGS_SCENE_TEST_WORK_ROOT "" CACHE PATH "Existing owned test directory (required for CTest registration)")
    if(BGS_SCENE_TEST_WORK_ROOT)
        add_test(NAME bgs_scene_core COMMAND bgs_scene_core_tests --work-root "${BGS_SCENE_TEST_WORK_ROOT}")
        add_test(NAME bgs_scene_scene_package_tests COMMAND bgs_scene_scene_package_tests --work-root "${BGS_SCENE_TEST_WORK_ROOT}")
    endif()
endif()
