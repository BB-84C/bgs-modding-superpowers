#include "lit_assembly_internal.hpp"
#include "bgs_scene/lit_export_view.hpp"
#include "bgs_scene/starfield_diagnostic_geometry.hpp"
#include "detail.hpp"

namespace bgs::scene {
namespace {
Json member_context(std::string_view logical,uint32_t root,std::string_view stage,
    size_t ordinal,const StarfieldDiagnosticGeometry* member) {
    Json context=Json::Object{{"logical_nif",logical},{"root_block",root},{"stage",stage},
        {"retained_ordinal",member?Json(ordinal):Json(nullptr)},
        {"geometry_block",member?Json(member->block):Json(nullptr)},{"mesh_slot",0}};
    if(member)context["logical_mesh"]=member->mesh_slots[0].logical_mesh;
    return context;
}
[[noreturn]] void rethrow(const Error& error,Json context) {
    context["cause"]=Json::Object{{"code",error.code()},{"message",error.what()},{"context",error.context()}};
    throw Error(error.code(),error.what(),std::move(context));
}
void qualify(const StarfieldDiagnosticGeometry& g,const StarfieldGeometryBinding& b) {
    if(g.mesh_slot!=0)throw Error("unsupported_feature","Retained object requires external mesh slot zero");
    if(g.flags&1u)throw Error("hidden_geometry","Retained object member is hidden");
    if(g.controller!=starfield_graph_no_ref)throw Error("unsupported_controller","Retained object member has a controller");
    if(g.skin!=starfield_graph_no_ref)throw Error("unsupported_skin","Retained object member is skinned");
    if(g.alpha!=starfield_graph_no_ref)throw Error("unsupported_alpha","Retained object member has an alpha property");
    if(g.flags&0x200u)throw Error("unsupported_inline_geometry","Retained object member is inline");
    if(!g.mesh_slots[0].present)throw Error("missing_geometry_slot","Retained object member has no external slot zero");
    lit_assembly::validate_selected_binding(b,0);
    if(b.geometry_block!=g.block||b.mesh_slot!=0||b.shader_block!=g.shader||b.name!=g.name)
        throw Error("binding_mismatch","Selected qualification disagrees with retained member identity");
    for(size_t i=0;i<g.mesh_slots.size();++i) {
        const auto& a=g.mesh_slots[i];const auto& s=b.mesh_slots[i];
        if(a.present!=s.present||a.index_count!=s.index_count||a.vertex_count!=s.vertex_count||
            a.mesh_flags!=s.mesh_flags||a.logical_mesh!=s.logical_mesh)
            throw Error("binding_mismatch","Selected qualification disagrees with retained mesh slots",Json::Object{{"slot",i}});
    }
    for(size_t i=0;i<g.serialized_transform.m.size();++i) {
        const float a=g.serialized_transform.m[i],s=b.nif_root_transform.m[i];
        // Numeric equality intentionally accepts +0 == -0. No epsilon, JSON
        // round trip, bitwise comparison or root-reset replacement is used.
        if(!std::isfinite(a)||!std::isfinite(s)||a!=s)
            throw Error("binding_mismatch","Selected and retained serialized transforms disagree",Json::Object{{"matrix_index",i}});
    }
    const auto& m=g.serialized_transform.m;
    if(m[12]!=0||m[13]!=0||m[14]!=0||m[15]!=1)
        throw Error("malformed_input","Retained transform must be affine");
    const auto& slot=g.mesh_slots[0];
    if(!slot.vertex_count||!slot.index_count||slot.index_count%3)
        throw Error("malformed_input","Retained object slot must contain vertices and complete triangles");
    const auto logical=normalize_logical_path(slot.logical_mesh);
    if(!logical.starts_with("geometries/")||!logical.ends_with(".mesh"))
        throw Error("unsupported_format","Retained object slot requires a geometries/... .mesh path");
}
void validate_points(const StarfieldShadingMesh& mesh,const Mat4& world) {
    for(const auto& vertex:mesh.mesh.vertices) {
        const auto point=transform_point(world,vertex.position);
        for(float value:{vertex.position.x,vertex.position.y,vertex.position.z,vertex.uv.x,vertex.uv.y,point.x,point.y,point.z})
            if(!std::isfinite(value))throw Error("malformed_input","Nonfinite retained mesh position, UV or transformed vertex");
    }
    for(uint32_t index:mesh.mesh.indices)if(index>=mesh.mesh.vertices.size())
        throw Error("index_out_of_range","Retained mesh index is outside its vertex array");
}
} // namespace

namespace {
void validate_export_streams(const StarfieldShadingMesh& s) {
    const auto n=s.mesh.vertices.size();
    if(s.mesh.uv1_count!=n||s.mesh.color_count!=s.surface_streams.rgba8.size()||
        s.mesh.uv2_count!=s.surface_streams.uv2.size()||
        (s.mesh.color_count&&s.mesh.color_count!=n)||(s.mesh.uv2_count&&s.mesh.uv2_count!=n))
        throw Error("invalid_lit_binding","Export requires exact complete typed source stream counts");
    for(const auto uv:s.surface_streams.uv2)if(!std::isfinite(uv.x)||!std::isfinite(uv.y))
        throw Error("invalid_lit_binding","Export source UV2 must be finite even when unselected");
}
LitAsset load_object_impl(ResourceProvider& provider,std::string_view logical_nif,
    const FileData& cdb,uint32_t root_block,const LitObjectLimits& limits,detail::LitExportBudgetState* budget) {
    std::string logical;
    try {
        validate_lit_object_limits(limits); // pure; before provider/CDB processing
        logical=normalize_logical_path(logical_nif);
        if(!logical.starts_with("meshes/")||!logical.ends_with(".nif"))
            throw Error("unsupported_format","Requires a meshes/... .nif logical path");
    }catch(const Error& error) {rethrow(error,member_context(logical_nif,root_block,"request",0,nullptr));}
    LitAsset result;auto& base=result.base;base.game="starfield";
    lit_assembly::Resources resources{provider,base,logical,&limits};
    std::shared_ptr<const FileData> nif;
    StarfieldDiagnosticBinding retained;
    try {
        resources.charge_file(cdb); // caller allocation; never copy the CDB
        nif=resources.required(logical);base.nif=nif->source;resources.add_source(cdb.source);
        retained=read_starfield_diagnostic_binding(*nif,root_block);
        if(retained.root_block!=root_block)throw Error("binding_mismatch","Diagnostic binding returned another root");
        if(retained.geometries.empty())throw Error("missing_geometry","Explicit retained root has no drawable geometry");
        if(retained.geometries.size()>limits.max_surfaces)
            throw Error("resource_limit","Lit object retained surface budget exceeded");
    }catch(const Error& error) {rethrow(error,member_context(logical,root_block,"structure-membership",0,nullptr));}

    std::vector<StarfieldGeometryBinding> bindings;bindings.reserve(retained.geometries.size());
    uint64_t declared_bytes=0;
    uint64_t declared_stream_bound=0;
    // Qualify EVERY retained member against the original NIF before extra IO.
    // The diagnostic reader supplies normal retained membership in raw directory
    // order; visited blocks are never a selector and no failed member is skipped.
    for(size_t i=0;i<retained.geometries.size();++i) {
        const auto& g=retained.geometries[i];
        try {
            if(i&&retained.geometries[i-1].block>=g.block)
                throw Error("binding_mismatch","Retained geometry is not in unique raw block order");
            auto b=read_starfield_geometry_binding(*nif,g.block,0);qualify(g,b);
            const auto& slot=g.mesh_slots[0];
            lit_assembly::charge(declared_bytes,lit_assembly::geometry_bytes(slot.vertex_count,slot.vertex_count,slot.index_count),
                limits.max_geometry_bytes,"Lit object declared geometry payload exceeds budget");
            if(budget) {
                // Stream counts are not yet parsed. Complete RGBA+UV2 is the
                // conservative declared upper bound, used for working-set
                // admission only, never as an actual geometry payload count.
                declared_stream_bound=detail::export_add(declared_stream_bound,detail::export_product(slot.vertex_count,12));
                budget->pending(detail::export_add(declared_bytes,declared_stream_bound));
            }
            // Retained serialized root occurs exactly once. Qualification proved
            // numeric agreement; preserve these source matrix values for output.
            b.nif_root_transform=g.serialized_transform;bindings.push_back(std::move(b));
        }catch(const Error& error) {rethrow(error,member_context(logical,root_block,"qualification",i,&g));}
    }
    std::vector<uint32_t> original_members;
    if(budget&&budget->member_block) {
        for(const auto& member:retained.geometries)original_members.push_back(member.block);
        const auto found=std::find_if(bindings.begin(),bindings.end(),[&](const auto& b){return b.geometry_block==*budget->member_block;});
        if(found==bindings.end())throw Error("invalid_member_selection","Geometry block is not a retained member of the original footer root",Json::Object{{"root_block",root_block},{"requested_block",*budget->member_block}});
        const auto i=size_t(found-bindings.begin());
        // The original graph was qualified above; narrow the owned request, not
        // the NIF or its footer. Unselected surfaces never reach the projector.
        auto b=std::move(bindings[i]);auto g=std::move(retained.geometries[i]);
        bindings.clear();bindings.push_back(std::move(b));
        retained.geometries.clear();retained.geometries.push_back(std::move(g));
    }
    std::map<std::string,std::shared_ptr<const StarfieldShadingMesh>> mesh_cache;
    std::vector<std::shared_ptr<const StarfieldShadingMesh>> meshes;meshes.reserve(bindings.size());
    std::vector<StarfieldLitMaterialRequest> requests;requests.reserve(bindings.size());
    uint64_t actual_bytes=0,mesh_decodes=0;
    for(size_t i=0;i<bindings.size();++i) {
        const auto& g=retained.geometries[i];const auto& b=bindings[i];
        try {
            const auto path=normalize_logical_path(g.mesh_slots[0].logical_mesh);
            auto found=mesh_cache.find(path);
            if(found==mesh_cache.end()) {
                const auto file=resources.required(path);
                if(budget)budget->observe(); // provider return, before raw parse
                // Actual wire counts, not merely the NIF declaration, must pass
                // before that SAME parser allocates decoded arrays/metadata.
                const auto& expected=b.mesh_slots[0];
                StarfieldShadingMesh shading;
                if(budget)shading=read_starfield_surface_mesh_admitted(*file,[&](const StarfieldSurfaceMeshCounts& actual) {
                    detail::admit_export_mesh_counts(actual,expected.vertex_count,expected.index_count,limits,*budget);
                });
                else shading=read_starfield_surface_mesh(*file);
                ++mesh_decodes;
                if(budget)validate_export_streams(shading);
                found=mesh_cache.emplace(path,std::make_shared<const StarfieldShadingMesh>(std::move(shading))).first;
            }
            const auto& shading=*found->second;
            lit_assembly::validate_counts(shading,b,0); // including every cache hit
            lit_assembly::charge(actual_bytes,lit_assembly::geometry_bytes(shading.mesh.vertices.size(),shading.frames.size(),shading.mesh.indices.size()),
                limits.max_geometry_bytes,"Lit object actual geometry payload exceeds budget");
            validate_points(shading,g.serialized_transform);
            meshes.push_back(found->second);
            requests.push_back({b.logical_material,lit_assembly::mesh_context(shading,b,0)});
        }catch(const Error& error) {rethrow(error,member_context(logical,root_block,"mesh",i,&g));}
    }
    std::vector<StarfieldSurfaceProjection> projections;
    auto request_map=Json::array();
    for(size_t i=0;i<bindings.size();++i)request_map.push_back(Json::Object{{"request_ordinal",i},{"retained_ordinal",i},
        {"geometry_block",bindings[i].geometry_block},{"logical_mesh",retained.geometries[i].mesh_slots[0].logical_mesh},
        {"logical_material",bindings[i].logical_material}});
    try {
        // One database/batch. Do not turn per-request Json evidence into runtime
        // state; the projector's error cause carries its request ordinal, mapped
        // to the complete typed request roster below without decoding that Json.
        projections=budget?detail::project_starfield_object_surface_materials_cached(cdb,requests,budget->material_database):
            project_starfield_object_surface_materials(cdb,requests);
        if(projections.size()!=bindings.size())throw Error("invalid_lit_binding","Batch projection must match retained members one-to-one");
    }catch(const Error& error) {
        auto context=member_context(logical,root_block,"material-projection",0,nullptr);
        context["retained_requests"]=request_map;rethrow(error,std::move(context));
    }
    uint64_t stream_bytes=0;
    for(size_t i=0;i<projections.size();++i)if(budget||std::holds_alternative<OpaqueTwoLayerProjection>(projections[i])) {
        try {
            const auto bytes=lit_assembly::surface_stream_bytes(meshes[i]->surface_streams);
            lit_assembly::charge(actual_bytes,bytes,limits.max_geometry_bytes,"Lit object saved surface streams exceed geometry budget");
            lit_assembly::charge(stream_bytes,bytes,limits.max_geometry_bytes,"Lit object stream payload overflow");
        }catch(const Error& error) {rethrow(error,member_context(logical,root_block,"mesh",i,&retained.geometries[i]));}
    }
    std::shared_ptr<LitExportRetention> export_retention;
    std::map<const StarfieldShadingMesh*,std::shared_ptr<const LitVertexStreams>> saved_single_streams;
    if(budget) {
        budget->pending(actual_bytes); // before saved copies or texture assembly
        export_retention=std::make_shared<LitExportRetention>();
        export_retention->original_member_blocks=std::move(original_members);
        export_retention->surfaces.reserve(bindings.size());
    }
    base.surfaces.reserve(bindings.size());result.inputs.reserve(bindings.size());
    auto sources=Json::array();
    for(size_t i=0;i<bindings.size();++i) {
        const auto& g=retained.geometries[i];
        try {
            std::shared_ptr<const LitVertexStreams> saved;
            if(budget&&std::holds_alternative<StarfieldLitMaterial>(projections[i])) {
                budget->observe();
                auto [entry,fresh]=saved_single_streams.try_emplace(meshes[i].get());
                if(fresh)entry->second=std::make_shared<const LitVertexStreams>(meshes[i]->surface_streams);
                saved=entry->second;
            }
            // Payload budget has already charged this Surface's own copies,
            // regardless of whether source mesh bytes/decoded arrays are shared.
            if(auto* legacy=std::get_if<StarfieldLitMaterial>(&projections[i])) {
                if(legacy->base.root_template=="reference-opaque-two-layer-v1")
                    throw Error("invalid_lit_binding","New raster template cannot masquerade as a legacy projection");
                auto shading=*meshes[i];shading.surface_streams={};
                lit_assembly::append_surface(result,resources,bindings[i],0,std::move(shading),std::move(*legacy),true);
            } else lit_assembly::append_two_layer_surface(result,resources,bindings[i],0,*meshes[i],
                std::move(std::get<OpaqueTwoLayerProjection>(projections[i])));
            if(budget) {
                if(result.inputs.back().two_layer)saved=result.inputs.back().surface_streams;
                const auto& mesh=meshes[i]->mesh;
                export_retention->surfaces.push_back({mesh.source,bindings[i].logical_material,0,
                    mesh.uv1_count,mesh.uv2_count,mesh.color_count,std::move(saved)});
            }
            auto& surface=base.surfaces.back();
            surface.metadata["scene_scope"]="normal-membership-retained-object";
            surface.metadata["retained_ordinal"]=i;surface.metadata["root_block"]=root_block;
            surface.metadata["retained_source_facts"]=g.source_facts;
            sources.push_back(Json::Object{{"surface_index",i},{"retained_ordinal",i},{"geometry_block",g.block},
                {"mesh_slot",0},{"mesh_source",assets::source_json(meshes[i]->mesh.source)},
                {"logical_material",bindings[i].logical_material},
                {"material_source",assets::source_json(base.surfaces.back().material.source)},
                {"serialized_transform",assets::matrix_json(g.serialized_transform)}});
        }catch(const Error& error) {rethrow(error,member_context(logical,root_block,"material-bindings",i,&g));}
    }
    base.unconsumed_features={
        "Only normal-membership retained geometry under the explicit footer root is drawn; detached and other roots are not drawn",
        "Reference material interpretation, not Starfield game lighting or full CE2 shader semantics",
        "NIF-root coordinates include the serialized root once, not REFR placement or validated game-world units",
        "Reference-viewer-unconsumed curvature constants remain in material evidence; no game curvature semantics are claimed"};
    result.evidence=Json::Object{{"mode","reference-studio-ggx-v1"},{"authority","reference-not-game"},
        {"scene_scope","normal-membership-retained-object"},{"root_block",root_block},
        {"surface_count",bindings.size()},{"draw_sources",std::move(sources)},
        {"retained_requests",std::move(request_map)},{"binding",starfield_diagnostic_binding_to_json(retained)},
        {"whole_weapon_claim",false},{"engine_lighting_claim",false},{"game_shader_claim",false},{"complete_pbr_claim",false},
        {"game_world_placement",false},{"provider_scope",provider.scope()},
        {"required_resource_policy","one actual NIF, explicit caller CDB, retained declared meshes and actual nonempty channel DDS files; constants have no SourceFile"},
        {"cache_policy","file bytes by normalized path; decoded mesh by path with per-binding count checks; DDS by path AND LitRole"},
        {"limits",Json::Object{{"max_surfaces",limits.max_surfaces},{"max_input_bytes",limits.max_input_bytes},
            {"max_geometry_bytes",limits.max_geometry_bytes}}},
        {"input_bytes",resources.input_bytes},{"geometry_bytes",actual_bytes},{"declared_geometry_bytes",declared_bytes},
        {"provider_reads",resources.provider_reads},{"mesh_decodes",mesh_decodes},{"dds_decodes",resources.dds_decodes},
        {"budget_scope","distinct provider FileData plus caller CDB once, charged after provider return before decode/cache; per-Surface Vertex20 + Frame28 + index32 copies; not a preallocation heap limit"},
        {"material_projection_batches",1},{"diagnostic_overrides_applied",false},{"v_flip",false}};
    bool two_layer=false;for(const auto& input:result.inputs)two_layer=two_layer||bool(input.two_layer);
    if(two_layer) {
        result.evidence["surface_stream_bytes"]=stream_bytes;
        result.evidence["scalar_mask_purpose_decodes"]=resources.mask_textures.size();
        result.evidence["two_layer_expression"]="reference-opaque-two-layer-v1; both layers and declared mask files fully bound";
    }
    if(budget) {
        export_retention->input_bytes=resources.input_bytes;export_retention->geometry_bytes=actual_bytes;
        budget->stats.max_object_input_bytes=std::max(budget->stats.max_object_input_bytes,resources.input_bytes);
        budget->stats.max_object_geometry_bytes=std::max(budget->stats.max_object_geometry_bytes,actual_bytes);
        result.export_retention=std::move(export_retention);
    }
    base.metadata=result.evidence;return result;
}
} // namespace
LitAsset load_starfield_lit_object(ResourceProvider& provider,std::string_view logical_nif,
    const FileData& cdb,uint32_t root_block,const LitObjectLimits& limits) {
    return load_object_impl(provider,logical_nif,cdb,root_block,limits,nullptr);
}
LitAsset detail::load_starfield_lit_object_for_export(ResourceProvider& provider,std::string_view logical_nif,
    const FileData* cdb,uint32_t root_block,const LitObjectLimits& limits,LitExportBudgetState& budget) {
    if(!cdb)throw Error("invalid_arguments","Starfield object export requires its explicit CDB receipt");
    return load_object_impl(provider,logical_nif,*cdb,root_block,limits,&budget);
}
} // namespace bgs::scene
