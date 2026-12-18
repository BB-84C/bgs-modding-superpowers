#include "detail.hpp"
#include <map>

namespace bgs::scene {
namespace {
LoadedAsset load_bs100_asset(ResourceProvider& provider,std::string_view logical_nif,std::string_view game,
                             const Fo4IdlePose* idle=nullptr,bool preview=false) {
    using namespace assets;
    const auto logical=normalize_logical_path(logical_nif);
    if(!logical.starts_with("meshes/")||!logical.ends_with(".nif"))throw Error("unsupported_format","Requires a meshes/... .nif logical path");
    LoadedAsset result;result.game=game;
    auto source=provider.read(logical);
    if(!source)throw Error("missing_asset","Resource provider returned no NIF: "+std::string(logical),Json::Object{{"required_dependency",logical}});
    result.nif=source->source;result.required_files.push_back(source->source);
    auto nif=read_nif(*source,NifDialect::SkyrimSeClassicBs100,nullptr,idle);
    result.unsupported_features=std::move(nif.unsupported);result.unconsumed_features=std::move(nif.unconsumed);
    std::map<std::string,std::shared_ptr<const DdsTexture>> textures;
    std::map<std::string,std::shared_ptr<const Tes5Cube>> environments;
    // A shape whose shader is not a BSLightingShaderProperty (effect shaders, no
    // shader ref at all) has no embedded slot-0 diffuse. The object is still a draw,
    // so it keeps a neutral authored-grey surface: the material source stays this
    // NIF (the export contract requires every surface to originate in its own NIF)
    // and the degradation is recorded per block.
    uint32_t effect_shader_skipped=0,decal_skipped=0,refraction_skipped=0;
    const auto is_glass=[&](const auto& shape) {
        return !shape.effect_shader&&shape.shader<nif.refraction_shaders.size()&&
            nif.refraction_shaders[shape.shader]&&!nif.fire_refraction_shaders[shape.shader]&&
            nif.inline_materials[shape.shader].has_value();
    };
    // Only isolated refraction-only objects become glass. Do not draw the
    // distortion sheet over a fireplace (or an effect card beside a solid).
    const bool pure_glass=!nif.instances.empty()&&std::all_of(nif.instances.begin(),nif.instances.end(),[&](const auto& i){
        return is_glass(nif.shapes.at(i.shape));
    });
    for(const auto& instance:nif.instances) {
        const auto& shape=nif.shapes.at(instance.shape);
        if(!pure_glass&&shape.shader<nif.refraction_shaders.size()&&nif.refraction_shaders[shape.shader]) {
            feature(result.unsupported_features,"refraction_not_drawn:block "+std::to_string(shape.block));
            ++refraction_skipped;
            continue;
        }
        if(shape.effect_shader) {
            // Fog cards, light shafts and glow rings: their additive blend is not
            // projected yet, and drawing them as opaque planes paints the street white.
            feature(result.unsupported_features,"effect_shader_not_drawn:block "+std::to_string(shape.block));
            ++effect_shader_skipped;
            continue;
        }
        LocalMaterial synthesized;
        const bool inline_shader=shape.shader!=assets::no_ref&&shape.shader<nif.inline_materials.size()&&
            nif.inline_materials[shape.shader];
        if(!inline_shader) {
            synthesized.source=result.nif;
            synthesized.root_template="synthesized-default";
            synthesized.metadata=Json::Object{{"synthesized_default",true},
                {"reason","shape carries no embedded BSLightingShaderProperty diffuse"},
                {"constant_color","0.45 0.45 0.45"}};
            feature(result.unsupported_features,"material_synthesized_default:block "+std::to_string(shape.block));
            feature(result.unsupported_features,"material_constant_grey:block "+std::to_string(shape.block));
        }
        LocalMaterial material=inline_shader?*nif.inline_materials[shape.shader]:synthesized;
        if(pure_glass) {
            material.diffuse_logical.clear(); // the original slot may be a distortion map
            const auto opacity=material.alpha>0&&material.alpha<1?material.alpha:.35f;
            material.alpha=opacity;material.alpha_blend=true;material.alpha_test=false;
            material.preview_alpha_blend=true;material.z_test=true;material.z_write=false;
            feature(result.unconsumed_features,"glass_projected_approx:block "+std::to_string(shape.block));
        } else if(shape.alpha_test&&!material.alpha_test) {
            // NiAlphaProperty asked for a cutout. The draw arm already carries an
            // authored cutout mask, so the test is projected instead of refused.
            material.alpha_test=true;
            feature(result.unsupported_features,"alpha_test_projected_from_nif:block "+std::to_string(shape.block));
        }
        if(material.alpha_test&&shape.alpha_test_ref_authored) {
            material.alpha_test_ref_authored=true;
            material.alpha_test_ref=shape.alpha_test_ref;
        }
        const auto texture_name=std::string_view(material.diffuse_logical).substr(material.diffuse_logical.find_last_of('/')+1);
        auto shape_name=shape.name;for(char& c:shape_name)if(c>='A'&&c<='Z')c=char(c-'A'+'a');
        const bool transmissive_blend=material.tes5_transmissive_candidate&&shape.alpha_source_over&&!shape.alpha_test&&
            !texture_name.empty()&&(texture_name.find("glass")!=std::string_view::npos||shape_name.starts_with("liquid"));
        // A dynamic decal can carry all of its opacity in the colour DDS.
        // Preserve declared alpha tests and non-source-over approximations.
        material.tes5_dynamic_decal=material.tes5_dynamic_decal&&!pure_glass&&shape.alpha_source_over&&
            !shape.alpha_test&&!texture_name.empty()&&material.z_test&&!material.z_write&&
            material.alpha>=0&&material.alpha<=1;
        if(material.tes5_dynamic_decal) {
            material.preview_alpha_blend=material.alpha_blend=true;
            material.alpha_test=false;
            feature(result.unconsumed_features,"dynamic_decal_source_over:block "+std::to_string(shape.block));
        } else if(!pure_glass&&transmissive_blend&&material.alpha>=0&&material.alpha<=1) {
            // Even when material alpha is 1 the actual glass texture carries
            // transparency. 0.5 cutout used to turn this whole surface solid.
            material.alpha_blend=true;material.alpha_test=false;material.z_test=true;
            material.z_write=false;material.preview_alpha_blend=true;
            feature(result.unconsumed_features,"transmissive_source_over:block "+std::to_string(shape.block));
            // No transmissive lighting model in this preview. Unmasked high
            // Own_Emit on colored glass otherwise saturates whole liquid volumes.
            // Preserve the authored tint and strength through the authored glass RGB.
            if(auto& e=material.emissive;e&&e->logical_texture.empty()&&e->multiplier>0&&
                (e->color.x>0||e->color.y>0||e->color.z>0)) {
                e->logical_texture=material.diffuse_logical;
                feature(result.unconsumed_features,"transmissive_emission_mask_approx:block "+std::to_string(shape.block));
            }
        } else if(!pure_glass&&project_authored_alpha(material,shape.alpha_blend,shape.alpha_test)) {
            feature(result.unconsumed_features,"authored_alpha_blend:block "+std::to_string(shape.block));
        } else if(!pure_glass&&shape.alpha_blend&&!shape.alpha_test) {
            // Blended decals (road ribbons, stains) carry no cutout mask in the record.
            // Drawn opaque their soft fringe paints a dark sheet over the ground, so the
            // blend is projected as a 0.5 cutout: dense decal pixels survive, the soft
            // fringe is dropped. A blended surface with no authored texture at all has
            // nothing to cut against and is left out.
            if(material.diffuse_logical.empty()) {
                feature(result.unsupported_features,"decal_material_not_drawn:block "+std::to_string(shape.block));
                ++decal_skipped;
                continue;
            }
            material.alpha_test=true;
            material.alpha_blend=false;
            feature(result.unsupported_features,"alpha_blend->alpha_test:block "+std::to_string(shape.block));
        }
        if(!material.diffuse_logical.empty()&&!textures.contains(material.diffuse_logical)) {
            try {
                auto file=provider.read(material.diffuse_logical);
                if(!file)throw Error("missing_asset","Resource provider returned no diffuse: "+material.diffuse_logical);
                auto dds=read_dds(file);result.required_files.push_back(file->source);
                // A cube or volume map is projected from its first face, which is the
                // slice the dump starts with; the rest of the faces are not read.
                if(dds->cube_or_volume)
                    feature(result.unsupported_features,"texture_cube_first_face:"+material.diffuse_logical);
                else if(dds->swizzled)
                    feature(result.unsupported_features,"texture_channel_order_projected_as_rgba8:"+material.diffuse_logical);
                else if(dds->unknown_caps)
                    feature(result.unsupported_features,"texture_unknown_caps_first_slice:"+material.diffuse_logical);
                textures.emplace(material.diffuse_logical,std::move(dds));
            }catch(const Error& e){
                if(!preview||e.code()!="missing_asset")throw Error(e.code(),e.what(),Json::Object{{"required_dependency",material.diffuse_logical},{"input",logical},{"detail",e.context()}});
                missing_diffuse(material,result);
            }
        }
        Surface surface;surface.block_index=shape.block;surface.name=shape.name;surface.world=instance.world;
        surface.vertices=shape.vertices;surface.indices=shape.indices;surface.metadata=shape.metadata;
        // Same-parse BSVertexData frames; empty when the descriptor carried no
        // normal/tangent pair, which the export path then refuses.
        surface.frames=shape.frames;
        surface.material=material;
        apply_lighting_vertex_flags(nif,shape,surface);
        if(material.emissive&&!material.emissive->logical_texture.empty()) {
            const auto& key=material.emissive->logical_texture;
            try {
                if(!textures.contains(key)) {
                    auto file=provider.read(key);
                    if(!file)throw Error("missing_asset","Resource provider returned no glow DDS",Json::Object{{"required_dependency",key}});
                    textures.emplace(key,read_dds(file));result.required_files.push_back(file->source);
                }
                surface.emissive_texture=textures.at(key);
            } catch(const Error& e) {
                if(e.code()!="missing_asset"||(material.diffuse_logical.empty()&&!material.missing_diffuse_placeholder))throw;
                surface.material.emissive.reset();
                feature(result.unconsumed_features,"optional_texture_missing:glow:"+key);
            }
        }
        if(preview&&material.tes5_environment) {
            const auto& key=material.tes5_environment->logical_texture;
            try {
                if(!environments.contains(key)) {
                    auto file=provider.read(key);
                    if(!file)throw Error("missing_asset","Resource provider returned no environment DDS");
                    environments.emplace(key,read_tes5_environment(file));
                    result.required_files.push_back(file->source);
                }
                surface.environment_cube=environments.at(key);
            } catch(const Error& e) {
                // Do not drop a drawable mesh when only its optional reflection is absent.
                if(e.code()!="missing_asset"&&e.code()!="unsupported_format"&&e.code()!="malformed_input")throw;
                surface.material.tes5_environment.reset();
                feature(result.unconsumed_features,"environment_unavailable:"+e.code()+":"+key);
            }
        }
        if(surface.environment_cube&&!material.tes5_environment->mask_path.empty()) {
            const auto& key=material.tes5_environment->mask_path;
            try {
                const bool fresh=!textures.contains(key);
                std::shared_ptr<const DdsTexture> page;
                if(fresh) {
                    auto file=provider.read(key);
                    if(!file)throw Error("missing_asset","Missing TES5 environment mask");
                    page=read_dds(file);
                } else page=textures.at(key);
                if(page->cube_or_volume||page->unknown_caps||page->format!=TextureFormat::Bc3||page->header_bytes!=128)
                    throw Error("unsupported_format","TES5 environment masks require a 2D DXT5 page");
                if(fresh) {textures.emplace(key,page);result.required_files.push_back(page->file->source);}
                surface.environment_mask=page;
            } catch(const Error& e) {
                if(e.code()!="missing_asset"&&e.code()!="unsupported_format"&&e.code()!="malformed_input")throw;
                feature(result.unconsumed_features,"environment_mask_unavailable:"+e.code()+":"+key);
            }
        }
        if(!material.diffuse_logical.empty())surface.diffuse=textures.at(material.diffuse_logical);
        auto probes=Json::array();
        for(const auto& v:surface.vertices) {
            expand_bounds(result.world_bounds,transform_point(surface.world,v.position));
            if(surface.diffuse)probes.push_back(sample_probe(*surface.diffuse,v.uv,surface.material));
        }
        surface.metadata["diffuse_cpu_probes"]=std::move(probes);result.surfaces.push_back(std::move(surface));
    }
    if(result.surfaces.empty()) {
        auto notes=Json::array();
        for(const auto& note:result.unsupported_features)notes.push_back(note);
        const bool effect_only=!nif.instances.empty()&&effect_shader_skipped==nif.instances.size();
        throw Error(effect_only?"not_drawable_effect":"unsupported_feature",
            "No supported reachable BS100 draw surfaces: instances="+std::to_string(nif.instances.size())+
            " shapes="+std::to_string(nif.shapes.size())+
            " effect_shader_skipped="+std::to_string(effect_shader_skipped)+
            " decal_skipped="+std::to_string(decal_skipped)+
            " refraction_skipped="+std::to_string(refraction_skipped),
            Json::Object{{"unsupported_features",std::move(notes)}});
    }
    result.metadata=Json::Object{{"mode","base-color-local-v1"},{"provider_scope",provider.scope()},{"nif",std::move(nif.metadata)},
        {"material_kind","embedded_nif_lighting"},{"required_resource_policy","NIF and each embedded slot0 DDS only; no external BGSM or unused lighting texture loads"},
        {"color_policy","explicit diffuse-role sRGB sampling and sRGB output; legacy DDS does not encode sRGB"},
        {"units","source asset-local coordinates, not validated game-world units"},{"v_flip",false}};
    return result;
}
}
LoadedAsset assets::tes5_preview(ResourceProvider& provider,std::string_view logical_nif,std::string_view game,const Fo4IdlePose* idle) {
    return load_bs100_asset(provider,logical_nif,game,idle,true);
}
LoadedAsset load_skyrim_actor_asset(ResourceProvider& provider,std::string_view logical_nif,std::string_view game,
                                    const Fo4IdlePose& idle) {
    return load_bs100_asset(provider,logical_nif,game,&idle);
}
LoadedAsset load_skyrim_se_classic_asset(ResourceProvider& provider,std::string_view logical_nif) {
    return load_bs100_asset(provider,logical_nif,"skyrim-se-classic");
}
LoadedAsset load_skyrim_ng_asset(ResourceProvider& provider,std::string_view logical_nif) {
    return load_bs100_asset(provider,logical_nif,"skyrim-ng");
}
} // namespace bgs::scene
