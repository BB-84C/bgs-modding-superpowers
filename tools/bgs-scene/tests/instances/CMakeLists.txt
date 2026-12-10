cmake_minimum_required(VERSION 3.27)
cmake_policy(SET CMP0091 NEW)
cmake_policy(SET CMP0141 NEW)
project(bgs_scene_instance_tests LANGUAGES CXX)
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/BgsSceneCore.cmake")
bgs_scene_add_core(instance_test_core)
# A private, complete alternate implementation can be selected for behavioral
# counterfactuals. The public implementation is never modified by those runs.
set(BGS_INSTANCES_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../../src/assets/instances.cpp"
    CACHE FILEPATH "Instance implementation under test")
add_library(instances_under_test STATIC "${BGS_INSTANCES_SOURCE}")
target_include_directories(instances_under_test PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(instances_under_test PUBLIC instance_test_core)
bgs_scene_native_settings(instances_under_test)
add_executable(instance_tests instance_tests.cpp allocation_probe.cpp)
target_link_libraries(instance_tests PRIVATE instances_under_test)
bgs_scene_native_settings(instance_tests)
# Release vector operations stay optimized. Keep replacement allocation and its
# atomic observer separate from the caller; do not let whole-program analysis
# fold away the test's measurement seam.
set_property(TARGET instances_under_test instance_tests PROPERTY INTERPROCEDURAL_OPTIMIZATION FALSE)
target_compile_options(instance_tests PRIVATE /GL-)
enable_testing()
add_test(NAME instances COMMAND instance_tests)
