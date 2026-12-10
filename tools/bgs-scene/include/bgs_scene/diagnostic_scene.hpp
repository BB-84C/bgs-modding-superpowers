#pragma once
#include "bgs_scene/starfield_diagnostic_geometry.hpp"

namespace bgs::scene {
struct DiagnosticModelSpec { std::string id, logical_nif; uint32_t root_block{}; };
struct DiagnosticPlacementSpec { std::string id, model_id; Mat4 transform; };
struct DiagnosticSourceModel {
    DiagnosticModelSpec spec;
    std::shared_ptr<const StarfieldDiagnosticBinding> binding;
    // Aligned with binding.geometries; actual provider inputs only.
    std::vector<SourceFile> mesh_sources;
};
struct GeneratedDiagnosticTexture {
    std::string id;
    std::array<uint8_t, 4> rgba{};
    std::shared_ptr<const DdsTexture> texture;
};
struct DiagnosticDrawSource {
    uint32_t model_index{}, placement_index{}, source_geometry_index{}, texture_index{};
    Mat4 source_transform;
};
struct DiagnosticScene {
    std::vector<DiagnosticSourceModel> models;
    std::vector<DiagnosticPlacementSpec> placements;
    std::vector<Surface> surfaces;
    std::vector<DiagnosticDrawSource> draw_sources;
    std::vector<GeneratedDiagnosticTexture> generated_textures;
    std::vector<SourceFile> required_files;
    Aabb preview_bounds;
    uint64_t provider_reads{}, mesh_decodes{}, upload_bytes{};
};
// Whole request admission before provider reads. Explicit models and placements;
// no default root, first draw, implicit placement, or unused model declarations.
void validate_diagnostic_request(std::span<const DiagnosticModelSpec>,
    std::span<const DiagnosticPlacementSpec>);
DiagnosticScene load_starfield_diagnostic_scene(ResourceProvider&,
    std::span<const DiagnosticModelSpec>, std::span<const DiagnosticPlacementSpec>);
Json diagnostic_scene_to_json(const DiagnosticScene&);
} // namespace bgs::scene
