#include "bgs_scene/asset.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>

using namespace bgs::scene;
namespace {
constexpr uint32_t none = 0xffffffff;
size_t checks=0,error_ordinal=0;
void check(bool ok, const std::string& what) { ++checks;if (!ok) throw std::runtime_error(what); }
struct Wire {
    std::vector<uint8_t> b;
    std::map<std::string,size_t> at;
    void mark(std::string key) { at[std::move(key)] = b.size(); }
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v) { u8(uint8_t(v)); u8(uint8_t(v>>8)); }
    void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v>>16)); }
    void u64(uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v>>32)); }
    void f(float v) { u32(std::bit_cast<uint32_t>(v)); }
    void raw(std::string_view s) { b.insert(b.end(),s.begin(),s.end()); }
    void str(std::string_view s, bool nul=false) { u32(uint32_t(s.size()+(nul?1:0))); raw(s); if(nul) u8(0); }
    void patch(size_t p, uint32_t v) { check(p+4<=b.size(),"test patch bounds"); for(int i=0;i<4;++i)b[p+i]=uint8_t(v>>(i*8)); }
};
Wire material(bool nul_empty=false) {
    Wire w; w.raw("BGSM"); w.u32(2); w.mark("tile"); w.u32(2); // U wraps, V clamps.
    w.mark("uv"); w.f(.25f);w.f(-.5f);w.f(2);w.f(3);w.mark("alpha");w.f(1);
    w.mark("blend"); w.u8(0);w.u32(6);w.u32(7);w.u8(128);
    w.mark("test");w.u8(0);w.mark("z_write");w.u8(1);w.mark("z_test");w.u8(1);w.u8(0);w.u8(0);
    for(auto key:{"decal","two_sided","decal_no_fade","non_occluder","refraction","refraction_falloff"}){w.mark(key);w.u8(0);}
    w.f(0);w.u8(0);w.f(1);w.mark("palette");w.u8(0);
    for(int i=0;i<9;++i) { w.mark("slot"+std::to_string(i)); w.str(i==0?"Synthetic/Albedo.dds":"",i==0||nul_empty); }
    w.u8(0);w.mark("rim");w.u8(0);w.f(0);w.f(0);w.u8(0);w.f(0);w.mark("specular");w.u8(1);
    for(int i=0;i<12;++i)w.f(i==0?.125f:1.f); // specular + nine scalar fields, NOT diffuse tint.
    w.mark("root");w.str("Materials/Wet/Template.bgsm",true);
    w.u8(0);w.mark("emit");w.u8(0);w.f(1);w.u8(0);w.u8(0);w.u8(0);
    for(int i=0;i<8;++i){if(i==5)w.mark("glow");w.u8(0);}w.mark("hair");w.u8(0);
    w.f(.2f);w.f(.3f);w.f(.4f);
    w.mark("tree");for(int i=0;i<4;++i)w.u8(0);
    for(int i=0;i<6;++i)w.f(0);
    w.u8(0);return w;
}
Wire dds(std::string_view format="DXT1") {
    Wire w;w.raw("DDS ");w.u32(124);w.u32(0x81007);w.u32(4);w.u32(4);w.u32(format=="DXT1"?8:16);w.u32(0);w.u32(1);
    for(int i=0;i<11;++i)w.u32(0);
    w.u32(32);w.u32(4);w.raw(format);for(int i=0;i<5;++i)w.u32(0);
    w.u32(0x1000);for(int i=0;i<4;++i)w.u32(0);
    if(format=="DXT5") { w.u8(0);w.u8(255);for(int i=0;i<6;++i)w.u8(0); }
    w.u16(0xf800);w.u16(0x07e0);w.u32(0x39551be4);return w;
}
void net(Wire& w,uint32_t name) { w.u32(name);w.u32(0);w.mark("controller");w.u32(none); }
void av(Wire& w,uint32_t name, Vec3 t={}, float scale=1, bool rotate=false) {
    net(w,name);w.u32(14);w.mark("transform");w.f(t.x);w.f(t.y);w.f(t.z);
    const std::array<float,9> r=rotate?std::array<float,9>{0,-1,0,1,0,0,0,0,1}:std::array<float,9>{1,0,0,0,1,0,0,0,1};
    for(float f:r)w.f(f);w.f(scale);w.u32(none);
}
Wire node(uint32_t name,std::initializer_list<uint32_t> children,Vec3 t={},float scale=1,bool rotate=false) {
    Wire w;av(w,name,t,scale,rotate);w.u32(uint32_t(children.size()));w.mark("children");for(auto c:children)w.u32(c);return w;
}
Wire shape(uint32_t name,uint32_t shader,bool full=false,bool colors=false) {
    Wire w;av(w,name,{1,0,0});for(int i=0;i<4;++i)w.f(1);
    w.mark("skin");w.u32(none);w.mark("shader");w.u32(shader);w.mark("alpharef");w.u32(none);
    const uint32_t p=full?16:8, stride=p+12+(colors?4:0);
    uint64_t desc=(uint64_t(27|(full?1024:0)|(colors?32:0))<<44)|(stride/4)|(uint64_t(p/4)<<8)|(uint64_t((p+4)/4)<<16)|(uint64_t((p+8)/4)<<20);
    if(colors)desc|=uint64_t((p+12)/4)<<24;
    w.mark("descriptor");w.u64(desc);w.u32(1);w.u16(3);w.u32(3*stride+6);w.mark("vertices");
    for(int i=0;i<3;++i) {
        // A synthetic drawable shape carries a valid tangent space: normal (0,1,0),
        // tangent (0,0,1) and bitangent (1,0,0) in the byte lanes, so the loader has no
        // reason to record a shading-frame degradation. Byte lanes map 0..255 to -1..1,
        // so 0x80 is zero and 0xff is one; the bitangent X slot follows the position
        // triplet and takes the position format (hfloat or f32).
        if(full) { w.f(float(i));w.f(0);w.f(0);w.f(1); }
        else { w.u16(i==0?0:i==1?0x3c00:0x4000);w.u16(0);w.u16(0);w.u16(0x3c00); }
        w.u16(0xb800);w.u16(0x4000);
        w.u32(0x8080ff80);w.u32(0x80ff8080);
        if(colors)w.u32(0x00122546);
    }
    w.mark("indices");w.u16(0);w.u16(1);w.u16(2);return w;
}
// Same geometry, but the shape names an alpha property block as well.
Wire shape_with_alpha(uint32_t name,uint32_t shader,uint32_t alpha) {
    Wire w=shape(name,shader);
    for(int i=0;i<4;++i)w.b[w.at["alpharef"]+i]=uint8_t(alpha>>(i*8));
    return w;
}
Wire shader(uint32_t name) {
    Wire w;w.u32(0);net(w,name);w.mark("flags1");w.u32(0);w.u32(0);
    w.f(0);w.f(0);w.f(1);w.f(1);w.u32(none);
    for(int i=0;i<4;++i)w.f(0);w.u32(5);w.u32(3);w.mark("alpha");w.f(1);
    for(int i=0;i<8;++i)w.f(0);
    for(int i=0;i<8;++i)w.f(0);return w;
}
// A FO4 texture-set shader: empty NiObjectNET name (no BGSM) and a BSShaderTextureSet
// whose slot 0 is the colour page. This is how FaceGen heads author their materials.
Wire shader_with_texture_set(uint32_t name,uint32_t textures) {
    Wire w;w.u32(0);net(w,name);w.u32(0);w.u32(0);
    w.f(0);w.f(0);w.f(1);w.f(1);w.u32(textures);
    for(int i=0;i<4;++i)w.f(0);w.u32(none);w.u32(3);w.mark("alpha");w.f(1);
    for(int i=0;i<8;++i)w.f(0);
    for(int i=0;i<8;++i)w.f(0);return w;
}
Wire texture_set(std::initializer_list<std::string> slots) {
    Wire w;w.u32(uint32_t(slots.size()));
    std::vector<std::string> all(slots);
    for(int i=int(all.size());i<10;++i)all.push_back("");
    for(const auto& slot:all)w.str(slot);
    return w;
}
// NiAlphaProperty: NiObjectNET, then flags and the authored cutoff byte.
Wire alpha_property(uint16_t flags,uint8_t threshold) {
    Wire w;w.u32(0);w.u32(0);w.u32(none);w.u16(flags);w.u8(threshold);return w;
}
// BSSkin::Instance: skeleton root, bone transform block, bone order, no bone scales.
Wire skin_instance(uint32_t root,uint32_t data,std::initializer_list<uint32_t> bones) {
    Wire w;w.u32(root);w.u32(data);w.u32(uint32_t(bones.size()));
    for(auto bone:bones)w.u32(bone);
    w.u32(0);return w;
}
// One BSSkinBoneTrans: NiBound (center + radius), Matrix33 identity, translation, scale.
Wire bone_row(Vec3 center,float radius,Vec3 translation,float scale) {
    Wire w;w.f(center.x);w.f(center.y);w.f(center.z);w.f(radius);
    for(float f:{1.f,0.f,0.f,0.f,1.f,0.f,0.f,0.f,1.f})w.f(f);
    w.f(translation.x);w.f(translation.y);w.f(translation.z);w.f(scale);return w;
}
Wire bone_data(std::initializer_list<Wire> rows) {
    Wire w;w.u32(uint32_t(rows.size()));
    for(const auto& row:rows)w.b.insert(w.b.end(),row.b.begin(),row.b.end());
    return w;
}
// A BS130 shape whose descriptor declares the Skinned bit (0x40): the standard
// attributes are followed by four hfloat weights and four byte bone indices.
Wire skinned_shape(uint32_t name,uint32_t shader,uint32_t skin) {
    Wire w;av(w,name,{1,0,0});for(int i=0;i<4;++i)w.f(1);
    w.mark("skin");w.u32(skin);w.mark("shader");w.u32(shader);w.mark("alpharef");w.u32(none);
    const uint32_t p=8,stride=p+12+12;   // half XYZ + bitangent X, UV, frame, then the skin lanes
    uint64_t desc=(uint64_t(27|64)<<44)|(stride/4)|(uint64_t(p/4)<<8)|(uint64_t((p+4)/4)<<16)|(uint64_t((p+8)/4)<<20);
    w.mark("descriptor");w.u64(desc);w.u32(1);w.u16(3);w.u32(3*stride+6);w.mark("vertices");
    for(int i=0;i<3;++i) {
        w.u16(i==0?0:i==1?0x3c00:0x4000);w.u16(0);w.u16(0);w.u16(0);
        w.u16(0xb800);w.u16(0x4000);w.u32(0);w.u32(0);
        // Weights 1,0,0,0 on bone 0: the vertex follows the one bound bone.
        w.u16(0x3c00);w.u16(0);w.u16(0);w.u16(0);
        w.u8(0);w.u8(0);w.u8(0);w.u8(0);
    }
    w.mark("indices");w.u16(0);w.u16(1);w.u16(2);return w;
}
struct Fixture {
    Wire nif, bgsm=material(), texture=dds();
    std::vector<Wire> blocks;
    std::vector<uint16_t> types{0,0,1,2,1,2};
    std::vector<std::string> type_names{"NiNode","BSTriShape","BSLightingShaderProperty"};
    std::string authored="Q:\\authored\\Data\\MaTeRiAlS\\Synthetic\\Test.BGSM";
    std::vector<std::string> string_names{"root","parent","first",authored,"second",""};
    uint32_t root_block=0;
    std::vector<size_t> offsets;
    Fixture(bool full=false) {
        blocks={node(0,{1},{10,0,0},2,true),node(1,{2,4},{0,3,0},3),shape(2,3,full),shader(3),shape(4,5,full),shader(3)};
        rebuild();
    }
    void rebuild() {
        Wire w;w.raw("Gamebryo File Format, Version 20.2.0.7\n");w.u32(0x14020007);w.u8(1);w.u32(12);w.u32(uint32_t(blocks.size()));w.mark("bs");w.u32(130);
        for(int i=0;i<4;++i)w.u8(0);
        w.u16(uint16_t(type_names.size()));
        for(const auto& name:type_names)w.str(name);
        check(types.size()==blocks.size(),"synthetic block type table size");
        for(auto i:types)w.u16(i);for(const auto& b:blocks)w.u32(uint32_t(b.b.size()));
        w.u32(uint32_t(string_names.size()));w.u32(200);
        for(const auto& s:string_names)w.str(s);
        w.u32(0);offsets.clear();for(const auto& b:blocks){offsets.push_back(w.b.size());w.b.insert(w.b.end(),b.b.begin(),b.b.end());}
        w.mark("footer");w.u32(1);w.u32(root_block);nif=std::move(w);
    }
};
// Root(0) with a bone(1) and a skinned shape(2); the shape names skin instance(3),
// which names bone data(4) and the bone. The bone's BSSkin row puts the bone's part
// space at model z=-5 while the bone node sits at model z=+10, so the bind adds +5.
struct SkinnedFixture : Fixture {
    SkinnedFixture() {
        blocks={node(0,{1,2}),node(1,{},{0,0,10}),skinned_shape(2,3,4),shader(3),
                skin_instance(0,5,{1}),bone_data({bone_row({0,0,0},1,{0,0,-5},1)})};
        types={0,0,1,2,3,4};
        type_names={"NiNode","BSTriShape","BSLightingShaderProperty","BSSkin::Instance","BSSkin::BoneData"};
        string_names={"root","bone","shape",authored,"",""};
        rebuild();
    }
};
struct Memory : ResourceProvider {
    std::map<std::string,std::shared_ptr<FileData>> files;
    std::vector<std::string> reads;
    void put(std::string name,const Wire& w) {
        auto f=std::make_shared<FileData>();f->bytes=w.b;f->source={name,{},w.b.size(),sha256(w.b)};files[name]=f;
    }
    explicit Memory(const Fixture& f) { put("meshes/test.nif",f.nif);put("materials/synthetic/test.bgsm",f.bgsm);put("textures/synthetic/albedo.dds",f.texture); }
    std::shared_ptr<const FileData> read(std::string_view path) override {
        auto p=normalize_logical_path(path);reads.push_back(p);auto i=files.find(p);
        if(i==files.end())throw Error("missing_asset","Missing synthetic dependency",Json::Object{{"logical_path",p}});return i->second;
    }
    std::string scope() const override{return "test-memory";}
};
template<class F> void error(std::string_view code,F f) {
    const auto ordinal=++error_ordinal;
    try { f(); } catch(const Error& e) {
        check(e.code()==code,"negative case "+std::to_string(ordinal)+": expected "+std::string(code)+", got "+e.code());
        return;
    }throw std::runtime_error("negative case "+std::to_string(ordinal)+": expected typed error");
}
void bad_nif(const std::function<void(Fixture&)>& mutate,std::string_view code="malformed_input") { Fixture f;mutate(f);Memory p(f);error(code,[&]{load_fo4_asset(p,"meshes/test.nif");}); }
void bad_material(const std::function<void(Wire&)>& mutate,std::string_view code="malformed_input") { Fixture f;mutate(f.bgsm);Memory p(f);error(code,[&]{load_fo4_asset(p,"meshes/test.nif");}); }
Fixture reverse_numbered_chain(uint32_t node_count) {
    Fixture f;f.blocks={shape(2,1),shader(3)};f.types={1,2};
    // Each parent has a larger block ID than its child. validate()'s cached
    // per-ID walk is shallow, but the actual footer-root traversal is not.
    for(uint32_t i=0;i<node_count;++i){f.blocks.push_back(node(0,{i?i+1:0}));f.types.push_back(0);}
    f.root_block=node_count+1;f.rebuild();return f;
}
Json run_depth_limit() {
    auto boundary=reverse_numbered_chain(512);Memory valid(boundary);
    check(load_fo4_asset(valid,"meshes/test.nif").surfaces.size()==1,"reverse-numbered depth 512 is a legal drawable chain");
    auto excessive=reverse_numbered_chain(513);Memory invalid(excessive);
    try {load_fo4_asset(invalid,"meshes/test.nif");}
    catch(const Error& e) {
        check(e.code()=="resource_limit","reverse-numbered depth rejection must be resource_limit");
        return Json::Object{{"accepted_depth",512},{"rejected_depth",513},{"error",e.code()},{"context",e.context()}};
    }
    throw std::runtime_error("reverse-numbered depth 513 must return resource_limit");
}
Json run_material_nonzero() {
    Fixture f;
    for(auto key:{"two_sided","z_write","z_test","specular"})f.bgsm.b[f.bgsm.at[key]]=2;
    f.bgsm.b[f.bgsm.at["rim"]]=255;
    Memory provider(f);auto a=load_fo4_asset(provider,"meshes/test.nif");const auto& m=a.surfaces.at(0).material;
    check(m.two_sided&&m.z_write&&m.z_test,"BGSM u8 value 2 maps to true in supported Boolean consumers");
    check(a.unsupported_features.empty(),"unused nonzero lighting flags do not introduce format errors or unsupported draws");
    auto metadata=m.metadata;
    check(metadata["source_bytes_consumed"]==Json(f.bgsm.b.size()),"nonzero flag parsing consumes exact BGSM size");
    for(auto [key,field]:{std::pair{"blend","bAlphaBlend"},std::pair{"test","bAlphaTest"},std::pair{"palette","bGrayscaleToPaletteColor"},std::pair{"tree","bTree"},std::pair{"hair","bHair"}}) {
        Fixture enabled;enabled.bgsm.b[enabled.bgsm.at[key]]=2;Memory p(enabled);
        auto loaded=load_fo4_asset(p,"meshes/test.nif");
        const std::string reason=std::string("BGSM ")+field+": materials/synthetic/test.bgsm";
        const auto found=std::find(loaded.unsupported_features.begin(),loaded.unsupported_features.end(),reason)
            !=loaded.unsupported_features.end();
        if(std::string_view(key)=="blend") {
            // A blend enable on a draw that keeps its diffuse page and full opacity is the
            // authored-opacity path: the loader admits it as opaque and retires the three
            // BGSM alpha diagnostics instead of leaving an unsupported draw.
            check(!found,"authored opaque blend enable is admitted, not left as an unsupported draw");
        } else {
            check(found,"nonzero unsupported enable retains unsupported_features classification, not malformed_input");
        }
    }
    return Json::Object{{"two_sided",m.two_sided},{"z_write",m.z_write},{"z_test",m.z_test},{"material",std::move(metadata)}};
}
Json run_authored_palette() {
    {
        Fixture fixture;auto& mat=fixture.bgsm;
        const std::string key="textures/architecture/diamondcity/diamondcorrugated01_m.dds";
        mat.b[mat.at["glow"]]=1;
        Wire page;page.str(key,true);const auto off=mat.at["slot5"];
        mat.b.erase(mat.b.begin()+off,mat.b.begin()+off+4);mat.b.insert(mat.b.begin()+off,page.b.begin(),page.b.end());
        Memory absent(fixture);const auto kept=load_fo4_asset(absent,"meshes/test.nif");
        check(kept.surfaces.size()==2&&kept.surfaces.front().diffuse&&!kept.surfaces.front().material.emissive,
              "missing optional BGSM glow mask must not remove geometry or emit unmasked light");
        check(std::find(kept.unconsumed_features.begin(),kept.unconsumed_features.end(),"optional_texture_missing:glow:"+key)!=kept.unconsumed_features.end(),
              "receipt identifies the authored glow slot, not a guessed _m suffix");
        Memory loaded(fixture);loaded.put(key,dds());const auto enabled=load_fo4_asset(loaded,"meshes/test.nif");
        check(enabled.surfaces.front().emissive_texture!=nullptr,"present glow page still binds");
        absent.files.erase("textures/synthetic/albedo.dds");
        error("missing_asset",[&]{load_fo4_asset(absent,"meshes/test.nif");});
    }
    Fixture f;
    const std::string key="textures/synthetic/palette.dds";
    Wire slot;slot.str(key,true);
    const auto at=f.bgsm.at["slot3"];
    f.bgsm.b.erase(f.bgsm.b.begin()+at,f.bgsm.b.begin()+at+4);
    f.bgsm.b.insert(f.bgsm.b.begin()+at,slot.b.begin(),slot.b.end());
    Memory disabled(f);disabled.put(key,dds());
    load_fo4_asset(disabled,"meshes/test.nif");
    check(std::count(disabled.reads.begin(),disabled.reads.end(),key)==0,"unflagged slot 3 must not recolor the diffuse");
    f.bgsm.b[f.bgsm.at["palette"]]=1;
    Memory active(f);active.put(key,dds());
    const auto loaded=load_fo4_asset(active,"meshes/test.nif");
    check(std::count(active.reads.begin(),active.reads.end(),key)==1,"flagged palette row zero needs one shared LUT read");
    check(loaded.surfaces.size()==2&&loaded.required_files.size()==4,"palette retains geometry and adds its own source");
    const auto& surface=loaded.surfaces[0];
    check(surface.material.fo4_palette&&surface.material.fo4_palette->row==0&&
        !surface.material.fo4_palette->alpha&&surface.fo4_palette_texture&&
        surface.fo4_palette_texture->file->source.logical_path==key,"row zero must bind as color rather than opacity");
    Fixture stain;
    auto& w=stain.bgsm;
    w.b.resize(w.at["slot0"]);w.patch(0,0x4d454742); // BGEM, v2 shared prefix.
    w.b[w.at["decal"]]=1;w.b[w.at["blend"]]=1;w.b[w.at["z_write"]]=0;
    w.str("Synthetic/Albedo.dds",true);w.str(key,true);for(int i=0;i<3;++i)w.u32(0);
    for(int i=0;i<6;++i)w.u8(i==4); // GrayscaleToPaletteAlpha
    for(int i=0;i<9;++i)w.f(1);w.u8(0);w.f(100);
    Memory fx(stain);fx.put(key,dds());const auto decal=load_fo4_asset(fx,"meshes/test.nif");
    const auto& layer=decal.surfaces[0];
    check(layer.material.preview_alpha_blend&&!layer.material.z_write&&layer.material.alpha==1&&layer.diffuse&&
        !layer.material.emissive&&layer.fo4_palette_texture&&layer.material.fo4_palette->alpha,
        "source-over stain must use texture coverage even at unit opacity");
    Memory missing(f);auto degraded=load_fo4_asset(missing,"meshes/test.nif");
    check(degraded.surfaces.size()==2&&degraded.surfaces[0].diffuse,"missing optional LUT must preserve the base surface");
    return Json::Object{{"palette",key}};
}
// Root(0) with a texture-set shape(1) whose shader(2) names no BGSM, a texture set(3)
// with a colour page, and the NiAlphaProperty(4) that carries the authored cutoff (90,
// the FaceGen hair value). A texture-set material has no BGSM to declare bAlphaTest.
struct TextureSetFixture : Fixture {
    TextureSetFixture() {
        blocks={node(0,{1}),shape_with_alpha(1,2,4),shader_with_texture_set(5,3),
                texture_set({"Textures/Synthetic/Albedo.dds"}),alpha_property(0x0200,90)};
        types={0,1,2,3,4};
        type_names={"NiNode","BSTriShape","BSLightingShaderProperty","BSShaderTextureSet","NiAlphaProperty"};
        string_names={"root","","shape","","",""};
        rebuild();
    }
};
Json run_texset_cutout() {
    TextureSetFixture f;Memory p(f);
    auto a=load_fo4_asset(p,"meshes/test.nif");
    check(a.surfaces.size()==1,"a texture-set shape stays one drawable surface");
    const auto& m=a.surfaces.front().material;
    check(m.alpha_test,"the NIF NiAlphaProperty test reaches the material");
    check(m.alpha_test_ref_authored&&m.alpha_test_ref==90,"the authored cutoff byte travels with it");
    check(a.surfaces.front().diffuse!=nullptr,"the texture-set colour page is bound");
    return Json::Object{{"alpha_test",m.alpha_test},{"alpha_test_ref",int(m.alpha_test_ref)},
        {"diffuse",a.surfaces.front().material.diffuse_logical}};
}
Json run_fo4_skin_bind() {
    SkinnedFixture f;Memory p(f);
    auto a=load_fo4_asset(p,"meshes/test.nif");
    check(a.surfaces.size()==1,"a skinned shape stays one drawable surface");
    const auto& s=a.surfaces.front();
    check(s.vertices.size()==3,"the skinned vertex stream keeps every vertex");
    for(int i=0;i<3;++i) {
        // The authored bind is T(0,0,10) * T(0,0,-5) = T(0,0,5); the shape's own node
        // transform (translation x=+1) is applied once by the graph, not twice.
        const auto world=transform_point(s.world,s.vertices[i].position);
        check(std::abs(world.z-5.f)<1e-4f,"the bone bind moves the skinned vertex onto the bone");
        check(std::abs(world.x-float(i))<1e-4f,"the shape's own node transform is applied exactly once");
        check(std::abs(world.y)<1e-4f,"the bind keeps the lateral coordinate");
    }
    // A FaceGeom placeholder is translation-only. Resolve the identically named
    // bone through the race skeleton's parent chain, including its rotation.
    Fixture rig;rig.blocks={node(0,{1},{0,0,3}),node(1,{},{0,0,10},1,true)};
    rig.string_names[1]="bone";rig.types={0,0};rig.rebuild();
    Fo4FaceGen face;face.skeleton="meshes/rig.nif";
    p.put(face.skeleton,rig.nif);
    const auto bound=load_fo4_asset(p,"meshes/test.nif",&face);
    const auto& head=bound.surfaces.front();const auto point=transform_point(head.world,head.vertices[1].position);
    check(std::abs(point.x)<1e-4f&&std::abs(point.y-1.f)<1e-4f&&std::abs(point.z-8.f)<1e-4f,
          "FaceGen must use the race bone orientation and parent, not placeholder axes");
    // The same world delta must reach both the driver and otherwise untracked
    // skinned descendants, without being doubled at every level.
    Mat4 delta;delta.m[3]=2;delta.m[11]=-3;
    auto pose=std::make_shared<Fo4IdlePose>();
    pose->emplace("root",delta);
    face.idle=pose;
    for(int i=0;i<2;++i) {
        if(i)pose->emplace("bone",delta);
        const auto posed=load_fo4_asset(p,"meshes/test.nif",&face);
        const auto& part=posed.surfaces.front();
        const auto moved=transform_point(part.world,part.vertices[1].position);
        check(std::abs(moved.x-2)<1e-4f&&std::abs(moved.y-1)<1e-4f&&std::abs(moved.z-5)<1e-4f,
              "apply the idle delta once, including untracked skin helpers");
    }
    f.type_names.push_back("BSEyeCenterExtraData");f.types.push_back(5);f.blocks.push_back(Wire{});f.rebuild();
    Memory eyes(f);const auto eye_asset=load_fo4_asset(eyes,"meshes/test.nif");
    check(std::none_of(eye_asset.unsupported_features.begin(),eye_asset.unsupported_features.end(),
          [](const auto& note){return note.find("BSEyeCenterExtraData")!=std::string::npos;}),
          "eye tracking metadata must not remove the head");
    auto metadata=s.metadata;
    auto skin=metadata["skin"];
    check(skin["bone_count"]==Json(size_t(1)),"skin evidence records the bound bone count");
    check(skin["blended_vertices"]==Json(size_t(3)),"skin evidence records how many vertices were blended");
    check(skin["instance_block"]==Json(size_t(4))&&skin["bone_data_block"]==Json(size_t(5)),"skin evidence names its blocks");
    return Json::Object{{"bone_count",skin["bone_count"]},{"bind_spread",skin["bind_spread"]},
        {"bind_matrix",skin["bind_matrix_row_major"]},{"world_z",5}};
}
Json run_authored_glass() {
    for(bool full:{false,true}) {
        Fixture f(full);f.blocks[2]=shape(2,3,full,true);f.blocks[4]=shape(4,5,full,true);
        auto& shader=f.blocks[3];shader.patch(shader.at["flags1"],8);shader.patch(shader.at["flags1"]+4,32);
        f.rebuild();Memory provider(f);const auto result=load_fo4_asset(provider,"meshes/test.nif");
        const auto& first=result.surfaces[0];const auto& second=result.surfaces[1];
        check(first.vertex_rgb&&!first.vertex_alpha&&first.rgba8.size()==3&&first.rgba8[0]==std::array<uint8_t,4>{70,37,18,0},
              "BS130 reads vertex colour with BGSM but no alpha stream use on an opaque surface");
        check(!second.vertex_rgb&&second.rgba8.empty(),"sharing a BGSM must not share lighting-property flags");
    }
    Fixture f;f.bgsm.patch(f.bgsm.at["alpha"],std::bit_cast<uint32_t>(.375f));
    f.bgsm.b[f.bgsm.at["blend"]]=1;f.bgsm.b[f.bgsm.at["z_write"]]=0;
    Memory p(f);auto a=load_fo4_asset(p,"meshes/test.nif");
    const auto& m=a.surfaces.at(0).material;
    check(m.preview_alpha_blend&&m.alpha==.375f&&m.alpha_blend&&!m.alpha_test&&m.z_test&&!m.z_write,
          "authored BGSM alpha and blend must survive FO4 asset loading");
    for(const auto& note:a.unsupported_features) {
        if(note.starts_with("BGSM "))throw std::runtime_error("qualified BGSM alpha left a stale warning: "+note);
    }
    ++checks;
    return Json::Object{{"opacity",m.alpha},{"blend",m.preview_alpha_blend},{"depth_write",m.z_write}};
}
Json run_emittance_nonzero() {
    Fixture f;auto at=f.bgsm.at["emit"];f.bgsm.b[at]=2;
    Wire color;color.f(.1f);color.f(.2f);color.f(.3f);
    f.bgsm.b.insert(f.bgsm.b.begin()+at+1,color.b.begin(),color.b.end());
    Memory provider(f);auto a=load_fo4_asset(provider,"meshes/test.nif");auto metadata=a.surfaces.at(0).material.metadata;
    check(a.surfaces.size()==2&&a.unsupported_features.empty(),"nonzero emittance flag consumes conditional color without changing local base-color support");
    check(metadata["source_bytes_consumed"]==Json(f.bgsm.b.size()),"emittance value 2 consumes all 12 conditional color bytes and exact EOF");
    check(a.surfaces[0].material.alpha==1&&a.surfaces[0].material.uv_scale.y==3,"conditional color does not shift subsequent material state");
    return Json::Object{{"material",std::move(metadata)},{"source_bytes",f.bgsm.b.size()},{"conditional_color_bytes",12}};
}
Json run_authored_opaque_alpha() {
    // Authored opacity without blend or test (vanilla FO4 HitTechMetalDetails_01.bgsm
    // stores fAlpha 128 with both flags clear). The scene projection draws it opaque
    // and records the authored value per block, so the material note must not survive
    // as a fatal skip for the whole object.
    Fixture f;f.bgsm.patch(f.bgsm.at["alpha"],std::bit_cast<uint32_t>(.5f));
    Memory p(f);auto a=load_fo4_asset(p,"meshes/test.nif");
    check(a.surfaces.size()==2,"authored opacity without blend/test keeps every draw");
    for(const auto& note:a.unsupported_features) {
        if(note.starts_with("BGSM nonopaque alpha:"))throw std::runtime_error("covered authored alpha left a fatal note: "+note);
    }
    const auto& m=a.surfaces.at(0).material;
    check(m.alpha==.5f&&!m.alpha_blend&&!m.alpha_test&&!m.preview_alpha_blend,
        "authored opacity and the absent blend/test state are retained for the projection");
    ++checks;
    return Json::Object{{"opacity",m.alpha},{"blend",m.alpha_blend},{"test",m.alpha_test}};
}
void run_synthetic(const std::filesystem::path& root) {
    run_depth_limit();run_material_nonzero();run_emittance_nonzero();run_authored_opaque_alpha();
    run_fo4_skin_bind();run_texset_cutout();
    Fixture bc5;bc5.texture=dds("DXT5");bc5.texture.b[84]='B';bc5.texture.b[85]='C';bc5.texture.b[86]='5';bc5.texture.b[87]='U';
    Memory bc5p(bc5);const auto neutral=load_fo4_asset(bc5p,"meshes/test.nif");
    check(neutral.surfaces.size()==2&&!neutral.surfaces.front().diffuse&&neutral.surfaces.front().material.diffuse_logical.empty(),"BC5U diffuse cannot remove geometry or masquerade as RGB");
    check(std::any_of(neutral.unsupported_features.begin(),neutral.unsupported_features.end(),[](const auto& n){return n.starts_with("texture_role_format_degraded:");}),"BC5U neutral binding is attributed");
    Fixture f;Memory p(f);auto a=load_fo4_asset(p,"MESHES\\TEST.NIF");
    check(a.surfaces.size()==2,"all two shapes must survive");
    check(a.required_files.size()==3,"unique required resources, not wet/lighting refs");
    check(a.unsupported_features.empty(),"supported synthetic opaque input");
    for(const auto& s:a.surfaces) {
        check(s.vertices.size()==3&&s.indices==std::vector<uint32_t>{0,1,2},"native arrays");
        check(s.vertices[0].uv.x==-.5f&&s.vertices[0].uv.y==2,"half UV, no flip or clamp");
        auto pt=transform_point(s.world,s.vertices[1].position);
        check(pt.x==4&&pt.y==12&&pt.z==0,"parent*local T*R*S composition");
        check(s.material.uv_scale.x==2&&s.material.uv_scale.y==3&&s.material.uv_offset.x==.25f,"local BGSM UV overrides NIF");
        check(s.material.wrap_u&&!s.material.wrap_v,"BGSM tile bits: U=2 V=1");
        check(!s.material.alpha_blend&&!s.material.alpha_test&&s.material.alpha==1,"opaque material");
        check(!s.material.root_template.empty(),"retain wet template");
        check(s.diffuse&&s.diffuse->mips.size()==1&&s.diffuse->mips[0].row_pitch==8,"BC1 mip layout");
        Json expected=Json::array();
        for(int i=0;i<3;++i)expected.push_back(Json::Object{{"source_uv",Json::Array{-.5f,2.f}},
            {"material_uv",Json::Array{-.75,5.5}},{"texel",Json::Array{1u,3u}},{"source_offset",size_t(128)},
            {"encoded_rgba",Json::Array{170u,85u,0u,255u}},
            {"method","mip0 nearest CPU probe; wrap/clamp; no V flip; encoded sRGB-role bytes, not rendered pixels"},{"opaque_output_alpha",255}});
        auto metadata=s.metadata;check(metadata["diffuse_cpu_probes"]==expected,"negative UV wraps, out-of-range V clamps, no V flip and no specular/hair tint");
    }
    check(std::all_of(p.reads.begin(),p.reads.end(),[](const auto& s){return s.find(':')==std::string::npos;}),"author path never physically opened");
    check(a.unconsumed_features.size()>0,"unconsumed lighting/root is explicit");
    auto doc=asset_to_json(a);check(doc.dump().find("source_offset")!=std::string::npos,"recomputable source offsets");
    Fixture full(true);Memory fp(full);auto fa=load_fo4_asset(fp,"meshes/test.nif");check(fa.surfaces[0].vertices[2].position.x==2,"descriptor full precision");
    Fixture empty;empty.bgsm=material(true);Memory ep(empty);check(load_fo4_asset(ep,"meshes/test.nif").surfaces.size()==2,"NUL-empty slots accepted");
    Fixture bc3;bc3.texture=dds("DXT5");Memory bp(bc3);auto ba=load_fo4_asset(bp,"meshes/test.nif");check(ba.surfaces[0].diffuse->format==TextureFormat::Bc3&&!ba.surfaces[0].material.alpha_blend,"BC3 alpha does not enable blend");
    Fixture rgba;rgba.texture.b.resize(128);rgba.texture.patch(8,0x2100f);rgba.texture.patch(20,16);rgba.texture.patch(28,3);
    rgba.texture.patch(80,0x41);rgba.texture.patch(84,0);rgba.texture.patch(88,32);rgba.texture.patch(92,0xff);
    rgba.texture.patch(96,0xff00);rgba.texture.patch(100,0xff0000);rgba.texture.patch(104,0xff000000);rgba.texture.patch(108,0x401008);
    for(int i=0;i<21;++i){rgba.texture.u8(17);rgba.texture.u8(61);rgba.texture.u8(99);rgba.texture.u8(0);}
    Memory rp(rgba);auto ra=load_fo4_asset(rp,"meshes/test.nif");auto rt=ra.surfaces[0].diffuse;
    check(rt->format==TextureFormat::Rgba8&&rt->mips.size()==3&&rt->mips[1].offset==192&&rt->mips[2].row_pitch==4,"explicit RGBA8 complete mips and source offsets");
    Fixture emitted;auto emit=emitted.bgsm.at["emit"];emitted.bgsm.b[emit]=1;Wire rgb;rgb.f(.1f);rgb.f(.2f);rgb.f(.3f);
    emitted.bgsm.b.insert(emitted.bgsm.b.begin()+emit+1,rgb.b.begin(),rgb.b.end());Memory em(emitted);
    check(load_fo4_asset(em,"meshes/test.nif").surfaces.size()==2,"BGSM conditional emittance fields retained");
    bad_nif([](auto& x){x.nif.b.pop_back();});
    bad_nif([](auto& x){x.nif.patch(x.nif.at["bs"],173);},"unsupported_format");
    bad_nif([](auto& x){x.nif.patch(39,0);},"unsupported_format");
    bad_nif([](auto& x){x.nif.patch(x.offsets[2]+x.blocks[2].at["indices"],99);});
    // The vertex descriptor is one u64; zero both halves so the case really declares no
    // attributes instead of keeping the high word's flag bits.
    bad_nif([](auto& x){const auto at=x.offsets[2]+x.blocks[2].at["descriptor"];x.nif.patch(at,0);x.nif.patch(at+4,0);},"unsupported_feature");
    bad_nif([](auto& x){x.nif.patch(x.offsets[0]+x.blocks[0].at["children"],999);});
    bad_nif([](auto& x){x.nif.patch(x.nif.at["footer"]+4,999);});
    bad_nif([](auto& x){x.nif.patch(x.offsets[2],999);});
    // A shape whose shader ref does not name a lighting shader is no longer fatal: the
    // loader keeps a neutral constant draw and records the substitution per block.
    {
        Fixture substitute;substitute.nif.patch(substitute.offsets[2]+substitute.blocks[2].at["shader"],1);
        Memory sp(substitute);auto loaded=load_fo4_asset(sp,"meshes/test.nif");
        check(loaded.surfaces.size()==2,"a shape without a lighting shader keeps its draw");
        check(std::any_of(loaded.unconsumed_features.begin(),loaded.unconsumed_features.end(),
            [](const auto& note){return note.starts_with("material_synthesized_default:block 2");}),
            "the substitute default material is recorded against its block");
    }
    bad_nif([](auto& x){x.nif.patch(x.offsets[1]+x.blocks[1].at["children"],0);});
    bad_nif([](auto& x){x.nif.patch(x.offsets[1]+x.blocks[1].at["children"]+4,2);},"unsupported_feature");
    bad_nif([](auto& x){x.nif.patch(x.offsets[2]+x.blocks[2].at["vertices"]+8,0x7c00);});
    bad_material([](auto& x){x.b.pop_back();});
    bad_material([](auto& x){x.patch(4,3);},"unsupported_format");
    bad_material([](auto& x){x.patch(x.at["uv"],0x7f800000);});
    // An unknown signature is unsupported_format. (A BGEM signature in a .bgsm file is a
    // separate extension/magic mismatch that the dependency-prefix reader reports; the full
    // material reader accepts the BGEM layout and then fails on its own wire tail.)
    bad_material([](auto& x){x.patch(0,0x58585858);},"unsupported_format");
    bad_material([](auto& x){auto at=x.at["slot0"];Reader r(x.b);r.seek(at);auto n=r.u32();x.b.erase(x.b.begin()+at+4,x.b.begin()+at+4+n);x.patch(at,0);},"missing_asset");
    bad_material([](auto& x){x.patch(x.at["slot0"],0xffffffff);},"resource_limit");
    for(auto flag:{"blend","test","palette"}) {
        Fixture u;u.bgsm.b[u.bgsm.at[flag]]=1;Memory up(u);
        check(!load_fo4_asset(up,"meshes/test.nif").unsupported_features.empty(),"active material feature reported, not fallback");
    }
    for(auto key:{"skin","alpharef","controller"}) {
        Fixture u;u.nif.patch(u.offsets[2]+u.blocks[2].at[key],3);Memory up(u);
        check(!load_fo4_asset(up,"meshes/test.nif").unsupported_features.empty(),"shape unsupported dependency reported");
    }
    for(auto dependency:{"meshes/test.nif","materials/synthetic/test.bgsm","textures/synthetic/albedo.dds"}) {
        Fixture missing;Memory mp(missing);mp.files.erase(dependency);error("missing_asset",[&]{load_fo4_asset(mp,"meshes/test.nif");});
    }
    for(auto path:{"../escape.nif","/root.nif","meshes/../escape.nif","meshes//x.nif"})error("unsafe_path",[&]{load_fo4_asset(p,path);});
    // A cubemap/volume caps bit is a recorded texture degradation, not a refusal: the draw
    // keeps its base-color page and the texture carries the flag forward.
    {
        Fixture cube;cube.texture.patch(112,0x200);Memory cp(cube);
        auto loaded=load_fo4_asset(cp,"meshes/test.nif");
        check(loaded.surfaces.size()==2&&loaded.surfaces[0].diffuse, "cubemap caps do not remove the draw");
        check(loaded.surfaces[0].diffuse->cube_or_volume, "cubemap caps are recorded on the texture");
    }
    // A complete DX10 extension with BC1_UNORM (71) is the ordinary DX10 spelling of the
    // base-color format; the reader admits it as BC1 instead of refusing the draw.
    {
        Fixture dx10;Wire extension;extension.u32(71);extension.u32(3);extension.u32(0);extension.u32(1);extension.u32(0);
        dx10.texture.patch(84,0x30315844);
        dx10.texture.b.insert(dx10.texture.b.begin()+128,extension.b.begin(),extension.b.end());
        Memory dp(dx10);auto loaded=load_fo4_asset(dp,"meshes/test.nif");
        check(loaded.surfaces.size()==2&&loaded.surfaces[0].diffuse&&loaded.surfaces[0].diffuse->format==TextureFormat::Bc1,
            "DX10 BC1_UNORM is admitted as BC1 rather than refused");
    }
    for(int mode:{0,3,4}) {
        Fixture d;if(mode==0)d.texture.b.pop_back();if(mode==3)d.texture.b.push_back(0);
        if(mode==4)d.texture.patch(84,0x30315844); // Separate malformed short extension.
        Memory dp(d);error("malformed_input",[&]{load_fo4_asset(dp,"meshes/test.nif");});
    }
    // Every real filesystem write is beneath the explicitly supplied, new owned root.
    const auto owned=root/"frozen";std::filesystem::create_directories(owned/"MeShEs");
    auto path=owned/"MeShEs"/"TeSt.NiF";{std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(f.nif.b.data()),std::streamsize(f.nif.b.size()));check(bool(out),"fixture write");}
    FrozenRootProvider frozen(owned);check(frozen.read("MESHES\\test.nif")->bytes==f.nif.b,"frozen case/slash");
    error("unsafe_path",[&]{frozen.read("../escape");});
    check(sha256(f.nif.b)==frozen.read("meshes/test.nif")->source.sha256,"native source hash");
}
}
int main(int argc,char** argv) {
    try {
        const bool selected_case=argc==4&&std::string_view(argv[2])=="--case";
        if(argc!=2&&argc!=4)throw Error("invalid_arguments","Pass new owned test directory, optionally fixture root and logical NIF or --case NAME");
        auto root=path_from_utf8(argv[1]);
        if(!root.is_absolute()||root==root.root_path()||root.parent_path()==root.root_path()||!std::filesystem::is_directory(root.parent_path())||std::filesystem::exists(root))throw Error("unsafe_path","Test root must be a new directory beneath an existing non-root parent");
        std::filesystem::create_directory(root);
        struct Cleanup { std::filesystem::path p;~Cleanup(){std::error_code e;std::filesystem::remove_all(p,e);} } cleanup{root};
        Json regression;
        if(selected_case) {
            std::string_view name=argv[3];
            if(name=="depth-limit")regression=run_depth_limit();
            else if(name=="material-nonzero")regression=run_material_nonzero();
            else if(name=="emittance-nonzero")regression=run_emittance_nonzero();
            else if(name=="authored-glass")regression=run_authored_glass();
            else if(name=="authored-opaque-alpha")regression=run_authored_opaque_alpha();
            else if(name=="authored-palette")regression=run_authored_palette();
            else if(name=="fo4-skin-bind")regression=run_fo4_skin_bind();
            else if(name=="texset-cutout")regression=run_texset_cutout();
            else throw Error("invalid_arguments","Unknown asset regression case");
        } else run_synthetic(root);
        Json result=Json::Object{{"ok",true},{"synthetic_tests","passed"},{"checks",checks},{"scope","native asset only; no renderer or CLI acceptance"}};
        if(selected_case)result["regression"]=std::move(regression);
        else if(argc==4) {FrozenRootProvider provider(path_from_utf8(argv[2]));auto actual=load_fo4_asset(provider,argv[3]);result["actual"]=asset_to_json(actual);}
        std::cout<<result.dump()<<'\n';return 0;
    }catch(const Error& e){std::cout<<Json(Json::Object{{"ok",false},{"error",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<'\n';return 1;}
    catch(const std::exception& e){std::cout<<Json(Json::Object{{"ok",false},{"assertion",e.what()}}).dump()<<'\n';return 1;}
}
