#pragma once
#include "bgs_scene/lit_asset.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include <map>

namespace bgs::scene::lit_assembly {
// Private shared seams for the selected and retained-object assemblers. This TU
// has no diagnostic-binding or batch-projector dependencies. Standalone typed
// tests link lit_assembly_internal.cpp alongside starfield_lit.cpp and core,
// supplying the existing read_lit_dds/geometry/mesh/projector/base-JSON doubles.
inline constexpr std::array<std::string_view,5> role_names{
    "color","normal","roughness","metalness","occlusion"};
struct Resources {
    ResourceProvider& provider;
    LoadedAsset& base;
    std::string logical_nif;
    const LitObjectLimits* limits{}; // null preserves legacy unbudgeted behavior
    uint64_t input_bytes{},provider_reads{},dds_decodes{};
    std::map<std::string,std::shared_ptr<const FileData>> files;
    std::map<std::pair<std::string,LitRole>,std::shared_ptr<const DdsTexture>> textures;
    // Identity here is actual bytes/source, not a material replacement record.
    std::vector<const FileData*> charged;
    // Separate qualification/cache identity from PBR (path, LitRole).
    std::map<std::pair<std::string,ScalarMaskPurpose>,std::shared_ptr<const DdsTexture>> mask_textures;
    // Scoped to one export surface; strict inspect/render leave it null.
    std::vector<std::string>* texture_degradations{};
    uint32_t texture_geometry_block{};
    void add_source(const SourceFile&);
    void charge_file(const FileData&);
    std::shared_ptr<const FileData> required(std::string_view);
};
void validate_selected_binding(const StarfieldGeometryBinding&,uint32_t mesh_slot);
void validate_counts(const StarfieldShadingMesh&,const StarfieldGeometryBinding&,uint32_t mesh_slot);
StarfieldBaseMapContext mesh_context(const StarfieldShadingMesh&,const StarfieldGeometryBinding&,uint32_t mesh_slot);
void append_surface(LitAsset&,Resources&,const StarfieldGeometryBinding&,uint32_t mesh_slot,
    StarfieldShadingMesh,StarfieldLitMaterial,bool allow_authored_color);
// Checked uint64 arithmetic. Payload accounting is not a heap-allocation cap.
void charge(uint64_t&,uint64_t count,uint64_t limit,std::string_view);
uint64_t geometry_bytes(uint64_t vertices,uint64_t frames,uint64_t indices);
// Arm exclusivity only, before path-specific admission. Compare every legacy
// material field to StarfieldLitMaterial{} (including null evidence), not padding
// or a JSON-derived proxy. Violations use invalid_lit_binding.
void validate_surface_input_arm(const LitSurfaceInputs&);
// Actual saved RGBA8*4 + UV2*8 with checked uint64 arithmetic.
uint64_t surface_stream_bytes(const LitVertexStreams&);
std::shared_ptr<const DdsTexture> bind_scalar_mask(Resources&,ScalarMaskProjection&);
void append_two_layer_surface(LitAsset&,Resources&,
    const StarfieldGeometryBinding&,uint32_t mesh_slot,
    StarfieldShadingMesh,OpaqueTwoLayerProjection);
} // namespace bgs::scene::lit_assembly
