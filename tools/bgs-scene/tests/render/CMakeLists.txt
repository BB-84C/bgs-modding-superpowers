cmake_minimum_required(VERSION 3.24)
project(bgs_scene_render_tests LANGUAGES CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/BgsSceneCore.cmake")
bgs_scene_add_core(render_test_core)
option(BGS_RENDER_COUNTERFACTUAL "Test-only empty-frame counterfactual" OFF)
if(BGS_RENDER_COUNTERFACTUAL)
    set(renderer_sources counterfactual.cpp)
else()
    set(renderer_sources ../../src/render/renderer.cpp ../../src/render/png.cpp ../../src/render/audit.cpp)
endif()
add_executable(render_tests render_tests.cpp ${renderer_sources})
target_link_libraries(render_tests PRIVATE render_test_core d3d11 dxgi d3dcompiler windowscodecs ole32 psapi user32)
bgs_scene_native_settings(render_tests)

if(NOT BGS_RENDER_COUNTERFACTUAL)
    # The lit renderer remains an additive entrypoint in renderer.cpp. No new
    # library or guessed private helper TU is introduced here.
    add_executable(bgs_scene_lit_render_tests lit_render_tests.cpp ${renderer_sources}
        ../../src/assets/dds.cpp)
    target_link_libraries(bgs_scene_lit_render_tests PRIVATE render_test_core
        d3d11 dxgi d3dcompiler windowscodecs ole32 psapi user32)
    bgs_scene_native_settings(bgs_scene_lit_render_tests)
    set_target_properties(bgs_scene_lit_render_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
    # Direct-only: one positional NEW_OWNED_DIRECTORY, no implicit shared root.
    add_executable(bgs_scene_lit_object_render_tests lit_object_render_tests.cpp ${renderer_sources}
        ../../src/assets/dds.cpp)
    target_link_libraries(bgs_scene_lit_object_render_tests PRIVATE render_test_core
        d3d11 dxgi d3dcompiler windowscodecs ole32 psapi user32)
    bgs_scene_native_settings(bgs_scene_lit_object_render_tests)
    set_target_properties(bgs_scene_lit_object_render_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
    add_executable(bgs_scene_lit_draw_render_tests lit_draw_render_tests.cpp ${renderer_sources}
        ../../src/assets/dds.cpp)
    target_link_libraries(bgs_scene_lit_draw_render_tests PRIVATE render_test_core
        d3d11 dxgi d3dcompiler windowscodecs ole32 psapi user32)
    bgs_scene_native_settings(bgs_scene_lit_draw_render_tests)
    set_target_properties(bgs_scene_lit_draw_render_tests PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endif()
