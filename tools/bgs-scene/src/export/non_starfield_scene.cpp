// Non-starfield export scene assembly.
//
// These adapters have no separate material CDB and (for now) no decoded
// per-vertex shading frames: the surface NIF is both the geometry and the
// material origin, and materials are the NIF-embedded lighting with a single
// slot-0 diffuse texture. The package still describes every stream explicitly,
// it just reports an empty frame stream instead of inventing one.
#include "bgs_scene/lit_export_view.hpp"
#include "bgs_scene/asset.hpp"
#include <array>
#include <algorithm>
#include <string>
#include <vector>

namespace bgs::scene {
namespace {
// Shader-domain authored constants for the roles a NIF-embedded lighting
// material does not author. Color with no diffuse keeps an opaque white value.
constexpr std::array<std::array<float,4>,5> role_defaults{{
    {1,1,1,1}, // color
    {0,0,1,0}, // normal (signed tangent XY + Z)
    {1,0,0,0}, // roughness
    {0,0,0,0}, // metalness
    {1,0,0,0}, // occlusion
}};
std::string material_name(std::string_view nif_logical) {
    constexpr std::string_view prefix="meshes/";
    if(!nif_logical.starts_with(prefix))
        throw Error("malformed_input","Non-starfield material identity requires a meshes/ NIF path");
    return normalize_logical_path("materials/"+std::string(nif_logical.substr(prefix.size()))+".mat");
}
void require_opaque(const Surface& surface,std::string_view game) {
    const auto& m=surface.material;
    // Alpha, alpha-test and two-sided state project through the opaque arm with the
    // authored cutout mask (the same alpha-test approximation the NiAlphaProperty
    // note records); only a surface that cannot be depth-composited stays fatal.
    if(!m.z_test||!m.z_write)
        throw Error("unsupported_feature","Non-starfield export is limited to the opaque single-layer subdomain",
            Json::Object{{"game",game},{"surface",surface.name},{"block",surface.block_index},
                {"alpha",m.alpha},{"alpha_blend",m.alpha_blend},{"alpha_test",m.alpha_test},
                {"two_sided",m.two_sided},{"z_test",m.z_test},{"z_write",m.z_write}});
}
// The projected material of this domain is the opaque NIF-embedded diffuse arm.
// Four BS100 reader notes describe alpha/shader inputs that arm deliberately does
// not consume, and the package states them instead of decoding them: vertex colors
// leave the rgba8 stream empty with vertex_color_affects_material false, the
// skin/vertex-alpha/colors/palette shader flags do not change this draw state (the
// reader already refuses nonopaque/refraction/depth/animation shaders), and an
// NiAlphaProperty is projected as alpha-test rather than as blended transparency -
// the shape is drawn with its authored cutout mask, so the surface stays in the
// opaque draw arm and the note is recorded in export_accepted_approximations for
// the caller to audit. Anything outside these exact notes stays fatal, so a new
// shape property can never be exported by omission.
constexpr std::string_view accepted_notes[]{
    "NIF vertex colors on block ",
    "classic skin/vertex alpha/colors/palette shader on block ",
    "NIF AlphaProperty dependency on block ",
    "NIF block type NiAlphaProperty at ",
    "NIF block type BSInvMarker at ",
    "NIF block type BSFurnitureMarkerNode at ",
    "NIF block type BSFurnitureMarker at ",
    "lighting_subtype_admitted_as_default:",
    "block_tail_admitted_as_default:",
    "shading_frame_admitted_as_default:",
    "vertex_layout_admitted_partial:"};
Json notes_json(const std::vector<std::string>& notes) {
    auto array=Json::array();
    for(const auto& note:notes)array.push_back(note);
    return array;
}
void classify(LoadedAsset& base) {
    std::vector<std::string> fatal,accepted;
    for(const auto& note:base.unsupported_features) {
        const auto matches=std::any_of(std::begin(accepted_notes),std::end(accepted_notes),
            [&](std::string_view prefix){return std::string_view(note).starts_with(prefix);});
        (matches?accepted:fatal).push_back(note);
    }
    if(!fatal.empty())
        throw Error("unsupported_feature","Non-starfield export source has a feature this projection does not cover",
            Json::Object{{"unsupported_features",notes_json(fatal)},
                {"accepted_approximations",notes_json(accepted)}});
    base.unsupported_features.clear();
    for(const auto& note:accepted)base.unconsumed_features.push_back(note);
    // The exact set this export absorbed is reported in the asset evidence, so
    // the acceptance is a recorded decision rather than a silent removal.
    if(!accepted.empty())base.metadata["export_accepted_approximations"]=notes_json(accepted);
}
LitAsset load_bs100_object_impl(ResourceProvider& provider,std::string_view logical_nif,std::string_view game,
    uint32_t root_block,const LitObjectLimits& limits,detail::LitExportBudgetState& budget) {
    // The BS100 asset reader selects the whole NIF; there is no footer root
    // selection in this domain yet, so a nonzero root must not silently pass.
    if(root_block!=0)
        throw Error("unsupported_feature","Non-starfield export loads the whole NIF and requires root_block 0",
            Json::Object{{"game",game},{"root_block",root_block}});
    const auto logical=normalize_logical_path(logical_nif);
    LoadedAsset base=game=="skyrim-ng"?load_skyrim_ng_asset(provider,logical):load_skyrim_se_classic_asset(provider,logical);
    classify(base);
    if(base.surfaces.empty())
        throw Error("unsupported_feature","Non-starfield export requires at least one BS100 draw surface",
            Json::Object{{"game",game},{"logical_nif",logical}});
    if(base.surfaces.size()>limits.max_surfaces)
        throw Error("resource_limit","Object surface count exceeds the object limit",
            Json::Object{{"limit",limits.max_surfaces},{"observed",base.surfaces.size()}});
    LitAsset result;result.base=std::move(base);
    const auto count=result.base.surfaces.size();
    const auto nif=result.base.nif;
    const auto logical_material=material_name(nif.logical_path);
    auto retention=std::make_shared<LitExportRetention>();
    retention->surfaces.resize(count);
    result.inputs.reserve(count);
    uint64_t geometry=0;
    for(size_t i=0;i<count;++i) {
        const auto& surface=result.base.surfaces[i];
        require_opaque(surface,game);
        // Frames are mandatory now that the reader decodes them: a surface whose
        // descriptor carried no normal/tangent pair has no authored frame, and
        // inventing one would silently replace the source shading basis.
        if(surface.frames.size()!=surface.vertices.size())
            throw Error("unsupported_feature","Non-starfield export requires one decoded shading frame per vertex",
                Json::Object{{"game",game},{"surface",surface.name},{"block",surface.block_index},
                    {"vertices",surface.vertices.size()},{"frames",surface.frames.size()}});
        LitSurfaceInputs input;
        input.frames=surface.frames;
        // surface_streams/two_layer stay null: the legacy single-layer arm is the
        // honest description of an embedded material.
        auto& material=input.material;
        material.base=surface.material; // NIF receipt, shared with the geometry source
        material.normal_strength=1;
        for(size_t role=0;role<5;++role) {
            material.bindings[role].kind=LitBindingKind::authored_constant;
            material.bindings[role].constant=role_defaults[role];
        }
        if(surface.diffuse) {
            material.bindings[0].kind=LitBindingKind::texture;
            material.bindings[0].logical_path=surface.material.diffuse_logical;
            input.textures[0]=surface.diffuse;
        } else {
            material.bindings[0].constant=role_defaults[0];
        }
        auto& retained=retention->surfaces[i];
        retained.mesh_source=nif; // whole-NIF geometry, one implicit mesh slot
        retained.logical_material=logical_material;
        retained.mesh_slot=0;
        retained.uv1_count=uint32_t(surface.vertices.size());
        retained.uv2_count=0;
        retained.color_count=0;
        retained.streams=std::make_shared<const LitVertexStreams>(); // both streams empty
        geometry=detail::export_add(geometry,detail::export_add(
            detail::export_add(detail::export_product(surface.vertices.size(),sizeof(Vertex)),
                detail::export_product(surface.indices.size(),sizeof(uint32_t))),
            detail::export_product(surface.frames.size(),sizeof(ShadingFrame))));
        result.inputs.push_back(std::move(input));
    }
    const auto input_bytes=detail::export_source_union_bytes(result.base.required_files);
    if(input_bytes>limits.max_input_bytes)
        throw Error("resource_limit","Object input bytes exceed the object budget",
            Json::Object{{"limit",limits.max_input_bytes},{"observed",input_bytes}});
    if(geometry>limits.max_geometry_bytes)
        throw Error("resource_limit","Object geometry bytes exceed the object budget",
            Json::Object{{"limit",limits.max_geometry_bytes},{"observed",geometry}});
    retention->input_bytes=input_bytes;
    retention->geometry_bytes=geometry;
    result.evidence=Json::Object{{"mode","non-starfield-embedded-material-export-v1"},{"adapter",game},
        {"material_origin","surface NIF embedded lighting; slot-0 diffuse DDS is the only external texture"},
        {"material_expression","single-layer-v1; unauthored roles are authored constants, not game observations"},
        {"shading_frames","decoded from BSVertexData: ByteVector3 normal + Bitangent Y, ByteVector3 tangent + Bitangent Z, Bitangent X in the position triplet's fourth slot; byte lanes map [0,255] to [-1,1] and handedness is the sign of the bitangent against cross(normal,tangent)"},
        {"lighting","default single-layer shading; not a full PBR authoring replacement"},
        {"nif",nif.logical_path},{"surfaces",count}};
    budget.stats.max_object_input_bytes=std::max(budget.stats.max_object_input_bytes,input_bytes);
    budget.stats.max_object_geometry_bytes=std::max(budget.stats.max_object_geometry_bytes,geometry);
    budget.pending(geometry);
    budget.observe();
    result.export_retention=std::move(retention);
    return result;
}
} // namespace

LitAsset detail::load_skyrim_se_classic_lit_object_for_export(ResourceProvider& provider,std::string_view logical_nif,
    const FileData* cdb,uint32_t root_block,const LitObjectLimits& limits,LitExportBudgetState& budget) {
    if(cdb)throw Error("invalid_arguments","Non-starfield object export must not carry an explicit CDB");
    return load_bs100_object_impl(provider,logical_nif,"skyrim-se-classic",root_block,limits,budget);
}
LitAsset detail::load_skyrim_ng_lit_object_for_export(ResourceProvider& provider,std::string_view logical_nif,
    const FileData* cdb,uint32_t root_block,const LitObjectLimits& limits,LitExportBudgetState& budget) {
    if(cdb)throw Error("invalid_arguments","Non-starfield object export must not carry an explicit CDB");
    return load_bs100_object_impl(provider,logical_nif,"skyrim-ng",root_block,limits,budget);
}

LitExportScene load_non_starfield_lit_scene_for_export(ResourceProvider& provider,std::string_view game,
    std::span<const LitModelSpec> models,std::span<const LitInstanceSpec> instances,
    const LitSceneLimits& limits,const LitExportLoadPolicy& policy) {
    validate_lit_scene_request(models,instances,limits);
    detail::validate_export_load_policy(policy);
    detail::LitExportObjectLoader loader{};
    if(game=="skyrim-se-classic")loader=&detail::load_skyrim_se_classic_lit_object_for_export;
    else if(game=="skyrim-ng")loader=&detail::load_skyrim_ng_lit_object_for_export;
    else throw Error("unsupported_game","Non-starfield scene export is not wired for this adapter yet",
        Json::Object{{"game",game},{"wired",Json::Array{"skyrim-se-classic","skyrim-ng"}}});
    LitExportScene result;result.explicit_cdb=false;
    detail::LitExportBudgetState budget{policy,result.stats};budget.observe();
    result.scene=detail::load_starfield_lit_scene_impl(provider,nullptr,models,instances,limits,&budget,loader);
    // A roster whose every model was skipped still has to say why: the empty-scene
    // request check would otherwise mask the recorded skip reasons.
    if(result.scene.models.empty()&&!result.scene.skipped.empty()) {
        Json::Array notes;for(const auto& s:result.scene.skipped)notes.push_back(s);
        throw Error("unsupported_feature","Every model in the roster was skipped",
            Json::Object{{"skipped",std::move(notes)}});
    }
    (void)make_lit_export_view(result);
    return result;
}
} // namespace bgs::scene
