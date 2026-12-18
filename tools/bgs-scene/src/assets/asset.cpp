#include "detail.hpp"
#include <map>

namespace bgs::scene {
LoadedAsset load_fo4_asset(ResourceProvider& provider,std::string_view logical_nif) {
    return load_fo4_asset(provider,logical_nif,nullptr);
}
static LoadedAsset load_fo4_impl(ResourceProvider& provider,std::string_view logical_nif,const Fo4FaceGen* face,bool preview);
LoadedAsset load_fo4_asset(ResourceProvider& provider,std::string_view logical_nif,const Fo4FaceGen* face) {
    return load_fo4_impl(provider,logical_nif,face,false);
}
LoadedAsset assets::fo4_preview(ResourceProvider& provider,std::string_view logical_nif,const Fo4FaceGen* face) {
    return load_fo4_impl(provider,logical_nif,face,true);
}
static LoadedAsset load_fo4_impl(ResourceProvider& provider,std::string_view logical_nif,const Fo4FaceGen* face,bool preview) {
    using namespace assets;
    auto path=normalize_logical_path(logical_nif);
    if(!path.starts_with("meshes/")||!path.ends_with(".nif"))throw Error("unsupported_format","Requires a meshes/... .nif logical path");
    LoadedAsset result;result.game="fallout4";
    std::map<std::string,std::shared_ptr<const FileData>> files;
    auto required=[&](std::string_view logical) {
        auto normalized=normalize_logical_path(logical);auto i=files.find(normalized);if(i!=files.end())return i->second;
        std::shared_ptr<const FileData> file;
        try{file=provider.read(normalized);}catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"required_dependency",normalized},{"input",path},{"detail",e.context()}});}
        if(!file)throw Error("missing_asset","Resource provider returned no file",Json::Object{{"required_dependency",normalized}});
        files.emplace(normalized,file);result.required_files.push_back(file->source);return file;
    };
    auto source=required(path);result.nif=source->source;
    std::shared_ptr<const FileData> rig;
    std::vector<std::string> appearance_notes;
    auto optional=[&](const std::string& logical)->std::shared_ptr<const FileData> {
        if(logical.empty())return {};
        try {return required(logical);}
        catch(const Error& e) {
            if(e.code()!="missing_asset")throw;
            feature(appearance_notes,"facegen_optional_missing:"+logical);
            return {};
        }
    };
    if(face)rig=optional(face->skeleton);
    const auto* idle=face?face->idle.get():nullptr;
    // A shared idle pose can also be bound to clothes and skin. It must not
    // route them through the FaceGen-specific material or damage-cap logic.
    if(!path.starts_with("meshes/actors/character/facegendata/facegeom/"))face=nullptr;
    auto nif=read_nif(*source,NifDialect::Fo4Bs130,rig.get(),idle);
    result.unsupported_features=std::move(nif.unsupported);result.unconsumed_features=std::move(nif.unconsumed);
    std::map<std::string,LocalMaterial> materials;
    std::map<std::string,std::shared_ptr<const DdsTexture>> textures;
    for(const auto& instance:nif.instances) {
        const auto& shape=nif.shapes.at(instance.shape);const auto& material_path=nif.material_names.at(shape.shader);
        if(face) {
            // Intact actors do not display the exposed neck cap. Eye wetness is
            // an environment overlay, not a flat grey shell. Slot 30 replaces
            // the top hair, but leaves facial hair and the underlying hairline.
            const auto reason=shape.name.ends_with("NeckGore")?"intact_neck":
                (shape.name.ends_with("EyesHumanWet")&&shape.alpha_blend)?"eye_wet_overlay":
                (face->hair_top_covered&&shape.name.starts_with("Hair")&&
                 shape.name.find("Hairline")==std::string::npos)?"hair_top_covered":nullptr;
            if(reason) {
                feature(result.unconsumed_features,std::string("facegen_")+reason+":block "+std::to_string(shape.block));
                continue;
            }
        }
        LocalMaterial inline_material;
        const LocalMaterial* material_ptr=nullptr;
        if(material_path.empty()) {
            // Texture-set shader admitted by the reader; slot0 diffuse / slot1 normal only.
            if(shape.shader>=nif.inline_materials.size()||!nif.inline_materials[shape.shader]) {
                // Effect meshes (mist, glow sheets, decal planes) are not a base-colour static
                // draw; projecting a neutral opaque sheet over the room is worse than leaving
                // them out, so they are named and dropped.
                if(shape.effect_shader) {
                    feature(result.unconsumed_features,"effect_geometry_not_drawn:block "+std::to_string(shape.block));
                    continue;
                }
                // Otherwise neither a lighting shader nor a texture set authored a material here
                // (or the reader admitted the shape as a default). Keep the draw as a constant
                // neutral surface and record the substitution instead of losing the object.
                inline_material=LocalMaterial{};
                inline_material.source=source->source;
                inline_material.alpha=1;inline_material.z_test=true;inline_material.z_write=true;
                inline_material.metadata["material_mode"]="material_synthesized_default";
                feature(result.unconsumed_features,"material_synthesized_default:block "+std::to_string(shape.block));
                material_ptr=&inline_material;
            } else {
                inline_material=*nif.inline_materials[shape.shader];
                inline_material.source=source->source;
                inline_material.metadata["material_mode"]="texture_set_material_admitted_as_default";
                feature(result.unconsumed_features,"texture_set_material_admitted_as_default");
                material_ptr=&inline_material;
            }
        } else {
            if(!materials.contains(material_path)) {
                auto material_file=required(material_path);
                try{materials.emplace(material_path,read_material(*material_file,result.unsupported_features,result.unconsumed_features));}
                catch(const Error& e){throw Error(e.code(),e.what(),Json::Object{{"required_dependency",material_path},{"detail",e.context()}});}
            }
            material_ptr=&materials.at(material_path);
        }
        auto material=*material_ptr;
        // BGSM wins when both declare a cutoff. A NiAlphaProperty can also be
        // the only authored test on a shape that references an external BGSM.
        if(shape.alpha_test_ref_authored&&!material.alpha_test_ref_authored) {
            material.alpha_test=true;material.alpha_test_ref_authored=true;
            material.alpha_test_ref=shape.alpha_test_ref;
        }
        std::shared_ptr<const DdsTexture> diffuse;
        if(!material.diffuse_logical.empty()) {
            if(!textures.contains(material.diffuse_logical)) {
                try{textures.emplace(material.diffuse_logical,read_dds(required(material.diffuse_logical)));}
                catch(const Error& e){
                    if(!preview||e.code()!="missing_asset")throw Error(e.code(),e.what(),Json::Object{{"required_dependency",material.diffuse_logical},{"detail",e.context()}});
                    missing_diffuse(material,result);
                }
            }
            if(!material.diffuse_logical.empty())diffuse=textures.at(material.diffuse_logical);
            // A validated two-channel normal cannot supply a colour page. Keep
            // authored geometry with the ordinary fileless neutral colour.
            if(diffuse&&diffuse->format==TextureFormat::Bc5Unorm) {
                feature(result.unsupported_features,"texture_role_format_degraded:block "+std::to_string(shape.block)+
                    ":color:"+material.diffuse_logical+":legacy_BC5U_neutral");
                material.diffuse_logical.clear();diffuse.reset();
                material.metadata["diffuse_tint"]="neutral preview: BC5U has no authored RGB colour";
            }
        }
        Surface s;s.block_index=shape.block;s.name=shape.name;s.world=instance.world;
        s.vertices=shape.vertices;s.indices=shape.indices;s.metadata=shape.metadata;
        // Same-parse BSVertexData frames; empty only when the descriptor carried no
        // normal/tangent lanes, never "present but dropped".
        s.frames=shape.frames;s.uv_absent=shape.uv_absent;
        s.material=material;s.diffuse=diffuse;
        if(face&&diffuse) {
            // The generated head page is unique to this NPC. Bind the race base
            // separately; never modify or tint the shared source DDS in place.
            const bool scalp=material.diffuse_logical.find("/actors/character/hair/")!=std::string::npos;
            const bool complexion=material.diffuse_logical.find("/actors/character/facecustomization/")!=std::string::npos;
            if(scalp&&face->rgb)s.hair_rgb=face->rgb;
            if((scalp&&face->index)||complexion) {
                std::string key=scalp?face->lut:face->base;
                try {
                    if(scalp&&key.empty()&&nif.hair_gradients.contains(shape.shader))
                        key=texture_path(nif.hair_gradients.at(shape.shader));
                    if(key.ends_with(".bgsm")) {
                        auto bgsm=optional(key);
                        std::vector<std::string> ignored;
                        key=bgsm?read_material(*bgsm,ignored,ignored).diffuse_logical:std::string{};
                    }
                    if(!key.empty()&&!textures.contains(key)) {
                        if(auto file=optional(key))textures.emplace(key,read_dds(file));
                    }
                    if(auto it=textures.find(key);it!=textures.end()&&it->second!=diffuse) {
                        const auto& page=it->second;
                        if(page->format==TextureFormat::Bc1||page->format==TextureFormat::Bc3||page->format==TextureFormat::Rgba8)
                            s.facegen=Fo4ColorLayer{page,scalp?face->index:std::nullopt};
                    }
                } catch(const Error& e) {
                    if(e.code()=="unsafe_path"||e.code()=="resource_limit")throw;
                    feature(appearance_notes,"facegen_page_invalid:"+key+":"+e.code());
                }
                if(!s.facegen)feature(appearance_notes,"facegen_diffuse_only:block "+std::to_string(shape.block));
            }
        }
        if(material.emissive&&!material.emissive->logical_texture.empty()) {
            const auto& key=material.emissive->logical_texture;
            try {
                if(!textures.contains(key))textures.emplace(key,read_dds(required(key)));
                s.emissive_texture=textures.at(key);
            } catch(const Error& e) {
                // A masked glow is supplementary to a bound diffuse page. A
                // BGEM using its source as the *only* page must still fail.
                if(e.code()!="missing_asset"||(!s.diffuse&&!s.material.missing_diffuse_placeholder))throw;
                s.material.emissive.reset(); // never light the entire unmasked surface
                feature(result.unconsumed_features,"optional_texture_missing:glow:"+key);
            }
        }
        if(s.diffuse&&material.fo4_palette) {
            const auto& key=material.fo4_palette->logical_texture;
            try {
                if(!textures.contains(key))textures.emplace(key,read_dds(required(key)));
                const auto& table=textures.at(key);
                const bool rgba=table->format==TextureFormat::Rgba8&&(!table->swizzled||
                    table->swizzle==std::array<int,4>{2,1,0,3});
                if(!table->cube_or_volume&&(rgba||table->format==TextureFormat::Bc1||table->format==TextureFormat::Bc3||
                    table->format==TextureFormat::Bc7))s.fo4_palette_texture=table;
            } catch(const Error& e) {
                if(e.code()!="missing_asset"&&e.code()!="malformed_input"&&e.code()!="unsupported_format")throw;
            }
            if(!s.fo4_palette_texture)feature(result.unconsumed_features,"FO4_palette_unavailable:"+key);
        }
        // FaceGen uses source-over, often with shader opacity 1, for eyelashes,
        // hairlines and beards. These are soft DDS coverage, not alpha tests.
        if(face&&material_path.empty()&&shape.alpha_source_over&&!material.alpha_test&&diffuse&&
           (diffuse->format==TextureFormat::Bc3||diffuse->format==TextureFormat::Bc1)) {
            s.material.preview_alpha_blend=true;s.material.alpha_blend=true;
            // Hair and beard cards must remain visible from both sides, as
            // on the opaque native preview path. Keep their soft coverage.
            if(s.facegen||s.hair_rgb)s.material.two_sided=true;
            // FaceGen lashes can author gain >1 (e.g. 1.2). The package
            // represents opacity, not gain, and requires it in [0,1].
            s.material.alpha=std::clamp(material.alpha,0.f,1.f);
            if(s.material.alpha!=material.alpha)
                feature(result.unconsumed_features,"facegen_opacity_clamped:block "+std::to_string(shape.block));
            s.material.z_test=true;s.material.z_write=false;
            feature(result.unconsumed_features,"facegen_texture_source_over:block "+std::to_string(shape.block));
        } else if(s.material.preview_alpha_blend||project_authored_alpha(s.material,shape.alpha_blend||material.alpha_blend,shape.alpha_test||material.alpha_test))
            feature(result.unconsumed_features,"authored_alpha_blend:block "+std::to_string(shape.block));
        else if(s.material.alpha_blend&&s.diffuse) {
            s.material.alpha_blend=false;s.material.alpha_test=true;s.material.alpha=1;
            s.material.z_write=true;s.material.z_test=true;
            feature(result.unsupported_features,"alpha_blend->alpha_test:block "+std::to_string(shape.block));
        }
        apply_lighting_vertex_flags(nif,shape,s);
        auto probes=Json::array();
        for(const auto& vertex:s.vertices) {
            expand_bounds(result.world_bounds,transform_point(s.world,vertex.position));
            if(s.diffuse)probes.push_back(sample_probe(*s.diffuse,vertex.uv,s.material));
        }
        s.metadata["diffuse_cpu_probes"]=std::move(probes);result.surfaces.push_back(std::move(s));
    }
    result.unconsumed_features.insert(result.unconsumed_features.end(),appearance_notes.begin(),appearance_notes.end());
    // These three BGSM diagnostics are covered only when every draw using that exact
    // material qualified for one of the documented single-layer treatments: a
    // source-over pass, a cutout, or an authored opacity admitted as opaque (the
    // scene projection sets opacity to full and records the value per block).
    // An unresolved blend or a draw with no diffuse page keeps the notes.
    for(const auto& [path,material]:materials) {
        if(!std::any_of(result.surfaces.begin(),result.surfaces.end(),[&](const Surface& s){return s.material.source.logical_path==path;}))continue;
        if(std::any_of(result.surfaces.begin(),result.surfaces.end(),[&](const Surface& s){return s.material.source.logical_path==path&&
            (!s.diffuse||(s.material.alpha_blend&&!s.material.preview_alpha_blend));}))continue;
        for(const char* note:{"BGSM bAlphaBlend: ","BGSM nonopaque alpha: ","BGSM nonstandard depth state: "})
            std::erase(result.unsupported_features,std::string(note)+path);
    }
    if(result.surfaces.empty()) {
        // A roster ledger must be able to separate "nothing here is displayable" from
        // "this projection lost a real surface", so the refusal names which case it is.
        const bool placeholder=nif.shapes.empty();
        const bool effect_only=!nif.instances.empty()&&std::all_of(nif.instances.begin(),nif.instances.end(),[&](const Nif::Instance& instance){
            return nif.shapes.at(instance.shape).effect_shader;});
        throw Error("unsupported_feature",placeholder?"No drawable geometry: the NIF declares no shape block (placeholder model)":
            effect_only?"No drawable geometry: every reachable shape is an effect-shader surface":
            "No supported reachable draw surfaces");
    }
    result.metadata=Json::Object{{"mode","base-color-local-v1"},{"provider_scope",provider.scope()},{"nif",std::move(nif.metadata)},
        {"required_resource_policy","NIF + each reachable local BGSM + its slot0 DDS, unique logical files; no unused lighting or wet-template loads"},
        {"color_policy","explicit diffuse-role sRGB sampling and sRGB output; legacy DDS does not encode sRGB"},
        {"units","source asset-local coordinates, not validated game-world units"},{"v_flip",false}};
    return result;
}

Json surface_geometry_to_json(const Surface& s) {
    using namespace assets;
    auto positions=Json::array(),uvs=Json::array(),indices=Json::array();
    for(const auto& v:s.vertices){positions.push_back(vector_json(v.position));uvs.push_back(uv_json(v.uv));}
    for(auto i:s.indices)indices.push_back(i);
    // Frames are reported by count and handedness split, not dumped: the payload
    // itself is the export stream, and a per-vertex dump would outweigh the asset.
    size_t positive=0,negative=0;
    for(const auto& f:s.frames)(f.handedness>0?positive:negative)++;
    return Json::Object{{"block_index",s.block_index},{"name",s.name},{"world_matrix",matrix_json(s.world)},
        {"vertex_count",s.vertices.size()},{"triangle_count",s.indices.size()/3},{"positions",std::move(positions)},{"uvs",std::move(uvs)},{"indices",std::move(indices)},
        {"shading_frames",Json::Object{{"count",s.frames.size()},{"handedness_positive",positive},{"handedness_negative",negative}}},
        {"metadata",s.metadata}};
}

Json asset_to_json(const LoadedAsset& asset) {
    using namespace assets;
    auto required=Json::array(),surfaces=Json::array(),unsupported=Json::array(),unconsumed=Json::array();
    size_t vertex_total=0,triangle_total=0;
    for(const auto& f:asset.required_files)required.push_back(source_json(f));
    for(const auto& f:asset.unsupported_features)unsupported.push_back(f);
    for(const auto& f:asset.unconsumed_features)unconsumed.push_back(f);
    for(const auto& s:asset.surfaces) {
        auto surface=surface_geometry_to_json(s);
        vertex_total+=s.vertices.size();triangle_total+=s.indices.size()/3;
        const auto& m=s.material;
        auto material=Json::Object{{"source",source_json(m.source)},{"diffuse_logical",m.diffuse_logical},{"root_template",m.root_template},
            {"uv_scale",uv_json(m.uv_scale)},{"uv_offset",uv_json(m.uv_offset)},{"wrap_u",m.wrap_u},{"wrap_v",m.wrap_v},
            {"alpha",m.alpha},{"alpha_blend",m.alpha_blend},{"alpha_test",m.alpha_test},{"two_sided",m.two_sided},
            {"z_write",m.z_write},{"z_test",m.z_test},{"metadata",m.metadata}};
        if(m.alpha_test_ref_authored) material["alpha_test_ref"]=static_cast<int>(m.alpha_test_ref);
        Json texture;
        if(s.diffuse) {
            const auto& t=*s.diffuse;auto mips=Json::array();
            for(const auto& mip:t.mips)mips.push_back(Json::Object{{"width",mip.width},{"height",mip.height},{"row_pitch",mip.row_pitch},{"source_offset",mip.offset},{"size_bytes",mip.size_bytes}});
            texture=Json::Object{{"source",source_json(t.file->source)},{"format",t.format==TextureFormat::Bc1?"BC1":t.format==TextureFormat::Bc3?"BC3":"RGBA8"},
                {"width",t.width},{"height",t.height},{"mips",std::move(mips)},{"header_bytes",t.header_bytes},{"dxgi_format",t.dxgi_format},
                {"srgb_tagged",t.srgb_tagged},{"srgb_authority",t.dxgi_format==72?"observed DXGI_FORMAT_BC1_UNORM_SRGB (72)":"diffuse-role preview policy, not a legacy header tag"},
                {"raw_header_hex",hex(std::span(t.file->bytes).first(t.header_bytes))},{"file_eof",t.file->bytes.size()}};
        }
        surface["material"]=std::move(material);surface["diffuse"]=std::move(texture);
        surfaces.push_back(std::move(surface));
    }
    return Json::Object{{"game",asset.game},{"nif",source_json(asset.nif)},{"surface_count",asset.surfaces.size()},
        {"vertex_count",vertex_total},{"triangle_count",triangle_total},{"surfaces",std::move(surfaces)},{"required_files",std::move(required)},
        {"world_bounds",Json::Object{{"valid",asset.world_bounds.valid},{"min",vector_json(asset.world_bounds.min)},{"max",vector_json(asset.world_bounds.max)}}},
        {"unsupported_features",std::move(unsupported)},{"unconsumed_features",std::move(unconsumed)},{"metadata",asset.metadata}};
}
} // namespace bgs::scene
