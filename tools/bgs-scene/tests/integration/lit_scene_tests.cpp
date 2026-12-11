// Scene A/B CPU target: actual scene/request/views/json TUs, core-only placement
// and object-limits validators, typed object-loader and asset-JSON doubles below. No real
// asset/material/wire/renderer implementations are linked. B's additional test
// TU defines run_lit_scene_view_tests(); this file owns the only main().
#include "lit_scene_fixtures.hpp"
#include "bgs_scene/instances.hpp"
#include <functional>
#include <iostream>
#include <limits>
#include <map>

void run_lit_scene_view_tests();
using namespace bgs::scene;
using namespace bgs::scene::lit_scene_fixtures;
namespace {
unsigned checks{},object_calls{},material_batches{},role_decodes{};
const FileData* expected_cdb{};
std::vector<const FileData*> seen_cdbs,nifs_seen,shared_files_seen;
std::vector<LitObjectLimits> seen_limits;
std::vector<std::pair<std::string,uint32_t>> object_requests;
std::map<std::pair<std::string,uint32_t>,uint32_t> surface_counts;
std::string fail_model;
void check(bool ok,const char* message) {++checks;require(ok,message);}
struct Provider final:ResourceProvider {
    std::map<std::string,std::shared_ptr<const FileData>> files;
    std::map<std::string,unsigned> reads;
    std::shared_ptr<const FileData> read(std::string_view name) override {
        const auto path=normalize_logical_path(name);++reads[path];
        auto found=files.find(path);
        if(found==files.end())throw Error("missing_asset","fixture file is absent",Json::Object{{"required_dependency",path}});
        return found->second;
    }
    // All providers deliberately have the same scope. It is not an identity key.
    std::string scope() const override {return "same-memory-scope";}
};
Provider reset(const FileData& cdb) {
    object_calls=material_batches=role_decodes=0;expected_cdb=&cdb;
    seen_cdbs.clear();nifs_seen.clear();shared_files_seen.clear();seen_limits.clear();
    object_requests.clear();surface_counts.clear();fail_model.clear();
    Provider p;p.files["meshes/a.nif"]=memory_file("meshes/a.nif",10);
    p.files["meshes/b.nif"]=memory_file("meshes/b.nif",20);
    p.files["geometries/shared.mesh"]=memory_file("geometries/shared.mesh",3,2);
    p.files["textures/shared.dds"]=memory_file("textures/shared.dds",4,144);return p;
}
std::string error(std::string_view code,const std::function<void()>& operation) {
    try {operation();}catch(const Error& e) {check(e.code()==code,"wrong scene rejection");return e.context().dump();}
    throw std::runtime_error("scene unexpectedly succeeded");
}
std::vector<LitModelSpec> one_model() {return {{"source","meshes/a.nif",0}};}
std::vector<LitInstanceSpec> three_instances() {
    Mat4 translated;translated.m[3]=-50;
    return {{"origin","source",Mat4{}},{"moved","source",placement()},{"last","source",translated}};
}
void matrix_equal(const Mat4& a,const Mat4& b,const char* why) {check(a.m==b.m,why);}
void request_cases(const FileData& cdb) {
    auto bad=[&](std::vector<LitModelSpec> models,std::vector<LitInstanceSpec> instances,
                 std::string_view code="invalid_arguments",LitSceneLimits limits=LitSceneLimits{}) {
        auto p=reset(cdb);error(code,[&]{load_starfield_lit_scene(p,cdb,models,instances,limits);});
        check(p.reads.empty()&&object_calls==0,"entire request must fail before provider/object IO");
    };
    bad({},three_instances());bad(one_model(),{});
    auto models=one_model();models.push_back(models[0]);bad(models,three_instances());
    auto instances=three_instances();instances[1].id=instances[0].id;bad(one_model(),instances);
    instances=three_instances();instances[1].model_id="unknown";bad(one_model(),instances);
    models=one_model();models.push_back({"unused","meshes/b.nif",0});bad(models,three_instances());
    for(const auto id:{std::string{},std::string(257,'x'),std::string("control\n"),std::string("\xc2\x85"),std::string("\xff")}) {
        models=one_model();models[0].id=id;bad(models,three_instances());
        instances=three_instances();instances[0].id=id;bad(one_model(),instances);
    }
    models=one_model();models[0].logical_nif="textures/not-nif.dds";bad(models,three_instances(),"unsupported_format");
    models[0].logical_nif="meshes/../escape.nif";bad(models,three_instances(),"unsafe_path");
    models=one_model();models[0].root_block=std::numeric_limits<uint32_t>::max();bad(models,three_instances());
    for(unsigned which=0;which<5;++which) {
        instances=three_instances();auto& m=instances[1].transform.m;
        if(which==0)m[0]=-1;
        if(which==1)m[0]=0;
        if(which==2)m[12]=1;
        if(which==3)m[7]=std::numeric_limits<float>::infinity();
        if(which==4)m[3]=std::numeric_limits<float>::quiet_NaN();
        bad(one_model(),instances);
    }
    for(unsigned which=0;which<10;++which) {
        LitSceneLimits limits;
        if(which==0)limits.max_models=0;
        if(which==1)limits.max_models=controlled_instance_budget+1;
        if(which==2)limits.max_instances=0;
        if(which==3)limits.max_instances=controlled_instance_budget+1;
        if(which==4)limits.max_draws=0;
        if(which==5)limits.max_draws=draw_capacity_budget+1;
        if(which==6)limits.max_unique_input_bytes=0;
        if(which==7)limits.max_unique_geometry_bytes=0;
        if(which==8)limits.object_limits.max_surfaces=4097;
        if(which==9)limits.object_limits.max_input_bytes=0;
        bad(one_model(),three_instances(),"invalid_arguments",limits);
    }
    LitSceneLimits instances_cap;instances_cap.max_instances=2;
    bad(one_model(),three_instances(),"resource_limit",instances_cap);
    LitSceneLimits models_cap;models_cap.max_models=1;
    bad({{"a","meshes/a.nif",0},{"b","meshes/b.nif",0}},{{"ia","a",{}},{"ib","b",{}}},"resource_limit",models_cap);
    // Positive uniform scale is enforced by the existing construction helper;
    // typed matrices follow its existing finite positive-affine admission policy.
    error("invalid_arguments",[]{make_preview_placement({},{},0);});
    error("invalid_arguments",[]{make_preview_placement({},{},-1);});
    auto p=reset(cdb);auto unicode=one_model();unicode[0].id="model-\xce\xb1";
    auto instance=three_instances();for(auto& i:instance)i.model_id=unicode[0].id;
    (void)load_starfield_lit_scene(p,cdb,unicode,instance);
}
}
namespace bgs::scene {
namespace lit_assembly {
// The arm validator is supplied by core's neutral lit_surface_contract.cpp.
// Only stream measurement remains a link-only trap in this legacy executable.
uint64_t surface_stream_bytes(const LitVertexStreams&) {
    throw std::logic_error("Legacy-only scene double must never measure new streams");
}
} // namespace lit_assembly
// Strong public-seam double in this isolated CPU executable, not a production
// implementation or a renamed/weak linker symbol. B's serializer still runs;
// detailed object JSON is covered by the separate actual object/CLI regressions.
Json lit_asset_to_json(const LitAsset& asset) {
    const auto& source=asset.base.nif;auto colors=Json::array();
    for(const auto& input:asset.inputs)colors.push_back(input.material.bindings[0].constant[0]);
    return Json::Object{{"typed_fixture_nif",Json::Object{{"logical_path",source.logical_path},
        {"physical_path",path_to_utf8(source.physical_path)},{"size",source.size},{"sha256",source.sha256}}},
        {"colors",std::move(colors)}};
}
LitAsset load_starfield_lit_object(ResourceProvider& provider,std::string_view logical_nif,const FileData& cdb,
                                 uint32_t root,const LitObjectLimits& limits) {
    ++object_calls;object_requests.emplace_back(logical_nif,root);seen_cdbs.push_back(&cdb);seen_limits.push_back(limits);
    check(&cdb==expected_cdb,"scene copied/replaced caller CDB");
    const auto nif=provider.read(logical_nif);if(!nif)throw Error("missing_asset","null fixture NIF");
    nifs_seen.push_back(nif.get());
    if(logical_nif==fail_model)throw Error("unsupported_controller","later model remains unsupported",Json::Object{{"geometry_block",4}});
    const auto mesh=provider.read("geometries/shared.mesh");
    const auto dds=provider.read("textures/shared.dds");
    if(!mesh||!dds)throw Error("missing_asset","null fixture dependency");
    shared_files_seen.push_back(dds.get());++material_batches;++role_decodes;
    const auto key=std::make_pair(std::string(logical_nif),root);
    const auto count=surface_counts.contains(key)?surface_counts.at(key):5u;
    if(count>limits.max_surfaces)throw Error("resource_limit","typed object fixture exceeds object surface cap");
    auto asset=lit_scene_fixtures::make_asset(std::string(logical_nif),count,4,float(nif->bytes.at(0))/100.f);
    asset.base.nif=nif->source;asset.base.required_files={nif->source,mesh->source,cdb.source,dds->source};
    auto normal=std::make_shared<DdsTexture>();normal->file=dds;normal->width=normal->height=4;
    normal->format=TextureFormat::Bc5Snorm;normal->mips={{4,4,16,128,16}};
    for(size_t i=0;i<asset.inputs.size();++i) {
        auto& input=asset.inputs[i];input.material.base.source=cdb.source;
        input.material.bindings[1]={LitBindingKind::texture,dds->source.logical_path,{},Json{}};
        input.textures[1]=normal;asset.base.surfaces[i].material=input.material.base;
    }
    return asset;
}
}
int main() {
    try {
        const auto cdb=memory_file("materials/scene.cdb",5,3);
        request_cases(*cdb);
        auto p=reset(*cdb);const auto models=one_model();const auto instances=three_instances();
        auto scene=load_starfield_lit_scene(p,*cdb,models,instances);
        check(scene.models.size()==1&&scene.instances.size()==3&&scene.draw_sources.size()==15,"one complete model, three instances, fifteen draws");
        check(object_calls==1&&material_batches==1&&scene.object_loads==1,"instances must not reparse their CDB/object");
        check(scene.required_files.size()==4&&scene.provider_reads==3&&scene.unique_input_bytes==150,"synthetic input union must charge CDB once and actual distinct file bytes");
        unsigned cdb_receipts=0;
        for(const auto& source_file:scene.required_files)if(source_file.physical_path==cdb->source.physical_path)++cdb_receipts;
        check(cdb_receipts==1,"one caller CDB must have exactly one required-source receipt");
        check(scene.unique_geometry_bytes==780,"unique source payload is Vertex20+Frame28+indices, not fifteen uploads");
        for(const auto& [name,n]:p.reads)check(n==1,"raw provider read must be request cached");
        for(size_t i=0;i<scene.draw_sources.size();++i) {
            const auto& d=scene.draw_sources[i];
            check(d.model_index==0&&d.instance_index==i/5&&d.source_surface_index==i%5,"instance/source order lost");
        }
        const auto views=lit_scene_draw_views(scene);const auto source=scene.models[0].asset;
        check(views[0].surface==views[5].surface&&views[0].inputs==views[5].inputs,"instances must borrow the same arrays");
        matrix_equal(source->base.surfaces[0].world,source_world(),"placement mutated source world");
        matrix_equal(views[5].world,multiply(placement(),source_world()),"effective world must be placement*source root once");
        check(views[5].world.m!=multiply(source_world(),placement()).m,"noncommuting matrix control was ineffective");
        check(views[5].surface->vertices.data()==source->base.surfaces[0].vertices.data(),"vertex array was copied per draw");
        Aabb expected_bounds;
        for(const auto& instance:instances)for(const auto& s:source->base.surfaces)for(const auto& vertex:s.vertices)
            expand_bounds(expected_bounds,transform_point(multiply(instance.transform,s.world),vertex.position));
        check(scene.preview_bounds.valid&&scene.preview_bounds.min.x==expected_bounds.min.x&&scene.preview_bounds.min.y==expected_bounds.min.y&&
            scene.preview_bounds.min.z==expected_bounds.min.z&&scene.preview_bounds.max.x==expected_bounds.max.x&&
            scene.preview_bounds.max.y==expected_bounds.max.y&&scene.preview_bounds.max.z==expected_bounds.max.z,"all placed source geometry must contribute to bounds");
        auto copied=scene;auto moved=std::move(scene);scene={};
        check(copied.models[0].asset==moved.models[0].asset&&moved.models[0].asset==source,"move/copy must preserve immutable owner");
        const auto moved_views=lit_scene_draw_views(moved);
        check(moved_views[5].surface==views[5].surface&&moved_views[5].inputs==views[5].inputs,"scene move invalidated asset pointers");

        auto alias_provider=reset(*cdb);
        const std::vector<LitModelSpec> aliases{{"a","MESHES\\A.NIF",0},{"alias","meshes/a.nif",0}};
        const std::vector<LitInstanceSpec> alias_instances{{"ia","a",{}},{"ib","alias",placement()}};
        const auto alias=load_starfield_lit_scene(alias_provider,*cdb,aliases,alias_instances);
        check(alias.models.size()==2&&alias.models[0].asset==alias.models[1].asset&&object_calls==1,"normalized aliases require one immutable asset/object load");
        check(alias.models[0].spec.logical_nif=="meshes/a.nif"&&alias.unique_geometry_bytes==780&&alias.unique_input_bytes==150,"alias receipt normalization/accounting");
        auto roots_provider=reset(*cdb);auto roots=aliases;roots[1].root_block=1;
        const auto roots_scene=load_starfield_lit_scene(roots_provider,*cdb,roots,alias_instances);
        check(object_calls==2&&roots_scene.models[0].asset!=roots_scene.models[1].asset,"explicit root must participate in source cache key");
        check(roots_scene.provider_reads==3&&roots_scene.unique_input_bytes==150&&roots_scene.unique_geometry_bytes==1560,"same NIF bytes, distinct root assets");
        check(nifs_seen.size()==2&&nifs_seen[0]==nifs_seen[1],"different roots must adopt the same first provider FileData in one request");

        auto two_provider=reset(*cdb);
        const std::vector<LitModelSpec> two_models{{"a","meshes/a.nif",0},{"b","meshes/b.nif",0}};
        const std::vector<LitInstanceSpec> two_instances{{"ia","a",{}},{"ib","b",placement()}};
        const auto two=load_starfield_lit_scene(two_provider,*cdb,two_models,two_instances);
        check(two.models[0].asset!=two.models[1].asset&&two.models[0].asset->base.surfaces[0].block_index==two.models[1].asset->base.surfaces[0].block_index,"different NIFs must not collide on local block identity");
        check(two.models[0].asset->inputs[0].material.bindings[0].constant[0]!=two.models[1].asset->inputs[0].material.bindings[0].constant[0],"same-block source colors were mixed");
        check(two.provider_reads==4&&two.required_files.size()==5&&two.unique_input_bytes==151&&two.unique_geometry_bytes==1560,"cross-model shared file/CDB accounting");
        check(shared_files_seen.size()==2&&shared_files_seen[0]==shared_files_seen[1]&&role_decodes==2,"raw bytes share across objects but DDS decode count is per object");
        check(two.models[0].asset->inputs[0].textures[1]!=two.models[1].asset->inputs[0].textures[1],"test must not pretend global DDS decode caching");

        // Separate providers/requests have identical scope labels, not identity.
        auto other=reset(*cdb);other.files["meshes/a.nif"]=memory_file("meshes/a.nif",30);
        const auto isolated=load_starfield_lit_scene(other,*cdb,models,instances);
        check(object_calls==1&&isolated.models[0].asset!=source&&isolated.models[0].asset->inputs[0].material.bindings[0].constant[0]==.3f,"global/scope-string cache crossed provider boundary");
        other.files["meshes/a.nif"]=memory_file("meshes/a.nif",40);
        const auto fresh=load_starfield_lit_scene(other,*cdb,models,instances);
        check(object_calls==2&&fresh.models[0].asset!=isolated.models[0].asset&&fresh.models[0].asset->inputs[0].material.bindings[0].constant[0]==.4f,"request cache must not outlive one request");

        auto failure=reset(*cdb);fail_model="meshes/b.nif";
        const auto failure_context=error("unsupported_controller",[&]{load_starfield_lit_scene(failure,*cdb,two_models,two_instances);});
        check(failure_context.find("\"model_id\":\"b\"")!=std::string::npos&&failure_context.find("\"root_block\":0")!=std::string::npos&&
            failure_context.find("meshes/b.nif")!=std::string::npos&&failure_context.find("cause")!=std::string::npos&&
            failure_context.find("instance_id")==std::string::npos,"model failure must preserve model/root/cause, not blame a first instance");
        auto missing=reset(*cdb);missing.files.erase("meshes/b.nif");
        error("missing_asset",[&]{load_starfield_lit_scene(missing,*cdb,two_models,two_instances);});
        auto null_file=reset(*cdb);null_file.files["textures/shared.dds"]=nullptr;
        error("missing_asset",[&]{load_starfield_lit_scene(null_file,*cdb,models,instances);});
        auto empty_asset=reset(*cdb);surface_counts[{"meshes/a.nif",0}]=0;
        error("malformed_input",[&]{load_starfield_lit_scene(empty_asset,*cdb,models,instances);});

        LitSceneLimits exact;exact.max_unique_input_bytes=150;exact.max_unique_geometry_bytes=780;exact.max_draws=15;
        exact.object_limits={5,300,780};auto exact_provider=reset(*cdb);
        const auto exact_scene=load_starfield_lit_scene(exact_provider,*cdb,models,instances,exact);
        check(exact_scene.limits.max_draws==15&&seen_limits[0].max_surfaces==5&&seen_limits[0].max_input_bytes==300&&
            seen_limits[0].max_geometry_bytes==780,"effective scene/object configuration must be retained and forwarded");
        auto input=reset(*cdb);auto low=exact;low.max_unique_input_bytes=149;
        error("resource_limit",[&]{load_starfield_lit_scene(input,*cdb,models,instances,low);});
        check(material_batches==0&&role_decodes==0,"charge actual provider return before dependent decode");
        auto cdbcap=reset(*cdb);low=exact;low.max_unique_input_bytes=2;
        error("resource_limit",[&]{load_starfield_lit_scene(cdbcap,*cdb,models,instances,low);});
        check(cdbcap.reads.empty()&&object_calls==0,"caller CDB charge must precede model IO");
        auto geom=reset(*cdb);low=exact;low.max_unique_geometry_bytes=779;
        error("resource_limit",[&]{load_starfield_lit_scene(geom,*cdb,two_models,two_instances,low);});
        check(object_calls==1&&geom.reads.count("meshes/b.nif")==0,"unique geometry cap before loading the next model");
        auto draw=reset(*cdb);low=exact;low.max_draws=4;
        error("resource_limit",[&]{load_starfield_lit_scene(draw,*cdb,two_models,two_instances,low);});
        check(object_calls==1&&draw.reads.count("meshes/b.nif")==0,"actual draw cap before expanding/next model");
        auto aggregate=reset(*cdb);low=exact;low.max_unique_geometry_bytes=1559;low.max_unique_input_bytes=151;
        error("resource_limit",[&]{load_starfield_lit_scene(aggregate,*cdb,two_models,two_instances,low);});
        auto physical=reset(*cdb);auto same_physical=std::make_shared<FileData>(*physical.files["meshes/a.nif"]);
        same_physical->source.logical_path="meshes/b.nif";physical.files["meshes/b.nif"]=same_physical;
        const auto physical_scene=load_starfield_lit_scene(physical,*cdb,two_models,two_instances);
        check(physical_scene.unique_input_bytes==150&&physical_scene.required_files.size()==4,"actual same physical source/digest must not charge a second alias");
        auto physical_json=lit_scene_to_json(physical_scene);
        check(physical_scene.models[0].asset!=physical_scene.models[1].asset&&physical_scene.object_loads==2&&
            physical_json["object_loads"]==Json(2u)&&physical_json["source_asset_count"]==Json(2u)&&
            physical_json["model_count"]==Json(2u)&&physical_json["unique_nif_count"]==Json(1u),
            "two logical selections/allocations of one physical NIF must serialize as one unique NIF");
        auto expected_models=Json::array(),expected_assets=Json::array();
        for(size_t i=0;i<two_models.size();++i) {
            const auto& spec=two_models[i];const auto& asset=*physical_scene.models[i].asset;const auto& nif=asset.base.nif;
            expected_models.push_back(Json::Object{{"model_index",i},{"id",spec.id},{"logical_nif",spec.logical_nif},
                {"root_block",spec.root_block},{"source_asset_index",i}});
            expected_assets.push_back(Json::Object{{"source_asset_index",i},
                {"source_nif",Json::Object{{"logical_path",nif.logical_path},{"physical_path",path_to_utf8(nif.physical_path)},
                    {"size",nif.size},{"sha256",nif.sha256}}},{"asset",lit_asset_to_json(asset)}});
        }
        check(physical_json["models"]==expected_models&&physical_json["source_assets"]==expected_assets,
            "physical NIF deduplication must retain both logical selections and actual source asset rows");
        auto unavailable=reset(*cdb);
        auto logical_a=std::make_shared<FileData>(*unavailable.files["meshes/a.nif"]);logical_a->source.physical_path.clear();
        auto logical_b=std::make_shared<FileData>(*logical_a);logical_b->source.logical_path="meshes/b.nif";
        unavailable.files["meshes/a.nif"]=logical_a;unavailable.files["meshes/b.nif"]=logical_b;
        const auto fallback_scene=load_starfield_lit_scene(unavailable,*cdb,two_models,two_instances);
        auto fallback_json=lit_scene_to_json(fallback_scene);
        check(fallback_json["model_count"]==Json(2u)&&fallback_json["source_asset_count"]==Json(2u)&&
            fallback_json["unique_nif_count"]==Json(2u),
            "absent physical paths require logical fallback, not same-digest NIF collapse");
        // Includes B's independent malformed-scene/view/serialization controls.
        run_lit_scene_view_tests();
        std::cout<<"PASS "<<checks<<" scene assembly assertions plus independent scene view controls (typed fixtures, not real multi-NIF acceptance)\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL lit scene: "<<e.what()<<'\n';return 1;}
}
