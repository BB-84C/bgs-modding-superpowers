#pragma once
#include "bgs_scene/asset.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <optional>

namespace bgs::scene::assets {
enum class NifDialect { Fo4Bs130, SkyrimSeClassicBs100 };
struct NifProfile {
    uint32_t bs_version, export_strings;
    bool narrow_triangles, force_f32, node_effects, particle_tail, embedded_material;
};
inline constexpr NifProfile fo4_profile{130,4,false,false,false,false,false};
inline constexpr NifProfile classic_profile{100,3,true,true,true,true,true};
// Skyrim LE keeps the pre-BS100 layout: geometry lives in a separate NiTriShapeData
// block and the node effects list is the same. The BS-version field in the stream is
// what selects this profile, not the caller's game id.
inline constexpr NifProfile classic_le_profile{83,3,true,true,true,false,true};
inline constexpr const NifProfile& nif_profile(NifDialect dialect) {
    return dialect==NifDialect::Fo4Bs130?fo4_profile:classic_profile;
}
constexpr uint32_t no_ref = 0xffffffff;
inline void fail(std::string_view code, std::string_view field, size_t offset, std::string_view message) {
    throw Error(std::string(code),std::string(message),Json::Object{{"field",field},{"source_offset",offset}});
}
inline void count(Reader& r,size_t n,size_t stride,std::string_view field,size_t limit=200000) {
    if(n>limit)fail("resource_limit",field,r.offset(),"Count exceeds parser budget");
    r.require(checked_multiply(n,stride,field));
}
inline float finite(Reader& r) {
    auto at=r.offset();float f=r.f32();
    if(!std::isfinite(f))fail("malformed_input","float",at,"Nonfinite consumed number");return f;
}
inline std::string hex(std::span<const uint8_t> b) {
    constexpr char digits[]="0123456789abcdef";std::string s;s.reserve(b.size()*2);
    for(auto v:b){s+=digits[v>>4];s+=digits[v&15];}return s;
}
inline Json matrix_json(const Mat4& m) { auto j=Json::array();for(float f:m.m)j.push_back(f);return j; }
inline Json vector_json(Vec3 v) { return Json::Array{v.x,v.y,v.z}; }
inline Json uv_json(Vec2 v) { return Json::Array{v.x,v.y}; }
inline Json source_json(const SourceFile& f) {
    return Json::Object{{"logical_path",f.logical_path},{"physical_path",path_to_utf8(f.physical_path)},{"size",f.size},{"sha256",f.sha256}};
}
inline void feature(std::vector<std::string>& list,std::string value) {
    if(std::find(list.begin(),list.end(),value)==list.end())list.push_back(std::move(value));
}
inline std::string texture_path(std::string_view input) {
    auto result=normalize_logical_path(input);
    // Vanilla BS100 models occasionally retain the authoring build root, for example
    // "skyrimhd/build/pc/data/textures/..." or "dlc02/build/pc/data/textures/...".
    // Strip that one leading component run, after full path validation, and only when
    // what follows is still a Data-relative texture path.
    constexpr std::string_view build_root="build/pc/data/";
    if(const auto at=result.find(build_root);at!=std::string::npos&&(at==0||result[at-1]=='/')) {
        const std::string_view tail=std::string_view(result).substr(at+build_root.size());
        if(tail.starts_with("textures/"))result.erase(0,at+build_root.size());
    }
    // FaceGen and some BS100 texture sets encode a Data-relative path.
    // Validate before stripping the exact prefix; a later Data is a real folder.
    if(result.starts_with("data/textures/"))result.erase(0,5);
    if(!result.starts_with("textures/"))result="textures/"+result;
    if(!result.ends_with(".dds"))throw Error("unsupported_format","Diffuse requires a DDS logical path",Json::Object{{"logical_path",result}});
    return result;
}
inline bool project_authored_alpha(LocalMaterial& m,bool blend,bool cutout) {
    // Do not reinterpret opaque-alpha decals or tested foliage as glass.
    if(!blend||cutout||!std::isfinite(m.alpha)||m.alpha<0||m.alpha>=1)return false;
    m.alpha_blend=true;m.alpha_test=false;m.z_test=true;m.z_write=false;m.preview_alpha_blend=true;
    return true;
}
inline bool valid_emission(const LocalEmission& e) {
    for(float v:{e.color.x,e.color.y,e.color.z,e.multiplier})if(!std::isfinite(v)||v<0)return false;
    return true;
}
LocalMaterial read_material(const FileData&,std::vector<std::string>& unsupported,std::vector<std::string>& unconsumed);
std::shared_ptr<const DdsTexture> read_dds(std::shared_ptr<const FileData>);
std::shared_ptr<const Tes5Cube> read_tes5_environment(std::shared_ptr<const FileData>);
Json sample_probe(const DdsTexture&,Vec2 source_uv,const LocalMaterial&);
struct Shape {
    uint32_t block{},shader{no_ref},alpha{no_ref};std::string name;Mat4 local;
    std::vector<Vertex> vertices;std::vector<uint32_t> indices;Json metadata;
    // BSVertexData shading frames, one per vertex, only when the descriptor
    // carries both normal and tangent. Empty means the stream was not present,
    // never "present but dropped": the export path refuses an incomplete roster.
    std::vector<ShadingFrame> frames;
    // Descriptor declares no UV channel; the vertex UVs stay zero.
    bool uv_absent{};
    // Effect meshes (fog cards, light shafts, glow rings) carry a
    // BSEffectShaderProperty whose additive blend is not projected yet; the export
    // path leaves those surfaces out instead of drawing them as opaque planes.
    bool effect_shader{};
    // NiAlphaProperty declares an alpha test (flags bit 9). Trees and foliage depend
    // on it: without the test the leaf cards draw as opaque rectangles whose
    // transparent texels are black, which is the floating black blob in the frame.
    bool alpha_test{};
    // Authored NiAlphaProperty threshold (the byte after the flags). A BGSM declares the
    // same value as iAlphaTestRef; a texture-set material has no BGSM, so FaceGen hair
    // (90) and lashes (128) carry their cutout reference here instead.
    bool alpha_test_ref_authored{};
    uint8_t alpha_test_ref{128};
    // NiAlphaProperty blending (flags bit 0) without the test bit: a blended decal or
    // stain. Drawn opaque it paints a dark sheet, so the export projects it as a cutout.
    bool alpha_blend{}, alpha_source_over{};
    std::vector<std::array<uint8_t,4>> rgba8;
};
struct Nif {
    std::vector<Shape> shapes;
    struct Instance { size_t shape{};Mat4 world; };
    std::vector<Instance> instances;
    std::vector<std::string> material_names;
    struct VertexUse {bool rgb,alpha;};
    std::map<uint32_t,VertexUse> lighting_vertex_flags;
    std::vector<std::optional<LocalMaterial>> inline_materials;
    std::map<size_t,std::string> hair_gradients; // FO4 texture set slot 3, by shader
    // Indexed by shader block. The classic single-layer path cannot sample the
    // scene behind a refraction surface; it must not draw the distortion texture.
    std::vector<bool> refraction_shaders,fire_refraction_shaders;
    Json metadata;
    std::vector<std::string> unsupported,unconsumed;
};
inline void apply_lighting_vertex_flags(const Nif& nif,const Shape& shape,Surface& surface) {
    if(shape.rgba8.empty())return;
    const auto found=nif.lighting_vertex_flags.find(shape.shader);
    if(found==nif.lighting_vertex_flags.end())return;
    surface.vertex_rgb=found->second.rgb;
    surface.vertex_alpha=found->second.alpha&&(shape.alpha_test||shape.alpha_blend)&&
        (surface.material.alpha_test||surface.material.preview_alpha_blend);
    if(surface.vertex_rgb||surface.vertex_alpha)surface.rgba8=shape.rgba8;
}
Nif read_nif(const FileData&,NifDialect dialect=NifDialect::Fo4Bs130,const FileData* skeleton=nullptr,
             const Fo4IdlePose* idle=nullptr);
// Preview-only adapters may retain a draw with a neutral missing colour.
// The standalone inspection and strict loaders still require each authored DDS.
LoadedAsset fo4_preview(ResourceProvider&,std::string_view,const Fo4FaceGen*);
LoadedAsset tes5_preview(ResourceProvider&,std::string_view,std::string_view,const Fo4IdlePose*);
inline void missing_diffuse(LocalMaterial& material,LoadedAsset& asset) {
    feature(asset.unconsumed_features,"missing_diffuse_placeholder:"+material.diffuse_logical);
    material.diffuse_logical.clear();
    material.missing_diffuse_placeholder=true;
}
struct NifTextureDependencies {
    std::vector<std::string> materials, textures;
    std::vector<Error> skipped;
};
NifTextureDependencies read_nif_texture_dependencies(const FileData&,NifDialect);
std::vector<std::string> read_fo4_material_texture_slots(const FileData&);
} // namespace bgs::scene::assets
