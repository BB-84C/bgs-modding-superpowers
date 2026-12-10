#pragma once
#include "bgs_scene/asset.hpp"

namespace bgs::scene {
// CPU-only, explicit single CDB. No prior-database, VFS or shader evaluation.
Json inspect_starfield_material(const FileData& cdb, std::string_view logical_material);
// Runtime inputs are typed. Inspection JSON is output-only and is never parsed
// to make rendering decisions. False is the safe default until NIF binding has
// established the static BSLighting property/reset path.
struct StarfieldBaseMapContext {
    uint32_t vertex_count{}, uv1_count{}, uv2_count{}, color_count{};
    bool static_lighting_property{};
};
struct StarfieldBaseMap {
    LocalMaterial material;
    Json evidence;
};
// Bounded reference-viewer baseMap reduction, not a complete CE2 shader.
// An effective dependency outside LocalMaterial is an explicit typed failure.
StarfieldBaseMap project_starfield_base_map(const FileData& cdb,
    std::string_view logical_material, const StarfieldBaseMapContext& context);
}
