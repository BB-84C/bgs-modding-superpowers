cmake_minimum_required(VERSION 3.24)
cmake_policy(SET CMP0091 NEW)
project(bgs_scene_starfield_material_tests LANGUAGES CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/BgsSceneCore.cmake")
bgs_scene_add_core(starfield_material_test_core)
set(material_sources ../../src/starfield_material/container.cpp ../../src/starfield_material/typed.cpp
    ../../src/starfield_material/empty_controller.cpp
    ../../src/starfield_material/projection.cpp ../../src/starfield_material/material.cpp
    ../../src/starfield_material/base_map.cpp ../../src/starfield_material/directory_metadata.cpp)
add_library(starfield_material_under_test STATIC ${material_sources})
target_link_libraries(starfield_material_under_test PUBLIC starfield_material_test_core)
bgs_scene_native_settings(starfield_material_under_test)
add_executable(starfield_material_tests material_tests.cpp)
target_link_libraries(starfield_material_tests PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_material_tests)
add_executable(starfield_material_driver driver.cpp)
target_link_libraries(starfield_material_driver PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_material_driver)
# Counterfactual is an isolated test-only stub, never replaces product sources.
add_executable(starfield_material_red public_contract_test.cpp red_stub.cpp)
target_link_libraries(starfield_material_red PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_material_red)
add_executable(starfield_material_green public_contract_test.cpp)
target_link_libraries(starfield_material_green PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_material_green)
enable_testing()
add_test(NAME starfield_material COMMAND starfield_material_tests)
add_test(NAME starfield_material_public COMMAND starfield_material_green)
add_executable(starfield_base_map_tests base_map_tests.cpp)
target_link_libraries(starfield_base_map_tests PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_base_map_tests)
add_executable(starfield_base_map_green base_map_public_test.cpp)
target_link_libraries(starfield_base_map_green PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_base_map_green)
add_executable(starfield_base_map_red base_map_public_test.cpp base_map_red_stub.cpp)
target_link_libraries(starfield_base_map_red PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_base_map_red)
add_executable(starfield_base_map_driver base_map_driver.cpp)
target_link_libraries(starfield_base_map_driver PRIVATE starfield_material_under_test)
bgs_scene_native_settings(starfield_base_map_driver)
add_test(NAME starfield_base_map COMMAND starfield_base_map_tests)
add_test(NAME starfield_base_map_public COMMAND starfield_base_map_green)
add_executable(bgs_scene_directory_metadata_tests directory_metadata_tests.cpp)
target_link_libraries(bgs_scene_directory_metadata_tests PRIVATE starfield_material_under_test)
bgs_scene_native_settings(bgs_scene_directory_metadata_tests)
set_target_properties(bgs_scene_directory_metadata_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
add_test(NAME bgs_scene_directory_metadata_tests COMMAND bgs_scene_directory_metadata_tests)
add_executable(bgs_scene_lit_material_tests lit_material_tests.cpp)
target_link_libraries(bgs_scene_lit_material_tests PRIVATE starfield_material_under_test)
bgs_scene_native_settings(bgs_scene_lit_material_tests)
set_target_properties(bgs_scene_lit_material_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
add_test(NAME bgs_scene_lit_material_tests COMMAND bgs_scene_lit_material_tests)
add_executable(bgs_scene_object_lit_material_tests object_lit_material_tests.cpp)
target_link_libraries(bgs_scene_object_lit_material_tests PRIVATE starfield_material_under_test)
bgs_scene_native_settings(bgs_scene_object_lit_material_tests)
set_target_properties(bgs_scene_object_lit_material_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
add_test(NAME bgs_scene_object_lit_material_tests COMMAND bgs_scene_object_lit_material_tests)

# This codec is internal to the material library; do not link a test-only parser.
add_executable(bgs_scene_empty_controller_tests empty_controller_tests.cpp)
target_link_libraries(bgs_scene_empty_controller_tests PRIVATE starfield_material_under_test)
bgs_scene_native_settings(bgs_scene_empty_controller_tests)
set_target_properties(bgs_scene_empty_controller_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
add_test(NAME bgs_scene_empty_controller_tests COMMAND bgs_scene_empty_controller_tests)
