// In-memory generated wires only. No renderer, native fixture files or IO.
#include "bgs_scene/lit_asset.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>

using namespace bgs::scene;
namespace {
size_t checks{};
void check(bool value,const char* message) { ++checks; if(!value)throw std::runtime_error(message); }
template<class F> void rejects(std::string_view code,F action) {
    try { action(); } catch(const Error& e) { check(e.code()==code,"wrong typed mesh error"); return; }
    throw std::runtime_error("expected mesh rejection");
}
uint32_t packed(uint32_t x,uint32_t y,uint32_t z,uint32_t w) { return x|(y<<10)|(z<<20)|(w<<30); }
struct Spec {
    uint32_t version{2},weights{};
    std::vector<uint16_t> indices{0,1,2,0,0,1};
    std::vector<uint32_t> normals{packed(511,512,0,0),packed(512,511,0,1),packed(511,511,0,2)};
    std::vector<uint32_t> tangents{packed(1023,511,512,0),packed(1023,512,511,3),packed(1023,511,511,3)};
    uint32_t uv2_count{},color_count{};
    std::optional<uint32_t> normal_count,tangent_count;
};
FileData wire(const Spec& s={}) {
    FileData f;
    auto u16=[&](uint16_t v) { f.bytes.push_back(uint8_t(v));f.bytes.push_back(uint8_t(v>>8)); };
    auto u32=[&](uint32_t v) { u16(uint16_t(v));u16(uint16_t(v>>16)); };
    u32(s.version);u32(uint32_t(s.indices.size()));for(auto v:s.indices)u16(v);
    u32(std::bit_cast<uint32_t>(1.0f));u32(s.weights);u32(3);
    for(auto p:std::array<std::array<uint16_t,3>,3>{{{0,0,0},{32767,0,0},{0,32767,0}}})for(auto v:p)u16(v);
    u32(3);for(int i=0;i<3;++i){u16(0x3800);u16(0x8000);}
    u32(s.uv2_count);for(uint32_t i=0;i<s.uv2_count;++i)u32(0);
    u32(s.color_count);for(uint32_t i=0;i<s.color_count;++i)u32(0xff112233);
    u32(s.normal_count.value_or(uint32_t(s.normals.size())));for(auto v:s.normals)u32(v);
    u32(s.tangent_count.value_or(uint32_t(s.tangents.size())));for(auto v:s.tangents)u32(v);
    u32(0);u32(0);u32(0);u32(0); // weights, LODs, meshlets, culls
    f.source={"generated/shading.mesh",{},f.bytes.size(),sha256(f.bytes)};
    return f;
}
float unpack(uint32_t value) { return float(double(value)/511.5-1.0); }
void positive() {
    const auto f=wire();const auto before=f.bytes;
    const auto old=read_starfield_mesh(f);const auto shaded=read_starfield_shading_mesh(f);
    check(starfield_mesh_to_json(old)==starfield_mesh_to_json(shaded.mesh),"legacy metadata and order unchanged");
    check(shaded.frames.size()==old.vertices.size(),"one frame per vertex");
    check(shaded.frames[0].handedness==-1&&shaded.frames[1].handedness==1,"both tangent signs");
    check(shaded.frames[0].normal.x==unpack(511)&&shaded.frames[0].normal.y==unpack(512)&&
          shaded.frames[0].normal.z==-1,"raw packed normal projection, not normalized or face-averaged");
    check(shaded.frames[0].tangent.x==1&&shaded.frames[0].tangent.y==unpack(511),"raw tangent XYZ");
    check(shaded.mesh.indices==std::vector<uint32_t>({0,1,2,0,0,1}),"opposing normal and degenerates never flip indices");
    check(std::signbit(shaded.mesh.vertices[0].uv.y),"negative-zero UV preserved");
    for(uint32_t w=0;w<4;++w) {
        Spec s;for(auto& n:s.normals)n=(n&0x3fffffff)|(w<<30);
        const auto result=read_starfield_shading_mesh(wire(s));
        check(result.frames[0].handedness==-1&&result.frames[1].handedness==1,"normal W is not handedness");
        check(result.mesh.metadata==read_starfield_mesh(wire(s)).metadata,"normal W raw facts retained");
    }
    Spec active;active.uv2_count=2;active.color_count=1;
    const auto extra=read_starfield_shading_mesh(wire(active));
    check(extra.mesh.uv2_count==2&&extra.mesh.color_count==1,"typed active attribute counts retained, no new material policy");
    // 10-bit UNORM remapped by u/511.5-1 has no exactly-zero component.
    // The closest encodable vector is nonzero and must not be rejected as zero.
    Spec central;for(auto& n:central.normals)n=packed(511,512,511,0);
    check(read_starfield_shading_mesh(wire(central)).frames[0].normal.x==unpack(511),"nearest-zero lattice vector is valid");
    check(f.bytes==before&&shaded.mesh.source.sha256==f.source.sha256,"source identity and bytes retained");
}
void negative() {
    for(size_t count:{size_t(0),size_t(2),size_t(4)})for(bool normal:{false,true}) {
        Spec s;(normal?s.normals:s.tangents).resize(count,packed(1023,511,512,3));
        const auto f=wire(s);const auto old=read_starfield_mesh(f);
        rejects("unsupported_shading_frame",[&]{read_starfield_shading_mesh(f);});
        check(read_starfield_mesh(f).metadata==old.metadata,"legacy partial/extra frames still accepted unchanged");
    }
    for(uint32_t w:{1u,2u}) {
        Spec s;s.tangents[1]=(s.tangents[1]&0x3fffffff)|(w<<30);const auto f=wire(s);
        check(read_starfield_mesh(f).vertices.size()==3,"legacy unknown tangent W accepted");
        rejects("unsupported_shading_frame",[&]{read_starfield_shading_mesh(f);});
    }
    const auto complete=wire();
    for(size_t n=0;n<complete.bytes.size();++n) {
        auto f=complete;f.bytes.resize(n);
        rejects("malformed_input",[&]{read_starfield_shading_mesh(f);});
        rejects("malformed_input",[&]{read_starfield_mesh(f);});
    }
    auto tail=complete;tail.bytes.push_back(0);rejects("malformed_input",[&]{read_starfield_shading_mesh(tail);});
    Spec bad;bad.version=3;rejects("unsupported_version",[&]{read_starfield_shading_mesh(wire(bad));});
    bad=Spec{};bad.weights=1;rejects("unsupported_weights",[&]{read_starfield_shading_mesh(wire(bad));});
    bad=Spec{};bad.indices[0]=3;rejects("index_out_of_range",[&]{read_starfield_shading_mesh(wire(bad));});
    for(bool normal:{false,true}) {
        bad=Spec{};(normal?bad.normal_count:bad.tangent_count)=4'000'001;
        rejects("resource_limit",[&]{read_starfield_shading_mesh(wire(bad));});
        rejects("resource_limit",[&]{read_starfield_mesh(wire(bad));});
    }
}
}
int main() {
    try { positive();negative();std::cout<<"shading mesh checks: "<<checks<<'\n';return 0; }
    catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
