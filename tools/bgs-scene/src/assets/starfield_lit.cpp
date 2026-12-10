#include "detail.hpp"
#include "bgs_scene/lit_asset.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include "lit_assembly_internal.hpp"

namespace bgs::scene {
namespace {
using lit_assembly::role_names;
std::string_view binding_name(LitBindingKind kind) {
    switch(kind) {
    case LitBindingKind::texture:return "texture";
    case LitBindingKind::authored_constant:return "authored_constant";
    case LitBindingKind::reference_default:return "reference_default";
    }
    throw Error("invalid_lit_binding","Unknown lit binding kind");
}
Json channels_json(const std::array<float,4>& values) {
    return Json::Array{values[0],values[1],values[2],values[3]};
}
Json texture_json(const DdsTexture& t,LitRole role) {
    using namespace assets;
    if(!t.file)throw Error("missing_asset","Lit texture lost its physical source");
    auto mips=Json::array();
    for(const auto& mip:t.mips)mips.push_back(Json::Object{{"width",mip.width},{"height",mip.height},
        {"row_pitch",mip.row_pitch},{"source_offset",mip.offset},{"size_bytes",mip.size_bytes}});
    const char* format="unknown";
    switch(t.format) {
    case TextureFormat::Bc1:format="BC1";break;
    case TextureFormat::Bc3:format="BC3";break;
    case TextureFormat::Rgba8:format="RGBA8";break;
    case TextureFormat::Bc4Unorm:format="BC4_UNORM";break;
    case TextureFormat::Bc5Snorm:format="BC5_SNORM";break;
    }
    return Json::Object{{"source",source_json(t.file->source)},{"format",format},
        {"role",role_names.at(size_t(role))},{"width",t.width},{"height",t.height},
        {"mips",std::move(mips)},{"header_bytes",t.header_bytes},{"dxgi_format",t.dxgi_format},
        {"srgb_tagged",t.srgb_tagged},{"sampling_domain",role==LitRole::color?"sRGB RGB decoded to linear":"linear; normal BC5 is already signed"},
        {"file_eof",t.file->bytes.size()}};
}
Json uv_json(const PbrUvProjection& uv) {
    return Json::Object{{"source_channel",uv.source_channel},{"coordinates",uint32_t(uv.coordinates)},
        {"scale",Json::Array{uv.scale.x,uv.scale.y}},{"offset",Json::Array{uv.offset.x,uv.offset.y}},
        {"address",uint32_t(uv.address)},{"evidence",uv.evidence}};
}
Json mask_json(const ScalarMaskInputs& input,ScalarMaskPurpose expected) {
    const auto& p=input.projection;
    if(p.purpose!=expected||(p.kind!=ScalarMaskKind::texture&&p.kind!=ScalarMaskKind::authored_constant&&p.kind!=ScalarMaskKind::reference_one))
        throw Error("invalid_lit_binding","Unknown or swapped serialized mask purpose/kind");
    const bool file=p.kind==ScalarMaskKind::texture;
    if(file!=bool(input.texture)||(file?p.logical_path.empty():!p.logical_path.empty()))
        throw Error("invalid_lit_binding","Mask projection/actual resource disagree");
    Json texture;
    if(file) {
        const auto& t=*input.texture;
        if(!t.file||t.format!=TextureFormat::Bc4Unorm||t.srgb_tagged)
            throw Error("invalid_lit_binding","Serialized scalar mask lacks actual linear BC4 bytes");
        auto mips=Json::array();for(const auto& mip:t.mips)mips.push_back(Json::Object{{"width",mip.width},{"height",mip.height},
            {"row_pitch",mip.row_pitch},{"source_offset",mip.offset},{"size_bytes",mip.size_bytes}});
        texture=Json::Object{{"source",assets::source_json(t.file->source)},{"format","BC4_UNORM"},{"purpose",uint32_t(expected)},
            {"sampling_domain","linear scalar R; purpose-qualified, not an AO role"},{"width",t.width},{"height",t.height},
            {"header_bytes",t.header_bytes},{"dxgi_format",t.dxgi_format},{"srgb_tagged",t.srgb_tagged},
            {"mips",std::move(mips)},{"file_eof",t.file->bytes.size()}};
    }
    return Json::Object{{"purpose",uint32_t(p.purpose)},{"kind",uint32_t(p.kind)},{"logical_path",p.logical_path},
        {"linear_r",p.linear_r},{"uv",uv_json(p.uv)},{"evidence",p.evidence},{"texture",std::move(texture)}};
}
Json two_layer_json(const OpaqueTwoLayerInputs& input) {
    auto layers=Json::array();
    for(size_t i=0;i<input.layers.size();++i) {
        const auto& layer=input.layers[i];const auto& p=layer.projection;auto bindings=Json::array();
        for(size_t role=0;role<5;++role) {
            const auto& binding=p.bindings[role];const bool file=binding.kind==LitBindingKind::texture;
            if(file!=bool(layer.textures[role])||(file?binding.logical_path.empty():!binding.logical_path.empty())||
                (role==0&&binding.kind==LitBindingKind::reference_default))
                throw Error("invalid_lit_binding","Serialized layer projection/actual binding disagree",Json::Object{{"layer_index",i},{"role",role_names[role]}});
            Json texture;if(file)texture=texture_json(*layer.textures[role],LitRole(role));
            bindings.push_back(Json::Object{{"role",role_names[role]},{"kind",binding_name(binding.kind)},
                {"logical_path",binding.logical_path},{"constant",channels_json(binding.constant)},
                {"constant_used",!file},{"constant_domain","shader-domain; linear RGB / signed tangent normal / linear R"},
                {"evidence",binding.evidence},{"texture",std::move(texture)}});
        }
        layers.push_back(Json::Object{{"layer_index",i},{"bindings",std::move(bindings)},{"uv",uv_json(p.uv)},
            {"normal_strength",p.normal_strength},{"evidence",p.evidence},
            {"color_transform",Json::Object{{"operation",uint32_t(p.color_transform.operation)},
                {"linear_tint",channels_json(p.color_transform.linear_tint)},{"evidence",p.color_transform.evidence}}}});
    }
    const auto& b=input.blender;
    return Json::Object{{"expression","reference-opaque-two-layer-v1"},{"layers",std::move(layers)},
        {"blender",Json::Object{{"position",b.position},{"effective_contrast_uniform",b.effective_contrast_uniform},
            {"mask_intensity",b.mask_intensity},{"vertex_channel",uint32_t(b.vertex_channel)},
            {"use_vertex_mask",b.use_vertex_mask},{"use_detail_mask",b.use_detail_mask},{"normal_mode",uint32_t(b.normal_mode)},
            {"channels",Json::Object{{"color",b.channels.color},{"metalness",b.channels.metalness},{"roughness",b.channels.roughness},
                {"normal",b.channels.normal},{"occlusion",b.channels.occlusion}}},{"evidence",b.evidence}}},
        {"blender_mask",mask_json(input.blender_mask,ScalarMaskPurpose::blender)},
        {"detail_mask",mask_json(input.detail_mask,ScalarMaskPurpose::global_detail)},
        {"detail_enabled",input.detail_enabled},{"evidence",input.evidence}};
}
Json streams_json(const LitVertexStreams& streams) {
    auto colors=Json::array(),uv2=Json::array();
    for(const auto& c:streams.rgba8)colors.push_back(Json::Array{c[0],c[1],c[2],c[3]});
    for(const auto& uv:streams.uv2)uv2.push_back(Json::Array{uv.x,uv.y});
    return Json::Object{{"rgba8",std::move(colors)},{"uv2",std::move(uv2)},
        {"rgba8_count",streams.rgba8.size()},{"uv2_count",streams.uv2.size()},{"rgba8_stride",4u},{"uv2_stride",8u},
        {"saved_bytes",lit_assembly::surface_stream_bytes(streams)},
        {"wire_policy","same mesh parse; source BGRA bytes 2,1,0,3 -> RGBA8; independent UV2 half2 -> float2"},
        {"ownership","asset-owned immutable streams; scene draws borrow"}};
}
}

LitAsset load_starfield_lit_geometry(ResourceProvider& provider,std::string_view logical_nif,
    const FileData& cdb,uint32_t geometry_block,uint8_t mesh_slot) {
    using namespace assets;
    const auto logical=normalize_logical_path(logical_nif);
    if(!logical.starts_with("meshes/")||!logical.ends_with(".nif"))
        throw Error("unsupported_format","Requires a meshes/... .nif logical path");
    if(mesh_slot!=0)throw Error("invalid_arguments","Lit geometry currently requires explicit external mesh slot 0");
    LitAsset result;auto& base=result.base;base.game="starfield";
    lit_assembly::Resources resources{provider,base,logical};
    const auto nif=resources.required(logical);base.nif=nif->source;
    auto binding=read_starfield_geometry_binding(*nif,geometry_block,mesh_slot);
    lit_assembly::validate_selected_binding(binding,mesh_slot);
    const auto& slot=binding.mesh_slots.at(mesh_slot);
    const auto mesh_file=resources.required(slot.logical_mesh);
    auto shading=read_starfield_shading_mesh(*mesh_file);
    lit_assembly::validate_counts(shading,binding,mesh_slot);
    const auto context=lit_assembly::mesh_context(shading,binding,mesh_slot);
    // Exactly one projector call and one caller-owned CDB. No public inspection
    // or old assembler call (which would parse the CDB and load color twice).
    auto projection=project_starfield_lit_material(cdb,binding.logical_material,context);resources.add_source(cdb.source);
    lit_assembly::append_surface(result,resources,binding,mesh_slot,std::move(shading),std::move(projection),false);
    base.unconsumed_features={"Other NIF geometry blocks are not selected or drawn",
        "Reference material interpretation, not Starfield game lighting or full CE2 shader semantics",
        "NIF-root coordinates are not REFR placement or validated game-world units"};
    result.evidence=Json::Object{{"mode","reference-studio-ggx-v1"},{"authority","reference-not-game"},
        {"scene_scope","selected-geometry-only"},{"whole_weapon_claim",false},{"engine_lighting_claim",false},
        {"game_shader_claim",false},{"complete_pbr_claim",false},{"provider_scope",provider.scope()},
        {"binding",starfield_geometry_binding_to_json(binding)},
        {"required_resource_policy","one actual selected NIF, declared mesh, caller CDB and actual nonempty channel DDS files; constants have no SourceFile"},
        {"cache_policy","file bytes by normalized path; decoded DDS by normalized path AND LitRole"},
        {"diagnostic_overrides_applied",false},{"v_flip",false}};
    base.metadata=result.evidence;return result;
}

Json lit_asset_to_json(const LitAsset& asset) {
    using namespace assets;
    if(asset.inputs.size()!=asset.base.surfaces.size())throw Error("invalid_lit_binding","Lit inputs must match actual NIF surfaces one-to-one");
    auto inputs=Json::array();
    for(size_t surface_index=0;surface_index<asset.inputs.size();++surface_index) {
        lit_assembly::validate_surface_input_arm(asset.inputs[surface_index]);
        if((asset.base.surfaces[surface_index].material.root_template=="reference-opaque-two-layer-v1")!=bool(asset.inputs[surface_index].two_layer))
            throw Error("invalid_lit_binding","Raster template and selected lit input arm disagree");
        if(asset.inputs[surface_index].two_layer) {
            const auto& input=asset.inputs[surface_index];const auto& surface=asset.base.surfaces[surface_index];
            if(surface.material.root_template!="reference-opaque-two-layer-v1"||!surface.material.diffuse_logical.empty()||surface.diffuse)
                throw Error("invalid_lit_binding","Two-layer raster must not proxy a legacy diffuse material");
            auto frames=Json::array();for(const auto& frame:input.frames)
                frames.push_back(Json::Object{{"normal",vector_json(frame.normal)},{"tangent",vector_json(frame.tangent)},{"handedness",frame.handedness}});
            inputs.push_back(Json::Object{{"surface_index",surface_index},{"frames",std::move(frames)},
                {"frame_count",input.frames.size()},{"frame_stride",sizeof(ShadingFrame)},
                {"two_layer",two_layer_json(*input.two_layer)},{"surface_streams",streams_json(*input.surface_streams)}});
            continue;
        }
        const auto& input=asset.inputs[surface_index];auto bindings=Json::array(),frames=Json::array();
        for(size_t i=0;i<input.material.bindings.size();++i) {
            const auto& binding=input.material.bindings[i];Json texture;
            if(input.textures[i])texture=texture_json(*input.textures[i],LitRole(i));
            bindings.push_back(Json::Object{{"role",role_names[i]},{"kind",binding_name(binding.kind)},
                {"logical_path",binding.logical_path},{"constant",channels_json(binding.constant)},
                {"constant_domain","shader-domain; linear RGB / signed tangent normal / linear R"},
                {"constant_used",binding.kind!=LitBindingKind::texture},{"evidence",binding.evidence},{"texture",std::move(texture)}});
        }
        for(const auto& frame:input.frames)frames.push_back(Json::Object{{"normal",vector_json(frame.normal)},
            {"tangent",vector_json(frame.tangent)},{"handedness",frame.handedness}});
        Json entry=Json::Object{{"surface_index",surface_index},{"bindings",std::move(bindings)},
            {"normal_strength",input.material.normal_strength},{"frames",std::move(frames)},
            {"frame_count",input.frames.size()},{"frame_stride",sizeof(ShadingFrame)},
            {"material_evidence",input.material.evidence},{"material_source",source_json(input.material.base.source)}};
        const auto& transform=input.material.color_transform;
        // Legacy default-null identity emits exactly the old evidence shape.
        if(transform.operation!=LitColorOperation::identity||transform.evidence!=Json{})
            entry["color_transform"]=Json::Object{{"operation",uint32_t(transform.operation)},
                {"linear_tint",channels_json(transform.linear_tint)},{"evidence",transform.evidence}};
        inputs.push_back(std::move(entry));
    }
    return Json::Object{{"base",asset_to_json(asset.base)},{"inputs",std::move(inputs)},
        {"evidence",asset.evidence},{"authority","reference-not-game"},{"engine_lighting_claim",false},{"complete_pbr_claim",false}};
}
} // namespace bgs::scene
