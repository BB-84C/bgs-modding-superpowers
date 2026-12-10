// Exercise the actual CLI token parser and typed wiring without filesystem IO,
// a graphics device, a window or a duplicate implementation of placement math.
#define wmain bgs_scene_unused_entry_for_instance_cli_tests
#include "../../src/cli/main.cpp"
#undef wmain
#include <functional>
#include <iostream>

namespace {
unsigned checks{};
void check(bool value,const char* reason) {++checks;if(!value)throw std::runtime_error(reason);}
void bad(const std::vector<std::string>& args,std::string_view command,std::string_view code="invalid_arguments") {
    try{(void)parse(args,command);}catch(const Error& e){check(e.code()==code,"wrong parser/admission error code");return;}
    throw std::runtime_error("invalid instance request accepted");
}
std::vector<std::string> one(std::string command="inspect",std::string id="Identity/用户") {
    return {std::move(command),"--instance",std::move(id),"0","0","0","0","0","0","1"};
}
void append(std::vector<std::string>& args,std::string id) {
    auto group=one("inspect",std::move(id));args.insert(args.end(),group.begin()+1,group.end());
}
LoadedAsset memory_source() {
    LoadedAsset source;source.game="fallout4";source.metadata=Json::Object{{"source_marker",true}};
    auto file=std::make_shared<FileData>();file->bytes={255,0,0,255};
    // Already-decoded memory texture; this path never reaches filesystem code.
    file->source={"memory.dds",{},4,sha256(file->bytes)};
    auto texture=std::make_shared<DdsTexture>();texture->file=file;texture->format=TextureFormat::Rgba8;
    texture->width=texture->height=1;texture->mips={{1,1,4,0,4}};
    Surface a;a.block_index=4;a.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};
    a.indices={0,1,2};a.diffuse=texture;a.material.metadata=Json::Object{{"material_marker",true}};
    Surface b=a;b.block_index=6;b.world.m[3]=3;source.surfaces={a,b};return source;
}
}
int main() {
    try {
        auto caps=capabilities();
        check(caps["controlled_instances"]==Json(Json::Object{{"games",Json::Array{"fallout4","skyrim-se-classic","skyrim-ng","starfield"}},
            {"commands",Json::Array{"inspect","render-asset","inspect-geometry","render-geometry"}},
            {"max_instances",controlled_instance_budget},{"same_asset_repeated",true},{"coordinate_authority","caller-defined-preview-space"},
            {"placement_order","T*Rz*Ry*Rx*S"},{"rotation_units","degrees"},{"gpu_instancing",false},{"scene_format",false}}),"instance sub-capability contract");
        for(const auto* command:{"inspect","render-asset","inspect-geometry","render-geometry"}) {
            auto args=one(command);args.insert(args.end(),{"--game","example"});append(args,"Right");
            auto options=parse(args,command);
            check(options.placements.size()==2,"repeatable group lost");
            check(required(options,"--game")=="example","unique value flag lost");
            check(options.placements[0].id=="Identity/用户"&&options.placements[1].id=="Right","caller ID lost");
            check(options.placements[0].transform.m==Mat4{}.m,"explicit identity changed");
        }
        for(const auto* command:{"capabilities","help","inspect-material","inspect-mesh"})bad(one(command),command);
        for(const auto* command:{"capabilities","help","inspect","render-asset"})
            check(parse({command,"--json","--json"},command).placements.empty(),"legacy JSON is not idempotent");
        for(const auto* command:{"inspect-material","inspect-mesh","inspect-geometry","render-geometry"})bad({command,"--json","--json"},command);
        bad({"inspect","--game","fallout4","--game","fallout4"},"inspect");
        auto values=one();values.push_back("extra");bad(values,"inspect");
        for(size_t length=2;length<10;++length) {auto v=one();v.resize(length);bad(v,"inspect");}
        auto missing=one();missing.back()="--out";bad(missing,"inspect");
        for(const auto& id:{std::string(),std::string(257,'a'),std::string("bad\n"),std::string("bad\x7f"),
                            std::string("\xc2\x80"),std::string("\xc0\xaf"),std::string("a\0b",3)})bad(one("inspect",id),"inspect");
        check(parse(one("inspect",std::string(256,'a')),"inspect").placements[0].id.size()==256,"256-byte ID rejected");
        auto duplicate=one("inspect","same");append(duplicate,"same");bad(duplicate,"inspect");
        auto distinct=one("inspect","A");append(distinct,"a");check(parse(distinct,"inspect").placements.size()==2,"ID case sensitivity lost");
        for(size_t index=3;index<=9;++index)for(const auto* value:{"nan","inf","-inf","1e100","bad"}) {
            auto v=one();v[index]=value;bad(v,"inspect");
        }
        for(const auto* scale:{"0","-1"}) {auto v=one();v.back()=scale;bad(v,"inspect");}
        std::vector<std::string> many{"inspect"};for(unsigned i=0;i<64;++i)append(many,"instance-"+std::to_string(i));
        check(parse(many,"inspect").placements.size()==64,"64 groups rejected");
        append(many,"instance-64");bad(many,"inspect","resource_limit");

        unsigned loads=0;auto source=memory_source();
        auto unchanged=load_preview(parse({"inspect"},"inspect"),[&]{++loads;return source;});
        check(loads==1&&!unchanged.instance_data(),"no-group path instantiated or loaded more than once");
        Json old_data=Json::Object{{"sentinel",true}},old_copy=old_data;
        instance_fields(old_data,nullptr,true);check(old_data==old_copy,"default data changed");
        auto old_side=Json::Object{{"surface_index",0},{"block_index",4}};
        check(sidecar_instance_fields(old_side,0,nullptr)==Json(old_side),"default sidecar changed");
        auto args=one("inspect","Left");append(args,"Right");
        auto loaded=load_preview(parse(args,"inspect"),[&]{++loads;return source;});
        const auto* preview=loaded.instance_data();
        check(loads==2&&preview&&loaded.asset().surfaces.size()==4,"source must load once then expand all surfaces");
        Json data=Json::object();instance_fields(data,preview,true);
        check(data==Json(Json::Object{{"instance_preview",instance_preview_to_json(*preview)},
            {"scene_scope","controlled-asset-instances"},{"source_scope","selected-geometry-only"},
            {"coordinate_authority","caller-defined-preview-space"},
            {"coordinate_scope","caller preview placement * source transform; not REFR/game-world placement"},
            {"source_coordinate_scope","unique source NIF-root transform; not REFR/world placement"},
            {"whole_weapon_claim",false},{"preview_expression","checked-reference-base-map-v1"}}),"selected source/instance scope mapping");
        check(sidecar_instance_fields(Json::Object{{"surface_index",2},{"block_index",4}},2,preview)==
            Json(Json::Object{{"surface_index",2},{"block_index",4},{"instance_index",1u},{"instance_id","Right"},{"source_surface_index",0u}}),"typed flat sidecar mapping");
        check(preview->asset.surfaces[0].block_index==preview->asset.surfaces[2].block_index,"repeated source block changed");
        check(preview->asset.surfaces[0].diffuse==preview->asset.surfaces[2].diffuse,"shared texture ownership lost");
        std::cout<<"{\"ok\":true,\"parser_wiring_checks\":"<<checks<<",\"input_io\":false,\"graphics_device_created\":false}\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
