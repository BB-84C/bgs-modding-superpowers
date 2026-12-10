#include "bgs_scene/diagnostic_scene.hpp"
#include "bgs_scene/preview_limits.hpp"
#include "bgs_scene/starfield_mesh.hpp"
#include "detail.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace bgs::scene {
namespace {
constexpr std::string_view generator="bgs-scene-diagnostic-rgba8";
constexpr uint32_t generator_version=1;

void validate_id(std::string_view id) {
    if (id.empty() || id.size()>instance_id_max_utf8_bytes)
        throw Error("invalid_arguments","Diagnostic IDs require 1..256 printable ASCII bytes");
    for (unsigned char c:id) if (c<0x20 || c>0x7e)
        throw Error("invalid_arguments","Diagnostic IDs require printable ASCII");
}
std::string nif_path(std::string_view input) {
    auto path=normalize_logical_path(input);
    if (!path.starts_with("meshes/") || !path.ends_with(".nif"))
        throw Error("invalid_arguments","Diagnostic models require meshes/... .nif paths");
    return path;
}
void validate_matrix(const Mat4& matrix,std::string_view code) {
    const auto& m=matrix.m;
    for (float f:m) if (!std::isfinite(f))
        throw Error(std::string(code),"Diagnostic transforms must be finite");
    if (m[12]!=0 || m[13]!=0 || m[14]!=0 || m[15]!=1)
        throw Error(std::string(code),"Diagnostic transforms must be affine");
    const double det=double(m[0])*(double(m[5])*m[10]-double(m[6])*m[9])
        -double(m[1])*(double(m[4])*m[10]-double(m[6])*m[8])
        +double(m[2])*(double(m[4])*m[9]-double(m[5])*m[8]);
    if (!std::isfinite(det) || det<=0)
        throw Error(std::string(code),"Diagnostic transforms require a finite positive determinant");
}
uint64_t product(uint64_t a,uint64_t b) {
    if (b && a>std::numeric_limits<uint64_t>::max()/b)
        throw Error("resource_limit","Diagnostic size multiplication overflow");
    return a*b;
}
void charge(uint64_t& used,uint64_t count,uint64_t limit,std::string_view what) {
    if (used>limit || count>limit-used) throw Error("resource_limit",std::string(what));
    used+=count;
}
uint64_t geometry_bytes(uint64_t vertices,uint64_t indices) {
    uint64_t bytes=4; // GPU texture upload per draw, even when CPU DDS is shared.
    charge(bytes,product(vertices,sizeof(Vertex)),preview_upload_budget,"Diagnostic upload budget is 512 MiB");
    charge(bytes,product(indices,sizeof(uint32_t)),preview_upload_budget,"Diagnostic upload budget is 512 MiB");
    return bytes;
}
Json context(const DiagnosticSourceModel& model,const StarfieldDiagnosticGeometry* geometry=nullptr) {
    Json result=Json::Object{{"model_id",model.spec.id},{"logical_nif",model.spec.logical_nif},
        {"root_block",model.spec.root_block}};
    if (geometry) {
        result["geometry_block"]=geometry->block;
        result["mesh_slot"]=geometry->mesh_slot;
        result["logical_mesh"]=geometry->mesh_slots[0].logical_mesh;
    }
    return result;
}
[[noreturn]] void rethrow(const Error& e,Json source) {
    // Keep parser-specific block/slot/offset facts intact inside cause. The outer
    // context supplies the request identity, including errors inside the batch.
    source["cause"]=e.context();
    throw Error(e.code(),e.what(),std::move(source));
}
std::string palette_key(const DiagnosticSourceModel& m,const StarfieldDiagnosticGeometry& g) {
    return "diagnostic-palette-v1/"+m.binding->source.sha256+"/root/"+
        std::to_string(m.spec.root_block)+"/block/"+std::to_string(g.block)+"/slot/"+std::to_string(g.mesh_slot);
}
std::array<uint8_t,4> color(std::string_view key) {
    const auto digest=sha256(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(key.data()),key.size()));
    auto nibble=[](char c)->uint8_t { return uint8_t(c<='9'?c-'0':c-'a'+10); };
    std::array<uint8_t,4> rgba{0,0,0,255};
    for (size_t i=0;i<3;++i) rgba[i]=uint8_t(32+(nibble(digest[2*i])*16+nibble(digest[2*i+1]))%192);
    return rgba;
}
GeneratedDiagnosticTexture generate(std::array<uint8_t,4> rgba) {
    auto file=std::make_shared<FileData>(); file->bytes.resize(132,0);
    auto put=[&](size_t offset,uint32_t value) {
        for (size_t i=0;i<4;++i) file->bytes[offset+i]=uint8_t(value>>(8*i));
    };
    put(0,0x20534444); put(4,124); put(8,0x100f); // DDSD_CAPS|HEIGHT|WIDTH|PITCH|PIXELFORMAT
    put(12,1); put(16,1); put(20,4); // one row, one texel, four bytes
    put(76,32); put(80,0x41); put(88,32);
    put(92,0x000000ff); put(96,0x0000ff00); put(100,0x00ff0000); put(104,0xff000000);
    put(108,0x1000); // DDSCAPS_TEXTURE; no mip flag/extension or fake data source
    std::copy(rgba.begin(),rgba.end(),file->bytes.begin()+128);
    file->source.size=file->bytes.size(); file->source.sha256=sha256(file->bytes);
    GeneratedDiagnosticTexture result;
    result.id="generated-rgba8-v1-"+assets::hex(rgba); result.rgba=rgba;
    result.texture=assets::read_dds(std::move(file));
    return result;
}
LocalMaterial material(const GeneratedDiagnosticTexture& t,std::string key) {
    LocalMaterial result;
    result.two_sided=true; result.wrap_u=false; result.wrap_v=false;
    result.metadata=Json::Object{{"origin","generated"},{"generator",generator},
        {"generator_version",generator_version},{"mode","geometry-diagnostic-v1"},
        {"unlit",true},{"opaque",true},{"two_sided",true},{"z_test",true},{"z_write",true},
        {"generated_texture_id",t.id},{"palette_key",std::move(key)},
        {"authored_material_evaluated",false}};
    return result;
}
void validate_mesh(const StarfieldMesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty() || mesh.indices.size()%3)
        throw Error("malformed_input","Diagnostic mesh must contain vertices and complete triangles");
    for (const auto& v:mesh.vertices)
        for (float f:{v.position.x,v.position.y,v.position.z,v.uv.x,v.uv.y})
            if (!std::isfinite(f)) throw Error("malformed_input","Nonfinite diagnostic mesh position or UV");
    for (uint32_t i:mesh.indices) if (i>=mesh.vertices.size())
        throw Error("index_out_of_range","Diagnostic mesh index is outside the vertex array");
}
} // namespace

void validate_diagnostic_request(std::span<const DiagnosticModelSpec> models,
                                std::span<const DiagnosticPlacementSpec> placements) {
    if (models.empty() || placements.empty())
        throw Error("invalid_arguments","Diagnostic models and placements must both be explicit and nonempty");
    if (models.size()>controlled_instance_budget || placements.size()>controlled_instance_budget)
        throw Error("resource_limit","Diagnostic requests support at most 64 models and 64 placements");
    std::map<std::string_view,size_t,std::less<>> declared;
    for (const auto& m:models) {
        validate_id(m.id); (void)nif_path(m.logical_nif);
        if (!declared.emplace(m.id,0).second) throw Error("invalid_arguments","Duplicate diagnostic model ID");
    }
    std::set<std::string_view,std::less<>> ids;
    for (const auto& p:placements) {
        validate_id(p.id); validate_id(p.model_id); validate_matrix(p.transform,"invalid_arguments");
        if (!ids.insert(p.id).second) throw Error("invalid_arguments","Duplicate diagnostic placement ID");
        auto found=declared.find(p.model_id);
        if (found==declared.end()) throw Error("invalid_arguments","Diagnostic placement references an undeclared model");
        ++found->second;
    }
    for (const auto& [id,n]:declared) if (!n)
        throw Error("invalid_arguments","Every diagnostic model requires an explicit placement",Json::Object{{"model_id",id}});
}

DiagnosticScene load_starfield_diagnostic_scene(ResourceProvider& provider,
    std::span<const DiagnosticModelSpec> models,std::span<const DiagnosticPlacementSpec> placements) {
    validate_diagnostic_request(models,placements); // Entire request, before IO.
    DiagnosticScene result;
    // All caches are scoped to this request and exactly this provider object.
    // No global cache or provider-scope string can mix providers' winners.
    std::map<std::string,std::shared_ptr<const FileData>,std::less<>> files;
    std::map<std::pair<std::string,uint32_t>,std::shared_ptr<const StarfieldDiagnosticBinding>> bindings;
    std::map<std::string,std::shared_ptr<const StarfieldMesh>,std::less<>> meshes;
    uint64_t raw_bytes=0;
    auto read=[&](const std::string& logical) {
        auto found=files.find(logical);
        if (found!=files.end()) return found->second;
        auto file=provider.read(logical); ++result.provider_reads;
        if (!file) throw Error("missing_asset","Diagnostic resource provider returned no file",
            Json::Object{{"required_dependency",logical}});
        charge(raw_bytes,file->bytes.size(),preview_upload_budget,"Diagnostic raw resource cache budget is 512 MiB");
        files.emplace(logical,file); result.required_files.push_back(file->source);
        return file;
    };
    result.models.reserve(models.size()); result.placements.assign(placements.begin(),placements.end());
    for (const auto& spec:models) {
        DiagnosticSourceModel model; model.spec=spec; model.spec.logical_nif=nif_path(spec.logical_nif);
        try {
            const auto key=std::make_pair(model.spec.logical_nif,spec.root_block);
            auto found=bindings.find(key);
            if (found==bindings.end()) {
                auto binding=std::make_shared<StarfieldDiagnosticBinding>(
                    read_starfield_diagnostic_binding(*read(model.spec.logical_nif),spec.root_block));
                found=bindings.emplace(key,std::move(binding)).first;
            }
            model.binding=found->second;
        } catch(const Error& e) { rethrow(e,context(model)); }
        result.models.push_back(std::move(model));
    }

    std::map<std::string_view,size_t,std::less<>> model_indices;
    std::vector<uint64_t> multiplicities(models.size(),0);
    for (size_t i=0;i<result.models.size();++i) model_indices.emplace(result.models[i].spec.id,i);
    for (const auto& p:placements) ++multiplicities[model_indices.at(p.model_id)];
    uint64_t draw_count=0,declared_bytes=0;
    // Charge ALL declarations before any external-mesh decode or Surface copy.
    for (size_t i=0;i<result.models.size();++i) {
        auto& model=result.models[i];
        try {
            charge(draw_count,product(model.binding->geometries.size(),multiplicities[i]),
                preview_surface_budget,"Diagnostic flattened draw budget is 4096");
        } catch(const Error& e) { rethrow(e,context(model)); }
        for (const auto& g:model.binding->geometries) {
            try {
                validate_matrix(g.serialized_transform,"malformed_input");
                if (g.mesh_slot!=0) throw Error("unsupported_feature","Diagnostic selection is explicitly slot zero");
                if (g.controller!=starfield_graph_no_ref) throw Error("unsupported_controller","Retained diagnostic geometry has a controller");
                if (g.skin!=starfield_graph_no_ref) throw Error("unsupported_skin","Retained diagnostic geometry is skinned");
                if (g.flags&0x200u) throw Error("unsupported_inline_geometry","Retained diagnostic geometry is inline");
                const auto& slot=g.mesh_slots[0];
                if (!slot.present) throw Error("missing_geometry_slot","Retained diagnostic geometry has no slot zero");
                if (!slot.vertex_count || !slot.index_count || slot.index_count%3)
                    throw Error("malformed_input","Retained diagnostic slot counts are invalid");
                const auto logical=normalize_logical_path(slot.logical_mesh);
                if (!logical.starts_with("geometries/") || !logical.ends_with(".mesh"))
                    throw Error("unsupported_format","Diagnostic slot requires a geometries/... .mesh path");
                charge(declared_bytes,product(geometry_bytes(slot.vertex_count,slot.index_count),multiplicities[i]),
                    preview_upload_budget,"Diagnostic aggregate upload budget is 512 MiB");
            } catch(const Error& e) { rethrow(e,context(model,&g)); }
        }
    }

    uint64_t actual_bytes=0;
    for (size_t i=0;i<result.models.size();++i) {
        auto& model=result.models[i]; model.mesh_sources.reserve(model.binding->geometries.size());
        for (const auto& g:model.binding->geometries) {
            try {
                const auto& slot=g.mesh_slots[0]; const auto logical=normalize_logical_path(slot.logical_mesh);
                auto found=meshes.find(logical);
                if (found==meshes.end()) {
                    auto mesh=std::make_shared<StarfieldMesh>(read_starfield_mesh(*read(logical)));
                    ++result.mesh_decodes; validate_mesh(*mesh);
                    found=meshes.emplace(logical,std::move(mesh)).first;
                }
                const auto& mesh=*found->second;
                // Never let a cache hit bypass another NIF's own declaration.
                if (mesh.vertices.size()!=slot.vertex_count || mesh.indices.size()!=slot.index_count)
                    throw Error("geometry_count_mismatch","Retained NIF slot counts disagree with the external mesh",
                        Json::Object{{"declared_vertices",slot.vertex_count},{"actual_vertices",mesh.vertices.size()},
                            {"declared_indices",slot.index_count},{"actual_indices",mesh.indices.size()}});
                charge(actual_bytes,product(geometry_bytes(mesh.vertices.size(),mesh.indices.size()),multiplicities[i]),
                    preview_upload_budget,"Diagnostic aggregate upload budget is 512 MiB");
                model.mesh_sources.push_back(mesh.source);
            } catch(const Error& e) { rethrow(e,context(model,&g)); }
        }
    }
    result.upload_bytes=actual_bytes;

    // Preflight composed transforms and every transformed point before large draw
    // copies. serialized_transform already contains the file root exactly once.
    std::vector<Mat4> worlds; worlds.reserve(size_t(draw_count));
    for (const auto& p:placements) {
        const auto& model=result.models[model_indices.at(p.model_id)];
        for (const auto& g:model.binding->geometries) {
            try {
                auto world=multiply(p.transform,g.serialized_transform); validate_matrix(world,"malformed_input");
                const auto& mesh=*meshes.at(normalize_logical_path(g.mesh_slots[0].logical_mesh));
                for (const auto& v:mesh.vertices) {
                    const auto point=transform_point(world,v.position);
                    for (float f:{point.x,point.y,point.z}) if (!std::isfinite(f))
                        throw Error("malformed_input","Diagnostic transformed vertex is nonfinite");
                    expand_bounds(result.preview_bounds,point);
                }
                worlds.push_back(world);
            } catch(const Error& e) { auto c=context(model,&g); c["placement_id"]=p.id; rethrow(e,std::move(c)); }
        }
    }

    std::map<std::array<uint8_t,4>,uint32_t> textures;
    result.surfaces.reserve(size_t(draw_count)); result.draw_sources.reserve(size_t(draw_count));
    for (size_t pi=0;pi<placements.size();++pi) {
        const auto mi=model_indices.at(placements[pi].model_id); const auto& model=result.models[mi];
        for (size_t gi=0;gi<model.binding->geometries.size();++gi) {
            const auto& g=model.binding->geometries[gi]; const auto key=palette_key(model,g); const auto rgba=color(key);
            auto found=textures.find(rgba);
            if (found==textures.end()) {
                const auto index=static_cast<uint32_t>(result.generated_textures.size());
                result.generated_textures.push_back(generate(rgba)); found=textures.emplace(rgba,index).first;
            }
            const auto& mesh=*meshes.at(normalize_logical_path(g.mesh_slots[0].logical_mesh));
            Surface surface;
            surface.block_index=g.block; surface.name=g.name; surface.world=worlds[result.surfaces.size()];
            surface.material=material(result.generated_textures[found->second],key);
            surface.diffuse=result.generated_textures[found->second].texture;
            surface.metadata=Json::Object{{"mode","geometry-diagnostic-v1"},{"mesh_slot",g.mesh_slot},
                {"palette_key",key},{"generated_texture_id",result.generated_textures[found->second].id}};
            surface.vertices=mesh.vertices; surface.indices=mesh.indices;
            result.surfaces.push_back(std::move(surface));
            result.draw_sources.push_back({static_cast<uint32_t>(mi),static_cast<uint32_t>(pi),
                static_cast<uint32_t>(gi),found->second,g.serialized_transform});
        }
    }
    return result;
}

Json diagnostic_scene_to_json(const DiagnosticScene& scene) {
    using assets::matrix_json;
    auto models=Json::array(),placements=Json::array(),surfaces=Json::array(),draws=Json::array();
    auto required=Json::array(),generated=Json::array();
    for (size_t i=0;i<scene.models.size();++i) {
        const auto& m=scene.models[i];
        if (!m.binding || m.mesh_sources.size()!=m.binding->geometries.size())
            throw Error("malformed_input","Diagnostic source binding/mesh alignment is invalid");
        auto meshes=Json::array(); for (const auto& f:m.mesh_sources) meshes.push_back(assets::source_json(f));
        models.push_back(Json::Object{{"model_index",i},{"id",m.spec.id},{"logical_nif",m.spec.logical_nif},
            {"root_block",m.spec.root_block},{"binding",starfield_diagnostic_binding_to_json(*m.binding)},
            {"mesh_sources",std::move(meshes)}});
    }
    for (size_t i=0;i<scene.placements.size();++i) {
        const auto& p=scene.placements[i];
        placements.push_back(Json::Object{{"placement_index",i},{"id",p.id},{"model_id",p.model_id},
            {"placement_matrix",matrix_json(p.transform)}});
    }
    if (scene.surfaces.size()!=scene.draw_sources.size())
        throw Error("malformed_input","Diagnostic draw attribution does not align with surfaces");
    std::vector<std::set<std::string>> keys(scene.generated_textures.size());
    for (size_t i=0;i<scene.draw_sources.size();++i) {
        const auto& d=scene.draw_sources[i];
        if (d.model_index>=scene.models.size() || d.placement_index>=scene.placements.size() ||
            d.texture_index>=scene.generated_textures.size())
            throw Error("malformed_input","Diagnostic draw attribution index is out of range");
        const auto& m=scene.models[d.model_index]; const auto& p=scene.placements[d.placement_index];
        if (d.source_geometry_index>=m.binding->geometries.size() || p.model_id!=m.spec.id)
            throw Error("malformed_input","Diagnostic draw attribution references the wrong source model");
        const auto& g=m.binding->geometries[d.source_geometry_index];
        const auto key=palette_key(m,g); keys[d.texture_index].insert(key);
        surfaces.push_back(surface_geometry_to_json(scene.surfaces[i]));
        draws.push_back(Json::Object{{"flat_ordinal",i},{"surface_index",i},{"model_index",d.model_index},
            {"model_id",m.spec.id},{"placement_index",d.placement_index},{"placement_id",p.id},
            {"source_geometry_index",d.source_geometry_index},{"geometry_block",g.block},{"mesh_slot",g.mesh_slot},
            {"nif_sha256",m.binding->source.sha256},{"root_block",m.spec.root_block},
            {"mesh_source",assets::source_json(m.mesh_sources[d.source_geometry_index])},
            {"texture_index",d.texture_index},{"generated_texture_id",scene.generated_textures[d.texture_index].id},
            {"palette_key",key},{"source_transform",matrix_json(d.source_transform)},
            {"world_matrix",matrix_json(scene.surfaces[i].world)},
            {"material",scene.surfaces[i].material.metadata}});
    }
    for (size_t i=0;i<scene.generated_textures.size();++i) {
        const auto& t=scene.generated_textures[i];
        if (!t.texture || !t.texture->file) throw Error("malformed_input","Generated diagnostic texture lacks DDS bytes");
        const auto& f=*t.texture->file;
        auto palette=Json::array(); for (const auto& key:keys[i]) palette.push_back(key);
        // This is a generated-resource record, NOT a provider SourceFile record.
        generated.push_back(Json::Object{{"texture_index",i},{"id",t.id},{"origin","generated"},
            {"generator",generator},{"generator_version",generator_version},
            {"rgba",Json::Array{t.rgba[0],t.rgba[1],t.rgba[2],t.rgba[3]}},
            {"palette_keys",std::move(palette)},{"dds_bytes",f.bytes.size()},
            {"dds_sha256",sha256(f.bytes)},{"dds_hex",assets::hex(f.bytes)},
            {"format","legacy-rgba8"},{"width",t.texture->width},{"height",t.texture->height}});
    }
    for (const auto& file:scene.required_files) required.push_back(assets::source_json(file));
    Json bounds=nullptr;
    if (scene.preview_bounds.valid) bounds=Json::Object{{"min",assets::vector_json(scene.preview_bounds.min)},
        {"max",assets::vector_json(scene.preview_bounds.max)}};
    return Json::Object{{"mode","geometry-diagnostic-v1"},{"game","starfield"},
        {"coordinate_authority","caller-defined-preview-space"},
        {"matrix_convention","row-major storage, column vectors; world=placement*serialized_root*retained_ancestor_locals*geometry_local"},
        {"model_count",scene.models.size()},{"placement_count",scene.placements.size()},
        {"surface_count",scene.surfaces.size()},{"models",std::move(models)},{"placements",std::move(placements)},
        {"surfaces",std::move(surfaces)},{"draw_sources",std::move(draws)},
        {"generated_textures",std::move(generated)},{"required_files",std::move(required)},
        {"preview_bounds",std::move(bounds)},{"provider_reads",scene.provider_reads},
        {"mesh_decodes",scene.mesh_decodes},{"upload_bytes",scene.upload_bytes},
        {"audit",Json::Object{{"engine_material_fidelity",false},{"game_world_placement",false},
            {"runtime_visibility",false},{"engine_lod_selection",false},{"lighting",false}}}};
}
} // namespace bgs::scene
