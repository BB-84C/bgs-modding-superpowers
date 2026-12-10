#pragma once
#include "bgs_scene/lit_export_view.hpp"

namespace bgs::scene {
// Internal G2A v1, not a persistent worker protocol or all-game SceneIR.
struct ScenePackageLimits {
    LitSceneLimits scene;
    uint64_t max_source_file_bytes{536870912};
    uint64_t max_textures{4096};
    uint64_t max_decoded_texture_bytes{536870912};
    uint64_t max_decode_scratch_bytes{1048576};
    uint64_t max_manifest_bytes{16777216};
    uint64_t max_output_bytes{2147483648};
    uint64_t max_working_set_estimate_bytes{2147483648};
    uint64_t working_set_headroom_bytes{268435456};
};
struct ScenePackageContext {
    // Adapter id written verbatim into scene.json ("starfield" by default so
    // existing callers and packages keep their exact bytes).
    std::string game{"starfield"};
    std::string dataset_id;
    uint64_t revision{};
    std::string producer_executable_sha256, producer_source_manifest_sha256;
    std::filesystem::path frozen_root;
    std::vector<std::string> caller_limit_names;
};
struct ScenePackageReceipt {
    std::filesystem::path scene_path;
    uint64_t scene_bytes{};
    std::string scene_sha256;
    Json counts, budgets;
};
ScenePackageReceipt write_scene_package(const LitExportScene&, const ScenePackageContext&,
    const ScenePackageLimits&, const std::filesystem::path& destination,
    std::span<const std::filesystem::path> protected_inputs);

// Small shared IO/admission primitives for the CPU CLI and its tests. No parser.
struct ScenePackageFilePin {
    std::filesystem::path path;
    uint64_t bytes{};
    std::string sha256;
};
ScenePackageFilePin pin_scene_package_file(const std::filesystem::path&, uint64_t max_bytes);
void validate_scene_package_limits(const ScenePackageLimits&);
void validate_scene_package_destination(const std::filesystem::path& work_root,
    const std::filesystem::path& destination,
    std::span<const std::filesystem::path> protected_inputs);
} // namespace bgs::scene
