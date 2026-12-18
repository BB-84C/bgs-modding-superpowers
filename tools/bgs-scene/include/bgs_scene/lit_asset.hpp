#pragma once
#include "bgs_scene/lit_surface.hpp"
#include "bgs_scene/starfield_material.hpp"
#include "bgs_scene/starfield_mesh.hpp"
#include <array>
#include <functional>

namespace bgs::scene {
struct LitExportRetention;
// Actual typed values populated directly from the existing wire parser.
// ShadingFrame itself lives in asset.hpp so the plain asset reader can carry it.
struct StarfieldShadingMesh {
    StarfieldMesh mesh;
    std::vector<ShadingFrame> frames;
    Json evidence;
    LitVertexStreams surface_streams;
    bool bind_pose_applied{};
};
struct LitSurfaceInputs {
    std::vector<ShadingFrame> frames;
    StarfieldLitMaterial material;
    std::array<std::shared_ptr<const DdsTexture>,5> textures;
    // Exclusive arm: null keeps the original material/textures path and requires
    // null streams. Nonnull requires a fieldwise canonical-empty legacy prefix,
    // all five legacy textures null, and nonnull owned immutable streams.
    std::shared_ptr<const OpaqueTwoLayerInputs> two_layer;
    std::shared_ptr<const LitVertexStreams> surface_streams;
    std::shared_ptr<const DdsTexture> decal_opacity;
};
struct LitAsset {
    // One honest selected or retained-object NIF identity, never an aggregate.
    LoadedAsset base;
    std::vector<LitSurfaceInputs> inputs;
    Json evidence;
    // Opt-in only. Legacy loaders and their JSON/material arms stay unchanged.
    std::shared_ptr<const LitExportRetention> export_retention;
};
StarfieldShadingMesh read_starfield_shading_mesh(const FileData&);
StarfieldLitMaterial project_starfield_lit_material(const FileData&,std::string_view,
    const StarfieldBaseMapContext&);
struct StarfieldLitMaterialRequest {
    std::string logical_material;
    StarfieldBaseMapContext context;
};
std::vector<StarfieldLitMaterial> project_starfield_object_lit_materials(
    const FileData&,std::span<const StarfieldLitMaterialRequest>);
// Full retained-object surface projection only; the flat/selected APIs retain
// their existing strict domain and return type. Results own all projected data.
std::vector<StarfieldSurfaceProjection> project_starfield_object_surface_materials(
    const FileData&,std::span<const StarfieldLitMaterialRequest>);
namespace sfmat { struct Database; }
namespace detail {
// The export request owns this cache and the immutable source outlives it.
std::vector<StarfieldSurfaceProjection> project_starfield_object_surface_materials_cached(
    const FileData&,std::span<const StarfieldLitMaterialRequest>,std::shared_ptr<sfmat::Database>&);
// Exact retained Layer0 preview used before enabling the richer material arm.
StarfieldLitMaterial project_starfield_layer0_for_export(const FileData&,const StarfieldLitMaterialRequest&,
    const std::shared_ptr<sfmat::Database>&);
}
StarfieldShadingMesh read_starfield_surface_mesh(const FileData&);
// Optional export-only admission from the EXISTING wire pass. Counts describe
// validated raw section spans, before any decoded LOD/vertex/frame/stream arrays
// or per-element metadata allocation. Throwing stops that same parse. The old
// one-argument entry has no admission and preserves its support/error policy.
// Callback is synchronous: keep FileData bytes unchanged through the call and
// do not retain a reference to the temporary counts argument.
struct StarfieldSurfaceMeshCounts {
    uint32_t vertex_count{}, index_count{}, uv1_count{}, uv2_count{}, color_count{};
    uint32_t normal_count{}, tangent_count{};
};
using StarfieldSurfaceMeshAdmission=std::function<void(const StarfieldSurfaceMeshCounts&)>;
// Distinct name preserves decltype(&read_starfield_surface_mesh) for old users.
StarfieldShadingMesh read_starfield_surface_mesh_admitted(const FileData&,const StarfieldSurfaceMeshAdmission&);
// Export preview. Exact wire weights are checked; without a locally resolvable
// palette they are not applied and authored positions remain unchanged.
StarfieldShadingMesh read_starfield_bind_pose_mesh(const FileData&,const StarfieldSurfaceMeshAdmission&,
    std::span<const Mat4> palette);
DdsTexture read_scalar_mask_dds(std::shared_ptr<const FileData>,ScalarMaskPurpose);
// CPU nearest mip linear-R probe; does not establish GPU filtering equivalence.
float probe_scalar_mask_texel(const DdsTexture&,ScalarMaskPurpose,
    uint32_t mip,uint32_t x,uint32_t y);
DdsTexture read_lit_dds(const FileData&,LitRole);
// CPU nearest mip probe in the shader domain; GPU filtering is a separate claim.
std::array<float,4> probe_lit_texel(const DdsTexture&,LitRole,uint32_t mip,uint32_t x,uint32_t y);
LitAsset load_starfield_lit_geometry(ResourceProvider&,std::string_view logical_nif,
    const FileData& cdb,uint32_t geometry_block,uint8_t mesh_slot);
struct LitObjectLimits {
    uint32_t max_surfaces{4096};
    uint64_t max_input_bytes{512ULL*1024*1024};
    uint64_t max_geometry_bytes{512ULL*1024*1024};
};
// Pure validation, shared by the CLI before provider/CDB/output acquisition.
void validate_lit_object_limits(const LitObjectLimits&);
LitAsset load_starfield_lit_object(ResourceProvider&,std::string_view logical_nif,
    const FileData& cdb,uint32_t root_block,const LitObjectLimits& limits = {});
Json lit_asset_to_json(const LitAsset&);
} // namespace bgs::scene
