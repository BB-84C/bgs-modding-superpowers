#include "bgs_scene/asset.hpp"
#include <bit>
#include <iostream>

using namespace bgs::scene;
namespace {
constexpr uint32_t absent=0xffffffffu;
struct Wire {
    std::vector<uint8_t> b;
    void u8(uint8_t v){b.push_back(v);}
    void u16(uint16_t v){u8(uint8_t(v));u8(uint8_t(v>>8));}
    void u32(uint32_t v){u16(uint16_t(v));u16(uint16_t(v>>16));}
    void f(float v){u32(std::bit_cast<uint32_t>(v));}
    void raw(std::string_view s){b.insert(b.end(),s.begin(),s.end());}
    void text(std::string_view s){u32(uint32_t(s.size()));raw(s);}
};
void net(Wire& w,uint32_t name) {w.u32(name);w.u32(0);w.u32(absent);}
void av(Wire& w,uint32_t name,Vec3 t={},float s=1) {
    net(w,name);w.u32(14);w.f(t.x);w.f(t.y);w.f(t.z);
    for(float v:{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f})w.f(v);w.f(s);w.u32(absent);
}
void box(Wire& b) {for(int i=0;i<6;++i)b.f(float(i));}
void sphere(Wire& b) {for(int i=0;i<4;++i)b.f(float(i));}
struct Knobs {
    uint32_t bs{130}, descriptor{0x203}, tex_count{10}, water_effect{6}, sub{18};
    uint16_t index{1}, unknown{0x7e00};
    size_t segment_bytes{268};
    std::string_view diffuse="Data\\Textures\\Terrain\\Synthetic\\A.DDS";
    bool ordinary_water{}, wrong_water_effect{}, wrong_water_type{}, wrong_water_name{}, wrong_water_tail{}, wrong_water_index{}, wrong_water_descriptor{};
    bool permute_water{}, no_water{}, segmented_water{};
    // Bethesda writes bound mode 1 and ten texture slots; LODGen-authored terrain writes 0 and a
    // shorter slot table. Both are qualified; every other value still fails closed.
    uint32_t bound_mode{1};
    unsigned segment_fault{};
};
Wire fixture(Knobs k={}) {
    std::array<Wire,11> b;
    av(b[0],0,{100,200,300},2);b[0].u32(2);b[0].u32(1);b[0].u32(4);b[0].u32(9);b[0].u32(k.bound_mode);
    av(b[1],1,{1,2,3},4);sphere(b[1]);b[1].u32(absent);b[1].u32(2);b[1].u32(absent);
    b[1].u32(k.descriptor);b[1].u32(0x3000);b[1].u32(1);b[1].u16(3);b[1].u32(42);
    for(auto row:std::array<std::array<uint16_t,3>,3>{{{0,0,0},{0x3c00,0,0xbc00},{0,0x3c00,0}}}) {
        for(auto x:row)b[1].u16(x);b[1].u16(k.unknown);b[1].u16(0x3800);b[1].u16(0x3400);
    }
    b[1].u16(0);b[1].u16(2);b[1].u16(k.index);
    b[2].u32(k.sub);net(b[2],2);b[2].u32(0x80401000);b[2].u32(3);b[2].f(0);b[2].f(0);b[2].f(1);b[2].f(1);b[2].u32(3);b[2].b.resize(b[2].b.size()+96);
    b[3].u32(k.tex_count);
    for(uint32_t i=0;i<k.tex_count;++i)b[3].text(i==0?k.diffuse:i==1?"Textures/Terrain/Synthetic/a_msn.DDS":"");
    av(b[4],3,k.permute_water?Vec3{-8,10,6}:Vec3{},k.permute_water?3.f:1.f);b[4].u32(1);b[4].u32(k.permute_water?10:5);b[4].u32(7);b[4].u32(1);
    av(b[5],k.wrong_water_name?1:2,k.permute_water?Vec3{2,-4,8}:Vec3{},k.permute_water?5.f:1.f);sphere(b[5]);b[5].u32(absent);b[5].u32(k.permute_water?8:k.water_effect);b[5].u32(absent);
    b[5].u32(k.wrong_water_descriptor?3:2);b[5].u32(0x1000);net(b[6],2);
    if(k.ordinary_water||k.segmented_water){
        b[5].u32(2);b[5].u16(4);b[5].u32(44);
        for(uint16_t x:{0,0,0,0,0x3c00,0xc000,0x3800,0x7e00,0,0x3c00,0,0,0x3c00,0x3c00,0,0})b[5].u16(x);
        for(auto i:{0u,1u,2u,0u,2u,k.wrong_water_index?4u:3u})b[5].u16(uint16_t(i));
        if(k.wrong_water_tail)b[5].u8(0);
        if(k.segmented_water){
            b[5].u32(0xAABBCCDD);b[5].u32(k.segment_fault==1?15:16);b[5].u32(k.segment_fault==2?17:16);
            for(unsigned i=0;i<16;++i){
                const auto start=i==13?(k.segment_fault==3?0u:k.segment_fault==4?6u:k.segment_fault==5?1u:3u):(i==0&&k.segment_fault==6?9u:0u);
                b[5].u32(start);b[5].u32(i==3||(i==13&&k.segment_fault!=9)?1u:0u);
                b[5].u32(i==13&&k.segment_fault==7?3:absent);b[5].u32(i==13&&k.segment_fault==8?1:0);
            }
        }
        constexpr std::string_view effect="000000800100000000000000000000000000803f0000803f0000000003ff0000000000000000000000000000000000000000803f0000803f0000803f0000803f0000803f0000c842000000000000000000000000000000000000803f";
        const auto nib=[](char x){return x<='9'?x-'0':x-'a'+10;};
        for(size_t i=0;i<effect.size();i+=2)b[6].u8(uint8_t(nib(effect[i])*16+nib(effect[i+1])));
        if(k.wrong_water_effect)b[6].b.back()^=1;
    }else{
        b[5].u32(24);b[5].u16(48);b[5].u32(528);b[5].b.resize(b[5].b.size()+528+k.segment_bytes,0xff);b[6].b.resize(104,0xff);
    }
    b[7].u32(8);box(b[8]);b[9].u32(10);box(b[10]);
    std::vector<uint16_t> types{0,1,2,3,0,uint16_t(k.wrong_water_type?7:k.ordinary_water?1:4),5,6,7,6,7};
    if(k.permute_water){
        b[7].b[0]=6;b[9].b[0]=5;std::swap(b[5],b[10]);std::swap(types[5],types[10]);std::swap(b[6],b[8]);std::swap(types[6],types[8]);
    }
    if(k.no_water){
        b[0].b.clear();av(b[0],0,{100,200,300},2);b[0].u32(1);b[0].u32(1);b[0].u32(4);b[0].u32(1);
        b[4].b.clear();b[4].u32(5);b[5].b.clear();box(b[5]);types={0,1,2,3,6,7};
    }
    Wire f;f.raw("Gamebryo File Format, Version 20.2.0.7\n");f.u32(0x14020007);f.u8(1);f.u32(12);f.u32(uint32_t(types.size()));f.u32(k.bs);
    for(int i=0;i<4;++i)f.u8(0);
    f.u16(8);for(auto t:{"BSMultiBoundNode","BSTriShape","BSLightingShaderProperty","BSShaderTextureSet","BSSubIndexTriShape","BSEffectShaderProperty","BSMultiBound","BSMultiBoundAABB"})f.text(t);
    for(auto t:types)f.u16(t);for(size_t i=0;i<types.size();++i)f.u32(uint32_t(b[i].b.size()));
    f.u32(4);f.u32(16);for(auto n:{"chunk","Land","","WATER"})f.text(n);f.u32(0);
    for(size_t i=0;i<types.size();++i)f.b.insert(f.b.end(),b[i].b.begin(),b[i].b.end());f.u32(1);f.u32(0);return f;
}
struct Memory : ResourceProvider {
    std::shared_ptr<FileData> f=std::make_shared<FileData>();size_t reads{};
    explicit Memory(Knobs k={}){f->bytes=fixture(k).b;f->source={"meshes/terrain/synthetic/a.btr",{},f->bytes.size(),sha256(f->bytes)};}
    std::shared_ptr<const FileData> read(std::string_view) override {++reads;return f;}
    std::string scope() const override{return "synthetic";}
};
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
template<class F> void refuses_typed(F call){try{call();}catch(const Error&){return;}throw std::runtime_error("expected a typed refusal");}
template<class F> void refuses(std::string_view code,F call){try{call();}catch(const Error& e){if(e.code()==code)return;throw;}throw std::runtime_error("expected typed refusal");}
void static_model_geometry_test() {
    // Deliberately different IDs, no material assets, opaque unselected shape.
    // The original fixture is tested in the independent recorded CLI test.
    auto sample=[](bool duplicate,bool bad_index) {
        std::array<Wire,5> b;
        av(b[0],0,{1,0,0},2);b[0].u32(2);b[0].u32(1);b[0].u32(duplicate?2:3);
        av(b[1],0,{0,3,0});b[1].u32(1);b[1].u32(2);
        av(b[2],0,{0,0,4});sphere(b[2]);b[2].u32(absent);b[2].u32(4);b[2].u32(absent);
        b[2].u32(0x203);b[2].u32(0x3000);b[2].u32(1);b[2].u16(3);b[2].u32(42);
        for(unsigned i=0;i<3;++i){b[2].u16(i==1?0x3c00:0);b[2].u16(i==2?0x3c00:0);b[2].u16(0);b[2].u16(0x7e00);b[2].u16(0x3800);b[2].u16(0);}
        b[2].u16(0);b[2].u16(2);b[2].u16(bad_index?3:1);
        b[3].u8(0xff);
        b[4].u32(1);net(b[4],0);for(unsigned i=0;i<6;++i)b[4].u32(0);b[4].u32(absent);
        Wire f;f.raw("Gamebryo File Format, Version 20.2.0.7\n");f.u32(0x14020007);f.u8(1);f.u32(12);f.u32(5);f.u32(130);
        for(int i=0;i<4;++i)f.u8(0);
        f.u16(3);for(auto t:{"NiNode","BSTriShape","BSLightingShaderProperty"})f.text(t);
        for(uint16_t i:std::array<uint16_t,5>{0,0,1,1,2})f.u16(i);
        for(const auto& w:b)f.u32(uint32_t(w.b.size()));f.u32(1);f.u32(0);f.text("");f.u32(0);
        for(const auto& w:b)f.b.insert(f.b.end(),w.b.begin(),w.b.end());f.u32(1);f.u32(0);return f;
    };
    Memory m;auto load=[&](bool duplicate=false,bool bad_index=false) {
        m.f->bytes=sample(duplicate,bad_index).b;return inspect_fo4_model_geometry(m,"meshes/diagnostic.nif",2);
    };
    auto q=load();auto text=q.dump();
    check(m.reads==1&&q["profile"]==Json("static-ninode-geometry")&&q["excluded_shape_blocks"]==Json(Json::Array{3u}),"select only reachable requested geometry; no sidecar or opaque mesh decode");
    check(text.find("\"ancestors\":[0,1]")!=std::string::npos&&text.find("\"source_world_matrix_row_major\":[2,0,0,1,0,2,0,6,0,0,2,8,0,0,0,1]")!=std::string::npos&&text.find("\"positions\":[[0,0,0],[1,0,0],[0,1,0]]")!=std::string::npos&&text.find("\"indices\":[0,2,1]")!=std::string::npos,"root-to-leaf matrix and local mesh stay separate");
    refuses("malformed_input",[&]{load(true);});
    refuses("malformed_input",[&]{load(false,true);});
}
// A real full LOD4 tile carries ~1.1e4-1.6e4 vertices; its land JSON is hundreds of kilobytes and
// used to be reachable only through the exporter. This pins the large-array path of the land
// projection and its dump (a 128x128 grid is 16384 vertices / 32768 triangles).
void large_land_json_test() {
    Fo4TerrainLand land;
    land.game = "fallout4";
    land.provider_scope = "synthetic";
    constexpr int side = 128;
    land.vertices.reserve(side * side);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            Vertex vertex;
            vertex.position = Vec3{float(x) * 8.f, float(y) * 8.f, 0.f};
            vertex.uv = Vec2{float(x) / (side - 1), float(y) / (side - 1)};
            land.vertices.push_back(vertex);
        }
    }
    land.indices.reserve((side - 1) * (side - 1) * 6);
    for (int y = 0; y < side - 1; ++y) {
        for (int x = 0; x < side - 1; ++x) {
            const auto a = uint32_t(y * side + x), b = a + 1, c = a + uint32_t(side), d = c + 1;
            land.indices.insert(land.indices.end(), {a, c, b, b, c, d});
        }
    }
    land.texture_slots[0] = "Data\\Textures\\Terrain\\Synthetic\\A.DDS";
    land.texture_slots[1] = "Data\\Textures\\Terrain\\Synthetic\\A_n.DDS";
    land.texture_keys[0] = "textures/terrain/synthetic/a.dds";
    land.texture_keys[1] = "textures/terrain/synthetic/a_n.dds";
    Json document = fo4_terrain_land_to_json(land);
    const auto wire = document.dump();
    check(wire.find("\"triangle_count\":32258") != std::string::npos,
          "large land keeps every vertex and triangle");
    check(wire.size() > 600u * 1024u, "large land JSON is emitted in full, not truncated");
    check(wire.front() == '{' && wire.back() == '}', "large land JSON is a complete object");
    check(wire.find("\"vertex_count\":16384") != std::string::npos, "large land JSON carries its counts");
    check(wire.find("textures/terrain/synthetic/a.dds") != std::string::npos, "large land JSON carries its key");
}
void tests() {
    static_model_geometry_test();
    large_land_json_test();
    Memory p;const auto z=load_fo4_terrain_land(p,p.f->source.logical_path);
    check(p.reads==1&&z.vertices.size()==3&&z.indices==std::vector<uint32_t>{0,2,1},"preserve mesh topology, no DDS read");
    check(z.vertices[1].position.x==1.f&&z.vertices[1].position.z==-1.f&&z.vertices[1].uv.x==.5f&&z.vertices[1].uv.y==.25f,"half xyz and UV; ignore opaque NaN half word");
    check(z.has_water&&z.water_root==4&&z.water_shapes==std::vector<uint32_t>{5}&&z.water_effects==std::vector<uint32_t>{6},"classify and skip only authored FO4 water graph");
    check(z.source_world.m==std::array<float,16>{8,0,0,102, 0,8,0,204, 0,0,8,306, 0,0,0,1},"root*local only");
    check(z.texture_slots.size()==10&&z.texture_slots[0]=="Data\\Textures\\Terrain\\Synthetic\\A.DDS"&&z.texture_keys[0]=="textures/terrain/synthetic/a.dds"&&z.texture_slots.back().empty(),"ten actual authored slots");
    auto j=fo4_terrain_land_to_json(z);check(j["game"]==Json("fallout4")&&j["schema"]==Json("bgs-scene-fo4-terrain-land/v1")&&j["bs_version"]==Json(130),"separate schema");
    Memory other(Knobs{.unknown=0x7c00});const auto changed=load_fo4_terrain_land(other,other.f->source.logical_path);
    check(changed.vertices[1].position.z==z.vertices[1].position.z&&changed.vertices[1].uv.x==z.vertices[1].uv.x,"opaque word not a consumed field");
    for(auto k:{Knobs{.bs=100},Knobs{.descriptor=0x405},Knobs{.tex_count=11},Knobs{.tex_count=0},Knobs{.sub=0},Knobs{.index=9},Knobs{.diffuse="Data/Textures/../outside.dds"}}) {
        Memory m(k);const auto code=k.bs==100?"unsupported_format": k.index==9?"malformed_input": k.diffuse.find("..")!=std::string_view::npos?"unsafe_path":"unsupported_feature";
        refuses(code,[&]{load_fo4_terrain_land(m,m.f->source.logical_path);});
    }
    // Water-payload faults are no longer land faults: the opt-in WATER projection still gates them.
    refuses_typed([&]{Memory m(Knobs{.water_effect=2});load_fo4_terrain_water(m,m.f->source.logical_path);});
    refuses_typed([&]{Memory m(Knobs{.segment_bytes=267});load_fo4_terrain_water(m,m.f->source.logical_path);});
    Memory ordinary(Knobs{.ordinary_water=true});const auto w=load_fo4_terrain_land(ordinary,ordinary.f->source.logical_path);
    check(w.has_water&&w.water_root==4&&w.water_shapes==std::vector<uint32_t>{5}&&w.water_effects==std::vector<uint32_t>{6}&&w.vertices.size()==z.vertices.size()&&w.indices==z.indices&&w.texture_keys==z.texture_keys,"ordinary WATER excluded from land and preserves its slots");
    // LODGen-authored terrain (xLODGen) writes bound mode 0 and a shorter texture-slot table; both
    // are qualified here because the bound chain and the primary slot order are still validated.
    Memory lgenerated(Knobs{.tex_count=2,.bound_mode=0});
    const auto generated=load_fo4_terrain_land(lgenerated,lgenerated.f->source.logical_path);
    check(generated.texture_keys[0]=="textures/terrain/synthetic/a.dds"&&generated.texture_slots[2].empty(),
          "short authored slot table keeps its primary diffuse key");
    refuses("unsupported_feature",[&]{Memory m(Knobs{.bound_mode=2});load_fo4_terrain_land(m,m.f->source.logical_path);});
    // A land read no longer fails on an unknown authored WATER payload: it records the branch and
    // keeps the tile. The strict gate still applies to the opt-in water projection below.
    for(auto k:{Knobs{.ordinary_water=true,.wrong_water_effect=true},Knobs{.ordinary_water=true,.wrong_water_type=true},Knobs{.ordinary_water=true,.wrong_water_name=true},Knobs{.ordinary_water=true,.wrong_water_tail=true},Knobs{.ordinary_water=true,.wrong_water_descriptor=true},Knobs{.water_effect=2,.ordinary_water=true}}){
        Memory m(k);const auto land_with_bad_water=load_fo4_terrain_land(m,m.f->source.logical_path);
        check(!land_with_bad_water.water_ignored.empty()&&land_with_bad_water.vertices.size()==z.vertices.size(),
              "unknown authored WATER payload is recorded and dropped, land is preserved");
    }
    Memory bad_water_index(Knobs{.ordinary_water=true,.wrong_water_index=true});
    refuses("malformed_input",[&]{load_fo4_terrain_land(bad_water_index,bad_water_index.f->source.logical_path);});
    Memory permuted(Knobs{.ordinary_water=true,.permute_water=true});
    const auto export_water=load_fo4_terrain_water(permuted,permuted.f->source.logical_path);
    check(export_water.water.has_value()&&permuted.reads==1,"opt-in WATER from one source read");
    const auto& water=*export_water.water;
    check(water.ancestry==std::array<uint32_t,3>{0,4,10}&&water.effect_block==8&&water.effect_bytes==104,"physical refs, not default block IDs");
    check(water.source_world.m==std::array<float,16>{30,0,0,96,0,30,0,196,0,0,30,360,0,0,0,1},"compose root, WATER and shape transforms in order");
    check(water.positions.size()==4&&water.positions[1].x==1&&water.positions[1].y==-2&&water.positions[1].z==.5f&&water.opaque_fourth_halfword[1]==0x7e00&&water.indices==std::vector<uint16_t>{0,1,2,0,2,3},"raw positions, opaque lane and indices unchanged");
    auto wjson=fo4_terrain_water_to_json(export_water);
    check(wjson["status"]==Json("complete")&&wjson["water"]["shape_block"]==Json(uint32_t(10))&&wjson["water"]["effect"]["bytes"]==Json(size_t(104)),"separate water JSON binding");
    Memory dry(Knobs{.no_water=true});auto absent_water=fo4_terrain_water_to_json(load_fo4_terrain_water(dry,dry.f->source.logical_path));
    check(absent_water["status"]==Json("no_water_branch")&&absent_water["water"]==Json(nullptr),"valid absent branch has no mesh");
    // The old land-only fixture has an opaque 0xff WATER stream: it passes
    // land projection but fails finite-position validation for WATER export.
    refuses("malformed_input",[&]{load_fo4_terrain_water(p,p.f->source.logical_path);});
    Memory segmented(Knobs{.permute_water=true,.segmented_water=true});
    const auto seg_projection=load_fo4_terrain_water(segmented,segmented.f->source.logical_path);
    check(seg_projection.water&&seg_projection.water->ancestry==water.ancestry&&seg_projection.water->effect_block==water.effect_block&&seg_projection.water->source_world.m==water.source_world.m&&seg_projection.water->indices==water.indices,"segmented WATER preserves source geometry and checked ancestry");
    auto segjson=fo4_terrain_water_to_json(seg_projection);
    check(segjson["schema"]==Json("bgs-scene-fo4-terrain-water-segmented/v1")&&segjson["water"]["segment_table"]["raw_first_counter"]==Json(uint32_t(0xAABBCCDD)),"new schema retains opaque counter");
    for(unsigned f:{1u,2u,7u,8u}){
        Memory m(Knobs{.segmented_water=true,.segment_fault=f});refuses("unsupported_feature",[&]{load_fo4_terrain_water(m,m.f->source.logical_path);});
    }
    for(unsigned f:{3u,4u,5u,6u,9u}){
        Memory m(Knobs{.segmented_water=true,.segment_fault=f});refuses("malformed_input",[&]{load_fo4_terrain_water(m,m.f->source.logical_path);});
    }
    Memory bad_segment_index(Knobs{.wrong_water_index=true,.segmented_water=true});
    refuses("malformed_input",[&]{load_fo4_terrain_water(bad_segment_index,bad_segment_index.f->source.logical_path);});
    Memory bad_segment_effect(Knobs{.wrong_water_effect=true,.segmented_water=true});
    refuses("unsupported_feature",[&]{load_fo4_terrain_water(bad_segment_effect,bad_segment_effect.f->source.logical_path);});
    Memory wrong_land(Knobs{.sub=0,.ordinary_water=true});
    refuses("unsupported_feature",[&]{load_fo4_terrain_water(wrong_land,wrong_land.f->source.logical_path);});
    refuses("malformed_input",[&]{load_fo4_terrain_water(bad_water_index,bad_water_index.f->source.logical_path);});
    refuses("unsupported_format",[&]{load_skyrim_terrain_land(p,"skyrim-se-classic",p.f->source.logical_path);});
    refuses("unsupported_format",[&]{load_fo4_asset(p,p.f->source.logical_path);});
    // With a .nif selector the ordinary model path attempts the stored WATER
    // geometry; unlike land-only projection, its nonfinite lanes are rejected.
    refuses("malformed_input",[&]{load_fo4_asset(p,"meshes/terrain/synthetic/a.nif");});
}
}
int main(){try{tests();std::cout<<"BS130 terrain admitted; old renderer and cross-game refused\n";return 0;}catch(const Error& e){std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<'\n';return 1;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
