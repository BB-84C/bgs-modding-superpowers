# Reuse the owning lanes' test drivers without editing their build surfaces.
add_executable(bgs_scene_asset_tests ../assets/asset_tests.cpp)
target_link_libraries(bgs_scene_asset_tests PRIVATE bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_asset_tests)
if(BGS_SCENE_TEST_WORK_ROOT)
    add_test(NAME bgs_scene_fo4_authored_glass_tests COMMAND bgs_scene_asset_tests
        "${BGS_SCENE_TEST_WORK_ROOT}/fo4-authored-glass" --case authored-glass)
    add_test(NAME bgs_scene_fo4_authored_palette_tests COMMAND bgs_scene_asset_tests
        "${BGS_SCENE_TEST_WORK_ROOT}/fo4-authored-palette" --case authored-palette)
    # Run the whole synthetic driver as well as the focused material cases.
    add_test(NAME bgs_scene_asset_regression_tests COMMAND bgs_scene_asset_tests
        "${BGS_SCENE_TEST_WORK_ROOT}/assets-synthetic")
endif()
add_executable(bgs_scene_render_tests ../render/render_tests.cpp)
target_link_libraries(bgs_scene_render_tests PRIVATE bgs_scene_render)
bgs_scene_native_settings(bgs_scene_render_tests)
add_executable(bgs_scene_classic_asset_tests ../assets/classic_asset_tests.cpp)
target_link_libraries(bgs_scene_classic_asset_tests PRIVATE bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_classic_asset_tests)
add_test(NAME bgs_scene_classic_asset_tests COMMAND bgs_scene_classic_asset_tests)

# Keep these target identities/output directories explicit: the standalone lane
# projects are not subprojects and must not create a second core/library copy.
add_executable(bgs_scene_starfield_material_tests ../starfield_material/material_tests.cpp)
target_link_libraries(bgs_scene_starfield_material_tests PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_starfield_material_tests)
add_executable(bgs_scene_starfield_material_contract ../starfield_material/public_contract_test.cpp)
target_link_libraries(bgs_scene_starfield_material_contract PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_starfield_material_contract)
add_executable(bgs_scene_directory_metadata_tests ../starfield_material/directory_metadata_tests.cpp)
target_link_libraries(bgs_scene_directory_metadata_tests PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_directory_metadata_tests)
set_target_properties(bgs_scene_directory_metadata_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
add_test(NAME bgs_scene_directory_metadata_tests COMMAND bgs_scene_directory_metadata_tests)

# Same real internal codec as the standalone material project, no parser double.
add_executable(bgs_scene_empty_controller_tests ../starfield_material/empty_controller_tests.cpp)
target_link_libraries(bgs_scene_empty_controller_tests PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_empty_controller_tests)
set_target_properties(bgs_scene_empty_controller_tests PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
add_test(NAME bgs_scene_empty_controller_tests COMMAND bgs_scene_empty_controller_tests)
add_executable(bgs_scene_starfield_mesh_tests ../starfield_mesh/starfield_mesh_tests.cpp)
target_link_libraries(bgs_scene_starfield_mesh_tests PRIVATE bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_starfield_mesh_tests)
foreach(target bgs_scene_starfield_material_tests bgs_scene_starfield_material_contract bgs_scene_starfield_mesh_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()

# Pure-memory graph/adapter tests and the real CLI parser/wmain wiring seam.
# They require no work-root argument and are distinct from assembler doubles.
add_executable(bgs_scene_starfield_graph_tests ../starfield_mesh/graph_tests.cpp)
target_link_libraries(bgs_scene_starfield_graph_tests PRIVATE bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_starfield_graph_tests)
add_executable(bgs_scene_starfield_membership_tests ../starfield_mesh/membership_tests.cpp)
target_link_libraries(bgs_scene_starfield_membership_tests PRIVATE bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_starfield_membership_tests)
add_executable(bgs_scene_membership_cli_tests membership_cli_tests.cpp)
target_link_libraries(bgs_scene_membership_cli_tests PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview bgs_scene_instances bgs_scene_diagnostic_scene)
bgs_scene_native_settings(bgs_scene_membership_cli_tests)
foreach(target bgs_scene_starfield_graph_tests bgs_scene_starfield_membership_tests bgs_scene_membership_cli_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
    add_test(NAME ${target} COMMAND ${target})
endforeach()

# Frozen instance core and direct inclusion of the real CLI parser/wiring.
# These targets are built only after the controller accepts the core lane.
add_executable(bgs_scene_instances_tests ../instances/instance_tests.cpp ../instances/allocation_probe.cpp)
target_link_libraries(bgs_scene_instances_tests PRIVATE bgs_scene_instances)
bgs_scene_native_settings(bgs_scene_instances_tests)
# Release stays optimized. Only the test executable disables whole-program
# folding across the noinline atomic observer translation unit. Do not change
# bgs_scene_instances or any other product target's optimization policy.
set_property(TARGET bgs_scene_instances_tests PROPERTY INTERPROCEDURAL_OPTIMIZATION FALSE)
target_compile_options(bgs_scene_instances_tests PRIVATE /GL-)
add_executable(bgs_scene_instances_cli_tests instances_cli_tests.cpp)
target_link_libraries(bgs_scene_instances_cli_tests PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview bgs_scene_instances bgs_scene_diagnostic_scene)
bgs_scene_native_settings(bgs_scene_instances_cli_tests)
foreach(target bgs_scene_instances_tests bgs_scene_instances_cli_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()

# Diagnostic scene tests share the existing parser and span renderer, but do not
# change the older typed assembler-double target's isolated dependency graph.
add_executable(bgs_scene_starfield_diagnostic_geometry_tests ../starfield_mesh/diagnostic_geometry_tests.cpp)
target_link_libraries(bgs_scene_starfield_diagnostic_geometry_tests PRIVATE bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_starfield_diagnostic_geometry_tests)
add_executable(bgs_scene_diagnostic_scene_tests ../diagnostic_scene/diagnostic_scene_tests.cpp)
target_link_libraries(bgs_scene_diagnostic_scene_tests PRIVATE bgs_scene_diagnostic_scene)
bgs_scene_native_settings(bgs_scene_diagnostic_scene_tests)
add_executable(bgs_scene_surface_span_tests ../render/surface_span_tests.cpp)
target_link_libraries(bgs_scene_surface_span_tests PRIVATE bgs_scene_render bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_surface_span_tests)
add_executable(bgs_scene_diagnostic_scene_cli_tests diagnostic_scene_cli_tests.cpp)
target_link_libraries(bgs_scene_diagnostic_scene_cli_tests PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview bgs_scene_instances bgs_scene_diagnostic_scene)
bgs_scene_native_settings(bgs_scene_diagnostic_scene_cli_tests)
foreach(target bgs_scene_starfield_diagnostic_geometry_tests bgs_scene_diagnostic_scene_tests
    bgs_scene_surface_span_tests bgs_scene_diagnostic_scene_cli_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()
foreach(target bgs_scene_starfield_diagnostic_geometry_tests bgs_scene_diagnostic_scene_tests bgs_scene_diagnostic_scene_cli_tests)
    add_test(NAME ${target} COMMAND ${target})
endforeach()
# bgs_scene_surface_span_tests has a positional new-owned-directory argument;
# its direct invocation is documented alongside the other native test entries.

add_executable(bgs_scene_starfield_base_map_tests ../starfield_material/base_map_tests.cpp)
target_link_libraries(bgs_scene_starfield_base_map_tests PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_starfield_base_map_tests)
add_executable(bgs_scene_starfield_base_map_contract ../starfield_material/base_map_public_test.cpp)
target_link_libraries(bgs_scene_starfield_base_map_contract PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_starfield_base_map_contract)
add_executable(bgs_scene_starfield_geometry_tests ../starfield_mesh/geometry_tests.cpp)
target_link_libraries(bgs_scene_starfield_geometry_tests PRIVATE bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_starfield_geometry_tests)
add_executable(bgs_scene_dds_tests ../assets/dds_tests.cpp)
target_link_libraries(bgs_scene_dds_tests PRIVATE bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_dds_tests)
# Compile the real assembler against typed module doubles, never link the
# production module implementations into this wiring-only control executable.
add_executable(bgs_scene_starfield_assembly_tests starfield_assembly_tests.cpp ../../src/assets/starfield.cpp)
target_link_libraries(bgs_scene_starfield_assembly_tests PRIVATE bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_starfield_assembly_tests)
foreach(target bgs_scene_starfield_base_map_tests bgs_scene_starfield_base_map_contract
    bgs_scene_starfield_geometry_tests bgs_scene_dds_tests bgs_scene_starfield_assembly_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()

# Every direct CLI inclusion references the new functions even when its own
# scenarios use only old commands. Link the real additive module explicitly.
foreach(target bgs_scene_membership_cli_tests bgs_scene_instances_cli_tests bgs_scene_diagnostic_scene_cli_tests)
    target_link_libraries(${target} PRIVATE bgs_scene_starfield_lit_preview)
endforeach()

add_executable(bgs_scene_shading_mesh_tests ../starfield_mesh/shading_mesh_tests.cpp)
target_link_libraries(bgs_scene_shading_mesh_tests PRIVATE bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_shading_mesh_tests)
add_executable(bgs_scene_lit_dds_tests ../assets/lit_dds_tests.cpp)
target_link_libraries(bgs_scene_lit_dds_tests PRIVATE bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_lit_dds_tests)
add_executable(bgs_scene_lit_material_tests ../starfield_material/lit_material_tests.cpp)
target_link_libraries(bgs_scene_lit_material_tests PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_lit_material_tests)

# Keep all module doubles isolated. asset_to_json shares asset.cpp with an old
# loader, which can pull the real DDS object from the asset archive and collide
# with the lit DDS double. Rename only this test's base-JSON seam and supply an
# explicit typed serializer double; no A/B parser library is linked here.
add_executable(bgs_scene_lit_assembly_tests lit_assembly_tests.cpp
    lit_assembly_support.cpp ../../src/assets/starfield_lit.cpp ../../src/assets/lit_assembly_internal.cpp)
target_compile_definitions(bgs_scene_lit_assembly_tests PRIVATE asset_to_json=lit_assembly_base_json_double)
target_link_libraries(bgs_scene_lit_assembly_tests PRIVATE bgs_scene_core)
bgs_scene_native_settings(bgs_scene_lit_assembly_tests)
add_executable(bgs_scene_lit_render_tests ../render/lit_render_tests.cpp)
target_link_libraries(bgs_scene_lit_render_tests PRIVATE bgs_scene_render bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_lit_render_tests)
add_executable(bgs_scene_lit_cli_tests lit_cli_tests.cpp)
target_link_libraries(bgs_scene_lit_cli_tests PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview
    bgs_scene_instances bgs_scene_diagnostic_scene bgs_scene_starfield_lit_preview)
bgs_scene_native_settings(bgs_scene_lit_cli_tests)
foreach(target bgs_scene_shading_mesh_tests bgs_scene_lit_dds_tests bgs_scene_lit_material_tests
    bgs_scene_lit_assembly_tests bgs_scene_lit_render_tests bgs_scene_lit_cli_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()
foreach(target bgs_scene_shading_mesh_tests bgs_scene_lit_dds_tests bgs_scene_lit_material_tests
    bgs_scene_lit_assembly_tests bgs_scene_lit_cli_tests)
    add_test(NAME ${target} COMMAND ${target})
endforeach()
# lit_render_tests takes a caller-selected new owned positional output directory.
# Never infer a reusable CTest destination or put output under an input root.

add_executable(bgs_scene_object_lit_material_tests ../starfield_material/object_lit_material_tests.cpp)
target_link_libraries(bgs_scene_object_lit_material_tests PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_object_lit_material_tests)
add_executable(bgs_scene_lit_object_tests lit_object_tests.cpp
    lit_assembly_support.cpp ../../src/assets/starfield_lit.cpp
    ../../src/assets/starfield_lit_object.cpp ../../src/assets/lit_assembly_internal.cpp)
# Typed module doubles remain isolated from real assets/mesh/material wire code.
target_compile_definitions(bgs_scene_lit_object_tests PRIVATE asset_to_json=lit_assembly_base_json_double)
target_link_libraries(bgs_scene_lit_object_tests PRIVATE bgs_scene_core bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_lit_object_tests)
add_executable(bgs_scene_lit_object_render_tests ../render/lit_object_render_tests.cpp)
target_link_libraries(bgs_scene_lit_object_render_tests PRIVATE bgs_scene_render bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_lit_object_render_tests)
add_executable(bgs_scene_lit_object_cli_tests lit_object_cli_tests.cpp)
target_link_libraries(bgs_scene_lit_object_cli_tests PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview
    bgs_scene_instances bgs_scene_diagnostic_scene bgs_scene_starfield_lit_preview bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_lit_object_cli_tests)
foreach(target bgs_scene_object_lit_material_tests bgs_scene_lit_object_tests
    bgs_scene_lit_object_render_tests bgs_scene_lit_object_cli_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()
foreach(target bgs_scene_object_lit_material_tests bgs_scene_lit_object_tests bgs_scene_lit_object_cli_tests)
    add_test(NAME ${target} COMMAND ${target})
endforeach()
# Object render tests are direct-only, one positional NEW_OWNED_DIRECTORY.

# Scene CPU tests compile the actual scene/view/JSON TUs against A's single
# object-loader/normal-signature asset-JSON doubles; B's optional double is off.
# Never link the real
# material/mesh/wire implementations here merely to resolve serializer symbols.
add_executable(bgs_scene_lit_scene_tests lit_scene_tests.cpp lit_scene_view_tests.cpp
    ../../src/assets/lit_scene.cpp ../../src/assets/lit_scene_views.cpp ../../src/assets/lit_scene_json.cpp)
target_link_libraries(bgs_scene_lit_scene_tests PRIVATE
    bgs_scene_core bgs_scene_instances bgs_scene_lit_scene_request bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_lit_scene_tests)

add_executable(bgs_scene_lit_draw_render_tests ../render/lit_draw_render_tests.cpp)
target_link_libraries(bgs_scene_lit_draw_render_tests PRIVATE bgs_scene_render bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_lit_draw_render_tests)

add_executable(bgs_scene_lit_scene_cli_tests lit_scene_cli_tests.cpp)
target_link_libraries(bgs_scene_lit_scene_cli_tests PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview
    bgs_scene_instances bgs_scene_diagnostic_scene bgs_scene_starfield_lit_preview
    bgs_scene_lit_object_limits bgs_scene_lit_scene)
bgs_scene_native_settings(bgs_scene_lit_scene_cli_tests)
foreach(target bgs_scene_lit_scene_tests bgs_scene_lit_draw_render_tests bgs_scene_lit_scene_cli_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()
foreach(target bgs_scene_lit_scene_tests bgs_scene_lit_scene_cli_tests)
    add_test(NAME ${target} COMMAND ${target})
endforeach()
# Draw render tests are direct-only: one caller-owned NEW output directory.

# Every old direct-include CLI TU also sees the additive scene branch. Keep its
# old macro seams and link the real additive module; parser doubles stay isolated
# in the CPU scene target above, not in these CLI acquisition/wiring targets.
foreach(target bgs_scene_membership_cli_tests bgs_scene_instances_cli_tests
    bgs_scene_diagnostic_scene_cli_tests bgs_scene_lit_cli_tests bgs_scene_lit_object_cli_tests)
    target_link_libraries(${target} PRIVATE bgs_scene_lit_scene)
endforeach()

# Fixed two-layer reference slice. Source registration is not build acceptance.
# The owning lanes supply the declared files before the integrated source freeze.
# A0's contract test calls the REAL C assembly validator/payload helper. Its
# wire/texture/projector seams use C's existing object-test module doubles, never
# the actual CDB/mesh/assets libraries. Disable only that support TU's main;
# A0's contract driver remains the sole executable entrypoint.
add_executable(bgs_scene_lit_surface_contract_tests
    ../starfield_material/lit_surface_contract_tests.cpp
    lit_object_tests.cpp lit_assembly_support.cpp
    ../../src/assets/starfield_lit.cpp ../../src/assets/lit_assembly_internal.cpp
    ../../src/assets/starfield_lit_object.cpp)
target_compile_definitions(bgs_scene_lit_surface_contract_tests PRIVATE
    asset_to_json=lit_assembly_base_json_double BGS_SCENE_OBJECT_TEST_NO_MAIN)
target_link_libraries(bgs_scene_lit_surface_contract_tests PRIVATE bgs_scene_core bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_lit_surface_contract_tests)

add_executable(bgs_scene_two_layer_material_tests ../starfield_material/two_layer_material_tests.cpp)
target_link_libraries(bgs_scene_two_layer_material_tests PRIVATE bgs_scene_starfield_material)
bgs_scene_native_settings(bgs_scene_two_layer_material_tests)
add_executable(bgs_scene_surface_stream_tests ../starfield_mesh/surface_stream_tests.cpp)
target_link_libraries(bgs_scene_surface_stream_tests PRIVATE bgs_scene_starfield_mesh)
bgs_scene_native_settings(bgs_scene_surface_stream_tests)
add_executable(bgs_scene_scalar_mask_tests ../assets/scalar_mask_tests.cpp)
target_link_libraries(bgs_scene_scalar_mask_tests PRIVATE bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_scalar_mask_tests)

# Preserve the established assembler/base-JSON double boundary. C supplies the
# module doubles in the test driver; asset.cpp/dds.cpp/material parsing must not
# be pulled in just to satisfy the new surface-batch or mask symbols.
add_executable(bgs_scene_two_layer_assembly_tests two_layer_assembly_tests.cpp
    lit_assembly_support.cpp ../../src/assets/starfield_lit.cpp
    ../../src/assets/starfield_lit_object.cpp ../../src/assets/lit_assembly_internal.cpp)
target_compile_definitions(bgs_scene_two_layer_assembly_tests PRIVATE
    asset_to_json=lit_assembly_base_json_double)
target_link_libraries(bgs_scene_two_layer_assembly_tests PRIVATE bgs_scene_core bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_two_layer_assembly_tests)
add_executable(bgs_scene_two_layer_scene_tests two_layer_scene_tests.cpp
    lit_assembly_support.cpp ../../src/assets/starfield_lit.cpp
    ../../src/assets/lit_assembly_internal.cpp ../../src/assets/starfield_lit_object.cpp
    ../../src/assets/lit_scene.cpp ../../src/assets/lit_scene_views.cpp ../../src/assets/lit_scene_json.cpp)
target_compile_definitions(bgs_scene_two_layer_scene_tests PRIVATE
    asset_to_json=lit_assembly_base_json_double)
target_link_libraries(bgs_scene_two_layer_scene_tests PRIVATE
    bgs_scene_core bgs_scene_instances bgs_scene_lit_scene_request bgs_scene_lit_object_limits)
bgs_scene_native_settings(bgs_scene_two_layer_scene_tests)

add_executable(bgs_scene_two_layer_render_tests ../render/two_layer_render_tests.cpp)
target_link_libraries(bgs_scene_two_layer_render_tests PRIVATE bgs_scene_render bgs_scene_assets)
bgs_scene_native_settings(bgs_scene_two_layer_render_tests)
add_executable(bgs_scene_two_layer_cli_tests two_layer_cli_tests.cpp)
target_link_libraries(bgs_scene_two_layer_cli_tests PRIVATE bgs_scene_assets bgs_scene_render
    bgs_scene_starfield_material bgs_scene_starfield_mesh bgs_scene_starfield_preview
    bgs_scene_instances bgs_scene_diagnostic_scene bgs_scene_starfield_lit_preview
    bgs_scene_lit_object_limits bgs_scene_lit_scene)
bgs_scene_native_settings(bgs_scene_two_layer_cli_tests)
foreach(target bgs_scene_lit_surface_contract_tests bgs_scene_two_layer_material_tests
    bgs_scene_surface_stream_tests bgs_scene_scalar_mask_tests bgs_scene_two_layer_assembly_tests
    bgs_scene_two_layer_scene_tests bgs_scene_two_layer_render_tests bgs_scene_two_layer_cli_tests)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/native-tests"
        RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/native-tests/Release")
endforeach()
foreach(target bgs_scene_lit_surface_contract_tests bgs_scene_two_layer_material_tests
    bgs_scene_surface_stream_tests bgs_scene_scalar_mask_tests bgs_scene_two_layer_assembly_tests
    bgs_scene_two_layer_scene_tests bgs_scene_two_layer_cli_tests)
    add_test(NAME ${target} COMMAND ${target})
endforeach()
# E1 owns the render driver's exact argument/G-buffer contract. It is direct-only;
# do not invent a CTest work directory, mode flag, expected pixels or a public view.
