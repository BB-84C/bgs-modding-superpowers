cmake_minimum_required(VERSION 3.27)
cmake_policy(SET CMP0091 NEW)
cmake_policy(SET CMP0141 NEW)
project(bgs_scene_starfield_mesh_tests LANGUAGES CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/BgsSceneCore.cmake")
bgs_scene_add_core(starfield_mesh_test_core)
add_library(starfield_mesh_under_test STATIC
    "${CMAKE_CURRENT_LIST_DIR}/../../src/starfield_mesh/mesh.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../src/starfield_mesh/geometry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../src/starfield_mesh/graph.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../src/starfield_mesh/membership.cpp")
target_link_libraries(starfield_mesh_under_test PUBLIC starfield_mesh_test_core)
target_include_directories(starfield_mesh_under_test PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}/../../include")
bgs_scene_native_settings(starfield_mesh_under_test)
add_executable(starfield_mesh_tests starfield_mesh_tests.cpp)
target_link_libraries(starfield_mesh_tests PRIVATE starfield_mesh_under_test)
target_include_directories(starfield_mesh_tests PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../../include")
bgs_scene_native_settings(starfield_mesh_tests)
add_executable(starfield_geometry_tests geometry_tests.cpp)
target_link_libraries(starfield_geometry_tests PRIVATE starfield_mesh_under_test)
target_include_directories(starfield_geometry_tests PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../../include")
bgs_scene_native_settings(starfield_geometry_tests)

enable_testing()
add_executable(bgs_scene_starfield_graph_tests graph_tests.cpp)
target_link_libraries(bgs_scene_starfield_graph_tests PRIVATE starfield_mesh_under_test)
bgs_scene_native_settings(bgs_scene_starfield_graph_tests)
add_executable(bgs_scene_starfield_membership_tests membership_tests.cpp)
target_link_libraries(bgs_scene_starfield_membership_tests PRIVATE starfield_mesh_under_test)
bgs_scene_native_settings(bgs_scene_starfield_membership_tests)
add_executable(bgs_scene_starfield_diagnostic_geometry_tests diagnostic_geometry_tests.cpp)
target_link_libraries(bgs_scene_starfield_diagnostic_geometry_tests PRIVATE starfield_mesh_under_test)
bgs_scene_native_settings(bgs_scene_starfield_diagnostic_geometry_tests)
foreach(target bgs_scene_starfield_graph_tests bgs_scene_starfield_membership_tests bgs_scene_starfield_diagnostic_geometry_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
    add_test(NAME ${target} COMMAND ${target})
endforeach()
add_executable(bgs_scene_shading_mesh_tests shading_mesh_tests.cpp)
target_link_libraries(bgs_scene_shading_mesh_tests PRIVATE starfield_mesh_under_test)
bgs_scene_native_settings(bgs_scene_shading_mesh_tests)
set_target_properties(bgs_scene_shading_mesh_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
add_test(NAME bgs_scene_shading_mesh_tests COMMAND bgs_scene_shading_mesh_tests)
