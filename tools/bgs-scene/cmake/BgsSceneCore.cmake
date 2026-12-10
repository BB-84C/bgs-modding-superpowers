include_guard(GLOBAL)
set(BGS_SCENE_CORE_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")

# Standalone asset/render tests can include this file and call
# bgs_scene_add_core(their_core_target), then link that target.
function(bgs_scene_native_settings target)
    if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "bgs-scene requires Windows x64 MSVC and the installed Windows SDK")
    endif()
    target_compile_features(${target} PUBLIC cxx_std_20)
    target_compile_definitions(${target} PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_options(${target} PRIVATE /utf-8 /W4 /permissive-)
    # Static CRT in every configuration. No compiler server (/MP or /Gm).
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET ${target} PROPERTY MSVC_DEBUG_INFORMATION_FORMAT "")
    get_target_property(kind ${target} TYPE)
    if(NOT kind STREQUAL "STATIC_LIBRARY")
        target_link_options(${target} PRIVATE /DEBUG:NONE /INCREMENTAL:NO)
    endif()
endfunction()

function(bgs_scene_add_core target)
    add_library(${target} STATIC
        "${BGS_SCENE_CORE_ROOT}/src/core/json.cpp"
        "${BGS_SCENE_CORE_ROOT}/src/core/core.cpp"
        "${BGS_SCENE_CORE_ROOT}/src/core/filesystem.cpp"
        "${BGS_SCENE_CORE_ROOT}/src/core/math.cpp"
        "${BGS_SCENE_CORE_ROOT}/src/lit_surface_contract.cpp")
    target_include_directories(${target} PUBLIC "${BGS_SCENE_CORE_ROOT}/include")
    target_link_libraries(${target} PUBLIC bcrypt)
    bgs_scene_native_settings(${target})
endfunction()
