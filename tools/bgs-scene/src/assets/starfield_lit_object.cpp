#include "lit_assembly_internal.hpp"
#include "../export/export_profile.hpp"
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
void qualify(const StarfieldDiagnosticGeometry& g,const StarfieldGeometryBinding& b,bool export_preview) {
    if(g.mesh_slot!=0)throw Error("unsupported_feature","Retained object requires external mesh slot zero");
    if(g.flags&1u)throw Error("hidden_geometry","Retained object member is hidden");
    if(g.controller!=starfield_graph_no_ref)throw Error("unsupported_controller","Retained object member has a controller");
    if(g.skin!=starfield_graph_no_ref&&!export_preview)throw Error("unsupported_skin","Retained object member is skinned");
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
// Repair exported frames only: healthy wire frames are never rewritten. A broken
// vertex uses the first usable incident UV triangle in source order; a vertex whose
// authored normal/tangent pair cannot produce a frame at all gets an axis-aligned
// tangent (and a default normal when the wire normal is zero) so the surface is
// projected with a recorded degradation instead of being dropped whole.
struct TangentRepair {size_t uv_rebuilt{},axis_fallback{},normal_fallback{};};
std::optional<TangentRepair> repair_export_tangents(StarfieldShadingMesh& s) {
    using D3=std::array<double,3>;
    auto vec=[](Vec3 v)->D3{return {v.x,v.y,v.z};};
    auto dot=[](const D3& a,const D3& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];};
    auto cross=[](const D3& a,const D3& b)->D3 {
        return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
    };
    auto nonzero=[](const D3& a){return a[0]!=0||a[1]!=0||a[2]!=0;};
    std::vector<uint8_t> pending;
    size_t missing=0;
    for(size_t i=0;i<s.frames.size();++i) {
        const auto& f=s.frames[i];
        if(nonzero(cross(vec(f.normal),vec(f.tangent))))continue;
        if(pending.empty())pending.resize(s.frames.size());
        pending[i]=1;++missing;
    }
    const auto repaired=missing;
    if(!missing)return TangentRepair{};
    if(s.frames.size()!=s.mesh.vertices.size())return std::nullopt;
    for(size_t i=0;missing&&i+2<s.mesh.indices.size();i+=3) {
        const auto ia=s.mesh.indices[i],ib=s.mesh.indices[i+1],ic=s.mesh.indices[i+2];
        if(ia>=pending.size()||ib>=pending.size()||ic>=pending.size())return std::nullopt;
        if(!pending[ia]&&!pending[ib]&&!pending[ic])continue;
        const auto& a=s.mesh.vertices[ia];const auto& b=s.mesh.vertices[ib];const auto& c=s.mesh.vertices[ic];
        const auto p=vec(a.position),q=vec(b.position),r=vec(c.position);
        const double du1=double(b.uv.x)-a.uv.x,dv1=double(b.uv.y)-a.uv.y;
        const double du2=double(c.uv.x)-a.uv.x,dv2=double(c.uv.y)-a.uv.y;
        const double det=du1*dv2-du2*dv1;
        if(det==0||!std::isfinite(det))continue;
        D3 u{},v{};
        for(size_t k=0;k<3;++k) {
            u[k]=((q[k]-p[k])*dv2-(r[k]-p[k])*dv1)/det;
            v[k]=((r[k]-p[k])*du1-(q[k]-p[k])*du2)/det;
        }
        for(auto index:{ia,ib,ic})if(pending[index]) {
            auto& frame=s.frames[index];const auto n=vec(frame.normal);
            // n × (u × n) is the Gram-Schmidt residual scaled by |n|².
            const auto perpendicular=cross(n,cross(u,n));
            const double len=std::hypot(perpendicular[0],perpendicular[1],perpendicular[2]);
            const double sign=dot(cross(n,perpendicular),v);
            if(!(len>0)||!std::isfinite(len)||sign==0||!std::isfinite(sign))continue;
            const Vec3 t{float(perpendicular[0]/len),float(perpendicular[1]/len),float(perpendicular[2]/len)};
            if(!nonzero(cross(n,vec(t))))continue;
            frame.tangent=t;frame.handedness=sign>0?1.f:-1.f;
            pending[index]=0;--missing;
        }
    }
    TangentRepair result;
    result.uv_rebuilt=repaired-missing;
    for(size_t i=0;i<pending.size();++i)if(pending[i]) {
        auto& frame=s.frames[i];
        D3 n=vec(frame.normal);
        double length=std::hypot(n[0],n[1],n[2]);
        if(!(length>0)||!std::isfinite(length)) {
            n={0,0,1};frame.normal=Vec3{0,0,1};++result.normal_fallback;
        } else {
            for(auto& value:n)value/=length;
        }
        const D3 axis=std::abs(n[2])<0.9?D3{0,0,1}:D3{1,0,0};
        auto tangent=cross(n,axis);
        const double tangent_length=std::hypot(tangent[0],tangent[1],tangent[2]);
        if(!(tangent_length>0)||!std::isfinite(tangent_length))return std::nullopt;
        frame.tangent=Vec3{float(tangent[0]/tangent_length),float(tangent[1]/tangent_length),float(tangent[2]/tangent_length)};
        frame.handedness=1;
        ++result.axis_fallback;
    }
    return result;
}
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
        export_profile::Scope phase(export_profile::Phase::nif);
        retained=read_starfield_diagnostic_binding(*nif,root_block,budget!=nullptr);
        if(retained.root_block!=root_block)throw Error("binding_mismatch","Diagnostic binding returned another root");
        if(retained.geometries.empty()) {
            // Separate an authored editor-only marker from a projection gap: with the
            // editor-marker gate set, conditional membership detaches every child whose
            // name carries the marker token, and the game draws nothing here either.
            const auto& membership=retained.membership;
            constexpr uint32_t marker_gate=0x20u;
            if(membership.bsx_found&&(membership.bsx_before&marker_gate)!=0&&!membership.detached_edges.empty())
                throw Error("missing_geometry",
                    "Explicit retained root carries only editor-marker geometry (BSX editor-marker gate detached every child)",
                    Json::Object{{"bsx_before",membership.bsx_before},{"detached_children",membership.detached_edges.size()}});
            throw Error("missing_geometry","Explicit retained root has no drawable geometry");
        }
        if(retained.geometries.size()>limits.max_surfaces)
            throw Error("resource_limit","Lit object retained surface budget exceeded");
    }catch(const Error& error) {rethrow(error,member_context(logical,root_block,"structure-membership",0,nullptr));}

    std::shared_ptr<const FileData> race_skeleton;
    const std::map<std::string,Mat4>* idle=nullptr;
    std::vector<std::string> unsupported_features;
    if(budget) {
        const auto rig=budget->policy.starfield_rigs.find(logical);
        if(rig!=budget->policy.starfield_rigs.end()) {
            const auto match=budget->policy.starfield_idle.find(rig->second);
            if(match!=budget->policy.starfield_idle.end())idle=&match->second;
            try { race_skeleton=resources.required(rig->second); }
            catch(const Error& e) {
                if(e.code()!="missing_asset")throw;
                unsupported_features.push_back("starfield_actor_skeleton_missing:"+rig->second);
            }
        }
    }
    std::vector<StarfieldGeometryBinding> bindings;bindings.reserve(retained.geometries.size());
    uint64_t declared_bytes=0;
    uint64_t declared_stream_bound=0;
    // Qualify EVERY retained member against the original NIF before extra IO.
    // The diagnostic reader supplies normal retained membership in raw directory
    // order; visited blocks are never a selector and no failed member is skipped.
    for(size_t i=0;i<retained.geometries.size();++i) {
        const auto& g=retained.geometries[i];
        try {
            export_profile::Scope phase(export_profile::Phase::nif);
            if(i&&retained.geometries[i-1].block>=g.block)
                throw Error("binding_mismatch","Retained geometry is not in unique raw block order");
            auto b=read_starfield_geometry_binding(*nif,g.block,0,budget!=nullptr,race_skeleton.get(),idle);qualify(g,b,budget!=nullptr);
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
    struct PreparedMesh {std::shared_ptr<const StarfieldShadingMesh> shading;std::optional<TangentRepair> rebuilt;};
    // A deformed mesh is never shared across different skin blocks/palettes.
    std::map<std::pair<std::string,uint32_t>,PreparedMesh> mesh_cache;
    std::vector<std::shared_ptr<const StarfieldShadingMesh>> meshes;meshes.reserve(bindings.size());
    std::vector<StarfieldLitMaterialRequest> requests;requests.reserve(bindings.size());
    std::vector<size_t> ordinals;ordinals.reserve(bindings.size());
    if(budget)for(const auto id:retained.membership.retained_blocks) {
        const auto& type=retained.raw_graph.blocks.at(id).type;
        if(type=="BSBlastNode")unsupported_features.push_back("empty_blast_node_ignored:block "+std::to_string(id));
        if(type=="NiSwitchNode")unsupported_features.push_back("static_switch_selected:block "+std::to_string(id));
    }
    for(const auto extra:retained.membership.ignored_root_extras)
        unsupported_features.push_back("unknown_extra_ignored:block "+std::to_string(extra)+":"+retained.raw_graph.blocks.at(extra).type);
    uint64_t actual_bytes=0,mesh_decodes=0;
    for(size_t i=0;i<bindings.size();++i) {
        const auto& g=retained.geometries[i];const auto& b=bindings[i];
        try {
            export_profile::Scope phase(export_profile::Phase::geometry);
            const auto path=normalize_logical_path(g.mesh_slots[0].logical_mesh);
            const bool skinned=budget&&g.skin!=starfield_graph_no_ref;
            const auto key=std::make_pair(path,skinned?g.block:starfield_graph_no_ref);
            auto found=mesh_cache.find(key);
            if(found==mesh_cache.end()) {
                const auto file=resources.required(path);
                if(budget)budget->observe(); // provider return, before raw parse
                // Actual wire counts, not merely the NIF declaration, must pass
                // before that SAME parser allocates decoded arrays/metadata.
                const auto& expected=b.mesh_slots[0];
                StarfieldShadingMesh shading;
                auto admit=[&](const StarfieldSurfaceMeshCounts& actual) {
                    detail::admit_export_mesh_counts(actual,expected.vertex_count,expected.index_count,limits,*budget);
                };
                if(skinned)shading=read_starfield_bind_pose_mesh(*file,admit,b.bind_skin_transforms);
                else if(budget)shading=read_starfield_surface_mesh_admitted(*file,admit);
                else shading=read_starfield_surface_mesh(*file);
                ++mesh_decodes;
                if(budget)validate_export_streams(shading);
                auto rebuilt=budget?repair_export_tangents(shading):std::optional<TangentRepair>{TangentRepair{}};
                found=mesh_cache.emplace(key,PreparedMesh{std::make_shared<const StarfieldShadingMesh>(std::move(shading)),rebuilt}).first;
            }
            const auto& prepared=found->second;
            const auto& shading=*prepared.shading;
            if(skinned) {
                unsupported_features.push_back("skinned_bind_pose_approx:block "+std::to_string(g.block));
                if(race_skeleton) {
                    if(shading.bind_pose_applied&&b.race_skeleton_bound)
                        unsupported_features.push_back((idle?"starfield_race_idle_pose:block ":"starfield_race_bind_pose:block ")+std::to_string(g.block)+
                            ":bones "+std::to_string(b.bind_skin_transforms.size())+":"+race_skeleton->source.logical_path);
                    else if(!shading.bind_pose_applied)
                        unsupported_features.push_back("starfield_race_bind_unresolved:block "+std::to_string(g.block));
                }
            }
            lit_assembly::validate_counts(shading,b,0); // including every cache hit
            validate_points(shading,g.serialized_transform);
            if(!prepared.rebuilt) {
                unsupported_features.push_back("degenerate_tangent_frame:skipped:block "+std::to_string(g.block));
                continue;
            }
            if(prepared.rebuilt->uv_rebuilt)unsupported_features.push_back("degenerate_tangent_frame:rebuilt_from_uv:block "+
                std::to_string(g.block)+":vertices "+std::to_string(prepared.rebuilt->uv_rebuilt));
            if(prepared.rebuilt->axis_fallback)unsupported_features.push_back("degenerate_tangent_frame:axis_fallback:block "+
                std::to_string(g.block)+":vertices "+std::to_string(prepared.rebuilt->axis_fallback));
            if(prepared.rebuilt->normal_fallback)unsupported_features.push_back("degenerate_tangent_frame:normal_fallback:block "+
                std::to_string(g.block)+":vertices "+std::to_string(prepared.rebuilt->normal_fallback));
            lit_assembly::charge(actual_bytes,lit_assembly::geometry_bytes(shading.mesh.vertices.size(),shading.frames.size(),shading.mesh.indices.size()),
                limits.max_geometry_bytes,"Lit object actual geometry payload exceeds budget");
            meshes.push_back(prepared.shading);ordinals.push_back(i);
            requests.push_back({b.logical_material,lit_assembly::mesh_context(shading,b,0)});
        }catch(const Error& error) {rethrow(error,member_context(logical,root_block,"mesh",i,&g));}
    }
    auto skipped_surface=[&](const Error& error,const StarfieldDiagnosticGeometry& g,std::string_view stage) {
        unsupported_features.push_back("surface_not_drawn:block "+std::to_string(g.block)+":"+
            std::string(stage)+":"+error.code()+":"+error.what());
    };
    auto feature_evidence=[&] {
        auto notes=Json::array();for(const auto& feature:unsupported_features)notes.push_back(feature);
        return notes;
    };
    if(requests.empty())throw Error("degenerate_tangent_frame","No drawable surfaces after tangent reconstruction",
        Json::Object{{"unsupported_features",feature_evidence()}});
    std::vector<StarfieldSurfaceProjection> projections;
    auto request_map=Json::array();
    for(size_t j=0;j<ordinals.size();++j) {
        const auto i=ordinals[j];
        request_map.push_back(Json::Object{{"request_ordinal",j},{"retained_ordinal",i},
            {"geometry_block",bindings[i].geometry_block},{"logical_mesh",retained.geometries[i].mesh_slots[0].logical_mesh},
            {"logical_material",bindings[i].logical_material}});
    }
    try {
        // One database/batch. Do not turn per-request Json evidence into runtime
        // state; the projector's error cause carries its request ordinal, mapped
        // to the complete typed request roster below without decoding that Json.
        export_profile::Scope phase(export_profile::Phase::material);
        if(budget&&budget->policy.oversize_model_lod) {
            // Isolated model retry: preserve the author's highest-detail (slot
            // zero) geometry, placement and skin, but don't load any DDS pages.
            StarfieldLitMaterial flat;
            flat.base.root_template="reference-studio-ggx-v1";
            flat.base.source=cdb.source;
            flat.bindings[0].kind=LitBindingKind::authored_constant;
            flat.bindings[0].constant={.7f,.7f,.7f,1};
            flat.bindings[1].constant={0,0,1,1};flat.bindings[4].constant={1,0,0,1};
            flat.evidence=Json::Object{{"projection","oversize_model_lod_fallback"},{"geometry_slot",0}};
            projections.assign(requests.size(),flat);
            unsupported_features.push_back("oversize_model_lod_fallback:slot0_geometry_only");
        } else if(budget&&budget->admit_surface&&budget->policy.package_only) {
            // The wire consumes typed bindings, not the inspection replay trees.
            // Never retain a copy of that tree per instance/surface; ordinary
            // inspect and render keep their full material evidence as before.
            // Only the CPU package CLI opts in: it is the one caller that never
            // replays this material evidence tree, so the public export API and
            // every JSON diagnostic consumer keep the single complete batch.
            projections.reserve(requests.size());
            for(const auto& request:requests) {
                const auto& c=request.context;
                const bool share=c.vertex_count>0&&c.uv1_count==c.vertex_count&&
                    (!c.uv2_count||c.uv2_count==c.vertex_count)&&(!c.color_count||c.color_count==c.vertex_count);
                const detail::LitExportBudgetState::MaterialKey key{request.logical_material,
                    c.uv2_count!=0,c.color_count!=0,c.static_lighting_property};
                if(share) {
                    auto hit=budget->wire_materials.find(key);
                    if(hit!=budget->wire_materials.end()) {projections.emplace_back(hit->second);continue;}
                }
                auto projected=detail::project_starfield_object_surface_materials_cached(cdb,
                    std::span(&request,1),budget->material_database);
                if(projected.size()!=1)throw Error("invalid_lit_binding","Missing surface material projection");
                if(auto* one=std::get_if<StarfieldLitMaterial>(&projected.front())) {
                    one->base.metadata=Json::Object{};one->evidence=Json::Object{};
                    one->color_transform.evidence=Json::Object{};
                    for(auto& binding:one->bindings)binding.evidence=Json::Object{};
                    if(share&&budget->wire_materials.size()<8192)budget->wire_materials.emplace(key,*one);
                }
                projections.push_back(std::move(projected.front()));
            }
        } else projections=budget?detail::project_starfield_object_surface_materials_cached(cdb,requests,budget->material_database):
            project_starfield_object_surface_materials(cdb,requests);
        if(projections.size()!=ordinals.size())throw Error("invalid_lit_binding","Batch projection must match drawable members one-to-one");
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
        }catch(const Error& error) {
            const auto ordinal=ordinals[i];
            rethrow(error,member_context(logical,root_block,"mesh",ordinal,&retained.geometries[ordinal]));
        }
    }
    std::shared_ptr<LitExportRetention> export_retention;
    std::map<const StarfieldShadingMesh*,std::shared_ptr<const LitVertexStreams>> saved_single_streams;
    if(budget) {
        budget->pending(actual_bytes); // before saved copies or texture assembly
        export_retention=std::make_shared<LitExportRetention>();
        export_retention->original_member_blocks=std::move(original_members);
        export_retention->surfaces.reserve(ordinals.size());
    }
    base.surfaces.reserve(ordinals.size());result.inputs.reserve(ordinals.size());
    auto sources=Json::array();
    uint64_t published_geometry=0,published_streams=0;
    resources.texture_degradations=budget?&unsupported_features:nullptr;
    for(size_t j=0;j<ordinals.size();++j) {
        const auto i=ordinals[j];
        const auto& g=retained.geometries[i];
        resources.texture_geometry_block=g.block;
        const auto checkpoint=base.surfaces.size();
        const auto bounds=base.world_bounds;
        try {
            export_profile::Scope phase(export_profile::Phase::assembly);
            std::shared_ptr<const LitVertexStreams> saved;
            auto save_single_streams=[&] {
                if(!budget)return;
                budget->observe();
                auto [entry,fresh]=saved_single_streams.try_emplace(meshes[j].get());
                if(fresh)entry->second=std::make_shared<const LitVertexStreams>(meshes[j]->surface_streams);
                saved=entry->second;
            };
            // Payload budget has already charged this Surface's own copies,
            // regardless of whether source mesh bytes/decoded arrays are shared.
            auto append_single=[&](StarfieldLitMaterial& material) {
                save_single_streams();
                auto shading=*meshes[j];shading.surface_streams={};
                lit_assembly::append_surface(result,resources,bindings[i],0,std::move(shading),std::move(material),true);
            };
            if(auto* legacy=std::get_if<StarfieldLitMaterial>(&projections[j])) {
                if(legacy->base.root_template=="reference-opaque-two-layer-v1")
                    throw Error("invalid_lit_binding","New raster template cannot masquerade as a legacy projection");
                if(budget&&!legacy->degradation_reason.empty())
                    unsupported_features.push_back("material_semantics_degraded:"+
                        legacy->degradation_reason+":block "+
                        std::to_string(g.block)+":"+bindings[i].logical_material);
                if(budget&&legacy->decal&&legacy->decal->write_mask==0x130u)
                    unsupported_features.push_back("decal_auxiliary_write_unprojected:0x100:block "+
                        std::to_string(g.block)+":"+bindings[i].logical_material);
                if(budget&&bindings[i].logical_material.empty())legacy->base.source=base.nif;
                append_single(*legacy);
            } else {
                const bool third_layer=std::get<OpaqueTwoLayerProjection>(projections[j]).third_layer.has_value();
                try {
                    lit_assembly::append_two_layer_surface(result,resources,bindings[i],0,*meshes[j],
                        std::move(std::get<OpaqueTwoLayerProjection>(projections[j])));
                } catch(const Error& error) {
                    if(!budget||error.code()!="missing_asset")throw;
                    // DDS binds precede publication. Keep read bytes charged;
                    // Layer0 still must bind its own dependencies.
                    auto flat=detail::project_starfield_layer0_for_export(cdb,requests[j],budget->material_database);
                    append_single(flat);
                    unsupported_features.push_back(std::string(third_layer?
                        "material_semantics_degraded:three_layer->layer0:block ":"material_semantics_degraded:two_layer->layer0:block ")+
                        std::to_string(g.block)+":"+bindings[i].logical_material);
                    unsupported_features.push_back("layered_dependency_missing:block "+std::to_string(g.block)+":"+error.what());
                }
            }
            if(budget) {
                if(result.inputs.back().two_layer)saved=result.inputs.back().surface_streams;
                const auto& mesh=meshes[j]->mesh;
                const bool unnamed=bindings[i].logical_material.empty();
                LitExportSurfaceRetention retained_surface{mesh.source,
                    unnamed?std::string(starfield_unnamed_preview_material):bindings[i].logical_material,0,
                    mesh.uv1_count,mesh.uv2_count,mesh.color_count,std::move(saved)};
                const auto& surface=base.surfaces.back();const auto& inputs=result.inputs.back();
                const auto bytes=budget->admit_surface?budget->admit_surface(surface,inputs,retained_surface,true):0;
                const auto& expected=unnamed?base.nif:cdb.source;
                if(surface.material.source.logical_path!=expected.logical_path||
                   surface.material.source.physical_path!=expected.physical_path||
                   surface.material.source.size!=expected.size||surface.material.source.sha256!=expected.sha256)
                    throw Error("invalid_lit_binding","Export surface material source is not its explicit CDB");
                published_geometry=detail::export_add(published_geometry,bytes);
                published_streams=detail::export_add(published_streams,lit_assembly::surface_stream_bytes(*retained_surface.streams));
                export_retention->surfaces.push_back(std::move(retained_surface));
            }
            auto& surface=base.surfaces.back();
            surface.metadata["scene_scope"]="normal-membership-retained-object";
            surface.metadata["retained_ordinal"]=i;surface.metadata["root_block"]=root_block;
            surface.metadata["retained_source_facts"]=g.source_facts;
            sources.push_back(Json::Object{{"surface_index",checkpoint},{"retained_ordinal",i},{"geometry_block",g.block},
                {"mesh_slot",0},{"mesh_source",assets::source_json(meshes[j]->mesh.source)},
                {"logical_material",bindings[i].logical_material},
                {"material_source",assets::source_json(base.surfaces.back().material.source)},
                {"serialized_transform",assets::matrix_json(g.serialized_transform)}});
        }catch(const Error& error) {
            if(!budget||!budget->admit_surface||error.code()=="resource_limit"||error.code()=="missing_asset")
                rethrow(error,member_context(logical,root_block,"material-bindings",i,&g));
            base.surfaces.resize(checkpoint);result.inputs.resize(checkpoint);
            export_retention->surfaces.resize(checkpoint);base.world_bounds=bounds;
            skipped_surface(error,g,"material-bindings");
        }
    }
    if(base.surfaces.empty())throw Error("surface_not_drawn",
        unsupported_features.empty()?"No drawable surfaces":unsupported_features.front(),
        Json::Object{{"unsupported_features",feature_evidence()}});
    if(budget&&budget->admit_surface){actual_bytes=published_geometry;stream_bytes=published_streams;}
    base.unconsumed_features={
        "Only normal-membership retained geometry under the explicit footer root is drawn; detached and other roots are not drawn",
        "Reference material interpretation, not Starfield game lighting or full CE2 shader semantics",
        "NIF-root coordinates include the serialized root once, not REFR placement or validated game-world units",
        "Reference-viewer-unconsumed curvature constants remain in material evidence; no game curvature semantics are claimed"};
    export_profile::Scope evidence_phase(export_profile::Phase::object_evidence);
    result.evidence=Json::Object{{"mode","reference-studio-ggx-v1"},{"authority","reference-not-game"},
        {"scene_scope","normal-membership-retained-object"},{"root_block",root_block},
        {"surface_count",base.surfaces.size()},{"draw_sources",std::move(sources)},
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
        export_retention->unsupported_features=unsupported_features;
        result.export_retention=std::move(export_retention);
    }
    if(!unsupported_features.empty())result.evidence["unsupported_features"]=feature_evidence();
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
