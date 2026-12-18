#include "bgs_scene/missing_assets.hpp"
#include "bgs_scene/starfield_diagnostic_geometry.hpp"
#include "../assets/detail.hpp"
#include <map>
#include <set>
#include <tuple>

namespace bgs::scene {
namespace {
std::set<std::string> projected_files(const StarfieldSurfaceProjection& projection) {
    std::set<std::string> files;
    auto layer=[&](const std::array<LitBinding,5>& bindings) {
        for(const auto& b:bindings)if(b.kind==LitBindingKind::texture)files.insert(b.logical_path);
    };
    if(const auto* flat=std::get_if<StarfieldLitMaterial>(&projection)) {
        layer(flat->bindings);
        if(flat->decal&&!flat->decal->opacity_path.empty())files.insert(flat->decal->opacity_path);
    }
    else {
        const auto& two=std::get<OpaqueTwoLayerProjection>(projection);
        for(const auto& l:two.layers)layer(l.bindings);
        if(two.third_layer) {
            layer(two.third_layer->layer.bindings);
            if(two.third_layer->mask.kind==ScalarMaskKind::texture)files.insert(two.third_layer->mask.logical_path);
        }
        for(const auto* m:{&two.blender_mask,&two.detail_mask})
            if(m->kind==ScalarMaskKind::texture)files.insert(m->logical_path);
    }
    return files;
}
MissingAssetReport collect(ResourceProvider& provider,const FileData* cdb,
    std::span<const LitModelSpec> models,const LitObjectLimits& limits,std::optional<uint32_t> member,
    const std::function<bool(std::string_view)>& contains,std::string_view missing_cdb,
    std::optional<assets::NifDialect> dialect,const std::map<std::string,std::string>& rigs = {},
    const std::map<std::string,Fo4FaceGen>& actors = {}) {
    using Reference=std::tuple<std::string,std::string,std::string>; // NIF, model ID, optional material
    struct Missing {std::string_view type;std::set<Reference> references;};
    std::map<std::string,Missing,std::less<>> missing;
    std::map<std::string,bool,std::less<>> presence;
    struct MaterialFiles {std::set<std::string> paths;std::string issue;};
    std::map<std::string,MaterialFiles,std::less<>> materials;
    std::shared_ptr<sfmat::Database> database;
    Json::Array skipped;
    std::map<std::string,std::set<std::string>,std::less<>> per_model;
    size_t reference_count=0, observed_edges=0;
    for(const auto& model:models) {
        const auto nif_path=normalize_logical_path(model.logical_nif);
        auto& model_paths=per_model[nif_path];
        auto record=[&](const std::string& path,std::string_view type,std::string_view material={}) {
            auto& record=missing[path];record.type=type;
            if(record.references.emplace(nif_path,model.id,std::string(material)).second&&++reference_count>262144)
                throw Error("resource_limit","Missing-assets reference count exceeds discovery budget");
        };
        auto probe=[&](std::string_view path,std::string_view type,std::string_view material={}) {
            auto logical=normalize_logical_path(path);
            if(model_paths.insert(logical).second&&++observed_edges>262144)
                throw Error("resource_limit","Model dependency inventory exceeds discovery budget");
            auto found=presence.find(logical);
            if(found==presence.end()) {
                if(presence.size()>=262144)throw Error("resource_limit","Dependency count exceeds discovery budget");
                found=presence.emplace(logical,contains(logical)).first;
            }
            if(!found->second)record(logical,type,material);
            return found->second;
        };
        auto note=[&](const Error& e,std::string_view dependency={}) {
            if(e.code()=="resource_limit")throw e;
            if(skipped.size()>=262144)throw Error("resource_limit","Skipped dependency count exceeds discovery budget");
            skipped.emplace_back(Json::Object{{"model",nif_path},{"model_id",model.id},
                {"dependency",dependency},{"code",e.code()},{"message",e.what()}});
        };
        if(!cdb&&!missing_cdb.empty())record(normalize_logical_path(missing_cdb),"material");
        if(const auto rig=rigs.find(nif_path);rig!=rigs.end())probe(rig->second,"nif");
        if(!probe(nif_path,"nif"))continue;
        StarfieldDiagnosticBinding retained;
        try {
            const auto file=provider.read(nif_path);
            if(!file){record(nif_path,"nif");continue;}
            if(dialect) {
                auto deps=assets::read_nif_texture_dependencies(*file,*dialect);
                // These bindings come from the placement file, not the FaceGeom
                // texture set. The same race rig also drives skinned idle clothes.
                // Include them both in the freeze list and per-model byte budget.
                if(*dialect==assets::NifDialect::Fo4Bs130) {
                    if(const auto it=actors.find(nif_path);it!=actors.end()) {
                        const auto& actor=it->second;
                        if(!actor.skeleton.empty())probe(actor.skeleton,"nif");
                        if(!actor.lut.empty())probe(actor.lut,"texture");
                        if(actor.base.ends_with(".bgsm"))deps.materials.push_back(actor.base);
                        else if(!actor.base.empty())probe(actor.base,"texture");
                    }
                }
                for(const auto& e:deps.skipped)note(e,nif_path);
                auto texture=[&](std::string_view raw,std::string_view material={}) {
                    try {probe(assets::texture_path(raw),"texture",material);}
                    catch(const Error& e){note(e,raw);}
                };
                for(const auto& raw:deps.textures)texture(raw);
                for(const auto& raw:deps.materials) {
                    try {
                        const auto path=normalize_authored_material_path(raw);
                        if(!probe(path,"material"))continue;
                        auto it=materials.find(path);
                        if(it==materials.end()) {
                            MaterialFiles material;
                            try {
                                const auto f=provider.read(path);
                                if(!f){record(path,"material");continue;}
                                for(auto& slot:assets::read_fo4_material_texture_slots(*f))material.paths.insert(std::move(slot));
                            } catch(const Error& e) {
                                if(e.code()=="resource_limit")throw;
                                if(e.code()=="missing_asset"){record(path,"material");continue;}
                                material.issue=e.code();note(e,path);
                            }
                            it=materials.emplace(path,std::move(material)).first;
                        } else if(!it->second.issue.empty())note(Error(it->second.issue,"Material dependency scan unavailable"),path);
                        for(const auto& slot:it->second.paths)texture(slot,path);
                    } catch(const Error& e){note(e,raw);}
                }
                continue;
            }
            retained=read_starfield_diagnostic_binding(*file,model.root_block,true);
            if(retained.geometries.size()>limits.max_surfaces)throw Error("resource_limit","Discovery surface limit exceeded");
            // The retained graph determines which external slot-zero meshes
            // the exporter can use; no external mesh needs to be opened here.
            for(const auto& g:retained.geometries) {
                if(member&&g.block!=*member)continue;
                if(g.mesh_slots[0].present)probe(g.mesh_slots[0].logical_mesh,"mesh");
                if(!cdb)continue;
                try {
                    const auto binding=read_starfield_geometry_binding(*file,g.block,0,true);
                    if(binding.logical_material.empty())continue; // fileless neutral preview
                    auto found=materials.find(binding.logical_material);
                    if(found==materials.end()) {
                        if(materials.size()>=262144)throw Error("resource_limit","Material count exceeds discovery budget");
                        MaterialFiles projected;
                        // The mesh may not exist yet. Provisional UV/RGBA availability
                        // is legal only for dependency discovery; normal export proves
                        // actual streams and may omit this material/mesh later.
                        const StarfieldLitMaterialRequest request{binding.logical_material,{1,1,1,1,binding.static_lighting_property}};
                        try {
                            auto batch=detail::project_starfield_object_surface_materials_cached(*cdb,std::span(&request,1),database);
                            if(batch.size()!=1)throw Error("invalid_lit_binding","Discovery requires its single requested material");
                            projected.paths=projected_files(batch.front());
                        } catch(const Error& e) {
                            if(e.code()=="resource_limit")throw;
                            // A missing material identity in an existing CDB is not an
                            // external .mat file the freezer could fetch to repair it.
                            projected.issue=e.code();
                            note(e,binding.logical_material);
                        }
                        found=materials.emplace(binding.logical_material,std::move(projected)).first;
                    } else if(!found->second.issue.empty()) {
                        note(Error(found->second.issue,"Material projection unavailable for dependency discovery"),binding.logical_material);
                    }
                    for(const auto& path:found->second.paths)probe(path,"texture",binding.logical_material);
                } catch(const Error& e) {note(e,g.mesh_slots[0].logical_mesh);}
            }
        } catch(const Error& e) {
            if(e.code()=="missing_asset")record(nif_path,"nif");
            else note(e);
        }
    }
    Json::Array paths,details;
    for(const auto& [path,entry]:missing) {
        paths.emplace_back(path);
        Json::Array refs;
        for(const auto& [model,id,material]:entry.references) {
            Json row=Json::Object{{"model",model},{"model_id",id}};
            if(!material.empty())row["material"]=material;
            refs.push_back(std::move(row));
        }
        details.emplace_back(Json::Object{{"logical_path",path},{"type",entry.type},{"references",std::move(refs)}});
    }
    Json::Object model_assets;
    for(const auto& [model,observed]:per_model) {
        Json::Array paths;
        for(const auto& path:observed) paths.emplace_back(path);
        model_assets.emplace(model,std::move(paths));
    }
    return {missing.empty(),Json::Object{{"schema","bgs-scene-missing-assets/v1"},{"complete",missing.empty()},
        {"missing_assets",std::move(paths)},{"missing_details",std::move(details)},{"skipped",std::move(skipped)},
        {"model_assets",std::move(model_assets)}}};
}
} // namespace
MissingAssetReport collect_starfield_missing_assets(ResourceProvider& provider,const FileData* cdb,
    std::span<const LitModelSpec> models,const LitObjectLimits& limits,std::optional<uint32_t> member,
    const std::function<bool(std::string_view)>& contains,std::string_view missing_cdb,
    const std::map<std::string,std::string>& starfield_rigs) {
    return collect(provider,cdb,models,limits,member,contains,missing_cdb,std::nullopt,starfield_rigs);
}
MissingAssetReport collect_classic_missing_assets(ResourceProvider& provider,std::string_view game,
    std::span<const LitModelSpec> models,const LitObjectLimits& limits,
    const std::function<bool(std::string_view)>& contains,
    const std::map<std::string,Fo4FaceGen>& actors) {
    if(game!="fallout4"&&game!="skyrim-se-classic"&&game!="skyrim-ng")
        throw Error("unsupported_arguments","Unknown classic discovery game");
    const auto dialect=game=="fallout4"?assets::NifDialect::Fo4Bs130:assets::NifDialect::SkyrimSeClassicBs100;
    return collect(provider,nullptr,models,limits,std::nullopt,contains,{},dialect,{},actors);
}
} // namespace bgs::scene
