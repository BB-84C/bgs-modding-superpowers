// Pure-memory assembly controls, NOT a wire/parser or native integration proof.
// Include the established typed module doubles only once; see lane-A/REPORT.md
// for the exact isolated target/link hook. No test opens a path or writes files.
#define BGS_TWO_LAYER_ASSEMBLY_NO_MAIN
#include "../integration/two_layer_assembly_tests.cpp"
#include "bgs_scene/lit_export_view.hpp"

namespace {
LitExportLoadPolicy policy() {return {1ULL<<30,1024,1024,1024,1024};}
const std::vector<LitModelSpec> export_models{{"a","meshes/object.nif",2},{"alias","MESHES/OBJECT.NIF",2}};
const std::vector<LitInstanceSpec> export_instances{{"ia","a",{}},{"ib","alias",{}}};
Provider mixed_fixture() {
    auto p=two_fixture();auto g=retained.geometries[0];g.block=7;g.shader=8;
    g.name="second-single";g.serialized_transform.m[3]=4;retained.geometries.push_back(g);
    auto b=selected.at(4);b.geometry_block=7;b.shader_block=8;b.name=g.name;b.nif_root_transform=g.serialized_transform;
    b.logical_material="materials/second-single.mat";selected[7]=b;
    // A budget-rejected asset is not entered in the scene cache. The alias may
    // attempt the load again; prove cache reuse inside each attempt, not globally.
    per_object_projection_proof=true;
    surface_batch_fixture=[](const FileData& cdb,std::span<const StarfieldLitMaterialRequest> requests) {
        ++batches;
        check(mesh_decodes-object_proof.mesh_begin==1&&requests.size()==2,
              "shared wire mesh parsed once per full object batch");
        StarfieldLitMaterial single;single.base.source=cdb.source;
        single.bindings[0]={LitBindingKind::authored_constant,"",{.3f,.2f,.1f,1},Json{}};
        return std::vector<StarfieldSurfaceProjection>{projected_two(cdb),single};
    };return p;
}
LitExportScene export_load(Provider& p,const FileData& cdb,LitSceneLimits limits={},LitExportLoadPolicy cap=policy()) {
    return load_starfield_lit_scene_for_export(p,cdb,export_models,export_instances,limits,cap);
}
template<class F> void rejected(F&& f,const char* why) {
    try {f();}catch(const Error&){++checks;return;}
    throw std::runtime_error(why);
}
// Mutate an owned copy, never const_cast shared product assets.
template<class F> LitExportScene modified(const LitExportScene& original,F&& f) {
    auto scene=original;auto a=std::make_shared<LitAsset>(*original.scene.models[0].asset);
    auto r=std::make_shared<LitExportRetention>(*a->export_retention);
    f(*a,*r);a->export_retention=r;
    for(auto& m:scene.scene.models)m.asset=a;return scene;
}
void geometry_only_retry() {
    auto p=mixed_fixture(); const auto cdb=file("materials/export.cdb");
    auto cap=policy();cap.oversize_model_lod=true;
    const auto out=export_load(p,*cdb,{},cap);
    const auto& asset=*out.scene.models.front().asset;
    check(asset.base.surfaces.size()==2&&asset.export_retention->surfaces.size()==2,
          "oversize retry keeps both slot-zero geometries");
    check(std::all_of(asset.inputs.begin(),asset.inputs.end(),[](const auto& input){
        return !input.two_layer&&!input.textures[0]&&input.material.bindings[0].kind==LitBindingKind::authored_constant;
    }),"oversize retry never binds the texture payload");
    check(std::any_of(asset.export_retention->unsupported_features.begin(),asset.export_retention->unsupported_features.end(),
        [](const auto& note){return note.starts_with("oversize_model_lod_fallback:");}),"oversize geometry fallback is reported");
}
void retention_controls() {
    const auto cdb=file("materials/export.cdb");auto p=mixed_fixture();
    const auto legacy=load_starfield_lit_scene(p,*cdb,export_models,export_instances);
    check(!legacy.models[0].asset->export_retention,"legacy must not opt in");
    check(!legacy.models[0].asset->inputs[1].surface_streams,"legacy single null arm");
    check(legacy.unique_geometry_bytes==348,"legacy counts only two-layer streams");
    const auto legacy_json=lit_scene_to_json(legacy).dump();
    p=mixed_fixture();auto out=export_load(p,*cdb);auto v=make_lit_export_view(out);
    check(v.owner==&out&&v.assets.size()==1&&v.model_asset_indices==std::vector<uint32_t>{0,0},"aliases share export asset");
    check(out.scene.object_loads==1&&mesh_decodes==1&&batches==1,"retention must not run a second loader/parse");
    check(v.draws.size()==4&&v.draws[0].surface==v.draws[2].surface,"instances borrow source arrays");
    check(v.assets[0].surfaces.size()==2,"all source surfaces retained");
    check(out.scene.unique_geometry_bytes==384&&out.stats.max_object_geometry_bytes==384,"single extra bytes charged once per surface, never per alias/draw");
    check(out.stats.max_object_input_bytes==10&&out.stats.max_source_file_bytes==1,"typed resource stats");
    check(out.cdb_source.sha256==cdb->source.sha256,"explicit CDB identity retained");
    for(const auto& s:v.assets[0].surfaces) {
        check(s.retained->streams&&s.retained->uv1_count==3&&s.retained->uv2_count==3&&s.retained->color_count==3,"raw counts and nonnull retention");
        check(s.retained->streams->rgba8[0]==std::array<uint8_t,4>{201,83,17,127},"exact unequal RGBA channels, not BGRA or white");
        check(s.retained->streams->rgba8==std::vector<std::array<uint8_t,4>>{{201,83,17,127},{11,129,53,255},{0,37,191,33}},
            "every retained color equals the typed source fixture");
        const std::array<Vec2,3> expected_uv2{{{.25f,.75f},{.5f,.25f},{.75f,.5f}}};
        for(size_t k=0;k<expected_uv2.size();++k)check(s.retained->streams->uv2[k].x==expected_uv2[k].x&&
            s.retained->streams->uv2[k].y==expected_uv2[k].y,"every retained UV2 equals the typed source fixture");
        check(s.retained->streams->uv2[0].x==.25f&&s.retained->streams->uv2[0].y==.75f&&s.surface->vertices[0].uv.x==0,"actual independent nonzero UV2, not UV1");
        check(s.retained->mesh_source.sha256==p.files.at("geometries/part0.mesh")->source.sha256&&s.retained->mesh_slot==0,"actual mesh receipt/slot");
    }
    const auto& a=*out.scene.models[0].asset;
    check(a.export_retention->surfaces[0].streams==a.inputs[0].surface_streams,"two-layer retention reuses immutable stream owner");
    check(!a.inputs[1].surface_streams&&!a.inputs[1].two_layer,"export single still uses old null material arm");
    for(const auto& t:a.inputs[0].textures)check(!t,"two-layer five legacy textures remain null");
    auto old_asset_json=lit_asset_to_json(*legacy.models[0].asset),export_asset_json=lit_asset_to_json(a);
    check(old_asset_json["inputs"]==export_asset_json["inputs"],"retention cannot add streams to old single JSON arm");
    auto again=mixed_fixture();
    check(lit_scene_to_json(load_starfield_lit_scene(again,*cdb,export_models,export_instances)).dump()==legacy_json,
        "legacy inspect JSON remains identical before/after opt-in export request");
    check(a.export_retention->surfaces[1].logical_material=="materials/second-single.mat","per-surface material identity");
    // Old missing retention/null must fail at the new API, not look like zero streams.
    LitExportScene missing;missing.scene=legacy;missing.cdb_source=cdb->source;
    rejected([&]{make_lit_export_view(missing);},"old missing retention accepted");
    auto bad=modified(out,[](auto&,auto& r){r.surfaces[1].streams.reset();});
    rejected([&]{make_lit_export_view(bad);},"second surface null retention accepted");
    bad=modified(out,[](auto&,auto& r){r.surfaces[1].uv1_count=2;});
    rejected([&]{make_lit_export_view(bad);},"second surface count mismatch accepted");
    bad=modified(out,[](auto&,auto& r){auto s=std::make_shared<LitVertexStreams>(*r.surfaces[1].streams);s->rgba8.resize(1);r.surfaces[1].color_count=1;r.surfaces[1].streams=s;});
    rejected([&]{make_lit_export_view(bad);},"partial color accepted");
    bad=modified(out,[](auto&,auto& r){auto s=std::make_shared<LitVertexStreams>(*r.surfaces[1].streams);s->uv2[1].x=std::numeric_limits<float>::quiet_NaN();r.surfaces[1].streams=s;});
    rejected([&]{make_lit_export_view(bad);},"unselected nonfinite UV2 accepted");
    bad=modified(out,[](auto& asset,auto&){asset.inputs[1].frames[0].handedness=0;});
    rejected([&]{make_lit_export_view(bad);},"invalid handedness accepted");
    bad=modified(out,[](auto&,auto& r){r.surfaces[1].mesh_slot=1;});
    rejected([&]{make_lit_export_view(bad);},"second surface nonzero mesh slot accepted");
    bad=modified(out,[](auto& asset,auto&){asset.inputs[1].surface_streams=asset.inputs[0].surface_streams;});
    rejected([&]{make_lit_export_view(bad);},"legacy arm validator bypassed");
    bad=out;bad.scene.draw_sources[3]=bad.scene.draw_sources[2];
    rejected([&]{make_lit_export_view(bad);},"duplicate draw accepted");
    auto kept=out.scene.models[0].asset;out={};p.files.clear();surface_stream_fixture={};meshes.clear();
    check(kept->export_retention->surfaces[1].streams->rgba8[0][2]==17&&kept->export_retention->surfaces[1].streams->uv2[2].x==.75f,"immutable streams survive temporary parser/cache/scene destruction");
}
void budget_and_absent_controls() {
    const auto cdb=file("materials/export.cdb");LitSceneLimits limits;limits.max_unique_geometry_bytes=384;limits.object_limits.max_geometry_bytes=384;
    auto p=mixed_fixture();const auto measured=export_load(p,*cdb,limits);
    auto exact=policy();exact.max_working_set_estimate_bytes=measured.stats.working_set_estimate_peak_bytes;
    exact.max_source_file_bytes=1;p=mixed_fixture();(void)export_load(p,*cdb,limits,exact);
    --exact.max_working_set_estimate_bytes;p=mixed_fixture();
    rejected([&]{export_load(p,*cdb,limits,exact);},"working set cap minus one accepted");
    limits.object_limits.max_geometry_bytes=383;p=mixed_fixture();rejected([&]{export_load(p,*cdb,limits);},"single retention ignored object geometry cap");
    limits.object_limits.max_geometry_bytes=384;limits.max_unique_geometry_bytes=383;p=mixed_fixture();
    rejected([&]{export_load(p,*cdb,limits);},"single retention ignored scene geometry cap");
    auto cap=policy();cap.max_working_set_estimate_bytes=1;p=mixed_fixture();
    rejected([&]{export_load(p,*cdb,{},cap);},"working set estimate ignored");check(p.reads.empty(),"base reserves rejected before provider IO");
    cap=policy();cap.manifest_reserve_bytes=std::numeric_limits<uint64_t>::max();p=mixed_fixture();
    rejected([&]{export_load(p,*cdb,{},cap);},"estimate arithmetic overflow ignored");
    p=reset();retained.geometries.resize(1);materials.resize(1);expected_mesh_decodes=1;
    const std::vector<LitModelSpec> m{{"a","meshes/object.nif",2}};const std::vector<LitInstanceSpec> i{{"ia","a",{}}};
    auto empty=load_starfield_lit_scene_for_export(p,*cdb,m,i,{},policy());auto v=make_lit_export_view(empty);
    check(v.assets[0].surfaces[0].retained->streams&&v.assets[0].surfaces[0].retained->streams->rgba8.empty()&&v.assets[0].surfaces[0].retained->streams->uv2.empty(),"real absent vectors are legal, never null retention");
    p=two_fixture();surface_batch_fixture=[](const FileData& db,std::span<const StarfieldLitMaterialRequest>) {
        ++batches;auto q=projected_two(db);
        for(auto& l:q.layers){l.uv.source_channel=1;l.uv.coordinates=PbrUvSet::first;}
        q.detail_mask.uv.source_channel=1;q.detail_mask.uv.coordinates=PbrUvSet::first;
        return std::vector<StarfieldSurfaceProjection>{q};
    };
    surface_stream_fixture=[](auto& s){s.mesh.color_count=3;s.surface_streams.rgba8.resize(3);};
    auto no_uv=load_starfield_lit_scene_for_export(p,*cdb,m,i,{},policy());(void)make_lit_export_view(no_uv);
    auto bad=modified(no_uv,[](auto& a,auto&){auto t=std::make_shared<OpaqueTwoLayerInputs>(*a.inputs[0].two_layer);t->detail_enabled=false;t->blender.use_detail_mask=false;t->detail_mask.projection.uv.source_channel=3;t->detail_mask.projection.uv.coordinates=PbrUvSet::second;a.inputs[0].two_layer=t;});
    rejected([&]{make_lit_export_view(bad);},"disabled owner selecting absent UV2 accepted");
    p=two_fixture();surface_stream_fixture=[](auto& s){s.mesh.color_count=3;s.surface_streams.rgba8.resize(3);};
    surface_batch_fixture=[](const FileData& db,std::span<const StarfieldLitMaterialRequest>) {
        ++batches;return std::vector<StarfieldSurfaceProjection>{projected_two(db)};
    };
    rejected([&]{load_starfield_lit_scene_for_export(p,*cdb,m,i,{},policy());},"selected absent UV2 accepted by loader");
    p=mixed_fixture();surface_stream_fixture=[](auto& s){s.mesh.color_count=1;s.surface_streams.rgba8.resize(1);};
    rejected([&]{export_load(p,*cdb);},"partial raw streams accepted by export loader");
    p=mixed_fixture();surface_stream_fixture=[](auto& s){s.mesh.uv2_count=3;s.surface_streams.uv2.resize(3);s.surface_streams.uv2[2].y=std::numeric_limits<float>::infinity();};
    rejected([&]{export_load(p,*cdb);},"nonfinite raw UV2 accepted by export loader");
    p=mixed_fixture();surface_stream_fixture=[](auto& s){s.mesh.vertices.resize(6);s.frames.resize(6);s.mesh.uv1_count=6;};
    bool count_rejected=false;
    try {(void)export_load(p,*cdb);}
    catch(const Error& e){
        check(e.code()=="unsupported_feature"&&e.context().dump().find("meshes/object.nif:geometry_count_mismatch:")!=std::string::npos,
            "the all-skipped export retains the individual actual-count mismatch");
        count_rejected=true;
    }
    check(count_rejected&&batches==0,"count admission must precede material projection");
    p=mixed_fixture();auto huge=std::make_shared<FileData>(*p.files.at("geometries/part0.mesh"));huge->bytes.resize(1025);huge->source.size=1025;huge->source.sha256=sha256(huge->bytes);p.files["geometries/part0.mesh"]=huge;
    rejected([&]{export_load(p,*cdb);},"provider returned oversized file accepted");check(mesh_decodes==0,"file cap checked before mesh decode");
}
void degraded_tangent_controls() {
    const auto cdb=file("materials/export.cdb");
    for(bool usable_uv:{true,false}) {
        auto p=reset();retained.geometries.resize(2);expected_mesh_decodes=2;
        surface_batch_fixture=[](const FileData& db,std::span<const StarfieldLitMaterialRequest> requests){
            ++batches;std::vector<StarfieldSurfaceProjection> out;
            for(const auto& request:requests) {
                auto m=materials.at(request.logical_material=="materials/part0.mat"?0:1);
                m.base.source=db.source;out.emplace_back(std::move(m));
            }
            return out;
        };
        auto& broken=meshes.at("geometries/part0.mesh");
        broken.frames[0].tangent=broken.frames[0].normal;
        broken.frames[1].tangent={0,0,0};
        if(!usable_uv)for(auto& vertex:broken.mesh.vertices)vertex.uv={0,0};
        auto out=export_load(p,*cdb);
        auto view=make_lit_export_view(out);
        const auto& a=*out.scene.models.front().asset;
        check(a.base.surfaces.size()==2,
              "a surface with an unrepairable tangent gradient is admitted with a recorded fallback");
        check(a.base.surfaces.back().block_index==7,"healthy sibling remains drawable");
        if(usable_uv) {
            const auto& frames=a.inputs.front().frames;
            check(frames[0].tangent.x==1&&frames[0].tangent.z==0&&frames[1].tangent.x==1,
                  "collinear and zero tangents rebuilt from authored UV gradient");
            check(frames[2].tangent.x==1&&frames[2].handedness==1,"untouched frame stays authored");
        } else {
            const auto& frame=a.inputs.front().frames.at(0);
            const auto dot=frame.normal.x*frame.tangent.x+frame.normal.y*frame.tangent.y+frame.normal.z*frame.tangent.z;
            check(std::abs(dot)<1e-4f,"axis fallback tangent is orthogonal to the authored normal");
            check(frame.tangent.x!=0||frame.tangent.y!=0||frame.tangent.z!=0,"fallback tangent is non-zero");
        }
        auto evidence=a.evidence;
        check(evidence["unsupported_features"].dump().find("degenerate_tangent_frame")!=std::string::npos,
              "repair/fallback is auditable without weakening writer admission");
        check(usable_uv||evidence["unsupported_features"].dump().find("degenerate_tangent_frame:axis_fallback:")!=std::string::npos,
              "the axis fallback is named per block instead of silently admitting the surface");
    }
}
void missing_second_layer_dependency_keeps_geometry() {
    {
        auto p=mixed_fixture();p.files.erase(two_files[2]);
        const auto cdb=file("materials/export.cdb");const auto out=export_load(p,*cdb);
        const auto& asset=*out.scene.models.at(0).asset;
        check(asset.inputs[0].two_layer&&out.scene.draw_sources.size()==4,"missing roughness keeps both layers, draws and aliases");
        const auto& layer=asset.inputs[0].two_layer->layers[0];
        check(!layer.textures[2]&&layer.projection.bindings[2].kind==LitBindingKind::reference_default,
              "unavailable roughness carries no fabricated file");
        const auto& notes=asset.export_retention->unsupported_features;
        check(std::any_of(notes.begin(),notes.end(),[](const auto& s){return s.starts_with("optional_texture_missing:roughness:")&&s.ends_with(two_files[2]);}),
              "partial channel degradation identifies role and actual source");
    }
    auto p=mixed_fixture();p.files.erase(two_files[5]);
    const auto cdb=file("materials/export.cdb");
    const auto out=export_load(p,*cdb);
    const auto& asset=*out.scene.models.at(0).asset;
    check(out.scene.draw_sources.size()==4&&asset.base.surfaces.size()==2&&!asset.inputs[0].two_layer,
        "a missing blender page must not remove either instance or the valid sibling");
    check(std::any_of(asset.export_retention->unsupported_features.begin(),asset.export_retention->unsupported_features.end(),[](const auto& s){return s.starts_with("layered_dependency_missing:block 4:");}),
        "fallback reports the missing upper-layer dependency against its original block");
}
void missing_third_layer_mask_keeps_geometry() {
    auto p=mixed_fixture();
    surface_batch_fixture=[](const FileData& cdb,std::span<const StarfieldLitMaterialRequest>) {
        ++batches;
        auto q=projected_two(cdb);auto& third=q.third_layer.emplace();
        third.layer=q.layers[1];third.blender=q.blender;third.mask=q.blender_mask;
        third.mask.logical_path="textures/third-stage-missing.dds";
        StarfieldLitMaterial single;single.base.source=cdb.source;
        single.bindings[0]={LitBindingKind::authored_constant,"",{.3f,.2f,.1f,1},{}};
        return std::vector<StarfieldSurfaceProjection>{q,single};
    };
    const auto cdb=file("materials/export.cdb");const auto out=export_load(p,*cdb);
    const auto& asset=*out.scene.models.at(0).asset;
    check(out.scene.draw_sources.size()==4&&asset.base.surfaces.size()==2&&!asset.inputs[0].two_layer,
        "a missing third-layer stage mask must keep the source geometry and sibling surface");
    const auto& notes=asset.export_retention->unsupported_features;
    check(std::any_of(notes.begin(),notes.end(),[](const auto& s){return s.starts_with("material_semantics_degraded:three_layer->layer0:block 4:");}),
        "three-layer fallback must name the correct source expression");
}
void model_local_admission_controls() {
    const auto cdb=file("materials/export.cdb");
    for(std::string_view failure:{"rgba","uv","layer","dds","index"}) {
        auto p=mixed_fixture();
        if(failure=="rgba")surface_stream_fixture=[](auto& s){s.mesh.uv2_count=3;s.surface_streams.uv2.resize(3);};
        if(failure=="uv")surface_stream_fixture=[](auto& s){s.mesh.color_count=3;s.surface_streams.rgba8.resize(3);};
        if(failure=="dds")p.files[two_files[0]]=file(two_files[0],4);
        if(failure=="index")meshes.at("geometries/part0.mesh").mesh.indices[0]=99;
        surface_batch_fixture=[failure](const FileData& db,std::span<const StarfieldLitMaterialRequest>) {
            ++batches;auto q=projected_two(db);
            if(failure=="layer")q.layers[1].normal_strength=4;
            StarfieldLitMaterial single;single.base.source=db.source;
            single.bindings[0]={LitBindingKind::authored_constant,"",{.3f,.2f,.1f,1},Json{}};
            return std::vector<StarfieldSurfaceProjection>{q,single};
        };
        try {
            auto out=export_load(p,*cdb);
            check(failure!="index","an invalid index cannot be published");
            auto view=make_lit_export_view(out);
            check(view.draws.size()==2&&view.assets.front().surfaces.size()==1,
                "bad surface does not hide the valid sibling or its alias");
            const auto& a=*out.scene.models.front().asset;
            const auto& notes=a.export_retention->unsupported_features;
            check(a.base.surfaces.front().block_index==7&&notes.size()==1&&notes.front().starts_with("surface_not_drawn:block 4:"),
                "degradation preserves original block identity");
            if(failure=="rgba")check(notes.front().find("requires actual RGBA")!=std::string::npos,"exact original late RGBA failure is recorded");
        } catch(const Error& error) {
            if(failure!="index"||error.code()!="unsupported_feature"||
                error.context().dump().find("index_out_of_range")==std::string::npos)
                throw std::runtime_error(std::string(failure)+": "+error.code()+": "+error.what()+": "+error.context().dump());
            ++checks;
        }
    }
}
void model_preflight_controls() {
    const auto cdb=file("materials/export.cdb");auto p=mixed_fixture();
    auto instances=export_instances;
    // This legal affine placement overflows only after composition with the
    // second surface's authored +4 X transform. The other alias still draws.
    instances[1].transform.m[0]=std::numeric_limits<float>::max()/2;
    auto out=load_starfield_lit_scene_for_export(p,*cdb,export_models,instances,{},policy());
    check(out.scene.models.size()==1&&out.scene.instances.size()==1&&out.scene.draw_sources.size()==2,
          "effective-transform failure skips its model alias, not the healthy alias");
    check(out.scene.skipped.size()==1&&out.scene.skipped.front().find(":malformed_input:")!=std::string::npos,
          "model placement failure retains the original error code");
    p=mixed_fixture();LitSceneLimits cap;cap.max_draws=3;
    bool limited=false;
    try {(void)export_load(p,*cdb,cap);}catch(const Error& e){limited=e.code()=="resource_limit";}
    check(limited,"scene-wide draw budget must fail rather than truncate models");
}
void cached_draw_bounds_controls() {
    const auto cdb=file("materials/export.cdb");auto p=mixed_fixture();
    auto out=export_load(p,*cdb);
    auto sheared=modified(out,[](auto& a,auto&){
        for(auto& s:a.base.surfaces) {
            s.vertices[0].position={0,0,0};s.vertices[1].position={1,0,0};s.vertices[2].position={0,1,0};
        }
    });
    for(auto& i:sheared.scene.instances)i.transform.m[1]=2;
    detail::compute_lit_scene_preview_bounds(sheared.scene);
    const auto& bounds=sheared.scene.preview_bounds;
    check(bounds.valid&&bounds.min.x==0&&bounds.max.x==6,
          "a sheared triangle must not inherit its unoccupied box corner");
    auto high=modified(out,[](auto& a,auto&){a.base.surfaces[0].vertices[1].position.x=2e28f;});
    high.scene.instances[1].transform.m[0]=1e10f;
    check(lit_scene_draw_views(high.scene).size()==4,"conservative bound is not a reason to reject a finite draw");
    high.scene.instances[1].transform.m[0]=2e10f;
    rejected([&]{lit_scene_draw_views(high.scene);},"placement-specific overflow was lost on a shared surface");
    auto invalid=modified(out,[](auto& a,auto&){a.base.surfaces[0].vertices[1].uv.y=std::numeric_limits<float>::infinity();});
    rejected([&]{lit_scene_draw_views(invalid.scene);},"local validation must not trust cached preview bounds or retention");
}
void shared_single_controls() {
    const auto cdb=file("materials/export.cdb");auto p=mixed_fixture();
    surface_batch_fixture=[](const FileData& db,std::span<const StarfieldLitMaterialRequest> requests) {
        ++batches;check(mesh_decodes==1&&requests.size()==2,"single source mesh decode sharing");
        StarfieldLitMaterial single;single.base.source=db.source;
        single.bindings[0]={LitBindingKind::authored_constant,"",{.1f,.2f,.3f,1},Json{}};
        return std::vector<StarfieldSurfaceProjection>{single,single};
    };
    auto out=export_load(p,*cdb);const auto& r=*out.scene.models[0].asset->export_retention;
    check(r.surfaces[0].streams==r.surfaces[1].streams,"single source mesh has one immutable retention allocation");
    check(r.geometry_bytes==384&&out.scene.unique_geometry_bytes==384,"shared vector still charges both surface payloads");
    auto bad=modified(out,[](auto&,auto& retained){retained.geometry_bytes-=36;});
    rejected([&]{make_lit_export_view(bad);},"shared vector pointer used to underreport output payload");
}
}
int main(int argc,char** argv) {
    try {
        degraded_tangent_controls();
        if(argc!=2||std::string_view(argv[1])!="--tangent-only") {
            geometry_only_retry();retention_controls();budget_and_absent_controls();missing_second_layer_dependency_keeps_geometry();missing_third_layer_mask_keeps_geometry();model_local_admission_controls();
            model_preflight_controls();cached_draw_bounds_controls();shared_single_controls();
        }
        std::cout<<"PASS "<<checks<<" export retention controls\n";return 0;
    }
    catch(const std::exception& e){std::cerr<<"FAIL export retention: "<<e.what()<<'\n';return 1;}
}
