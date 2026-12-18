#include "bgs_scene/asset.hpp"
#include <bit>
#include <iostream>

using namespace bgs::scene;
namespace {
constexpr uint32_t nil=0xffffffffu;
struct Wire {
    std::vector<uint8_t> b;
    void b8(uint8_t n){b.push_back(n);} void u16(uint16_t n){b8(uint8_t(n));b8(uint8_t(n>>8));}
    void u32(uint32_t n){u16(uint16_t(n));u16(uint16_t(n>>16));}
    void f(float v){u32(std::bit_cast<uint32_t>(v));}
    void raw(std::string_view s){b.insert(b.end(),s.begin(),s.end());}
    void str(std::string_view s){u32(uint32_t(s.size()));raw(s);}
};
void net(Wire& w,uint32_t name){w.u32(name);w.u32(0);w.u32(nil);}
void av(Wire& w,uint32_t name,float ty=0,float sc=1,uint32_t extra_count=0,uint32_t extra_ref=12){
    w.u32(name);w.u32(extra_count);for(uint32_t k=0;k<extra_count;++k)w.u32(extra_ref);w.u32(nil);
    w.u32(14);w.f(0);w.f(ty);w.f(0);for(float v:{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f})w.f(v);w.f(sc);w.u32(nil);
}
struct Knobs {
    uint32_t bs{130}, descriptor_low{0x00430205}, descriptor_high{0x0001b000}, first_start{0}, subsegments{0}, effect{5}, shader{6}, tex_count{10};
    uint16_t bad_index{2}, flags{4844};
    uint32_t extra_count{}, extra_ref{12}, extra_name{3}, extra_value{0x01234567};
    bool extra_wrong_type{}, held_bad_index{}, hold_all{};
    // xLODGen lays out the same half XYZ/UV and packed normal/tangent lanes and
    // appends one 4-byte authored vertex-colour lane (descriptor 0x0003b00005430206).
    bool vertex_color{};
    size_t extra_size{8};
};
Wire fixture(Knobs k={}) {
    std::vector<Wire> b(k.extra_count?13:12);
    for(uint32_t i:{0u,8u}) {
        auto& q=b[i];const bool held=i==0||k.hold_all;av(q,2,1,4,held?k.extra_count:0,k.extra_ref);for(unsigned a=0;a<4;++a)q.f(1);
        q.u32(nil);q.u32(k.shader);q.u32(i==0?k.effect:nil);q.u32(k.descriptor_low);q.u32(k.descriptor_high);q.u32(1);q.u16(3);q.u32(uint32_t(66+(k.vertex_color?12:0)));
        for(unsigned u=0;u<3;++u){q.u16(u==1?0x3c00:0);q.u16(u==2?0x3c00:0);q.u16(0xbc00);q.u16(0x7e00);q.u16(0x3800);q.u16(0x3400);q.u32(0x81818181);q.u32(0x80808080);if(k.vertex_color)q.u32(0x80808080);}
        q.u16(0);q.u16(i==0&&k.held_bad_index?9:k.bad_index);q.u16(1);
        q.u32(2);q.u32(2);q.u32(2);q.u32(k.first_start);q.u32(1);q.u32(nil);q.u32(k.subsegments);
        q.u32(0);q.u32(0);q.u32(nil);q.u32(0);
    }
    b[1].u32(k.tex_count);
    for(uint32_t j=0;j<k.tex_count;++j)b[1].str(j==0?"Data\\Textures\\LOD\\Proof.DDS":j==7?"textures/lod/gloss.dds":"");
    b[2].u32(3);b[9].u32(10);for(int i=0;i<6;++i){b[3].f(float(i));b[10].f(float(i));}
    av(b[4],1,10,2);b[4].u32(1);b[4].u32(0);b[4].u32(2);b[4].u32(1);
    net(b[5],1);b[5].u16(k.flags);b[5].b8(128);
    auto& sh=b[6];sh.u32(0);net(sh,1);sh.u32(0x80400001);sh.u32(5);sh.f(0);sh.f(0);sh.f(1);sh.f(1);sh.u32(1);sh.b.resize(sh.b.size()+96);
    av(b[7],0,100);b[7].u32(2);b[7].u32(11);b[7].u32(4);
    av(b[11],1,50);b[11].u32(1);b[11].u32(8);b[11].u32(9);b[11].u32(1);
    Wire n;n.raw("Gamebryo File Format, Version 20.2.0.7\n");n.u32(0x14020007);n.b8(1);n.u32(12);n.u32(uint32_t(b.size()));n.u32(k.bs);for(int j=0;j<4;++j)n.b8(0);
    n.u16(9);for(auto name:{"NiNode","BSMultiBoundNode","BSSubIndexTriShape","BSLightingShaderProperty","NiAlphaProperty","BSShaderTextureSet","BSMultiBound","BSMultiBoundAABB","NiIntegerExtraData"})n.str(name);
    for(uint16_t t:{2,5,6,7,1,4,3,0,2,6,7,1})n.u16(t);
    if(k.extra_count){n.u16(k.extra_wrong_type?4:8);b[12].u32(k.extra_name);b[12].u32(k.extra_value);b[12].b.resize(k.extra_size);}
    for(auto& x:b)n.u32(uint32_t(x.b.size()));n.u32(5);n.u32(32);for(auto s:{"test-root","","test-geometry","ToggleRefID","OtherExtra"})n.str(s);n.u32(0);
    for(auto& x:b)n.b.insert(n.b.end(),x.b.begin(),x.b.end());n.u32(1);n.u32(7);return n;
}
struct Memory final : ResourceProvider {
    std::shared_ptr<FileData> input=std::make_shared<FileData>();std::vector<std::string> reads;
    explicit Memory(Knobs k={}){input->bytes=fixture(k).b;input->source={"meshes/terrain/fixture/objects/variant.bto",{},input->bytes.size(),sha256(input->bytes)};}
    std::shared_ptr<const FileData> read(std::string_view s)override{reads.emplace_back(s);return input;}
    std::string scope()const override{return "synthetic";}
};
void check(bool v,const char* why){if(!v)throw std::runtime_error(why);}
template<class F> void rejects(std::string_view code,F call){try{call();}catch(const Error& e){if(e.code()==code)return;throw;}throw std::runtime_error("expected typed refusal");}
void tests(){
    Memory p;auto q=load_fo4_object_lod(p,p.input->source.logical_path);
    check(q.root_block==7&&q.block_count==12&&q.parts.size()==2&&q.parts[0].block_index==8&&q.parts[1].block_index==0,"traverse actual root order, not fixed ids");
    check(p.reads.size()==1,"only physical mesh asset read");
    const auto& a=q.parts[1];check(a.ancestors==std::array<uint32_t,2>{7,4}&&a.source_world.m[7]==112.f&&a.source_world.m[0]==8.f,"source compound transforms");
    check(a.indices==std::vector<uint32_t>{0,2,1}&&a.vertices[1].position.x==1.f&&a.vertices[1].position.z==-1.f&&a.vertices[1].uv.y==.25f,"leave winding, unknown half word and stored UV unchanged");
    check(a.segments.size()==2&&a.segments.front().primitive_count==1&&a.raw_segment_counter==2,"qualified segments cover index span");
    check(a.texture_set_ref==1&&a.texture_slots[0]=="Data\\Textures\\LOD\\Proof.DDS"&&a.texture_keys[0]=="textures/lod/proof.dds"&&a.texture_keys[7]=="textures/lod/gloss.dds","actual ten-slot binding");
    check(!q.parts.front().alpha&&a.alpha&&(a.alpha->flags==4844&&a.alpha->threshold==128&&a.alpha->block_index==5),"alpha owned by actual shape only");
    auto j=fo4_object_lod_to_json(q);check(j["schema"]==Json("bgs-scene-fo4-object-lod/v1"),"wire schema");
    const auto text=j.dump();check(text.find("\"test_name\":\"GREATER\"")!=std::string::npos&&text.find("\"blend_enabled\":false")!=std::string::npos,"decode comparison and blend from flags");
    Memory ge(Knobs{.flags=6892});auto counter=fo4_object_lod_to_json(load_fo4_object_lod(ge,ge.input->source.logical_path)).dump();
    check(counter.find("\"test_name\":\"GEQUAL\"")!=std::string::npos,"different authored comparator must not be fixed to GREATER");
    for(auto k:{Knobs{.bs=100},Knobs{.descriptor_low=0x203},Knobs{.first_start=3},Knobs{.subsegments=1},Knobs{.effect=6},Knobs{.shader=999},Knobs{.tex_count=9},Knobs{.bad_index=4}}){
        Memory u(k);auto code=k.bs==100?"unsupported_format":k.first_start||k.shader==999||k.bad_index==4?"malformed_input":"unsupported_feature";
        rejects(code,[&]{load_fo4_object_lod(u,u.input->source.logical_path);});
    }
    rejects("unsupported_format",[&]{load_fo4_terrain_land(p,p.input->source.logical_path);});
    rejects("unsupported_format",[&]{load_fo4_asset(p,p.input->source.logical_path);});
    // xLODGen's object LOD descriptor adds one authored vertex-colour lane. The
    // shared lanes keep their offsets, the colour lane is dropped (no consumer in
    // this projection) and recorded per shape instead of costing the whole tile.
    Memory color(Knobs{.descriptor_low=0x05430206,.descriptor_high=0x0003b000,.vertex_color=true});
    auto c=load_fo4_object_lod(color,color.input->source.logical_path);
    check(c.parts.size()==2&&c.ignored_vertex_colors==std::vector<uint32_t>({8,0}),"record every colour-lane shape");
    check(c.parts[0].vertices.size()==3&&c.parts[0].vertices[1].position.x==1.f&&c.parts[0].vertices[1].uv.y==.25f&&c.parts[0].indices==std::vector<uint32_t>{0,2,1},
        "shared XYZ/UV lanes keep their offsets next to the colour lane");
    check(c.parts[0].vertices[0].position.z==-1.f&&c.parts[0].indices.size()==3,"geometry counts unaffected by the extra lane");
    auto cj=fo4_object_lod_to_json(c);const auto ctext=cj.dump();
    check(ctext.find("\"ignored_vertex_colors\":[8,0]")!=std::string::npos,"wire colour-lane degradation list");
    check(ctext.find("colour lanes are dropped")!=std::string::npos,"scope states the dropped lane");
    // Only the two authored layouts are qualified: an unknown lane is refused, and
    // the colour stride must really be present in the vertex stream.
    for(auto k:{Knobs{.descriptor_high=0x0003b000},Knobs{.descriptor_low=0x05430206}}){
        Memory u(k);rejects("unsupported_feature",[&]{load_fo4_object_lod(u,u.input->source.logical_path);});
    }
    Memory short_lane(Knobs{.descriptor_low=0x05430206,.descriptor_high=0x0003b000});
    rejects("malformed_input",[&]{load_fo4_object_lod(short_lane,short_lane.input->source.logical_path);});
}
void partial_tests(){
    Memory plain;auto full=load_fo4_object_lod_partial(plain,plain.input->source.logical_path);
    check(full.parts.size()==2&&full.omitted_parts.empty()&&fo4_object_lod_partial_to_json(full)["complete"]==Json(true),"ordinary asset unchanged under explicit partial mode");
    Memory p(Knobs{.extra_count=1});
    rejects("unsupported_feature",[&]{load_fo4_object_lod(p,p.input->source.logical_path);});
    auto q=load_fo4_object_lod_partial(p,p.input->source.logical_path);
    check(q.parts.size()==1&&q.parts[0].block_index==8&&q.parts[0].indices==full.parts[0].indices&&q.omitted_parts.size()==1,"retain only the unconditional part by actual ref");
    const auto& o=q.omitted_parts.front();
    check(o.block_index==0&&o.ancestors==std::array<uint32_t,2>{7,4}&&o.vertex_count==3&&o.triangle_count==1&&o.toggle_ref.block_index==12,"isolated part provenance/counts");
    check(o.toggle_ref.value_u32==0x01234567&&o.toggle_ref.raw_hex=="0300000067452301","exact little endian attachment payload");
    auto j=fo4_object_lod_partial_to_json(q);
    check(j["schema"]==Json("bgs-scene-fo4-object-lod-partial/v1")&&j["complete"]==Json(false),"partial-only schema");
    auto d=j["denominator"];check(d["all_shapes"]==Json(2ul)&&d["skipped_mesh_streams"]==Json(1ul)&&d["supported_mesh_streams"]==Json(1ul),"correct shape denominator");
    rejects("unsupported_feature",[&]{fo4_object_lod_to_json(q);});
    for(auto k:{Knobs{.extra_count=2},Knobs{.extra_count=1,.extra_ref=99},Knobs{.extra_count=1,.extra_name=4},Knobs{.extra_count=1,.extra_wrong_type=true},
                 Knobs{.extra_count=1,.held_bad_index=true},Knobs{.extra_count=1,.extra_size=7},Knobs{.extra_count=1,.extra_size=9}}) {
        Memory m(k);const auto code=k.extra_ref==99||k.held_bad_index||k.extra_size<8?"malformed_input":"unsupported_feature";
        rejects(code,[&]{load_fo4_object_lod_partial(m,m.input->source.logical_path);});
    }
    Memory all(Knobs{.extra_count=1,.hold_all=true});auto held=load_fo4_object_lod_partial(all,all.input->source.logical_path);
    check(held.parts.empty()&&held.omitted_parts.size()==2&&held.omitted_parts[0].toggle_ref.block_index==held.omitted_parts[1].toggle_ref.block_index,"all-held metadata and shared actual attachment");
}
}
int main(){try{tests();partial_tests();std::cout<<"FO4 strict and explicit partial object contracts passed\n";return 0;}catch(const Error& e){std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<'\n';return 1;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
