// Synthetic, pure-memory wiring acceptance using the real binding/mesh/DDS
// readers. These are not real-game coverage or renderer/pixel acceptance.
#include "bgs_scene/diagnostic_scene.hpp"
#include "bgs_scene/instances.hpp"
#include "bgs_scene/starfield_mesh.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>

using namespace bgs::scene;
namespace {
size_t checks{};
void check(bool value, std::string_view text) {
    ++checks;
    if (!value) throw std::runtime_error(std::string(text));
}
template<class F> Error rejects(std::string_view code, F action) {
    try { action(); }
    catch (const Error& e) {
        check(e.code()==code, "wrong rejection code: "+e.code());
        return e;
    }
    throw std::runtime_error("missing rejection: "+std::string(code));
}
struct Wire {
    std::vector<uint8_t> b;
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(uint8_t(v)); u8(uint8_t(v>>8)); }
    void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v>>16)); }
    void f32(float v) { u32(std::bit_cast<uint32_t>(v)); }
    void raw(std::string_view s) { b.insert(b.end(),s.begin(),s.end()); }
    void text(std::string_view s) { u32(uint32_t(s.size())); raw(s); }
    void append(const Wire& v) { b.insert(b.end(),v.b.begin(),v.b.end()); }
};
struct GeometrySpec {
    std::string name{"body"}, mesh{"shared"};
    uint32_t vertices{3}, indices{3}, flags{0xE}, skin{starfield_graph_no_ref};
    bool present{true};
};
void transform(Wire& w, float tx=0) {
    for (float f:std::array<float,13>{tx,0,0, 1,0,0,0,1,0,0,0,1,1}) w.f32(f);
}
// Frozen BS173 wire fixture: explicit root, all ordinary children retained.
// Optional BSX callback removes EditorMarker children, including their bad tail.
std::vector<uint8_t> nif(const std::vector<GeometrySpec>& specs, float root_x=2,
                         bool removal=false) {
    const uint32_t none=starfield_graph_no_ref;
    std::vector<std::string> strings{"root"};
    for (const auto& g:specs) strings.push_back(g.name);
    if (removal) strings.push_back("BSX");
    std::vector<Wire> blocks;
    Wire root; root.u32(0); root.u32(removal?1:0);
    if (removal) root.u32(uint32_t(specs.size()+1));
    root.u32(none); root.u32(0xE); transform(root,root_x); root.u32(none);
    root.u32(uint32_t(specs.size()));
    for (size_t i=0;i<specs.size();++i) root.u32(uint32_t(i+1));
    blocks.push_back(root);
    for (size_t i=0;i<specs.size();++i) {
        const auto& g=specs[i]; Wire body;
        body.u32(uint32_t(i+1)); body.u32(0); body.u32(none);
        body.u32(g.flags); transform(body,1); body.u32(none);
        for (float f:std::array<float,10>{0,0,0,1,0,0,0,1,1,1}) body.f32(f);
        body.u32(g.skin); body.u32(none); body.u32(none);
        body.u8(g.present?1:0);
        if (g.present) { body.u32(g.indices); body.u32(g.vertices); body.u32(64); body.text(g.mesh); }
        body.u8(0); body.u8(0); body.u8(0);
        blocks.push_back(body);
    }
    if (removal) { Wire extra; extra.u32(uint32_t(strings.size()-1)); extra.u32(0x20); blocks.push_back(extra); }
    Wire w; w.raw("Gamebryo File Format, Version 20.2.0.7\n");
    w.u32(0x14020007); w.u8(1); w.u32(12); w.u32(uint32_t(blocks.size())); w.u32(173);
    w.u8(0); w.u32(3); w.u8(0); w.u8(0);
    w.u16(removal?3:2); w.text("NiNode"); w.text("BSGeometry");
    if (removal) w.text("NiIntegerExtraData");
    w.u16(0); for (size_t i=0;i<specs.size();++i) w.u16(1); if (removal) w.u16(2);
    for (const auto& b:blocks) w.u32(uint32_t(b.b.size()));
    w.u32(uint32_t(strings.size())); uint32_t max=0;
    for (const auto& s:strings) max=std::max(max,uint32_t(s.size()));
    w.u32(max); for (const auto& s:strings) w.text(s);
    w.u32(0); for (const auto& b:blocks) w.append(b);
    w.u32(1); w.u32(0); return w.b;
}
std::vector<uint8_t> mesh(bool bad_uv=false) {
    Wire w; w.u32(2); w.u32(3); w.u16(0); w.u16(1); w.u16(2);
    w.f32(1); w.u32(0); w.u32(3);
    for (auto q:std::array<uint16_t,9>{0,0,0,32767,0,0,0,32767,0}) w.u16(q);
    w.u32(3); for (int i=0;i<6;++i) w.u16(bad_uv && i==0?0x7c00:0);
    // UV2, color, normal, tangent, weights, LOD, meshlet, cull counts.
    for (int i=0;i<8;++i) w.u32(0);
    return w.b;
}
struct MemoryProvider final:ResourceProvider {
    std::map<std::string,std::shared_ptr<const FileData>> files;
    std::map<std::string,size_t> calls;
    void add(std::string logical, std::vector<uint8_t> bytes) {
        auto file=std::make_shared<FileData>(); file->bytes=std::move(bytes);
        file->source={logical,{},file->bytes.size(),sha256(file->bytes)};
        files.emplace(std::move(logical),std::move(file));
    }
    std::shared_ptr<const FileData> read(std::string_view logical) override {
        ++calls[std::string(logical)];
        auto it=files.find(std::string(logical));
        if (it==files.end()) throw Error("missing_asset","Synthetic provider has no requested input");
        return it->second;
    }
    std::string scope() const override { return "synthetic-memory-only"; }
};
DiagnosticPlacementSpec place(std::string id,std::string model,Mat4 m={}) {
    return {std::move(id),std::move(model),m};
}
void seed(MemoryProvider& p) {
    p.add("meshes/a.nif",nif({{},GeometrySpec{"second"}}));
    p.add("meshes/b.nif",nif({{}},4));
    auto hidden=GeometrySpec{}; hidden.flags|=1;
    p.add("meshes/c.nif",nif({hidden,GeometrySpec{"second"}},6));
    p.add("meshes/empty.nif",nif({}));
    p.add("geometries/shared.mesh",mesh());
}
std::vector<DiagnosticModelSpec> models() {
    return {{"a","meshes/a.nif",0},{"b","meshes/b.nif",0},
            {"c","meshes/c.nif",0},{"empty","meshes/empty.nif",0}};
}
std::vector<DiagnosticPlacementSpec> placements() {
    return {place("pa","a"),place("pb","b"),place("pc","c"),place("pe","empty")};
}
bool full_attribution(const DiagnosticScene& s) {
    if (s.models.size()!=4 || s.placements.size()!=4 || s.surfaces.size()!=5 || s.draw_sources.size()!=5) return false;
    const std::array<uint32_t,5> mi{0,0,1,2,2}, gi{0,1,0,0,1};
    for (size_t i=0;i<5;++i) {
        const auto& d=s.draw_sources[i];
        if (d.model_index!=mi[i] || d.placement_index!=mi[i] || d.source_geometry_index!=gi[i]) return false;
        const auto& source=s.models[d.model_index];
        if (source.spec.id!=std::string(1,char('a'+mi[i])) || source.mesh_sources.size()!=source.binding->geometries.size()) return false;
        if (s.surfaces[i].block_index!=gi[i]+1 || s.surfaces[i].vertices.size()!=3 || s.surfaces[i].indices!=std::vector<uint32_t>{0,1,2}) return false;
    }
    return s.models[3].binding->geometries.empty();
}
std::map<std::string,std::array<uint8_t,4>> palette(const DiagnosticScene& s) {
    std::map<std::string,std::array<uint8_t,4>> out;
    for (const auto& d:s.draw_sources) {
        const auto& m=s.models[d.model_index]; const auto& g=m.binding->geometries[d.source_geometry_index];
        out[m.binding->source.sha256+":"+std::to_string(m.spec.root_block)+":"+std::to_string(g.block)] = s.generated_textures[d.texture_index].rgba;
    }
    return out;
}
void composition() {
    MemoryProvider p; seed(p); auto m=models(); auto ps=placements();
    const auto before=p.files.at("meshes/a.nif")->bytes;
    auto s=load_starfield_diagnostic_scene(p,m,ps);
    check(full_attribution(s),"all geometry/models/empty source and cross-NIF block IDs");
    check(s.mesh_decodes==1 && s.provider_reads==5 && p.calls.size()==5,"request-local read and decode caches");
    for (const auto& [name,n]:p.calls) check(n==1,"one read per normalized provider input");
    check(s.required_files.size()==5 && s.upload_bytes==5*(3*sizeof(Vertex)+3*sizeof(uint32_t)+4),"whole scene uploads and only actual inputs");
    check(s.preview_bounds.valid && s.preview_bounds.min.x==3 && s.preview_bounds.max.x==8,"bounds over all transformed vertices");
    check(before==p.files.at("meshes/a.nif")->bytes,"original bytes unchanged");
    for (const auto& surface:s.surfaces) {
        check(surface.material.source.physical_path.empty() && surface.material.source.logical_path.empty(),"no synthetic physical material source");
        check(surface.material.two_sided && surface.material.z_test && surface.material.z_write && !surface.material.alpha_blend && !surface.material.alpha_test,"diagnostic render state");
    }
    for (const auto& t:s.generated_textures) {
        check(t.rgba[3]==255 && t.texture && t.texture->file,"opaque owned DDS");
        const auto& d=*t.texture;
        check(d.format==TextureFormat::Rgba8 && d.width==1 && d.height==1 && d.header_bytes==128 && d.mips.size()==1,"real DDS decode");
        check(d.file->bytes.size()==132 && d.mips[0].offset==128 && d.mips[0].size_bytes==4,"valid legacy RGBA8 payload");
        check(std::equal(t.rgba.begin(),t.rgba.end(),d.file->bytes.begin()+128),"DDS texel equals typed RGBA");
        check(d.file->source.physical_path.empty() && d.file->source.logical_path.empty() && d.file->source.sha256==sha256(d.file->bytes),"generated origin not file provenance");
    }
    const auto json=diagnostic_scene_to_json(s).dump();
    check(json.find("geometry-diagnostic-v1")!=std::string::npos && json.find("dds_hex")!=std::string::npos,"custom scene and actual generated bytes serializer");
    std::reverse(m.begin(),m.end()); std::reverse(ps.begin(),ps.end());
    MemoryProvider reorder; seed(reorder);
    check(palette(s)==palette(load_starfield_diagnostic_scene(reorder,m,ps)),"palette independent of model/placement order");

    // Explicit wrong implementations: first-draw-only and lost attribution.
    auto first=s; first.surfaces.resize(1); first.draw_sources.resize(1);
    check(!full_attribution(first),"counterfactual first-draw-only is detected");
    auto owner=s; owner.draw_sources[2].model_index=0;
    check(!full_attribution(owner),"counterfactual cross-NIF block-only attribution is detected");
}
void caching_and_coordinates() {
    MemoryProvider p; seed(p);
    std::vector<DiagnosticModelSpec> m{{"a","Meshes\\A.NIF",0},{"alias","meshes/a.nif",0}};
    auto rotation=make_preview_placement({10,0,0},{0,0,90},1);
    std::vector<DiagnosticPlacementSpec> ps{place("p","a",rotation),place("q","alias")};
    const auto s=load_starfield_diagnostic_scene(p,m,ps);
    check(s.models[0].binding==s.models[1].binding,"binding parsed once per normalized NIF/root");
    check(s.provider_reads==2 && s.mesh_decodes==1 && s.surfaces.size()==4,"alias cache and no implicit instance");
    check(s.surfaces[0].diffuse==s.surfaces[2].diffuse && s.surfaces[1].diffuse==s.surfaces[3].diffuse,
        "one generated texture per color reused across placements/models");
    const auto point=transform_point(s.surfaces[0].world,{0,0,0});
    check(std::abs(point.x-10)<1e-5 && std::abs(point.y-3)<1e-5,"placement * root * local noncommuting order");
    check(s.draw_sources[0].source_transform.m[3]==3,"root occurs once in source transform");
    const auto omitted=transform_point(rotation,{1,0,0});
    const auto duplicate=transform_point(rotation,{5,0,0});
    check(std::abs(omitted.y-point.y)>1 && std::abs(duplicate.y-point.y)>1,"counterfactual omitted/duplicated root is detected");
    MemoryProvider other; seed(other); other.files["geometries/shared.mesh"]=p.files.at("geometries/shared.mesh");
    (void)load_starfield_diagnostic_scene(other,m,ps);
    check(other.calls["geometries/shared.mesh"]==1,"no cross-provider retained cache");
    auto broken=s; broken.draw_sources[0].placement_index=uint32_t(s.placements.size());
    rejects("malformed_input",[&]{(void)diagnostic_scene_to_json(broken);});
    broken=s; broken.models[0].mesh_sources.clear();
    rejects("malformed_input",[&]{(void)diagnostic_scene_to_json(broken);});
}
void failures_and_no_removed_io() {
    MemoryProvider p; seed(p);
    p.add("meshes/bad.nif",nif({{},GeometrySpec{"second","shared",4,3}}));
    std::vector<DiagnosticModelSpec> m{{"bad","meshes/bad.nif",0}};
    std::vector<DiagnosticPlacementSpec> ps{place("p","bad")};
    const auto error=rejects("geometry_count_mismatch",[&]{(void)load_starfield_diagnostic_scene(p,m,ps);});
    const auto c=error.context().dump();
    check(c.find("bad")!=std::string::npos && c.find("geometry_block\":2")!=std::string::npos && c.find("mesh_slot\":0")!=std::string::npos,"failure attribution identifies model/NIF/root/block/slot");
    check(p.calls["geometries/shared.mesh"]==1,"cache hit still checks second declaration");
    // Wrong subset implementation can return the first source successfully; it
    // is rejected by the independent expected complete membership/count check.
    std::vector<DiagnosticModelSpec> subset{{"a","meshes/a.nif",0}};
    std::vector<DiagnosticPlacementSpec> subset_ps{place("pa","a")};
    check(!full_attribution(load_starfield_diagnostic_scene(p,subset,subset_ps)),"counterfactual silently dropping a failing member is detected");

    MemoryProvider removed;
    auto gone=GeometrySpec{"EditorMarker","../never-open",3,3,0x200};
    removed.add("meshes/removed.nif",nif({{},gone},2,true)); removed.add("geometries/shared.mesh",mesh());
    m={{"kept","meshes/removed.nif",0}}; ps={place("p","kept")};
    auto kept=load_starfield_diagnostic_scene(removed,m,ps);
    check(kept.surfaces.size()==1 && removed.calls.size()==2,"removed unsupported tail and dependency never opened");

    MemoryProvider missing; missing.add("meshes/a.nif",nif({{},GeometrySpec{"bad","missing"}}));
    m={{"a","meshes/a.nif",0}}; ps={place("p","a")};
    rejects("missing_asset",[&]{(void)load_starfield_diagnostic_scene(missing,m,ps);});
    MemoryProvider nan; nan.add("meshes/a.nif",nif({{}})); nan.add("geometries/shared.mesh",mesh(true));
    rejects("malformed_input",[&]{(void)load_starfield_diagnostic_scene(nan,m,ps);});
    MemoryProvider unsupported; unsupported.add("meshes/a.nif",nif({{}}));
    auto unknown=mesh(); unknown[0]=9; unsupported.add("geometries/shared.mesh",unknown);
    rejects("unsupported_version",[&]{(void)load_starfield_diagnostic_scene(unsupported,m,ps);});
    MemoryProvider retained; auto inline_geometry=GeometrySpec{}; inline_geometry.flags|=0x200;
    retained.add("meshes/a.nif",nif({{},inline_geometry}));
    const auto inline_error=rejects("unsupported_inline_geometry",[&]{(void)load_starfield_diagnostic_scene(retained,m,ps);});
    const auto inline_context=inline_error.context().dump();
    check(inline_context.find("model_id\":\"a\"")!=std::string::npos &&
          inline_context.find("geometry_block\":2")!=std::string::npos,
          "retained unsupported member fails the whole request with parser attribution");
    check(retained.calls.size()==1,"retained batch failure before mesh/material/texture IO");
    MemoryProvider overflow; seed(overflow);
    auto large=Mat4{}; large.m[0]=large.m[5]=large.m[10]=std::numeric_limits<float>::max();
    ps={place("p","a",large)};
    rejects("malformed_input",[&]{(void)load_starfield_diagnostic_scene(overflow,m,ps);});
    ps={place("p","a")};
    MemoryProvider root; seed(root); m[0].root_block=1;
    try { (void)load_starfield_diagnostic_scene(root,m,ps); throw std::runtime_error("non-footer root accepted"); }
    catch(const Error& e) { check(e.context().dump().find("root_block\":1")!=std::string::npos,"explicit root failure retained"); }
}
void admission_and_budgets() {
    const std::vector<DiagnosticModelSpec> valid_m{{"a","meshes/a.nif",0}};
    const std::vector<DiagnosticPlacementSpec> valid_p{place("p","a")};
    auto no_io=[&](auto m,auto ps) {
        MemoryProvider p;
        try { (void)load_starfield_diagnostic_scene(p,m,ps); throw std::runtime_error("invalid request accepted"); }
        catch(const Error&) { check(p.calls.empty(),"whole request rejected before any provider IO"); }
    };
    no_io(std::vector<DiagnosticModelSpec>{},valid_p); no_io(valid_m,std::vector<DiagnosticPlacementSpec>{});
    auto m=valid_m; auto ps=valid_p;
    m.push_back(m[0]); no_io(m,ps);
    m=valid_m; ps.push_back(ps[0]); no_io(m,ps);
    ps=valid_p; ps[0].model_id="undeclared"; no_io(valid_m,ps);
    ps=valid_p; m=valid_m; m.push_back({"unused","meshes/unused.nif",0}); no_io(m,ps);
    for (const auto& id:std::vector<std::string>{"",std::string(257,'x'),"bad\n",std::string(1,char(0x80))}) {
        m=valid_m; m[0].id=id; ps=valid_p; ps[0].model_id=id; no_io(m,ps);
        m=valid_m; ps=valid_p; ps[0].id=id; no_io(m,ps);
    }
    for (const auto& path:{"textures/a.dds","meshes/../a.nif","/meshes/a.nif","meshes/a.mesh"}) {
        m=valid_m; m[0].logical_nif=path; no_io(m,valid_p);
    }
    for (int kind=0;kind<5;++kind) {
        ps=valid_p;
        if (kind==0) ps[0].transform.m[0]=-1;
        if (kind==1) ps[0].transform.m[0]=0;
        if (kind==2) ps[0].transform.m[12]=1;
        if (kind==3) ps[0].transform.m[3]=std::numeric_limits<float>::infinity();
        if (kind==4) ps[0].transform.m[7]=std::numeric_limits<float>::quiet_NaN();
        no_io(valid_m,ps);
    }
    m.clear(); ps.clear();
    for (size_t i=0;i<=controlled_instance_budget;++i) { auto id=std::to_string(i); m.push_back({id,"meshes/a.nif",0}); ps.push_back(place(id,"a")); }
    no_io(m,ps); no_io(valid_m,ps);

    m=valid_m; ps.clear();
    // The diagnostic adapter retains its own 4096 flattened draw ceiling.
    for (int i=0;i<64;++i) ps.push_back(place(std::to_string(i),"a"));
    MemoryProvider draw_budget; draw_budget.add("meshes/a.nif",nif(std::vector<GeometrySpec>(65)));
    rejects("resource_limit",[&]{(void)load_starfield_diagnostic_scene(draw_budget,m,ps);});
    check(draw_budget.calls.size()==1,"draw budget before any mesh decode or surface copy");
    MemoryProvider bytes; auto huge=GeometrySpec{}; huge.vertices=4'000'000; huge.indices=12'000'000;
    bytes.add("meshes/a.nif",nif({huge}));
    rejects("resource_limit",[&]{(void)load_starfield_diagnostic_scene(bytes,m,ps);});
    check(bytes.calls.size()==1,"aggregate upload declarations before large decode/copy");
    // Each model is individually below 512 MiB, but the combined declarations
    // exceed it. Missing mesh bytes ensure a per-model-only budget cannot pass.
    MemoryProvider aggregate; aggregate.add("meshes/a.nif",nif({huge}));
    std::vector<DiagnosticModelSpec> many;
    std::vector<DiagnosticPlacementSpec> many_places;
    for (int i=0;i<5;++i) {
        auto id=std::to_string(i); many.push_back({id,"meshes/a.nif",0}); many_places.push_back(place(id,id));
    }
    rejects("resource_limit",[&]{(void)load_starfield_diagnostic_scene(aggregate,many,many_places);});
    check(aggregate.calls.size()==1,"scene-wide upload budget, not independent per-model allowances");
    MemoryProvider exact; exact.add("meshes/a.nif",nif(std::vector<GeometrySpec>(64))); exact.add("geometries/shared.mesh",mesh());
    auto limit=load_starfield_diagnostic_scene(exact,m,ps);
    check(limit.surfaces.size()==4096 && limit.mesh_decodes==1,"4096 boundary inclusive and shared mesh decoded once");
    MemoryProvider zero; zero.add("meshes/a.nif",nif({}));
    auto empty=load_starfield_diagnostic_scene(zero,m,valid_p);
    check(empty.models.size()==1 && empty.surfaces.empty() && empty.draw_sources.empty() && empty.generated_textures.empty() && !empty.preview_bounds.valid && empty.upload_bytes==0,"zero-draw inspection accepted without generated dependency");
    (void)diagnostic_scene_to_json(empty).dump();
}
} // namespace
int main() {
    try {
        composition(); caching_and_coordinates(); failures_and_no_removed_io(); admission_and_budgets();
        std::cout<<"diagnostic scene synthetic memory checks: "<<checks<<"\n"; return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
