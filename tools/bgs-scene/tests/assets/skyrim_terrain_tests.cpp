#include "bgs_scene/asset.hpp"
#include <bit>
#include <iostream>
#include <map>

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
    void append(const Wire& x){b.insert(b.end(),x.b.begin(),x.b.end());}
};
void av(Wire& w,uint32_t name,Vec3 t,float s){
    w.u32(name);w.u32(0);w.u32(absent);w.u32(14);w.f(t.x);w.f(t.y);w.f(t.z);
    for(float f:{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f})w.f(f);w.f(s);w.u32(absent);
}
struct Knobs {
    bool water{true}; uint32_t bs{100},subtype{18},land{1},texture_ref{3};
    uint16_t last_index{1}; uint32_t descriptor_low{0x405}; uint32_t opaque_word{0xffffffff};
    std::string_view diffuse="Data\\Textures\\Terrain\\Synthetic\\A.DDS";
    bool water_ordinary{};uint32_t water_shape_name{absent};
    std::string_view land_name="land";
    bool qualified_water{};
    uint16_t water_last_index{1}; uint32_t water_tail{};
    bool segmented_water{};
    uint32_t active_segment_start{};
};
Wire fixture(const Knobs& k={}) {
    std::vector<Wire> blocks(6);
    std::vector<uint16_t> types{0,1,2,3,4,5};
    auto& root=blocks[0];av(root,0,{100,200,300},2);root.u32(k.water?2:1);root.u32(k.land);if(k.water)root.u32(6);
    root.u32(0);root.u32(4);root.u32(1);
    auto& land=blocks[1];av(land,1,{1,2,3},4);for(int i=0;i<4;++i)land.f(1);
    land.u32(absent);land.u32(2);land.u32(absent);land.u32(k.descriptor_low);land.u32(0x00003000);
    land.u16(1);land.u16(3);land.u32(66);
    for(int i=0;i<3;++i){land.f(float(i));land.f(float(i==1));land.f(float(-i));land.u32(k.opaque_word);land.u16(0x3800);land.u16(0x3400);}
    land.u16(0);land.u16(2);land.u16(k.last_index);land.u32(0);
    auto& shader=blocks[2];shader.u32(k.subtype);shader.u32(absent);shader.u32(0);shader.u32(absent);
    shader.u32(2151682048u);shader.u32(3);shader.f(.25f);shader.f(-.5f);shader.f(2);shader.f(3);shader.u32(k.texture_ref);
    for(int i=0;i<14;++i)shader.u32(0);
    auto& tex=blocks[3];tex.u32(9);tex.text(k.diffuse);tex.text("textures/terrain/synthetic/a_n.dds");for(int i=0;i<7;++i)tex.text("");
    blocks[4].u32(5);for(int i=0;i<6;++i)blocks[5].f(float(i));
    if(k.water){
        Wire water;av(water,2,k.qualified_water?Vec3{2,3,4}:Vec3{},k.qualified_water?3.f:1.f);water.u32(1);water.u32(7);water.u32(0);water.u32(8);water.u32(1);
        Wire opaque;
        if(k.qualified_water){
            av(opaque,k.water_shape_name,{1,2,3},4);for(int i=0;i<4;++i)opaque.f(1);
            opaque.u32(absent);opaque.u32(absent);opaque.u32(absent);
            opaque.u32(4);opaque.u32(0x00001000);opaque.u16(1);opaque.u16(3);opaque.u32(54);
            for(int i=0;i<3;++i){opaque.f(float(i==1));opaque.f(float(i==2));opaque.f(-2);opaque.u32(0xffffffff);}
            opaque.u16(0);opaque.u16(2);opaque.u16(k.water_last_index);opaque.u32(k.water_tail);
            if(k.segmented_water){
                opaque.u32(16);
                for(unsigned i=0;i<16;++i){opaque.u8(0);opaque.u32(i==12?k.active_segment_start:0);opaque.u32(i==12?1:0);}
            }
        }else{if(k.water_ordinary)opaque.u32(k.water_shape_name);opaque.raw("bounded opaque bytes; water is not decoded");}
        Wire bound;bound.u32(9);Wire aabb;for(int i=0;i<6;++i)aabb.f(float(i));
        for(auto b:{water,opaque,bound,aabb})blocks.push_back(std::move(b));
        types.insert(types.end(),{0,uint16_t(k.water_ordinary&&!k.segmented_water?1:6),4,5});
    }
    Wire header;header.raw("Gamebryo File Format, Version 20.2.0.7\n");header.u32(0x14020007);header.u8(1);header.u32(12);
    header.u32(uint32_t(blocks.size()));header.u32(k.bs);header.u8(0);header.u8(0);header.u8(0);header.u16(7);
    for(auto name:{"BSMultiBoundNode","BSTriShape","BSLightingShaderProperty","BSShaderTextureSet","BSMultiBound","BSMultiBoundAABB","BSSubIndexTriShape"})header.text(name);
    for(auto type:types)header.u16(type);for(const auto& b:blocks)header.u32(uint32_t(b.b.size()));
    header.u32(3);header.u32(16);header.text("chunk");header.text(k.land_name);header.text("WATER");
    header.u32(0);for(const auto& b:blocks)header.append(b);header.u32(1);header.u32(0);return header;
}
struct Memory final : ResourceProvider {
    std::shared_ptr<FileData> file=std::make_shared<FileData>();std::vector<std::string> reads;
    explicit Memory(Knobs k={}){file->bytes=fixture(k).b;file->source={"meshes/terrain/synthetic/a.btr",{},file->bytes.size(),sha256(file->bytes)};}
    std::shared_ptr<const FileData> read(std::string_view logical) override { reads.emplace_back(logical);return file; }
    std::string scope() const override {return "test-memory";}
};
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F>void refuses(std::string_view code,F&& call){try{call();}catch(const Error& e){if(e.code()==code)return;throw;}throw std::runtime_error("expected refusal");}
void legacy(){
    Memory p;refuses("unsupported_format",[&]{load_skyrim_se_classic_asset(p,"meshes/terrain/synthetic/a.btr");});
    // A .nif selector no longer rejects by shader subtype (19fb385b); this
    // particular BTR still contains opaque WATER bytes, not a valid model.
    refuses("malformed_input",[&]{load_skyrim_se_classic_asset(p,"meshes/terrain/synthetic/a.nif");});
}
void terrain(){
    Memory p;const auto a=load_skyrim_terrain_land(p,"skyrim-se-classic","meshes/terrain/synthetic/a.btr");
    check(p.reads==std::vector<std::string>{p.file->source.logical_path},"terrain read must not load any DDS");
    check(a.land_block==1&&a.shader_block==2&&a.texture_set_block==3&&a.bound_block==4,"physical binding chain");
    check(a.vertices.size()==3&&a.indices==std::vector<uint32_t>{0,2,1},"stored winding unchanged");
    check(a.vertices[1].position.x==1&&a.vertices[1].position.z==-1&&a.vertices[1].uv.x==.5f&&a.vertices[1].uv.y==.25f,"raw f32 xyz/half uv");
    check(a.source_world.m==std::array<float,16>{8,0,0,102, 0,8,0,204, 0,0,8,306, 0,0,0,1},"parent*local matrix, no tile placement added");
    check(a.texture_slots[0]=="Data\\Textures\\Terrain\\Synthetic\\A.DDS"&&a.texture_keys[0]=="textures/terrain/synthetic/a.dds"&&a.texture_keys[1]=="textures/terrain/synthetic/a_n.dds"&&a.texture_keys[2].empty(),"literal slots and canonical keys");
    check(a.has_water&&a.water_root==6&&a.water_shapes==std::vector<uint32_t>{7},"skipped water binding reported");
    Memory lod8(Knobs{.water_ordinary=true});const auto water8=load_skyrim_terrain_land(lod8,"skyrim-se-classic",lod8.file->source.logical_path);
    check(water8.water_shapes==std::vector<uint32_t>{7}&&water8.indices==a.indices,"unnamed ordinary water child excluded, never treated as land");
    // An unknown authored WATER payload is no longer a land fault for either dialect: the land
    // projection records the branch and drops it; the opt-in WATER reader still gates it strictly.
    Memory wrong_water(Knobs{.water_ordinary=true,.water_shape_name=1});
    const auto tolerant=load_skyrim_terrain_land(wrong_water,"skyrim-ng",wrong_water.file->source.logical_path);
    check(!tolerant.water_ignored.empty()&&tolerant.vertices.size()==a.vertices.size(),
          "unknown authored WATER payload is recorded and dropped, land is preserved");
    // The strict WATER reader has its own refusals below; this fixture only proves land tolerance.
    Memory dry(Knobs{.water=false,.opaque_word=0});const auto b=load_skyrim_terrain_land(dry,"skyrim-ng",dry.file->source.logical_path);
    check(!b.has_water&&b.vertices[1].position.x==a.vertices[1].position.x,"water absence and opaque word independence");
    refuses("unsupported_game",[&]{load_skyrim_terrain_land(p,"fallout4",p.file->source.logical_path);});
    for(auto k:{Knobs{.bs=130},Knobs{.subtype=0},Knobs{.descriptor_low=0x406}}){
        Memory m(k);refuses(k.bs==100?"unsupported_feature":"unsupported_format",[&]{load_skyrim_terrain_land(m,"skyrim-ng",m.file->source.logical_path);});
    }
    for(auto k:{Knobs{.land=99},Knobs{.texture_ref=99},Knobs{.last_index=99}}){
        Memory m(k);refuses("malformed_input",[&]{load_skyrim_terrain_land(m,"skyrim-ng",m.file->source.logical_path);});
    }
    Memory capital(Knobs{.water_ordinary=true,.land_name="Land"});
    const auto upper=load_skyrim_terrain_land(capital,"skyrim-ng",capital.file->source.logical_path);
    check(upper.land_block==1&&upper.shader_block==2&&upper.texture_set_block==3&&upper.indices==a.indices&&upper.texture_slots==a.texture_slots&&upper.water_shapes==std::vector<uint32_t>{7},"NG Land is a distinct authored spelling with the same checked role");
    for(auto k:{Knobs{.land_name="LAND"},Knobs{.land_name="Water"},Knobs{.subtype=0,.land_name="Land"}}){
        Memory m(k);refuses("unsupported_feature",[&]{load_skyrim_terrain_land(m,"skyrim-ng",m.file->source.logical_path);});
    }
    // A named ordinary WATER child is a water-shape fault, not a land fault (see the tolerance check above).
    Memory named_water(Knobs{.water_ordinary=true,.water_shape_name=1,.land_name="Land"});
    check(!load_skyrim_terrain_land(named_water,"skyrim-ng",named_water.file->source.logical_path).water_ignored.empty(),
          "named ordinary WATER child is recorded and dropped by the land projection");
    const auto classic_upper=load_skyrim_terrain_land(capital,"skyrim-se-classic",capital.file->source.logical_path);
    check(classic_upper.indices==upper.indices&&classic_upper.texture_slots==upper.texture_slots&&classic_upper.water_shapes==upper.water_shapes,"Classic stock capital Land keeps the same checked geometry and WATER binding");
    Memory invalid(Knobs{.diffuse="Data\\Textures\\..\\out.dds"});
    refuses("unsafe_path",[&]{load_skyrim_terrain_land(invalid,"skyrim-ng",invalid.file->source.logical_path);});
}
void water(){
    constexpr std::string_view ng="skyrim-ng";
    Memory wet(Knobs{.water_ordinary=true,.qualified_water=true});
    const auto a=load_skyrim_terrain_water(wet,ng,wet.file->source.logical_path);
    check(wet.reads==std::vector<std::string>{wet.file->source.logical_path},"water reads only the BTR");
    check(a.water.has_value(),"expected real water projection");
    const auto& s=*a.water;
    check(s.ancestry==std::array<uint32_t,3>{0,6,7}&&s.source_world.m==std::array<float,16>{24,0,0,110,0,24,0,218,0,0,24,326,0,0,0,1},"three-level water transform");
    check(s.positions.size()==3&&s.positions[1].x==1&&s.positions[2].y==1&&s.positions[0].z==-2&&s.indices==std::vector<uint16_t>{0,2,1},"water raw coordinates and winding");
    Memory dry(Knobs{.water=false});
    check(!load_skyrim_terrain_water(dry,ng,dry.file->source.logical_path).water,"absence is not a malformed branch");
    Memory opaque;refuses("unsupported_feature",[&]{load_skyrim_terrain_water(opaque,ng,opaque.file->source.logical_path);});
    Memory bad(Knobs{.water_ordinary=true,.qualified_water=true,.water_last_index=3});
    refuses("malformed_input",[&]{load_skyrim_terrain_water(bad,ng,bad.file->source.logical_path);});
    check(load_skyrim_terrain_land(bad,ng,bad.file->source.logical_path).has_water,"default land remains classify-only");
    Memory tail(Knobs{.water_ordinary=true,.qualified_water=true,.water_tail=1});
    refuses("unsupported_feature",[&]{load_skyrim_terrain_water(tail,ng,tail.file->source.logical_path);});
    Memory bad_land(Knobs{.subtype=0,.water_ordinary=true,.qualified_water=true});
    refuses("unsupported_feature",[&]{load_skyrim_terrain_water(bad_land,ng,bad_land.file->source.logical_path);});
    Memory segmented(Knobs{.qualified_water=true,.segmented_water=true});
    const auto b=load_skyrim_terrain_water(segmented,ng,segmented.file->source.logical_path);
    check(!b.water && b.segmented_shapes.size()==1,"segmented stream does not masquerade as ordinary water");
    const auto& m=b.segmented_shapes.front();
    check(m.source_world.m==s.source_world.m && m.indices==s.indices && m.segments.has_value(),"segmented geometry and three-level matrix");
    for(unsigned i=0;i<16;++i){const auto& row=(*m.segments)[i];
        check(row.flags==0 && row.start_index==0 && row.triangle_count==(i==12?1u:0u),"exact packed zero-start segment order");}
    Memory nonzero(Knobs{.qualified_water=true,.segmented_water=true,.active_segment_start=3});
    refuses("unsupported_feature",[&]{load_skyrim_terrain_water(nonzero,ng,nonzero.file->source.logical_path);});
}
void objects(){
    constexpr std::string_view key="meshes/terrain/synthetic/objects/a.bto";
    std::array<Wire,7> blocks;
    auto& root=blocks[0];av(root,0,{100,200,300},2);root.u32(1);root.u32(1);root.u32(0);
    auto& parent=blocks[1];av(parent,absent,{1,2,3},1);parent.u32(1);parent.u32(2);parent.u32(0);parent.u32(5);parent.u32(1);
    auto& shape=blocks[2];av(shape,0,{0,0,0},1);for(int i=0;i<4;++i)shape.f(1);
    shape.u32(absent);shape.u32(3);shape.u32(absent);shape.u32(0x00650407);shape.u32(0x0001b000);
    shape.u16(1);shape.u16(3);shape.u32(90);
    for(int i=0;i<3;++i){shape.f(float(i==1));shape.f(float(i==2));shape.f(0);shape.u32(0);shape.u16(0x3800);shape.u16(0x3400);shape.u32(0);shape.u32(0);}
    shape.u16(0);shape.u16(1);shape.u16(2);shape.u32(0); // no BS100 particle payload
    shape.u32(1);shape.u8(0);shape.u32(0);shape.u32(1);
    auto& shader=blocks[3];for(uint32_t x:{0u,absent,0u,absent,0x80400000u,5u})shader.u32(x);
    for(float f:{0.f,0.f,1.f,1.f})shader.f(f);
    shader.u32(4);for(uint32_t x:{0u,0u,0u,0x3f800000u,0u,0x3f800000u,0u,0x3f800000u,0x3f800000u,0x3f800000u,0x3f800000u,0x3f800000u,0u,0u})shader.u32(x);
    auto& texture=blocks[4];texture.u32(9);texture.text("textures/terrain/synthetic/objects/a.dds");texture.text("textures/terrain/synthetic/objects/a_n.dds");for(int i=0;i<7;++i)texture.text("");
    blocks[5].u32(6);for(int i=0;i<6;++i)blocks[6].f(1);
    Wire wire;wire.raw("Gamebryo File Format, Version 20.2.0.7\n");wire.u32(0x14020007);wire.u8(1);wire.u32(12);wire.u32(7);wire.u32(100);
    const auto exporter_at=wire.b.size();
    wire.u8(0);wire.u8(0);wire.u8(0);wire.u16(7);
    for(auto t:{"NiNode","BSMultiBoundNode","BSSubIndexTriShape","BSLightingShaderProperty","BSShaderTextureSet","BSMultiBound","BSMultiBoundAABB"})wire.text(t);
    for(int i=0;i<7;++i)wire.u16(uint16_t(i));
    const auto block_sizes_at=wire.b.size();
    for(const auto& b:blocks)wire.u32(uint32_t(b.b.size()));
    wire.u32(1);wire.u32(3);wire.text("Obj");wire.u32(0);
    const auto root_at=wire.b.size(),shape_at=root_at+root.b.size()+parent.b.size();
    for(const auto& b:blocks)wire.append(b);wire.u32(1);wire.u32(0);
    Memory p;p.file->bytes=wire.b;p.file->source={std::string(key),{},wire.b.size(),sha256(wire.b)};
    refuses("unsupported_game",[&]{inspect_skyrim_object_lod(p,"fallout4",key);});
    check(p.reads.empty(),"unsupported object edition must not read the provider");
    auto classic=inspect_skyrim_object_lod(p,"skyrim-se-classic",key);
    check(classic["game"]==Json("skyrim-se-classic")&&classic["schema"]==Json("bgs-scene-skyrim-object-lod/v1"),"Classic edition remains explicit in shared layout schema");
    check(classic["parts"].dump().find("\"indices\":[0,1,2]")!=std::string::npos,"Classic keeps the stored triangle order");
    const auto ng=inspect_skyrim_ng_object_lod(p,key);classic["game"]="skyrim-ng";
    check(classic==ng&&p.reads==std::vector<std::string>{std::string(key),std::string(key)},"only edition differs; no DDS read");
    // Structural path (generator output): publish what the projection can carry and record
    // every difference instead of refusing the tile.
    const auto generated=[&](std::string_view game) {
        // Keep all shape bytes the same: select a projection from export field 0,
        // not the local game profile, path, file length or a particular mod name.
        Memory g;g.file->bytes=p.file->bytes;
        constexpr char tag[]="LODGen test";
        auto& bytes=g.file->bytes;bytes[exporter_at]=uint8_t(sizeof(tag));
        bytes.insert(bytes.begin()+exporter_at+1,tag,tag+sizeof(tag));
        g.file->source={std::string(key),{},bytes.size(),sha256(bytes)};
        return inspect_skyrim_object_lod_partial(g,game,key);
    };
    auto structural=generated("skyrim-se-classic");
    const auto structural_text=structural.dump();
    check(structural_text.find("\"schema\":\"bgs-scene-skyrim-object-lod-degraded/v1\"")!=std::string::npos,
          "structural path reports its own schema");
    check(structural_text.find("\"texture_keys\":[\"textures/terrain/synthetic/objects/a.dds\",\"textures/terrain/synthetic/objects/a_n.dds\"")!=std::string::npos,
          "structural parts keep their authored diffuse and normal keys");
    check(structural_text.find("\"indices\":[0,1,2]")!=std::string::npos && structural["complete"]==Json(false),
          "stock tile publishes its stored triangle order and records annotations");
    const auto patch=[&](size_t at,uint32_t v){for(unsigned b=0;b<4;++b)p.file->bytes[at+b]=uint8_t(v>>(b*8));};
    check(generated("skyrim-ng")["schema"]==Json("bgs-scene-skyrim-object-lod-degraded/v1"),"NG also routes generated tiles by header");
    auto partial=inspect_skyrim_object_lod_partial(p,"skyrim-ng",key);
    check(partial["schema"]==Json("bgs-scene-skyrim-object-lod-partial/v1")&&
          inspect_skyrim_object_lod_partial(p,"skyrim-se-classic",key)["schema"]==partial["schema"],
          "unmarked tiles retain the authored-normal partial route in both editions");
    check(partial["parts"].dump().find("\"indices\":[0,1,2]")!=std::string::npos,"static preview accepts a valid authored triangle");
    const auto pristine=p.file->bytes;
    const auto index_at=shape_at+shape.b.size()-23; // particle size and 13-byte segment tail follow the six indices bytes
    p.file->bytes[index_at]=0xff;
    auto broken=inspect_skyrim_object_lod_partial(p,"skyrim-ng",key);
    check(broken["parts"]==Json::array()&&broken["omitted_parts"].dump().find("No valid triangles remain")!=std::string::npos,"invalid triangle is omitted rather than poisoning the parser");
    p.file->bytes=pristine;
    const auto diag=[&]{return inspect_skyrim_classic_object_geometry(p,key);};
    refuses("unsupported_feature",diag); // ordinary flags are not a diagnostic match
    patch(shape_at+12,0x2080000Eu);
    refuses("unsupported_feature",[&]{inspect_skyrim_object_lod(p,"skyrim-se-classic",key);});
    // The structural path keeps the geometry and records the unqualified AV word.
    const auto tolerant=generated("skyrim-se-classic");
    check(tolerant.dump().find("\"indices\":[0,1,2]")!=std::string::npos &&
          tolerant.dump().find("\"av_dependencies\"")!=std::string::npos,
          "unqualified AV dependencies degrade instead of refusing the tile");
    auto geometry=diag();
    check(geometry["schema"]==Json("bgs-scene-skyrim-classic-object-geometry/v1")&&geometry["game"]==Json("skyrim-se-classic"),"diagnostic is not ordinary LOD");
    const auto text=geometry["parts"].dump();
    check(text.find("\"raw_u32\":545259534")!=std::string::npos&&text.find("\"uninterpreted_bits_lsb0\":[23,29]")!=std::string::npos&&text.find("\"source_offset\":"+std::to_string(shape_at+12))!=std::string::npos&&text.find("\"indices\":[0,1,2]")!=std::string::npos,"exact AV word, provenance, and geometry");
    patch(shape_at+12,0x0080000Eu);refuses("unsupported_feature",diag);patch(shape_at+12,0x2080000Eu);
    patch(root_at+12,0x2080000Eu);refuses("unsupported_feature",diag);patch(root_at+12,14u);
    patch(shape_at+8,0u);refuses("unsupported_feature",diag);patch(shape_at+8,absent);
    patch(shape_at+shape.b.size()-4,0);refuses("malformed_input",diag);patch(shape_at+shape.b.size()-4,1);
    // Give only the new diagnostic an exact empty-first dual row, and keep row offsets.
    const auto single=p.file->bytes;
    const auto segment_at=shape_at+shape.b.size()-13;
    p.file->bytes.insert(p.file->bytes.begin()+segment_at+4,9,0);
    patch(block_sizes_at+8,uint32_t(shape.b.size()+9));patch(segment_at,2);
    const auto dual=diag()["parts"].dump();
    const auto row=[&](unsigned i,unsigned count){return "{\"flags\":0,\"source_offset\":"+std::to_string(segment_at+4+9*i)+",\"start_index\":0,\"triangle_count\":"+std::to_string(count)+"}";};
    check(dual.find("\"segments\":["+row(0,0)+","+row(1,1)+"]")!=std::string::npos,"unmodified empty-first and complete-last rows with original wire offsets");
    patch(shape_at+12,14u);
    refuses("unsupported_feature",[&]{inspect_skyrim_object_lod(p,"skyrim-se-classic",key);});
    patch(shape_at+12,0x2080000Eu);
    patch(segment_at+9,1);refuses("malformed_input",diag);patch(segment_at+9,0);
    patch(segment_at+14,3);refuses("unsupported_feature",diag);patch(segment_at+14,0);
    patch(segment_at+18,0);refuses("malformed_input",diag);
    p.file->bytes=single;
    // Both paths retain the same footer validation.
    p.file->bytes.pop_back();refuses("malformed_input",diag);
    refuses("malformed_input",[&]{inspect_skyrim_object_lod(p,"skyrim-se-classic",key);});
}
}
int main(){const char* stage="legacy";try{legacy();stage="terrain";terrain();stage="water";water();stage="objects";objects();std::cout<<"BS100 terrain CPU and legacy refusal tests passed\n";return 0;}catch(const Error& e){std::cerr<<stage<<": "<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<'\n';return 1;}catch(const std::exception& e){std::cerr<<stage<<": "<<e.what()<<'\n';return 1;}}
