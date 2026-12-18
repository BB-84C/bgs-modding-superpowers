// Real generated wire -> real mesh.cpp. No assembler/parser doubles or files.
// The existing separate-TU allocation observer records heap requests; it is
// deliberately NOT linked into the typed retention/assembler test executable.
#include "bgs_scene/lit_export_view.hpp"
#include "../instances/allocation_probe.hpp"
#include <bit>
#include <iostream>
#include <type_traits>

using namespace bgs::scene;
static_assert(std::is_same_v<decltype(&read_starfield_surface_mesh),StarfieldShadingMesh(*)(const FileData&)>);
static_assert(std::is_same_v<decltype(&read_starfield_surface_mesh_admitted),
    StarfieldShadingMesh(*)(const FileData&,const StarfieldSurfaceMeshAdmission&)>);
namespace {
unsigned checks{};
void check(bool ok,const char* why) {++checks;if(!ok)throw std::runtime_error(why);}
uint32_t packed(uint32_t x,uint32_t y,uint32_t z,uint32_t w) {return x|(y<<10)|(z<<20)|(w<<30);}
FileData wire(uint32_t count,uint32_t lod_indices,uint32_t uv2_count,uint32_t color_count,bool skin=false) {
    FileData f;
    const auto u16=[&](uint16_t v){f.bytes.push_back(uint8_t(v));f.bytes.push_back(uint8_t(v>>8));};
    const auto u32=[&](uint32_t v){u16(uint16_t(v));u16(uint16_t(v>>16));};
    u32(2);u32(3);u16(0);u16(1);u16(2);
    u32(std::bit_cast<uint32_t>(1.f));u32(skin?1:0);u32(count);
    for(uint32_t k=0;k<count;++k){u16(k==1?32767:0);u16(k==2?32767:0);u16(0);}
    u32(count);for(uint32_t k=0;k<count;++k){u16(0);u16(0);}
    u32(uv2_count);for(uint32_t k=0;k<uv2_count;++k){u16(0x3400);u16(0x3a00);} // .25, .75
    u32(color_count);for(uint32_t k=0;k<color_count;++k)u32(0x7fc95311); // wire B17/G83/R201/A127
    u32(count);for(uint32_t k=0;k<count;++k)u32(packed(511,512,1023,0));
    u32(count);for(uint32_t k=0;k<count;++k)u32(packed(1023,511,512,3));
    u32(skin?count:0);if(skin)for(uint32_t k=0;k<count;++k){u16(0);u16(65535);}
    u32(1);u32(lod_indices);
    for(uint32_t k=0;k<lod_indices;++k)u16(uint16_t(k%3));
    u32(0);u32(0);
    f.source={"geometries/generated-admission.mesh",{},f.bytes.size(),sha256(f.bytes)};
    return f;
}
constexpr size_t large_allocation=32768;
bool large_request(const allocation_probe::Capture& c) {
    for(size_t k=0;k<c.count;++k)if(c.requests[k].bytes>=large_allocation)return true;
    return false;
}
void predecode(const allocation_probe::Capture& c) {
    check(!c.overflow,"raw-section allocation observation must not be truncated");
    check(!large_request(c),"decoded geometry/LOD/per-element metadata allocated before raw admission");
}
LitExportLoadPolicy policy() {return {1ULL<<30,1024,1024,1024,1ULL<<30};}
uint64_t estimate(uint64_t input,uint64_t geometry,uint64_t source,const LitExportLoadPolicy& p) {
    return input+4*geometry+2*source+p.decode_scratch_reserve_bytes+2*p.manifest_reserve_bytes+p.working_set_headroom_bytes;
}
// This invokes the exact production count/budget admission helper. The observer
// remains active through a rejection, so moving the callback after decode fails
// the same assertion even when the final Error/code still looks correct.
void rejects_before_decode(const FileData& file,uint32_t nif_vertices,uint32_t nif_indices,
    LitObjectLimits limits,LitExportLoadPolicy p,uint64_t other_pending,std::string_view expected) {
    LitExportLoadStats stats;detail::LitExportBudgetState b{p,stats};
    b.source(file);b.unique_input_bytes=file.bytes.size();b.committed_geometry_bytes=17;
    b.pending_geometry_bytes=other_pending;
    unsigned calls=0;bool rejected=false;
    const StarfieldSurfaceMeshAdmission admission=[&](const StarfieldSurfaceMeshCounts& actual) {
        ++calls;detail::admit_export_mesh_counts(actual,nif_vertices,nif_indices,limits,b);
    };
    allocation_probe::begin();
    try {(void)read_starfield_surface_mesh_admitted(file,admission);}
    catch(const Error& e) {
        const auto captured=allocation_probe::end();
        check(e.code()==expected,"wrong predecode admission rejection");predecode(captured);rejected=true;
    }catch(...) {(void)allocation_probe::end();throw;}
    (void)allocation_probe::end();
    check(rejected&&calls==1,"raw admission must be invoked exactly once and reject");
}
void allocation_controls() {
    constexpr uint32_t n=4096;const auto f=wire(n,60000,n,n);
    // Independent observer calibration uses real vector storage with escaped
    // contents in a non-LTCG TU, not a compiler-elidable unused allocation.
    std::vector<Vertex> vertices(n);
    allocation_probe::begin();const auto copied=allocation_probe::reference_copy(vertices);
    const auto calibration=allocation_probe::end();
    check(copied.size()==n&&large_request(calibration),"allocation observer failed its vertex-copy positive control");

    // Counterfactual: the old no-callback path decodes this actual large mesh;
    // an expected-small NIF is not known to that API, so mismatch detection later
    // in the assembler would already have paid decoded allocations.
    allocation_probe::begin();const auto old=read_starfield_surface_mesh(f);
    const auto decoded=allocation_probe::end();
    check(old.mesh.vertices.size()==n&&large_request(decoded),"legacy counterfactual must actually decode large source arrays");
    check(old.surface_streams.rgba8.back()==std::array<uint8_t,4>{201,83,17,127},"real wire RGBA conversion lost");
    check(old.surface_streams.uv2.back().x==.25f&&old.surface_streams.uv2.back().y==.75f,"real wire UV2 conversion lost");

    // NIF says 3 vertices, the real valid mesh says 4096. The 60000-word LOD
    // also detects a callback incorrectly placed after the old early LOD copy.
    rejects_before_decode(f,3,3,{},policy(),192,"geometry_count_mismatch");
    rejects_before_decode(f,n,6,{},policy(),192,"geometry_count_mismatch");
    const uint64_t payload=uint64_t(n)*60+12;
    LitObjectLimits object;object.max_geometry_bytes=payload-1;
    rejects_before_decode(f,n,3,object,policy(),192,"resource_limit");

    // Full request-state charge includes a committed earlier asset plus other
    // pending source surfaces; admission must not reset it to this mesh alone.
    auto p=policy();const auto pending=payload+192;
    p.max_working_set_estimate_bytes=estimate(f.bytes.size(),17+pending,f.bytes.size(),p)-1;
    rejects_before_decode(f,n,3,{},p,pending,"resource_limit");
    ++p.max_working_set_estimate_bytes;
    LitExportLoadStats stats;detail::LitExportBudgetState b{p,stats};
    b.source(f);b.unique_input_bytes=f.bytes.size();b.committed_geometry_bytes=17;b.pending_geometry_bytes=pending;
    allocation_probe::Capture before;unsigned calls=0;
    const StarfieldSurfaceMeshAdmission admit=[&](const StarfieldSurfaceMeshCounts& actual) {
        before=allocation_probe::end();++calls;
        check(actual.vertex_count==n&&actual.index_count==3&&actual.uv1_count==n&&actual.uv2_count==n&&
            actual.color_count==n&&actual.normal_count==n&&actual.tangent_count==n,"callback counts must be actual raw sections");
        detail::admit_export_mesh_counts(actual,n,3,{},b);
        allocation_probe::begin();
    };
    allocation_probe::begin();const auto accepted=read_starfield_surface_mesh_admitted(f,admit);
    const auto after=allocation_probe::end();
    predecode(before);
    check(calls==1&&large_request(after)&&accepted.mesh.vertices.size()==n,"decoded allocation must follow successful admission");
    check(b.pending_geometry_bytes==pending&&stats.working_set_estimate_peak_bytes==p.max_working_set_estimate_bytes,
        "effective exact working-set boundary and other pending surfaces preserved");
}
void legacy_and_malformed_controls() {
    const auto f=wire(3,9,3,3);const auto bytes=f.bytes;
    const auto old=read_starfield_surface_mesh(f);
    StarfieldSurfaceMeshCounts observed;unsigned calls=0;
    const auto admitted=read_starfield_surface_mesh_admitted(f,[&](const auto& c){observed=c;++calls;});
    const auto empty=read_starfield_surface_mesh_admitted(f,{});
    check(calls==1&&observed.vertex_count==3&&observed.index_count==3,"one same-pass raw admission");
    check(starfield_mesh_to_json(old.mesh)==starfield_mesh_to_json(admitted.mesh)&&
        starfield_mesh_to_json(old.mesh)==starfield_mesh_to_json(empty.mesh),"legacy/empty/successful callback mesh data and metadata differ");
    auto metadata=old.mesh.metadata;
    // Explicit Json row avoids same-type vector list initialization copying the
    // inner Array into the outer Array and losing the LOD nesting level.
    const Json expected_lods=Json(Json::Array{Json(Json::Array{0u,1u,2u,0u,1u,2u,0u,1u,2u})});
    const bool lods_equal=metadata["lods"]==expected_lods;
    if(!lods_equal) {
        std::cerr<<"LOD diagnostic actual="<<metadata["lods"].dump()<<'\n';
        std::cerr<<"LOD diagnostic expected="<<expected_lods.dump()<<'\n';
        // Diagnostic only: explicitly build one row through push_back, exposing
        // the row/item counts and nesting independently of nested list syntax.
        const std::array<uint16_t,9> row_values{0,1,2,0,1,2,0,1,2};
        Json::Array manual_rows;
        Json::Array manual_row;
        for(size_t i=0;i<row_values.size();++i) {
            std::cerr<<"LOD diagnostic manual row=0 item="<<i<<" u16="<<row_values[i]<<'\n';
            manual_row.push_back(Json(row_values[i]));
        }
        std::cerr<<"LOD diagnostic manual row=0 item_count="<<manual_row.size()<<'\n';
        manual_rows.push_back(Json(std::move(manual_row)));
        std::cerr<<"LOD diagnostic manual row_count="<<manual_rows.size()<<'\n';
        std::cerr<<"LOD diagnostic manual rows="<<Json(std::move(manual_rows)).dump()<<'\n';
    }
    check(lods_equal,
        "deferred LOD decode must preserve every original u16 and its order");
    check(old.evidence==admitted.evidence&&old.frames.size()==admitted.frames.size()&&old.surface_streams.rgba8==admitted.surface_streams.rgba8,
        "callback must not rewrite shading or retained raw colors");
    for(size_t k=0;k<old.frames.size();++k) {
        const auto a=old.frames[k],b=admitted.frames[k];
        check(a.normal.x==b.normal.x&&a.normal.y==b.normal.y&&a.normal.z==b.normal.z&&
            a.tangent.x==b.tangent.x&&a.tangent.y==b.tangent.y&&a.tangent.z==b.tangent.z&&a.handedness==b.handedness,
            "successful callback changed shading frames");
        check(old.surface_streams.uv2[k].x==admitted.surface_streams.uv2[k].x&&old.surface_streams.uv2[k].y==admitted.surface_streams.uv2[k].y,
            "successful callback changed raw UV2");
    }
    check(f.bytes==bytes,"parser admission mutated input bytes");
    const auto partial=wire(3,9,1,1);
    check(read_starfield_surface_mesh(partial).mesh.uv2_count==1&&read_starfield_surface_mesh_admitted(partial,{}).mesh.color_count==1,
        "absent callback must retain legacy partial attribute support");
    rejects_before_decode(partial,3,3,{},policy(),192,"invalid_lit_binding");
    for(bool tail:{false,true}) {
        auto bad=f;if(tail)bad.bytes.push_back(0);else bad.bytes.pop_back();calls=0;
        bool rejected=false;
        try {(void)read_starfield_surface_mesh_admitted(bad,[&](const auto&){++calls;});}
        catch(const Error& e){check(e.code()=="malformed_input","raw structure error changed");rejected=true;}
        check(rejected&&calls==0,"admission must follow complete raw structure and EOF validation");
    }
}
}
int main() {
    try {
        const auto f=wire(3,3,0,0,true); Mat4 bone;bone.m[3]=5;
        const auto raw=read_starfield_bind_pose_mesh(f,{},{}),bound=read_starfield_bind_pose_mesh(f,{},std::span(&bone,1));
        check(!raw.bind_pose_applied&&bound.bind_pose_applied&&raw.mesh.vertices[1].position.x==1&&bound.mesh.vertices[1].position.x==6,
            "bind-pose receipt agrees with the weighted vertices; unresolved rig preserves source");
        bool strict=false;try{(void)read_starfield_surface_mesh(f);}catch(const Error& e){strict=e.code()=="unsupported_weights";}
        check(strict,"legacy static API still rejects skinned meshes");
        allocation_controls();legacy_and_malformed_controls();std::cout<<"PASS "<<checks<<" real-wire export mesh admission controls\n";return 0;}
    catch(const std::exception& e){(void)allocation_probe::end();std::cerr<<"FAIL export mesh admission: "<<e.what()<<'\n';return 1;}
}
