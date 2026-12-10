#pragma once
#include "bgs_scene/lit_render.hpp"

namespace bgs::scene {
struct LitModelSpec { std::string id, logical_nif; uint32_t root_block{}; };
struct LitInstanceSpec { std::string id, model_id; Mat4 transform; };
struct LitSceneLimits {
    // A whole CELL is a roster: an interior can reference hundreds of distinct NIFs
    // and thousands of placements, so the shape of the scene is bounded by the
    // geometry/texture budgets instead of a small group count.
    uint32_t max_models{4096}, max_instances{4096}, max_draws{65536};
    uint64_t max_unique_input_bytes{512ULL*1024*1024};
    uint64_t max_unique_geometry_bytes{512ULL*1024*1024};
    LitObjectLimits object_limits;
};
struct LitSceneModel { LitModelSpec spec; std::shared_ptr<const LitAsset> asset; };
struct LitSceneDrawSource {
    uint32_t model_index{}, instance_index{}, source_surface_index{};
};
struct LitScene {
    std::vector<LitSceneModel> models;
    std::vector<LitInstanceSpec> instances;
    std::vector<LitSceneDrawSource> draw_sources;
    std::vector<SourceFile> required_files;
    Aabb preview_bounds;
    LitSceneLimits limits;
    uint64_t provider_reads{}, object_loads{}, unique_input_bytes{}, unique_geometry_bytes{};
    // Export loads record a model they cannot project and keep going: the roster
    // is a cell, not a single object, so one unreadable NIF must not lose the room.
    std::vector<std::string> skipped;
};
void validate_lit_scene_request(std::span<const LitModelSpec>,
    std::span<const LitInstanceSpec>,const LitSceneLimits& limits = {});
LitScene load_starfield_lit_scene(ResourceProvider&,const FileData& cdb,
    std::span<const LitModelSpec>,std::span<const LitInstanceSpec>,const LitSceneLimits& limits = {});
// Scene and its immutable assets must outlive use of the returned views.
std::vector<LitDrawView> lit_scene_draw_views(const LitScene&);
Json lit_scene_to_json(const LitScene&);
} // namespace bgs::scene
