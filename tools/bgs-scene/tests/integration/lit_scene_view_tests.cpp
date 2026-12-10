// Additional tests in the scene CPU target. No second main and no filesystem IO.
#include "bgs_scene/lit_scene.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

using namespace bgs::scene;
namespace {
void require_view(bool ok,const char* message) {
    if(!ok)throw std::runtime_error(message);
}
Json matrix_value(const Mat4& m) {
    auto out=Json::array();for(float f:m.m)out.push_back(f);return out;
}
Json source_value(const SourceFile& f) {
    return Json::Object{{"logical_path",f.logical_path},{"physical_path",path_to_utf8(f.physical_path)},
        {"size",f.size},{"sha256",f.sha256}};
}
std::shared_ptr<LitAsset> view_asset(std::string name,float color) {
    auto a=std::make_shared<LitAsset>();a->base.game="starfield";
    // Portable evidence labels only. These files are never opened.
    a->base.nif={name,path_from_utf8("memory/"+name),7,"sha-"+name};
    a->base.required_files={a->base.nif};
    Surface s;s.block_index=17;s.name="same-block";
    s.world.m={0,-2,0,10000, 2,0,0,-7000, 0,0,2,3000, 0,0,0,1};
    s.vertices={{{0,0,0},{0,0}},{{2,0,0},{1,0}},{{0,3,0},{0,1}}};
    s.indices={0,1,2};a->base.surfaces.push_back(s);
    LitSurfaceInputs input;input.frames.resize(3,{{0,0,1},{1,0,0},1});
    input.material.bindings[0]={LitBindingKind::authored_constant,"",{color,0,0,1},{}};
    a->inputs.push_back(input);return a;
}
LitScene view_scene() {
    LitScene s;auto a=view_asset("meshes/first.nif",.25f),b=view_asset("meshes/second.nif",.75f);
    s.models={{{"first","meshes/first.nif",4},a},{{"second","meshes/second.nif",8},b},
        {{"first-alias","meshes/first.nif",4},a}};
    Mat4 rotate;rotate.m={0,0,1,10, 0,1,0,20, -1,0,0,30, 0,0,0,1};
    Mat4 scale;scale.m={3,0,0,1, 0,3,0,2, 0,0,3,3, 0,0,0,1};
    Mat4 translated;translated.m[3]=-15;translated.m[7]=5;
    s.instances={{"pose-one","first",rotate},{"pose-two","second",scale},{"pose-three","first-alias",translated}};
    s.draw_sources={{0,0,0},{1,1,0},{2,2,0}};
    s.required_files={a->base.nif,b->base.nif};
    s.provider_reads=5;s.object_loads=2;s.unique_input_bytes=41;s.unique_geometry_bytes=312;
    // Source-local bounds are deliberately not trusted by the view adapter.
    s.preview_bounds={{3010,-20998,-9970},{30001,-6976,9003},true};return s;
}
void reject_view(const std::function<void()>& action,std::string_view code="malformed_input") {
    try {action();}catch(const Error& e) {
        require_view(e.code()==code,"wrong scene view error code");return;
    }
    throw std::runtime_error("malformed scene accepted by view adapter");
}
void reject_draw(LitScene s,const std::function<void(LitScene&)>& change,
                 std::string_view code="malformed_input",size_t ordinal=0) {
    change(s);
    try {(void)lit_scene_draw_views(s);}catch(const Error& e) {
        require_view(e.code()==code,"wrong draw error code");
        auto context=e.context();const auto& d=s.draw_sources[ordinal];
        require_view(context["flat_ordinal"]==Json(ordinal)&&context["model_index"]==Json(d.model_index)&&
            context["instance_index"]==Json(d.instance_index)&&
            context["source_surface_index"]==Json(d.source_surface_index),"draw rejection lacks exact attribution");
        return;
    }
    throw std::runtime_error("invalid draw accepted");
}
}

// Optional core-only target seam. Compile BOTH this TU and lit_scene_json.cpp
// with lit_asset_to_json=lit_scene_asset_json_double AND
// BGS_SCENE_LIT_SCENE_JSON_TEST_DOUBLE. Do not enable when linking real lit JSON.
#ifdef BGS_SCENE_LIT_SCENE_JSON_TEST_DOUBLE
namespace bgs::scene {
Json lit_scene_asset_json_double(const LitAsset& a) {
    auto colors=Json::array();
    for(const auto& input:a.inputs)colors.push_back(input.material.bindings[0].constant[0]);
    return Json::Object{{"typed_fixture_nif",source_value(a.base.nif)},{"colors",std::move(colors)}};
}
}
#endif

void run_lit_scene_view_tests() {
    auto s=view_scene();const auto views=lit_scene_draw_views(s);
    require_view(views.size()==3,"scene draw count");
    const auto& a=*s.models[0].asset;const auto& b=*s.models[1].asset;
    require_view(views[0].surface==&a.base.surfaces[0]&&views[0].inputs==&a.inputs[0],"first source not borrowed");
    require_view(views[2].surface==views[0].surface&&views[2].inputs==views[0].inputs,"alias duplicated CPU payload");
    require_view(views[1].surface==&b.base.surfaces[0]&&views[1].inputs==&b.inputs[0],"same-block models conflated");
    require_view(views[0].inputs->material.bindings[0].constant[0]==.25f&&
        views[1].inputs->material.bindings[0].constant[0]==.75f,"cross-model materials conflated");
    require_view(views[0].surface->vertices.data()==a.base.surfaces[0].vertices.data()&&
        views[0].inputs->frames.data()==a.inputs[0].frames.data(),"borrowed geometry/frame arrays copied");
    // Analytic noncommuting placement * serialized root, not producer-derived.
    Mat4 expected;expected.m={0,0,2,3010, 2,0,0,-6980, 0,2,0,-9970, 0,0,0,1};
    require_view(views[0].world.m==expected.m,"root missing, doubled or composed in reverse");
    const auto p=transform_point(views[0].world,{0,3,0});
    require_view(p.x==3010&&p.y==-6980&&p.z==-9964,"noncommuting point transform");
    require_view(views[1].world.m[3]==30001&&views[2].world.m[3]==9985,"three poses lost");
    require_view(a.base.surfaces[0].world.m[3]==10000&&a.base.surfaces[0].world.m[1]==-2,
        "source Surface.world mutated");
    auto copy=s;auto moved=std::move(s);s={};
    require_view(lit_scene_draw_views(copy)[0].surface==views[0].surface&&
        lit_scene_draw_views(moved)[0].inputs==views[0].inputs,"Scene copy/move invalidated pointees");
    moved={};require_view(views[0].surface->indices[2]==2,"surviving Scene owner did not retain views");
    s=copy;

    auto json=lit_scene_to_json(s);
    Json expected_assets=Json::Array{
        Json::Object{{"source_asset_index",0u},{"source_nif",source_value(a.base.nif)},
            {"asset",lit_asset_to_json(a)}},
        Json::Object{{"source_asset_index",1u},{"source_nif",source_value(b.base.nif)},
            {"asset",lit_asset_to_json(b)}}};
    require_view(json["source_assets"]==expected_assets,"source asset table must deduplicate actual shared pointers");
    require_view(json["source_asset_count"]==Json(2u)&&json["unique_nif_count"]==Json(2u)&&
        json["model_count"]==Json(3u),"model aliases fabricated NIF counts");
    Json expected_models=Json::Array{
        Json::Object{{"model_index",0u},{"id","first"},{"logical_nif","meshes/first.nif"},{"root_block",4u},{"source_asset_index",0u}},
        Json::Object{{"model_index",1u},{"id","second"},{"logical_nif","meshes/second.nif"},{"root_block",8u},{"source_asset_index",1u}},
        Json::Object{{"model_index",2u},{"id","first-alias"},{"logical_nif","meshes/first.nif"},{"root_block",4u},{"source_asset_index",0u}}};
    require_view(json["models"]==expected_models,"model alias identity table changed");
    auto expected_draws=Json::array(),expected_instances=Json::array();
    for(size_t i=0;i<3;++i) {
        const auto& model=s.models[i];const auto& instance=s.instances[i];
        const auto& surface=model.asset->base.surfaces[0];
        expected_instances.push_back(Json::Object{{"instance_index",i},{"id",instance.id},
            {"model_id",instance.model_id},{"transform",matrix_value(instance.transform)}});
        expected_draws.push_back(Json::Object{{"flat_ordinal",i},{"model_index",i},{"model_id",model.spec.id},
            {"instance_index",i},{"instance_id",instance.id},{"source_asset_index",i==1?1u:0u},
            {"source_surface_index",0u},{"geometry_block",17u},{"logical_nif",model.spec.logical_nif},
            {"root_block",model.spec.root_block},{"source_nif",source_value(model.asset->base.nif)},
            {"source_world",matrix_value(surface.world)},{"effective_world",matrix_value(views[i].world)}});
    }
    require_view(json["draw_sources"]==expected_draws&&json["instances"]==expected_instances,
        "draw sources/instance spec structural mismatch");
    require_view(json["provider_reads"]==Json(5u)&&json["object_loads"]==Json(2u)&&
        json["unique_input_bytes"]==Json(41u)&&json["unique_geometry_bytes"]==Json(312u),"receipts not from Scene");
    require_view(json["limits"]["max_draws"]==Json(s.limits.max_draws)&&
        json["limits"]["object_limits"]["max_surfaces"]==Json(s.limits.object_limits.max_surfaces),"effective limits lost");
    require_view(json["audit"]["game_world_placement"]==Json(false)&&
        json["scene_scope"]==Json("caller-preview-authored-lit-scene"),"preview overclaims game context");
    (void)json.dump();
    // A separate immutable allocation with identical provenance is NOT an alias.
    auto distinct=s;distinct.models[2].asset=std::make_shared<LitAsset>(*distinct.models[0].asset);
    require_view(lit_scene_to_json(distinct)["source_asset_count"]==Json(3u)&&
        lit_scene_to_json(distinct)["unique_nif_count"]==Json(2u),"pointer assets confused with distinct NIF sources");
    {
        auto aliases=view_scene();aliases.models.resize(2);aliases.instances.resize(2);aliases.draw_sources.resize(2);
        auto first=std::make_shared<LitAsset>(*aliases.models[0].asset);
        auto second=std::make_shared<LitAsset>(*aliases.models[1].asset);
        // Two logical names and retained roots, two allocations, one physical NIF.
        // Evidence-only strings: serializer source identity must perform no IO.
        for(auto* asset:{first.get(),second.get()}) {
            asset->base.nif.physical_path=path_from_utf8("memory/shared.nif");
            asset->base.nif.sha256="shared-source-sha";asset->base.nif.size=23;
            asset->base.required_files={asset->base.nif};
        }
        aliases.models[0].asset=first;aliases.models[1].asset=second;
        aliases.required_files={first->base.nif,second->base.nif};
        auto physical_aliases=lit_scene_to_json(aliases);
        require_view(physical_aliases["unique_nif_count"]==Json(1u)&&
            physical_aliases["source_asset_count"]==Json(2u)&&physical_aliases["model_count"]==Json(2u)&&
            physical_aliases["object_loads"]==Json(2u),"physical NIF aliases changed allocation/receipt counts");
        Json logical_models=Json::Array{
            Json::Object{{"model_index",0u},{"id","first"},{"logical_nif","meshes/first.nif"},{"root_block",4u},{"source_asset_index",0u}},
            Json::Object{{"model_index",1u},{"id","second"},{"logical_nif","meshes/second.nif"},{"root_block",8u},{"source_asset_index",1u}}};
        require_view(physical_aliases["models"]==logical_models,"physical dedup erased logical model/root identity");
        second->base.nif.sha256="changed-source-sha";
        require_view(lit_scene_to_json(aliases)["unique_nif_count"]==Json(2u),"different physical digests merged");
        second->base.nif.sha256=first->base.nif.sha256;second->base.nif.size=24;
        require_view(lit_scene_to_json(aliases)["unique_nif_count"]==Json(2u),"different physical sizes merged");
        second->base.nif.size=23;second->base.nif.physical_path=path_from_utf8("memory/other.nif");
        require_view(lit_scene_to_json(aliases)["unique_nif_count"]==Json(2u),"different physical paths merged by digest");
        first->base.nif.physical_path.clear();second->base.nif.physical_path.clear();
        require_view(lit_scene_to_json(aliases)["unique_nif_count"]==Json(2u),"unknown physical sources merged across logical names");
        // Even identical key text is not proof that physical and logical identities match.
        first->base.nif.physical_path=path_from_utf8(second->base.nif.logical_path);
        require_view(lit_scene_to_json(aliases)["unique_nif_count"]==Json(2u),"physical key collided with logical fallback");
        first->base.nif.physical_path.clear();
        second->base.nif.logical_path=first->base.nif.logical_path;
        aliases.models[1].spec.logical_nif=second->base.nif.logical_path;
        require_view(lit_scene_to_json(aliases)["unique_nif_count"]==Json(1u)&&
            lit_scene_to_json(aliases)["source_asset_count"]==Json(2u),"same explicit logical fallback/root selection changed allocation count");
    }
    auto reordered=s;std::swap(reordered.models[0],reordered.models[1]);
    reordered.draw_sources[0].model_index=1;reordered.draw_sources[1].model_index=0;
    std::swap(reordered.instances[0],reordered.instances[2]);
    reordered.draw_sources[0].instance_index=2;reordered.draw_sources[2].instance_index=0;
    const auto reordered_views=lit_scene_draw_views(reordered);
    require_view(reordered_views[0].surface==views[0].surface&&reordered_views[0].world.m==views[0].world.m,
        "reordering changed semantic identity");
    require_view(lit_scene_to_json(reordered)["draw_count"]==Json(3u),"reordered JSON rejected");

    reject_draw(s,[](auto& q){q.draw_sources[0].model_index=99;});
    reject_draw(s,[](auto& q){q.draw_sources[0].instance_index=99;});
    reject_draw(s,[](auto& q){q.draw_sources[0].source_surface_index=99;});
    reject_draw(s,[](auto& q){q.draw_sources[0].model_index=1;});
    reject_draw(s,[](auto& q){q.draw_sources[1]=q.draw_sources[0];},"malformed_input",1);
    reject_view([&]{auto q=s;q.draw_sources.pop_back();(void)lit_scene_draw_views(q);});
    reject_view([&]{auto q=s;q.models[0].asset.reset();(void)lit_scene_draw_views(q);});
    reject_view([&]{auto q=s;q.models[1].spec.id=q.models[0].spec.id;(void)lit_scene_draw_views(q);});
    reject_view([&]{auto q=s;q.instances[0].model_id="missing";(void)lit_scene_draw_views(q);});
    reject_view([&]{auto q=s;q.models[2].spec.root_block=99;(void)lit_scene_draw_views(q);});
    reject_draw(s,[](auto& q){q.instances[0].transform.m[0]=std::numeric_limits<float>::quiet_NaN();});
    reject_draw(s,[](auto& q){q.instances[0].transform.m[12]=.001f;});
    reject_draw(s,[](auto& q){q.instances[0].transform={};q.instances[0].transform.m[0]=-1;});
    reject_draw(s,[](auto& q){q.instances[0].transform={};q.instances[0].transform.m[0]=0;});
    for(int kind=0;kind<8;++kind) {
        auto q=s;auto broken=std::make_shared<LitAsset>(*q.models[0].asset);
        q.models[0].asset=broken;q.models[2].asset=broken;
        if(kind==0)broken->inputs.clear();
        if(kind==1)broken->inputs[0].frames.pop_back();
        if(kind==2)broken->base.surfaces[0].world.m[0]=-1; // negative determinant
        if(kind==2)broken->base.surfaces[0].world.m[5]=1;
        if(kind==2)broken->base.surfaces[0].world.m[1]=broken->base.surfaces[0].world.m[4]=0;
        if(kind==3)broken->base.surfaces[0].world.m[12]=.001f;
        if(kind==4)broken->base.surfaces[0].vertices[0].position.x=std::numeric_limits<float>::infinity();
        if(kind==5)broken->base.surfaces[0].indices[0]=3;
        if(kind==6)broken->base.nif.logical_path="meshes/wrong.nif";
        if(kind==7)broken->base.surfaces.clear();
        reject_view([&]{(void)lit_scene_draw_views(q);},kind==5?"index_out_of_range":"malformed_input");
    }
    auto unsupported=s;auto bad=std::make_shared<LitAsset>(*s.models[0].asset);
    bad->base.unsupported_features={"controller"};unsupported.models[0].asset=bad;
    reject_view([&]{(void)lit_scene_draw_views(unsupported);},"unsupported_feature");
    reject_view([&]{(void)lit_scene_to_json(unsupported);},"unsupported_feature");
    auto overflow=s;overflow.instances[0].transform.m[0]=std::numeric_limits<float>::max();
    reject_view([&]{(void)lit_scene_draw_views(overflow);});
    auto tiny=s;tiny.instances[0].transform={};tiny.instances[0].transform.m[0]=tiny.instances[0].transform.m[5]=
        tiny.instances[0].transform.m[10]=1e-8f;
    require_view(lit_scene_draw_views(tiny).size()==3,"arbitrary epsilon rejected a positive affine determinant");
    for(int kind=0;kind<3;++kind) {
        auto q=s;
        if(kind==0)q.preview_bounds.min.x=std::numeric_limits<float>::quiet_NaN();
        if(kind==1)q.preview_bounds.min.x=q.preview_bounds.max.x+1;
        if(kind==2)q.preview_bounds.valid=false;
        reject_view([&]{(void)lit_scene_to_json(q);});
    }
}
