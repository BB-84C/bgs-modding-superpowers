#pragma once

#include "bgs_scene/asset.hpp"
#include <map>

namespace bgs::scene {
struct StarfieldMeshSlot {
    bool present{};
    uint32_t index_count{}, vertex_count{}, mesh_flags{};
    std::string logical_mesh;
};
// Exactly one caller-selected static BS173 geometry and external-mesh slot.
// nif_root_transform is the unique NIF parent-chain product, not a REFR/world
// transform. Other draw blocks remain inventoried but unconsumed.
struct StarfieldGeometryBinding {
    SourceFile source;
    uint32_t geometry_block{}, mesh_slot{}, shader_block{};
    std::string name, logical_material;
    Mat4 nif_root_transform;
    std::array<StarfieldMeshSlot, 4> mesh_slots;
    bool static_lighting_property{};
    Json metadata;
    // Bone palette in the shape's own space; the ordinary NIF hierarchy still
    // applies exactly once. External bone names come from the shape's SkinAttach.
    std::vector<Mat4> bind_skin_transforms;
    bool race_skeleton_bound{};
};
// Raw bytes only; no resource IO, default-first selection, shader evaluation,
// controller execution, inline geometry, skinning or guessed parent paths.
StarfieldGeometryBinding read_starfield_geometry_binding(const FileData& nif,
    uint32_t geometry_block, uint32_t mesh_slot, bool preview_allow_unnamed_material = false,
    const FileData* race_skeleton = nullptr, const std::map<std::string,Mat4>* idle = nullptr);
// Normalized preview identity, never a source path or CDB lookup request.
inline constexpr std::string_view starfield_unnamed_preview_material="materials/__bgs_preview__/unnamed.mat";
Json starfield_geometry_binding_to_json(const StarfieldGeometryBinding&);

// Explicit CDB remains shared/const at the caller; the provider resolves only
// the selected NIF, declared mesh and evaluated diffuse logical paths.
LoadedAsset load_starfield_geometry(ResourceProvider&, std::string_view logical_nif,
    const FileData& cdb, uint32_t geometry_block, uint32_t mesh_slot);
} // namespace bgs::scene
