#pragma once
#include "bgs_scene/core.hpp"

#include <array>
#include <map>
#include <optional>

namespace bgs::scene {
struct Vec2 { float x{}, y{}; };
struct Vec3 { float x{}, y{}, z{}; };
struct Mat4 { std::array<float,16> m{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; };
struct Vertex { Vec3 position; Vec2 uv; };
static_assert(sizeof(Vertex) == 20);
// One authored shading frame. Not unit-normalized by the reader: these are the
// decoded source values, and normal/tangent quantization keeps them within ~1%.
struct ShadingFrame { Vec3 normal; Vec3 tangent; float handedness{}; };
static_assert(sizeof(ShadingFrame)==28);
struct Aabb { Vec3 min{}, max{}; bool valid{}; };
// Row-major storage, COLUMN vectors. local=T*R*S, world=parent*local.
Mat4 identity_matrix() noexcept;
Mat4 multiply(const Mat4& left, const Mat4& right);
Vec3 transform_point(const Mat4& matrix, Vec3 point);
Mat4 make_nif_transform(Vec3 translation, const std::array<float,9>& rotation, float uniform_scale);
void expand_bounds(Aabb& bounds, Vec3 point);

// Every BCn family the reader classifies. UNORM and SRGB variants share a value
// because the payload is the authored source slice either way; srgb_tagged
// records which one the file declared.
enum class TextureFormat { Bc1, Bc2, Bc3, Bc4Unorm, Bc5Snorm, Bc6h, Bc7, Rgba8, Bc5Unorm };
struct MipLevel { uint32_t width{}, height{}, row_pitch{}; size_t offset{}, size_bytes{}; };
struct DdsTexture {
    std::shared_ptr<const FileData> file;
    TextureFormat format{}; uint32_t width{}, height{};
    std::vector<MipLevel> mips; bool srgb_tagged{};
    uint32_t header_bytes{128}, dxgi_format{};
    // A cube or volume texture is projected from its first face: the authored slice
    // the dump starts with, with no claim about the other faces. A header whose
    // extended caps are not interpretable is read the same way.
    bool cube_or_volume{};
    bool unknown_caps{};
    // An explicit-channel 32-bit header may place R,G,B,A in any byte order; swizzle is
    // the byte lane of each output channel and swizzled says it is not the identity.
    std::array<int,4> swizzle{0,1,2,3};
    bool swizzled{};
};
// Unmodified TES5 BSLightingShaderProperty values. These are not PBR inputs.
struct Tes5Specular {
    uint32_t shader_block{};
    size_t source_offset{}; // glossiness, RGB and strength occupy five consecutive f32s
    float glossiness{};
    Vec3 color;
    float strength{};
};
// Optional BS100 environment mapping. The six +X,-X,+Y,-Y,+Z,-Z views
// retain one immutable DDS and point into its original face-major mip chains.
using Tes5Cube=std::array<std::shared_ptr<const DdsTexture>,6>;
struct Tes5Environment {
    float scale{};
    bool specular_enabled{};
    std::string logical_texture;
    std::string mask_path;
    uint32_t mask_slot{}; // 5: explicit reflectance R; 1: normal alpha only when slot 5 was empty
};
struct LocalEmission {
    Vec3 color{1,1,1};
    float multiplier{1};
    std::string logical_texture;
};
struct Fo4Palette {
    std::string logical_texture;
    float row{}; // BGSM grayscale-to-palette row selector; zero is a valid row.
    bool alpha{}; // BGEM decal coverage, not base color.
};
struct LocalMaterial {
    SourceFile source; std::string diffuse_logical, root_template;
    Vec2 uv_scale{1,1}, uv_offset{};
    bool wrap_u{true}, wrap_v{true}; float alpha{1};
    bool alpha_blend{}, alpha_test{}, two_sided{}, z_write{true}, z_test{true};
    // Authored cutout reference in 0..255 when the local material declares one
    // (BGSM iAlphaTestRef). Absent keeps the consumer's legacy 0.5 threshold, so
    // every material that never authored a reference keeps its accepted pixels.
    bool alpha_test_ref_authored{};
    uint8_t alpha_test_ref{128};
    Json metadata;
    std::optional<Tes5Specular> tes5_specular;
    std::optional<Tes5Environment> tes5_environment;
    // Opt-in package blend; old raster flags alone keep legacy semantics.
    bool preview_alpha_blend{};
    bool missing_diffuse_placeholder{}; // preview export only; no fabricated texture source
    std::optional<LocalEmission> emissive;
    // TES5 BSLighting environment-map arm, with decal flags clear.
    bool tes5_transmissive_candidate{};
    bool tes5_dynamic_decal{}; // BSLighting Decal + Dynamic Decal; not a Starfield WriteMask
    std::optional<Fo4Palette> fo4_palette;
};
// Optional xEdit appearance data for one FO4 FaceGen NIF. Paths are logical
// Data paths. A CLFM entry carries either a LUT coordinate or a literal RGB.
using Fo4IdlePose = std::map<std::string,Mat4>; // lower-case bone name -> model-space delta
struct Fo4FaceGen {
    std::string skeleton,base,lut;
    bool hair_top_covered{};
    std::optional<float> index;
    std::optional<std::array<float,3>> rgb;
    std::shared_ptr<const Fo4IdlePose> idle;
};
struct Fo4ColorLayer {
    std::shared_ptr<const DdsTexture> texture;
    std::optional<float> hair_index; // absent: base complexion; present: lookup row
};
struct Surface {
    uint32_t block_index{}; std::string name; Mat4 world;
    std::vector<Vertex> vertices; std::vector<uint32_t> indices;
    LocalMaterial material; std::shared_ptr<const DdsTexture> diffuse; Json metadata;
    // Same-parse BSVertexData shading frames, one per vertex. Empty means the
    // descriptor carried no normal/tangent pair; the geometry is still valid but
    // any consumer that needs a TBN must refuse rather than invent one.
    std::vector<ShadingFrame> frames;
    // True when the descriptor declares no UV channel at all (FO4 landscape skirts are
    // authored position+frame only and are textured by world position in the game). The
    // stored vertex UVs are then zero, not decoded: a consumer derives its own mapping.
    bool uv_absent{};
    std::shared_ptr<const DdsTexture> emissive_texture;
    std::shared_ptr<const Tes5Cube> environment_cube;
    std::shared_ptr<const DdsTexture> environment_mask;
    std::shared_ptr<const DdsTexture> fo4_palette_texture;
    std::optional<Fo4ColorLayer> facegen;
    std::optional<std::array<float,3>> hair_rgb;
    // NIF BSVertexData packs RGBA in this order. Application of RGB and
    // alpha is independent; an authored stream alone enables neither.
    std::vector<std::array<uint8_t,4>> rgba8;
    bool vertex_rgb{},vertex_alpha{};
};
struct LoadedAsset {
    std::string game; SourceFile nif; std::vector<Surface> surfaces;
    std::vector<SourceFile> required_files; Aabb world_bounds; Json metadata;
    std::vector<std::string> unsupported_features, unconsumed_features;
};
// Asset lane owns definitions. Foundation intentionally does NOT provide stubs.
LoadedAsset load_fo4_asset(ResourceProvider&, std::string_view logical_nif);
LoadedAsset load_fo4_asset(ResourceProvider&, std::string_view logical_nif,const Fo4FaceGen* face);
LoadedAsset load_skyrim_se_classic_asset(ResourceProvider&, std::string_view logical_nif);
LoadedAsset load_skyrim_ng_asset(ResourceProvider&, std::string_view logical_nif);
LoadedAsset load_skyrim_actor_asset(ResourceProvider&,std::string_view logical_nif,std::string_view game,const Fo4IdlePose&);

// Explicit CPU-only BS100 BTR land stream, not a LoadedAsset/renderable material.
// Vertices/UVs and winding are in source storage order; no tile/world placement.
struct SkyrimTerrainLand {
    SourceFile source;
    std::string game, provider_scope;
    uint32_t root_block{}, land_block{}, bound_block{}, shader_block{}, texture_set_block{};
    Mat4 source_world;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::array<std::string,9> texture_slots, texture_keys;
    uint32_t shader_flags1{}, shader_flags2{};
    Vec2 shader_uv_offset, shader_uv_scale;
    bool has_water{};
    uint32_t water_root{};
    std::vector<uint32_t> water_shapes;
    // Set when the authored WATER child exists but its payload is not one of the qualified
    // layouts: the land tile is still usable, so the water branch is recorded and dropped.
    std::string water_ignored;
};
SkyrimTerrainLand load_skyrim_terrain_land(ResourceProvider&, std::string_view game, std::string_view logical_btr);
Json skyrim_terrain_land_to_json(const SkyrimTerrainLand&);

// Opt-in BS100 WATER geometry. No material or archive-grid placement.
struct SkyrimTerrainWaterSegment {
    uint8_t flags{};
    uint32_t start_index{}, triangle_count{};
};
struct SkyrimTerrainWaterShape {
    std::array<uint32_t,3> ancestry{}; // chunk, WATER node, shape
    std::array<Mat4,3> local_matrices;
    Mat4 source_world;
    std::vector<Vec3> positions;
    std::vector<uint16_t> indices;
    std::optional<std::array<SkyrimTerrainWaterSegment,16>> segments;
};
struct SkyrimTerrainWater {
    SourceFile source;
    std::string game, provider_scope;
    std::optional<SkyrimTerrainWaterShape> water; // legacy ordinary shape
    std::vector<SkyrimTerrainWaterShape> segmented_shapes; // exact WATER child order
};
SkyrimTerrainWater load_skyrim_terrain_water(ResourceProvider&, std::string_view game, std::string_view logical_btr);
Json skyrim_terrain_water_to_json(const SkyrimTerrainWater&);

// Separate typed BS130 projection; not an ordinary FO4 renderer asset.
struct Fo4TerrainLand {
    SourceFile source;
    std::string game, provider_scope;
    uint32_t root_block{}, land_block{}, bound_block{}, shader_block{}, texture_set_block{};
    Mat4 source_world;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::array<std::string,10> texture_slots, texture_keys;
    uint32_t shader_flags1{}, shader_flags2{};
    Vec2 shader_uv_offset, shader_uv_scale;
    bool has_water{};
    uint32_t water_root{};
    std::vector<uint32_t> water_shapes, water_effects;
    // Set when the authored WATER child exists but its payload is not one of the qualified
    // layouts: the land tile is still usable, so the water branch is recorded and dropped.
    std::string water_ignored;
    // FO4 LOD generated by xLODGen carries blocks and chunk children outside the stock binding.
    // They are not interpreted (nothing is guessed from them) but they no longer cost the tile.
    std::vector<std::string> ignored_blocks, ignored_children;
};
Fo4TerrainLand load_fo4_terrain_land(ResourceProvider&, std::string_view logical_btr);
Json fo4_terrain_land_to_json(const Fo4TerrainLand&);

// Opt-in authored WATER stream; no archive-grid offset or effect execution.
struct Fo4TerrainWaterSegment {
    uint32_t start_index{}, primitive_count{};
    int32_t parent_array_index{};
    uint32_t subsegment_count{};
};
struct Fo4TerrainWaterShape {
    std::array<uint32_t,3> ancestry{}; // chunk, WATER node, shape
    std::array<Mat4,3> local_matrices;
    Mat4 source_world;
    uint32_t effect_block{};
    size_t effect_source_offset{}, effect_bytes{};
    std::string effect_raw_hex;
    std::vector<Vec3> positions;
    std::vector<uint16_t> indices, opaque_fourth_halfword;
    uint32_t raw_first_counter{};
    std::vector<Fo4TerrainWaterSegment> segments;
};
struct Fo4TerrainWater {
    SourceFile source;
    std::string provider_scope;
    std::optional<Fo4TerrainWaterShape> water;
};
Fo4TerrainWater load_fo4_terrain_water(ResourceProvider&, std::string_view logical_btr);
Json fo4_terrain_water_to_json(const Fo4TerrainWater&);

// Read-only source streams from compiled object LOD; no per-REFR identity.
struct Fo4ObjectLodAlpha { uint32_t block_index{}; uint16_t flags{}; uint8_t threshold{}; };
struct Fo4ObjectLodSegment { uint32_t start_index{}, primitive_count{}; int32_t parent_array_index{}; uint32_t subsegment_count{}; };
struct Fo4ObjectLodPart {
    uint32_t block_index{}, shader_ref{}, texture_set_ref{};
    std::string name;
    std::array<uint32_t,2> ancestors{};
    Mat4 source_local, source_world;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t raw_segment_counter{};
    std::vector<Fo4ObjectLodSegment> segments;
    std::array<std::string,10> texture_slots, texture_keys;
    uint32_t shader_flags1{}, shader_flags2{};
    Vec2 shader_uv_offset, shader_uv_scale;
    std::optional<Fo4ObjectLodAlpha> alpha;
};
struct Fo4ObjectLodToggleRef {
    uint32_t block_index{}, value_u32{};
    size_t source_offset{};
    std::string raw_hex;
};
struct Fo4ObjectLodOmittedPart {
    uint32_t block_index{};
    std::string name;
    std::array<uint32_t,2> ancestors{};
    size_t source_offset{}, vertex_count{}, triangle_count{};
    Fo4ObjectLodToggleRef toggle_ref;
};
struct Fo4ObjectLod {
    SourceFile source;
    std::string provider_scope;
    uint32_t root_block{}, block_count{};
    std::vector<Fo4ObjectLodPart> parts;
    Json blocks;
    std::vector<Fo4ObjectLodOmittedPart> omitted_parts;
    // xLODGen appends one authored vertex-colour lane to its object LOD vertex
    // descriptor. This projection publishes XYZ/UV/indices only, so the lane is
    // dropped (nothing is guessed from it) and the affected shapes are recorded.
    std::vector<uint32_t> ignored_vertex_colors;
};
Fo4ObjectLod load_fo4_object_lod(ResourceProvider&, std::string_view logical_bto);
Json fo4_object_lod_to_json(const Fo4ObjectLod&);
// Bounded BS100 object geometry and authored atlas metadata; preserve the explicit input edition.
Json inspect_skyrim_object_lod(ResourceProvider&, std::string_view game, std::string_view logical_bto);
// Partial projection: retain authored stock normals or emit per-shape generator bindings.
Json inspect_skyrim_object_lod_partial(ResourceProvider&, std::string_view game, std::string_view logical_bto);
// Explicit Classic-only CPU diagnostic; not an ordinary object-LOD packet.
Json inspect_skyrim_classic_object_geometry(ResourceProvider&, std::string_view logical_bto);
Json inspect_fo4_model_geometry(ResourceProvider&, std::string_view logical_nif, uint32_t block);
Json inspect_skyrim_ng_object_lod(ResourceProvider&, std::string_view logical_bto);
// Explicitly hold unresolved ToggleRefID parts; no runtime visibility inference.
Fo4ObjectLod load_fo4_object_lod_partial(ResourceProvider&, std::string_view logical_bto);
Json fo4_object_lod_partial_to_json(const Fo4ObjectLod&);
// Geometry/state identity only; no material or texture provenance.
Json surface_geometry_to_json(const Surface&);
Json asset_to_json(const LoadedAsset&);
} // namespace bgs::scene
