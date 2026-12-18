#include "bgs_scene/asset.hpp"
#include <algorithm>
#include <bit>
#include <functional>
#include <iostream>
#include <map>
#include <source_location>

using namespace bgs::scene;
namespace {
constexpr uint32_t none=0xffffffff;
size_t checks=0;
void check(bool v,const char* why){++checks;if(!v)throw std::runtime_error(why);}
struct Wire {
    std::vector<uint8_t> b;std::map<std::string,size_t> at;
    void mark(std::string key){at[std::move(key)]=b.size();}
    void u8(uint8_t v){b.push_back(v);}void u16(uint16_t v){u8(uint8_t(v));u8(uint8_t(v>>8));}
    void u32(uint32_t v){u16(uint16_t(v));u16(uint16_t(v>>16));}void u64(uint64_t v){u32(uint32_t(v));u32(uint32_t(v>>32));}
    void f(float v){u32(std::bit_cast<uint32_t>(v));}void raw(std::string_view s){b.insert(b.end(),s.begin(),s.end());}
    void text(std::string_view s){u32(uint32_t(s.size()));raw(s);}
    void patch(size_t p,uint32_t v){check(p+4<=b.size(),"owned synthetic patch bounds");for(unsigned i=0;i<4;++i)b[p+i]=uint8_t(v>>(8*i));}
};
void net(Wire& w,uint32_t name){w.u32(name);w.u32(0);w.mark("controller");w.u32(none);}
void av(Wire& w,uint32_t name,bool root=false) {
    net(w,name);w.u32(14);w.mark("transform");w.f(root?10.f:1.f);w.f(0);w.f(0);
    const std::array<float,9> rotation=root?std::array<float,9>{0,-1,0,1,0,0,0,0,1}:std::array<float,9>{1,0,0,0,1,0,0,0,1};
    for(float v:rotation)w.f(v);w.f(root?2.f:1.f);w.u32(none);
}
Wire node(uint32_t child,bool transform=false) {
    Wire w;av(w,0,transform);w.u32(1);w.mark("child");w.u32(child);w.mark("effects");w.u32(0);return w;
}
Wire shape(uint32_t shader,bool colors=false) {
    Wire w;av(w,1);for(unsigned i=0;i<4;++i)w.f(1);
    w.mark("skin");w.u32(none);w.mark("shader");w.u32(shader);w.mark("alpha");w.u32(none);
    const uint32_t stride=colors?32:28;
    uint64_t desc=(uint64_t(27|(colors?32:0))<<44)|(stride/4)|(4ULL<<8)|(5ULL<<16)|(6ULL<<20);
    if(colors)desc|=7ULL<<24;
    w.mark("descriptor");w.u64(desc);w.mark("triangles");w.u16(1);w.u16(3);w.mark("data_size");w.u32(stride*3+6);
    w.mark("vertices");
    for(unsigned i=0;i<3;++i){w.f(1.25f+float(i));w.f(-2.5f);w.f(0);w.f(0);w.u16(0xb800);w.u16(0x4000);w.u32(0xff8080);w.u32(0x8080ff);if(colors)w.u32(0xffffffff);}
    w.mark("indices");w.u16(0);w.u16(1);w.u16(2);w.mark("particles");w.u32(0);return w;
}
Wire shader(uint32_t textures) {
    Wire w;w.mark("subtype");w.u32(0);net(w,none);w.mark("flags1");w.u32(0x80000000);w.mark("flags2");w.u32(1);
    w.mark("uv");w.f(.25f);w.f(-.5f);w.f(2);w.f(3);w.mark("textures");w.u32(textures);
    w.mark("emissive");w.f(0);w.f(0);w.f(0);w.f(1);w.mark("clamp");w.u32(2);w.mark("alpha");w.f(1);
    w.mark("refraction");w.f(0);w.mark("glossiness");w.f(31.5f);
    w.f(.25f);w.f(.5f);w.f(.75f);w.f(1.5f);for(unsigned i=0;i<2;++i)w.f(0);return w;
}
Wire textures(std::string_view diffuse="Textures\\Synthetic\\Classic.dds",uint32_t n=9) {
    Wire w;w.mark("count");w.u32(n);
    for(uint32_t i=0;i<n;++i)w.text(i==0?diffuse:i==1?"textures/synthetic/unused_normal.dds":"");return w;
}
Wire dds() {
    Wire w;w.raw("DDS ");w.u32(124);w.u32(0xa1007);w.u32(4);w.u32(4);w.u32(8);w.u32(0);w.u32(2);
    for(unsigned i=0;i<11;++i)w.u32(0);w.u32(32);w.u32(4);w.raw("DXT1");for(unsigned i=0;i<5;++i)w.u32(0);
    w.u32(0x401008);for(unsigned i=0;i<4;++i)w.u32(0);
    for(unsigned i=0;i<2;++i){w.u16(0xf800);w.u16(0x07e0);w.u32(0x39551be4);}return w;
}
struct Fixture {
    std::vector<Wire> blocks;std::vector<uint16_t> types{0,1,2,3};std::vector<size_t> offsets;Wire nif;
    std::vector<std::string> extra_types,extra_names;uint32_t root=0;
    Fixture(){blocks={node(1,true),shape(2),shader(3),textures()};rebuild();}
    // A blended decal: NiAlphaProperty with blend on and the alpha-test bit clear.
    void add_alpha(uint16_t flags,uint8_t threshold=128) {
        Wire w;net(w,0);w.u16(flags);w.u8(threshold);
        blocks.push_back(std::move(w));types.push_back(4);extra_types.push_back("NiAlphaProperty");
        blocks[1].patch(blocks[1].at["alpha"],4u);rebuild();
    }
    void drop_inline_shader() {blocks[1].patch(blocks[1].at["shader"],none);rebuild();}
    void rebuild(){
        check(blocks.size()==types.size(),"classic synthetic type count");Wire w;
        w.raw("Gamebryo File Format, Version 20.2.0.7\n");w.u32(0x14020007);w.u8(1);w.u32(12);w.u32(uint32_t(blocks.size()));w.mark("bs");w.u32(100);
        for(auto s:{"maker","export1","export2"}){w.u8(uint8_t(std::string_view(s).size()));w.raw(s);}
        w.u16(uint16_t(4+extra_types.size()));
        for(auto s:{"BSFadeNode","BSTriShape","BSLightingShaderProperty","BSShaderTextureSet"})w.text(s);
        for(const auto& t:extra_types)w.text(t);
        for(auto t:types)w.u16(t);for(const auto& b:blocks)w.u32(uint32_t(b.b.size()));
        w.u32(uint32_t(3+extra_names.size()));w.u32(32);for(auto s:{"root","shape","not-an-external-material"})w.text(s);
        for(const auto& s:extra_names)w.text(s);w.u32(0);
        offsets.clear();for(const auto& b:blocks){offsets.push_back(w.b.size());w.b.insert(w.b.end(),b.b.begin(),b.b.end());}
        w.mark("footer");w.u32(1);w.u32(root);nif=std::move(w);
    }
};
struct Memory : ResourceProvider {
    std::map<std::string,std::shared_ptr<FileData>> files;std::vector<std::string> reads;
    void put(std::string logical,const Wire& w){auto f=std::make_shared<FileData>();f->bytes=w.b;f->source={logical,{},w.b.size(),sha256(w.b)};files[logical]=f;}
    explicit Memory(const Fixture& f){put("meshes/classic.nif",f.nif);put("textures/synthetic/classic.dds",dds());}
    std::shared_ptr<const FileData> read(std::string_view name)override{auto n=normalize_logical_path(name);reads.push_back(n);auto i=files.find(n);if(i==files.end())throw Error("missing_asset","Missing synthetic required resource");return i->second;}
    std::string scope()const override{return "synthetic-memory";}
};
template<class F>void rejects(std::string_view code,F f,std::source_location loc=std::source_location::current()){
    const auto where="line "+std::to_string(loc.line())+": expected "+std::string(code);
    try{f();}catch(const Error& e){
        if(e.code()!=code)throw std::runtime_error(where+", got "+e.code()+": "+e.what());
        ++checks;return;
    }
    throw std::runtime_error(where+", but the fixture was admitted");
}
void bad(const std::function<void(Fixture&)>& change,std::string_view code="malformed_input",
         std::source_location loc=std::source_location::current()){
    Fixture f;change(f);Memory m(f);rejects(code,[&]{load_skyrim_se_classic_asset(m,"meshes/classic.nif");},loc);
}
Fixture chain(uint32_t depth) {
    Fixture f;f.blocks={shape(1),shader(2),textures()};f.types={1,2,3};
    for(uint32_t i=0;i<depth;++i){auto n=node(i?i+2:0);f.blocks.push_back(std::move(n));f.types.push_back(0);}
    f.root=depth+2;f.rebuild();return f;
}
Json particle_bounds() {
    Fixture empty;Memory no_particles(empty);auto asset=load_skyrim_se_classic_asset(no_particles,"meshes/classic.nif");
    auto metadata=asset.surfaces.at(0).metadata;
    check(metadata["particle_data_size"]==Json(0u),"zero particle marker still closes the supported block");
    // Three half3 positions + three half3 normals + one u16 triangle = 42 B.
    // The nonzero marker is NOT a byte count and need not equal this length.
    Wire payload;
    for(unsigned i=0;i<3;++i){payload.u16(i?0x3c00:0);payload.u16(0);payload.u16(0);}
    for(unsigned i=0;i<3;++i){payload.u16(0);payload.u16(0);payload.u16(0x3c00);}
    payload.u16(0);payload.u16(1);payload.u16(2);
    check(payload.b.size()==42,"synthetic particle arrays have the source-derived byte length");
    Json results=Json::array();
    auto probe=[&](uint32_t marker,size_t bytes,std::string_view expected) {
        Fixture f;auto& shape=f.blocks[1];shape.patch(shape.at["particles"],marker);
        shape.b.insert(shape.b.end(),payload.b.begin(),payload.b.begin()+bytes);f.rebuild();Memory provider(f);
        if(expected=="projected_static") {
            const auto projected=load_skyrim_se_classic_asset(provider,"meshes/classic.nif");
            check(projected.surfaces.size()==1&&projected.surfaces[0].vertices.size()==3&&
                  projected.surfaces[0].indices==std::vector<uint32_t>{0,1,2},"only the original static mesh draws");
            auto metadata=projected.surfaces[0].metadata;
            check(metadata["particle_data_size"]==Json(marker),"authored marker stays in the evidence");
            check(std::find(projected.unsupported_features.begin(),projected.unsupported_features.end(),
                            "particle_geometry_not_drawn:block 1")!=projected.unsupported_features.end(),
                  "excluded particle geometry is recorded per block");
            results.push_back(Json::Object{{"marker",marker},{"payload_bytes",bytes},{"code","projected_static"}});return;
        }
        try {load_skyrim_se_classic_asset(provider,"meshes/classic.nif");}
        catch(const Error& e) {
            check(e.code()==expected,"particle payload bounds misclassified");auto context=e.context();
            check(context["block_source_offset"]==Json(f.offsets[1]),"particle rejection keeps absolute block source offset");
            results.push_back(Json::Object{{"marker",marker},{"payload_bytes",bytes},{"code",e.code()},{"context",std::move(context)}});return;
        }
        throw std::runtime_error("truncated particle arrays must not be admitted");
    };
    for(size_t bytes:{size_t(0),size_t(1),size_t(18),size_t(36),size_t(41)})probe(1,bytes,"malformed_input");
    for(uint32_t marker:{1u,42u,0xffffffffu})probe(marker,payload.b.size(),"projected_static");
    return results;
}
void decal_projection() {
    for(bool ng:{false,true})for(bool rgb:{false,true})for(bool alpha:{false,true})for(bool test:{false,true}) {
        Fixture f;f.blocks[1]=shape(2,true);
        auto& mesh=f.blocks[1];mesh.patch(mesh.at["vertices"]+28,0xdf051225u);
        auto& prop=f.blocks[2];prop.patch(prop.at["flags1"],0x80000000u|(alpha?8:0));
        prop.patch(prop.at["flags2"],1u|(rgb?32:0));
        if(test)f.add_alpha(512,78);else f.rebuild();
        Memory provider(f);const auto a=ng?load_skyrim_ng_asset(provider,"meshes/classic.nif"):load_skyrim_se_classic_asset(provider,"meshes/classic.nif");
        const auto& s=a.surfaces.at(0);
        check(s.vertex_rgb==rgb&&s.vertex_alpha==(test&&alpha),"BS100 lighting channels need independent authorization");
        if(rgb||(test&&alpha))check(s.rgba8.size()==3&&s.rgba8[0]==std::array<uint8_t,4>{37,18,5,223},"RGBA bytes stay in NIF order");
        else check(s.rgba8.empty(),"inert vertex data must not tint a draw");
    }
    // Oil puddle: both Decal/Dynamic Decal, tested depth without writes,
    // NiAlphaProperty SRC_ALPHA/INV_SRC_ALPHA, material opacity exactly one.
    for(bool ng:{false,true})for(bool test:{false,true})for(bool both:{false,true}) {
        Fixture source;
        auto& prop=source.blocks[2];
        prop.patch(prop.at["flags1"],both?0x8e400189u:0x86400189u);
        prop.patch(prop.at["flags2"],0x00208020u);
        source.add_alpha(uint16_t(4333|(test?512:0)),70);
        Memory reader(source);
        const auto layer=ng?load_skyrim_ng_asset(reader,"meshes/classic.nif"):load_skyrim_se_classic_asset(reader,"meshes/classic.nif");
        const auto& m=layer.surfaces.at(0).material;
        check(m.preview_alpha_blend==(both&&!test)&&m.alpha_test==(!both||test),"double-flag decal requires source-over without an authored test");
        if(both&&!test)check(m.alpha==1&&m.z_test&&!m.z_write,"decal opacity and depth state must survive");
        if(test)check(m.alpha_test_ref_authored&&m.alpha_test_ref==70,"decal test must retain its threshold");
    }
    // Blend on, test off: the draw keeps its alpha but is cut at 0.5, and the projection is
    // recorded per block instead of painting a dark sheet where the fringe used to be.
    Fixture blended;blended.add_alpha(1);
    Memory bp(blended);auto decal=load_skyrim_se_classic_asset(bp,"meshes/classic.nif");
    check(decal.surfaces.size()==1,"blended decal keeps one draw");
    check(decal.surfaces[0].material.alpha_test,"decal blend is projected as alpha test");
    check(!decal.surfaces[0].material.alpha_blend,"projected decal no longer blends");
    check(std::find(decal.unsupported_features.begin(),decal.unsupported_features.end(),
        "alpha_blend->alpha_test:block 1")!=decal.unsupported_features.end(),
        "decal projection is recorded in unsupported_features");
    // The same blend bit plus an explicit NiAlphaProperty test is the authored cutout path.
    Fixture tested;tested.add_alpha(uint16_t(1|512));
    Memory tp(tested);auto authored=load_skyrim_se_classic_asset(tp,"meshes/classic.nif");
    check(authored.surfaces[0].material.alpha_test,"authored alpha test survives");
    check(std::find(authored.unsupported_features.begin(),authored.unsupported_features.end(),
        "alpha_blend->alpha_test:block 1")==authored.unsupported_features.end(),
        "an authored cutout is not re-recorded as a blend projection");
    // Blend with no embedded diffuse has nothing to cut against: the draw is left out.
    Fixture nothing;nothing.add_alpha(1);nothing.drop_inline_shader();
    Memory np(nothing);
    try {
        load_skyrim_se_classic_asset(np,"meshes/classic.nif");
        throw std::runtime_error("a blended surface without a diffuse must not become a draw");
    } catch(const Error& e) {
        check(e.code()=="unsupported_feature","decal without diffuse rejects as unsupported_feature");
        check(std::string(e.what()).find("decal_skipped=1")!=std::string::npos,
            "the rejection counts the skipped decal");
    }
}
void glass_projection() {
    Fixture f;f.blocks[2].patch(f.blocks[2].at["alpha"],std::bit_cast<uint32_t>(.25f));f.add_alpha(1);
    for(bool ng:{false,true}) {
        Memory p(f);
        const auto a=ng?load_skyrim_ng_asset(p,"meshes/classic.nif"):load_skyrim_se_classic_asset(p,"meshes/classic.nif");
        const auto& m=a.surfaces.at(0).material;
        check(m.preview_alpha_blend&&m.alpha_blend&&!m.alpha_test&&m.z_test&&!m.z_write&&m.alpha==.25f,
              "NiAlpha blend plus BSLighting fractional alpha survives for TES5 glass");
    }
}
void refraction_projection() {
    // One drawable surface and one refraction plane in the same asset. The
    // first variant matches the fireplace, then isolate the two bits and the
    // nonzero strength so none of the supported observations is incidental.
    for(auto [flags,strength]:{std::pair{0x82418309u,.1f},std::pair{0x80008000u,0.f},
                              std::pair{0x80010000u,0.f},std::pair{0x80000000u,.1f}}) {
        Fixture f;
        f.blocks[0].patch(f.blocks[0].at["child"]-4,2);
        f.blocks[0].patch(f.blocks[0].at["effects"],4);
        f.blocks[0].u32(0);
        auto refract=shader(6);
        refract.patch(refract.at["flags1"],flags);
        refract.patch(refract.at["refraction"],std::bit_cast<uint32_t>(strength));
        f.blocks.push_back(shape(5));f.blocks.push_back(std::move(refract));
        f.blocks.push_back(textures("textures/synthetic/distortion.dds"));
        f.types.insert(f.types.end(),{1,2,3});f.rebuild();
        Memory p(f);p.put("textures/synthetic/distortion.dds",dds());
        const auto projected=load_skyrim_se_classic_asset(p,"meshes/classic.nif");
        check(projected.surfaces.size()==1&&projected.surfaces[0].block_index==1,
              "skip refraction surface without losing its sibling static draw");
        check(std::find(projected.unsupported_features.begin(),projected.unsupported_features.end(),
                        "refraction_not_drawn:block 4")!=projected.unsupported_features.end(),
              "refraction degradation names the skipped shape block");
        check(p.reads==std::vector<std::string>{"meshes/classic.nif","textures/synthetic/classic.dds"},
              "distortion texture is not consumed as diffuse");
    }
}
void pure_glass_and_color_controller() {
    for(bool fire:{false,true}) {
        Fixture f;
        f.blocks[2].patch(f.blocks[2].at["flags1"],0x80000000u|(1u<<(fire?16:15)));
        f.blocks[2].patch(f.blocks[2].at["alpha"],std::bit_cast<uint32_t>(.25f));
        f.blocks.emplace_back();f.types.push_back(4);f.extra_types.emplace_back("BSLightingShaderPropertyColorController");f.rebuild();
        Memory p(f);p.files.erase("textures/synthetic/classic.dds");
        try {
            const auto a=load_skyrim_ng_asset(p,"meshes/classic.nif");
            check(!fire&&a.surfaces.size()==1,"only the non-fire refraction object becomes glass");
            const auto& m=a.surfaces.at(0).material;
            check(m.preview_alpha_blend&&m.alpha==.25f&&!m.z_write&&m.z_test&&!a.surfaces[0].diffuse,
                  "glass keeps authored fractional alpha and never fetches the distortion page");
            for(const auto* note:{"controller_ignored:BSLightingShaderPropertyColorController:block 4","glass_projected_approx:block 1"})
                check(std::find(a.unconsumed_features.begin(),a.unconsumed_features.end(),note)!=a.unconsumed_features.end(),"exact projection note");
        } catch(const Error& e){if(!fire||e.code()!="unsupported_feature")throw;++checks;}
    }
}
void transmissive_vs_decal() {
    for(bool decal:{false,true})for(bool authored_test:{false,true}) {
        Fixture f;auto& shader=f.blocks[2];
        shader.patch(shader.at["subtype"],1);
        shader.patch(shader.at["flags1"],0x80000000u|(decal?(1u<<26):0));
        f.blocks[3]=textures("textures/synthetic/glasstile.dds");
        f.add_alpha(uint16_t(4333|(authored_test?512:0)));
        Memory p(f);p.put("textures/synthetic/glasstile.dds",dds());
        const auto a=load_skyrim_ng_asset(p,"meshes/classic.nif");const auto& m=a.surfaces.at(0).material;
        check(m.preview_alpha_blend==(!decal&&!authored_test)&&m.alpha_test==(decal||authored_test),
            "authored source-over glass uses texture alpha even at scalar alpha 1; decal/cutout stay tested");
    }
}
void actor_partition_tests() {
    // BS100 FaceGen: the partition's first dword is UV, never inline XYZ.
    Fixture f;f.extra_types={"BSDynamicTriShape","BSDismemberSkinInstance","NiSkinPartition"};
    f.blocks[3]=textures("Data\\Textures\\Synthetic\\Classic.dds");
    f.types[1]=4;f.types.push_back(5);f.types.push_back(6);
    auto& sh=f.blocks[1];sh.patch(sh.at["skin"],4);sh.b.resize(sh.at["descriptor"]);
    constexpr uint64_t descriptor=(uint64_t(2|64)<<44)|1;
    sh.u64(descriptor);sh.u16(0);sh.u16(3);sh.u32(0);sh.u32(0);sh.mark("dynamic_size");sh.u32(48);
    for(int i=0;i<3;++i){sh.f(float(i));sh.f(1);sh.f(float(100+i));sh.f(0);}
    Wire skin;skin.u32(none);skin.u32(5);skin.u32(0);skin.u32(0);skin.u32(1);skin.u16(0x101);skin.u16(32);
    Wire part;part.u32(1);part.u32(12);part.u32(4);part.u64(descriptor);
    for(int i=0;i<3;++i){part.u16(0x3800);part.u16(0x3c00);}
    part.u16(3);part.u16(1);part.u16(0);part.u16(0);part.u16(0);
    for(int i=0;i<6;++i)part.u8(0);
    part.u64(descriptor);part.u16(0);part.u16(1);part.u16(2);
    f.blocks.push_back(skin);f.blocks.push_back(part);f.rebuild();Memory src(f);
    const auto actor=load_skyrim_ng_asset(src,"meshes/classic.nif");
    const auto& face=actor.surfaces.at(0);
    check(face.material.diffuse_logical=="textures/synthetic/classic.dds",
        "FaceGen texture dependencies strip only the leading Data component");
    check(face.vertices.at(2).position.z==102.f&&face.vertices.at(0).uv.x==.5f&&face.indices.at(2)==2,
        "dynamic actor must pair authored XYZ with partition UV and global triangle indices");
    // Geometry starts in shape-local space. Move only the vertex selected by
    // the partition map, through a rotated and scaled root, in world units.
    auto weighted=f;Wire binding;
    binding.u32(none);binding.u32(5);binding.u32(0);binding.u32(1);binding.u32(0);
    binding.u32(1);binding.u16(0x101);binding.u16(32);weighted.blocks[4]=binding;
    Wire lanes=part;lanes.b.resize(32);
    lanes.u16(1);lanes.u16(1);lanes.u16(1);lanes.u16(0);lanes.u16(4);lanes.u16(0);
    lanes.u8(1);lanes.u16(2);lanes.u8(1);lanes.f(1);lanes.f(0);lanes.f(0);lanes.f(0);
    lanes.u8(0);lanes.u8(1);lanes.u32(0);lanes.u16(0);lanes.u64(descriptor);
    lanes.u16(0);lanes.u16(1);lanes.u16(2);weighted.blocks[5]=lanes;weighted.rebuild();Memory posed(weighted);
    Mat4 delta;delta.m[3]=8;
    auto moving=load_skyrim_actor_asset(posed,"meshes/classic.nif","skyrim-ng",{{"root",delta}});
    const auto& body=moving.surfaces.front();
    for(size_t i=0;i<3;++i) {
        const auto a=transform_point(face.world,face.vertices[i].position);
        const auto b=transform_point(body.world,body.vertices[i].position);
        check(b.x-a.x==(i==2?8.f:0.f)&&b.y==a.y&&b.z==a.z,"BS100 must respect partition remap and local basis");
    }
    check(std::any_of(moving.unconsumed_features.begin(),moving.unconsumed_features.end(),
        [](auto& note){return note.starts_with("actor_idle_pose_partial:");}),"untouched vertices must report partial pose");
    // Mixed FaceGeom: two meshes may have the same identity node and head
    // reference but positions in different frames. Never infer this by height.
    auto facial=[&](float bind_z,bool truncate=false) {
        auto g=f;g.extra_types.push_back("NiSkinData");
        g.extra_names={"BSFaceGenNiNodeSkinned","NPC Head [Head]"};
        Wire parent;av(parent,3);parent.patch(parent.at["transform"],0);
        parent.u32(3);parent.u32(1);parent.u32(7);parent.u32(8);parent.u32(0);
        g.blocks[0]=parent;g.blocks[1].patch(g.blocks[1].at["transform"],0);
        Wire bones;bones.u32(6);bones.u32(5);bones.u32(0);bones.u32(2);bones.u32(8);bones.u32(7);
        bones.u32(1);bones.u16(0x101);bones.u16(32);g.blocks[4]=bones;
        Wire data;auto transform=[&](float z) {
            for(int i=0;i<9;++i)data.f(i%4==0?1.f:0.f);
            data.f(0);data.f(0);data.f(z);data.f(1);
        };
        transform(0);data.u32(2);data.u8(1);
        for(const float z:{-40.f,bind_z}) {
            transform(z);for(int k=0;k<4;++k)data.f(0);
            data.u16(1);data.u16(0);data.f(1);
        }
        if(truncate)data.b.pop_back();
        Wire head;av(head,4);head.patch(head.at["transform"],0);
        head.patch(head.at["transform"]+8,std::bit_cast<uint32_t>(100.f));head.u32(0);head.u32(0);
        Wire other;av(other,1);other.u32(0);other.u32(0);
        g.blocks.insert(g.blocks.end(),{data,head,other});g.types.insert(g.types.end(),{7,0,0});g.rebuild();
        Memory bytes(g);return load_skyrim_se_classic_asset(bytes,"meshes/classic.nif");
    };
    check(facial(0).surfaces.at(0).world.m[11]==100.f,"head-local face attaches at referenced head");
    check(facial(-100).surfaces.at(0).world.m[11]==0.f,"model-space face must not receive the head offset twice");
    check(facial(-75).surfaces.at(0).world.m[11]==25.f,"preserve partial authored inverse bind");
    const auto degraded=facial(-100,true);
    check(degraded.surfaces.at(0).world.m[11]==100.f&&std::any_of(degraded.unconsumed_features.begin(),degraded.unconsumed_features.end(),
        [](auto& note){return note.starts_with("facegen_head_bind_unavailable:");}),"bad optional bind keeps the previous projection with evidence");
    auto wrong=f;wrong.blocks[1].patch(wrong.blocks[1].at["dynamic_size"],32);wrong.rebuild();Memory bad_size(wrong);
    rejects("malformed_input",[&]{load_skyrim_ng_asset(bad_size,"meshes/classic.nif");});
    auto bad_skin=f;bad_skin.blocks[4].b.pop_back();bad_skin.rebuild();Memory bad_extent(bad_skin);
    rejects("malformed_input",[&]{load_skyrim_ng_asset(bad_extent,"meshes/classic.nif");});
}
void legacy_vertex_frames() {
    // A separate NiTriShapeData can omit the entire T/B array or contain a
    // zero or collinear lane after a good vertex. All must remain drawable.
    for(bool authored:{false,true}) {
        Fixture f;f.extra_types={"NiTriShape","NiTriShapeData"};f.types={0,4,2,3,5};
        Wire shape;av(shape,1);shape.u32(4);shape.u32(none);shape.u64(0);shape.u8(0);shape.u32(2);shape.u32(none);
        Wire d;d.u32(0);d.u16(3);d.u8(0);d.u8(0);d.u8(1);
        auto point=[&](float x,float y,float z){d.f(x);d.f(y);d.f(z);};
        point(0,0,0);point(1,0,0);point(0,1,0);d.u16(authored?0x1001:1);d.u32(0);d.u8(1);
        point(0,0,1);point(0,0,1);point(1,0,0);
        if(authored) {
            point(0,1,0);point(0,0,0);point(1,0,0);
            point(1,0,0);point(0,1,0);point(0,1,0);
        }
        point(0,0,0);d.f(1);d.u8(0);
        d.f(0);d.f(0);d.f(1);d.f(0);d.f(0);d.f(1);
        d.u16(0);d.u32(none); // consistency flags, optional additional geometry
        d.u16(1);d.u32(3);d.u8(1);d.u16(0);d.u16(1);d.u16(2);d.u16(0);
        f.blocks[1]=std::move(shape);f.blocks.push_back(std::move(d));f.rebuild();Memory m(f);
        const auto asset=load_skyrim_se_classic_asset(m,"meshes/classic.nif");
        const auto& frames=asset.surfaces.at(0).frames;
        check(frames.size()==3,"classic frame count");
        if(authored)check(frames[0].tangent.y==1&&frames[0].handedness==-1,"valid mirrored authored frame retained");
        for(const auto& frame:frames) {
            const auto& a=frame.normal;const auto& b=frame.tangent;
            check((frame.handedness==1||frame.handedness==-1)&&
                (a.y*b.z!=a.z*b.y||a.z*b.x!=a.x*b.z||a.x*b.y!=a.y*b.x),"classic fallback frame must pass export admission");
        }
        check(std::find(asset.unsupported_features.begin(),asset.unsupported_features.end(),
            "shading_frame_admitted_as_default:NiTriShapeData")!=asset.unsupported_features.end(),"fallback logged for missing or bad frames");
    }
}
void tests() {
    legacy_vertex_frames();
    {
        Fixture leaf;leaf.types[0]=4;leaf.extra_types.push_back("BSLeafAnimNode");
        leaf.blocks[3]=textures("skyrimhd\\build\\pc\\data\\textures\\synthetic\\classic.dds");leaf.rebuild();
        Memory source(leaf);const auto shrub=load_skyrim_ng_asset(source,"meshes/classic.nif");
        check(shrub.surfaces.size()==1&&shrub.surfaces.front().material.diffuse_logical=="textures/synthetic/classic.dds",
            "static leaf node must retain its child and use the real texture after removing the known authoring prefix");
        // DLC-authored models keep the same redundant build root as the base game
        // (DLC02 spiky-grass ash variants are the observed case), not only skyrimhd.
        Fixture ash;ash.types[0]=4;ash.extra_types.push_back("BSLeafAnimNode");
        ash.blocks[3]=textures("dlc02\\build\\pc\\data\\textures\\synthetic\\classic.dds");ash.rebuild();
        Memory ash_source(ash);const auto grass=load_skyrim_ng_asset(ash_source,"meshes/classic.nif");
        check(grass.surfaces.size()==1&&grass.surfaces.front().material.diffuse_logical=="textures/synthetic/classic.dds",
            "a DLC authoring build root is removed like the base-game one");
    }
    {   // The same words deeper in a real texture path are not an authoring root and
        // must not be rewritten.
        Fixture f;f.blocks[3]=textures("textures/synthetic/build/pc/data/classic.dds");f.rebuild();
        Memory p(f);p.put("textures/synthetic/build/pc/data/classic.dds",dds());
        const auto a=load_skyrim_ng_asset(p,"meshes/classic.nif");
        check(a.surfaces.size()==1&&a.surfaces.front().material.diffuse_logical=="textures/synthetic/build/pc/data/classic.dds",
            "build/pc/data inside an already-Data-relative path is not a stripped authoring root");
    }
    actor_partition_tests();
    transmissive_vs_decal();
    {
        Fixture f;auto& s=f.blocks[2];s.patch(s.at["flags2"],1|(1<<6));
        s.patch(s.at["emissive"],std::bit_cast<uint32_t>(.5f));s.patch(s.at["emissive"]+12,std::bit_cast<uint32_t>(2.f));
        Wire tex;tex.u32(3);tex.text("textures/synthetic/classic.dds");tex.text("");tex.text("textures/synthetic/actual_g.dds");
        f.blocks[3]=std::move(tex);f.rebuild();Memory p(f);p.put("textures/synthetic/actual_g.dds",dds());
        const auto a=load_skyrim_se_classic_asset(p,"meshes/classic.nif");const auto& s0=a.surfaces.at(0);
        check(s0.material.emissive&&s0.material.emissive->color.x==.5f&&s0.material.emissive->multiplier==2&&
              s0.emissive_texture&&s0.emissive_texture->file->source.logical_path=="textures/synthetic/actual_g.dds",
              "Glow_Map binds slot 2, and carries authored RGB and strength");
        for(bool ng:{false,true}) {
            Memory absent(f);
            const auto fallback=ng?load_skyrim_ng_asset(absent,"meshes/classic.nif"):load_skyrim_se_classic_asset(absent,"meshes/classic.nif");
            const auto& kept=fallback.surfaces.at(0);
            check(kept.diffuse&&!kept.material.emissive&&!kept.emissive_texture&&fallback.required_files.size()==2,
                  "absent glow disables emission but retains diffuse and geometry");
            check(std::any_of(fallback.unconsumed_features.begin(),fallback.unconsumed_features.end(),[](const auto& note){
                return note=="optional_texture_missing:glow:textures/synthetic/actual_g.dds";
            }),"missing glow named in the projection receipt for both TES5 builds");
        }
    }
    for(bool own:{false,true})for(bool glow:{false,true})for(bool page:{false,true}) {
        Fixture f;auto& s=f.blocks[2];s.patch(s.at["flags1"],0x80000000u|(own?(1u<<22):0));
        s.patch(s.at["flags2"],1u|(glow?(1u<<6):0));s.patch(s.at["emissive"],std::bit_cast<uint32_t>(.5f));
        Wire tex;tex.u32(3);tex.text("textures/synthetic/classic.dds");tex.text("");tex.text(page?"textures/synthetic/actual_g.dds":"");
        f.blocks[3]=std::move(tex);f.rebuild();Memory p(f);p.put("textures/synthetic/actual_g.dds",dds());
        const auto a=load_skyrim_ng_asset(p,"meshes/classic.nif");const auto& surface=a.surfaces.at(0);
        check(bool(surface.material.emissive)==(own||(glow&&page)),"nonzero emissive RGB alone never enables emission; glow flag needs its actual slot");
        check(bool(surface.emissive_texture)==(page&&(own||glow)),"Own_Emit must sample a real authored _g mask even when Glow_Map bit is absent");
    }
    pure_glass_and_color_controller();
    decal_projection();
    glass_projection();
    refraction_projection();
    particle_bounds();
    Fixture f;Memory p(f);auto a=load_skyrim_se_classic_asset(p,"MESHES\\CLASSIC.NIF");
    check(a.game=="skyrim-se-classic"&&a.surfaces.size()==1&&a.required_files.size()==2,"classic closes one embedded draw with NIF + diffuse only");
    check(a.unsupported_features==std::vector<std::string>{"shading_frame_admitted_as_default:BSTriShape"},
          "the synthetic non-unit shading frame is explicitly degraded and the static surface still draws");
    const auto& s=a.surfaces[0];
    check(s.vertices.size()==3&&s.indices==std::vector<uint32_t>{0,1,2},"BS100 u16 triangles and u16 vertices");
    check(s.vertices[0].position.x==1.25f&&s.vertices[0].position.y==-2.5f,"BS100 positions forced f32 with FULLPREC clear");
    check(s.vertices[0].uv.x==-.5f&&s.vertices[0].uv.y==2,"actual source half UV at offset16, no flip");
    auto point=transform_point(s.world,s.vertices[0].position);check(point.x==15&&point.y==4.5f,"classic parent*local TRS composition");
    check(s.material.source.sha256==a.nif.sha256&&s.material.root_template.empty(),"embedded material source is real NIF, no invented BGSM/root");
    check(s.material.uv_scale.x==2&&s.material.uv_scale.y==3&&s.material.uv_offset.x==.25f,"typed classic shader UV projection");
    check(s.material.wrap_u&&!s.material.wrap_v&&s.material.z_test&&s.material.z_write,"classic clamp bits and depth flags");
    check(s.material.tes5_specular.has_value(),"embedded lighting carries authored high-light metadata");
    const auto& h=*s.material.tes5_specular;
    check(h.shader_block==2&&h.source_offset==f.offsets[2]+f.blocks[2].at["glossiness"],"specular identity is the actual shader block and source span");
    check(h.glossiness==31.5f&&h.strength==1.5f&&h.color.x==.25f&&h.color.y==.5f&&h.color.z==.75f,
          "specular values are authored, not rescaled, clamped or interpreted");
    auto meta=s.material.metadata;check(meta["kind"]==Json("embedded_nif_lighting")&&meta["shader_block_index"]==Json(uint32_t(2))&&meta["texture_set_block_index"]==Json(uint32_t(3)),"embedded material identity");
    check(s.diffuse->mips.size()==2&&s.diffuse->mips.back().width==2,"declared DDS chain need not reach one texel");
    check(p.reads==std::vector<std::string>{"meshes/classic.nif","textures/synthetic/classic.dds"},"no unused normal or shader Name opens");
    // Identical BS100 bytes do not identify a runtime. The selected input line
    // owns identity, and its provider owns the actual diffuse (including mips).
    Memory ng(f);auto ng_dds=dds();ng_dds.b[136]^=1;ng.put("textures/synthetic/classic.dds",ng_dds);
    auto ng_asset=load_skyrim_ng_asset(ng,"MESHES\\CLASSIC.NIF");
    check(ng_asset.game=="skyrim-ng"&&a.game=="skyrim-se-classic","explicit NG and classic identities remain distinct");
    check(ng_asset.nif.sha256==a.nif.sha256,"same NIF profile is reusable without runtime detection");
    const auto& ns=ng_asset.surfaces.at(0);
    check(ns.material.source.sha256==ng_asset.nif.sha256&&ns.material.root_template.empty(),"NG inline material is not fake BGSM");
    check(ns.diffuse->file->source.sha256==sha256(ng_dds.b)&&ns.diffuse->file->source.sha256!=s.diffuse->file->source.sha256,"NG consumes its provider's distinct lower mip bytes");
    check(ns.diffuse->mips.size()==2&&ns.diffuse->mips.back().width==2,"NG retains the declared partial mip chain");
    check(ns.vertices.size()==s.vertices.size()&&ns.indices==s.indices&&ns.vertices[0].uv.x==s.vertices[0].uv.x,"NG reuses raw geometry and UV without reinterpretation");
    check(ng.reads==std::vector<std::string>{"meshes/classic.nif","textures/synthetic/classic.dds"},"NG reads NIF and its diffuse only");
    {Memory missing(f);missing.files.erase("textures/synthetic/classic.dds");rejects("missing_asset",[&]{load_skyrim_ng_asset(missing,"meshes/classic.nif");});}
    {Fixture wrong;wrong.nif.patch(wrong.nif.at["bs"],130);Memory m(wrong);rejects("unsupported_format",[&]{load_skyrim_ng_asset(m,"meshes/classic.nif");});}
    Fixture early;early.blocks={node(1),shape(3),textures(),shader(2)};early.types={0,1,3,2};early.rebuild();Memory e(early);
    check(load_skyrim_se_classic_asset(e,"meshes/classic.nif").surfaces.size()==1,"texture-set resolution independent of block order");
    Fixture named;named.blocks[2].patch(4,2);named.rebuild();Memory n(named);
    check(load_skyrim_se_classic_asset(n,"meshes/classic.nif").surfaces.size()==1,"nonempty classic shader Name is not external BGSM");
    for(uint32_t mode=0;mode<4;++mode){Fixture x;x.blocks[2].patch(x.blocks[2].at["clamp"],mode);x.rebuild();Memory m(x);auto material=load_skyrim_se_classic_asset(m,"meshes/classic.nif").surfaces[0].material;check(material.wrap_u==bool(mode&2)&&material.wrap_v==bool(mode&1),"all classic clamp modes");}
    bad([](auto& x){x.nif.b.resize(20);});
    bad([](auto& x){x.nif.patch(x.nif.at["bs"],130);},"unsupported_format");
    rejects("unsupported_format",[&]{load_fo4_asset(p,"meshes/classic.nif");});
    bad([](auto& x){x.blocks[1].b.pop_back();x.rebuild();});
    bad([](auto& x){x.blocks[1].patch(x.blocks[1].at["triangles"],0xffff);x.rebuild();});
    bad([](auto& x){x.blocks[1].patch(x.blocks[1].at["data_size"],0xffff);x.rebuild();});
    bad([](auto& x){x.blocks[1].patch(x.blocks[1].at["indices"],99);x.rebuild();});
    // Zero stride contradicts the declared vertex data size; the wire is malformed.
    bad([](auto& x){x.blocks[1].patch(x.blocks[1].at["descriptor"],0);x.rebuild();});
    bad([](auto& x){x.blocks[1].patch(x.blocks[1].at["vertices"]+16,0x7c00);x.rebuild();});
    bad([](auto& x){x.blocks[2].patch(x.blocks[2].at["uv"],0x7f800000);x.rebuild();});
    bad([](auto& x){x.blocks[1].patch(x.blocks[1].at["shader"],999);x.rebuild();});
    {Fixture x;x.blocks[1].patch(x.blocks[1].at["shader"],3);x.rebuild();Memory m(x);
     const auto projected=load_skyrim_se_classic_asset(m,"meshes/classic.nif");
     check(projected.surfaces.size()==1&&!projected.surfaces[0].diffuse&&!projected.surfaces[0].material.tes5_specular&&
           projected.surfaces[0].material.root_template=="synthesized-default",
           "non-lighting shader reference retains the static mesh with a default material");
     check(std::find(projected.unsupported_features.begin(),projected.unsupported_features.end(),
                     "shader_property_missing_admitted_as_default")!=projected.unsupported_features.end(),
           "missing lighting shader is recorded");}
    bad([](auto& x){x.blocks[2].patch(x.blocks[2].at["textures"],999);x.rebuild();});
    bad([](auto& x){x.blocks[2].patch(x.blocks[2].at["textures"],0);x.rebuild();});
    {Fixture x;x.blocks[2].patch(x.blocks[2].at["subtype"],1);x.rebuild();Memory m(x);
     const auto projected=load_skyrim_se_classic_asset(m,"meshes/classic.nif");
     check(projected.surfaces.size()==1&&bool(projected.surfaces[0].diffuse)&&
           std::find(projected.unsupported_features.begin(),projected.unsupported_features.end(),
                     "lighting_subtype_admitted_as_default:1")!=projected.unsupported_features.end(),
           "extra lighting subtype is recorded and retains slot-0 diffuse");}
    bad([](auto& x){x.blocks[3]=textures("",9);x.rebuild();},"missing_asset");
    bad([](auto& x){x.blocks[3]=textures("../escape.dds",9);x.rebuild();},"unsafe_path");
    {Fixture x;x.blocks[3]=textures("textures/synthetic/classic.dds",8);x.rebuild();Memory m(x);
     const auto projected=load_skyrim_se_classic_asset(m,"meshes/classic.nif");
     check(projected.surfaces.size()==1&&bool(projected.surfaces[0].diffuse)&&
           std::find(projected.unsupported_features.begin(),projected.unsupported_features.end(),
                     "classic texture-set slot count admitted:8")!=projected.unsupported_features.end(),
           "short declared texture set keeps slot 0 and records the degradation");}
    bad([](auto& x){x.blocks[3].patch(4,0xffffffff);x.rebuild();},"resource_limit");
    bad([](auto& x){x.blocks[0].patch(x.blocks[0].at["effects"],1);x.blocks[0].u32(3);x.rebuild();},"unsupported_feature");
    bad([](auto& x){x.blocks[0].patch(x.blocks[0].at["effects"],2);x.rebuild();});
    bad([](auto& x){x.blocks[0].patch(x.blocks[0].at["child"],0);x.rebuild();});
    for(auto key:{"skin","alpha","controller"}){Fixture x;x.blocks[1].patch(x.blocks[1].at[key],3);x.rebuild();Memory m(x);check(!load_skyrim_se_classic_asset(m,"meshes/classic.nif").unsupported_features.empty(),"classic unsupported draw dependencies retained");}
    for(auto [field,bits]:{std::pair{"flags1",8u},std::pair{"flags1",16u},std::pair{"flags1",0x80080000u},std::pair{"flags2",33u},std::pair{"flags2",0x20000001u}}){Fixture x;x.blocks[2].patch(x.blocks[2].at[field],bits);x.rebuild();Memory m(x);check(!load_skyrim_se_classic_asset(m,"meshes/classic.nif").unsupported_features.empty(),"alpha/palette/vertex colors/tree are not silently opaque");}
    {Fixture x;x.blocks[1]=shape(2,true);x.rebuild();Memory m(x);check(!load_skyrim_se_classic_asset(m,"meshes/classic.nif").unsupported_features.empty(),"descriptor vertex colors explicitly unsupported");}
    {Fixture x;x.blocks[2].patch(x.blocks[2].at["alpha"],std::bit_cast<uint32_t>(.5f));x.rebuild();Memory m(x);check(!load_skyrim_se_classic_asset(m,"meshes/classic.nif").unsupported_features.empty(),"nonopaque classic alpha rejected for drawing");}
    {Memory m(f);m.files.erase("textures/synthetic/classic.dds");rejects("missing_asset",[&]{load_skyrim_se_classic_asset(m,"meshes/classic.nif");});}
    for(auto path:{"../bad.nif","/bad.nif","meshes/../bad.nif"})rejects("unsafe_path",[&]{load_skyrim_se_classic_asset(p,path);});
    auto boundary=chain(512);Memory b(boundary);check(load_skyrim_se_classic_asset(b,"meshes/classic.nif").surfaces.size()==1,"classic depth512 remains valid");
    auto excessive=chain(513);Memory deep(excessive);rejects("resource_limit",[&]{load_skyrim_se_classic_asset(deep,"meshes/classic.nif");});
}
}
int main(int argc,char** argv){
    try {
        // The full synthetic suite is in memory. CTest needs no scratch directory;
        // the existing explicit-root interface still supports real fixtures.
        if(argc==1) {
            tests();
            std::cout<<Json(Json::Object{{"ok",true},{"checks",checks},
                {"scope","classic native assets only; no renderer acceptance"}}).dump()<<'\n';
            return 0;
        }
        const bool selected=argc==4&&std::string_view(argv[2])=="--case";
        if(argc!=2&&argc!=4)throw Error("invalid_arguments","Pass a new owned test root and optionally fixture root plus logical NIF");
        auto root=path_from_utf8(argv[1]);
        if(!root.is_absolute()||root.parent_path()==root.root_path()||root==root.root_path()||!std::filesystem::is_directory(root.parent_path())||std::filesystem::exists(root))throw Error("unsafe_path","Tests need a new explicit owned directory below a non-root parent");
        std::filesystem::create_directory(root);
        struct Cleanup{std::filesystem::path p;~Cleanup(){std::error_code ec;std::filesystem::remove_all(p,ec);}}cleanup{root};
        Json regression;
        if(selected) {
            if(std::string_view(argv[3])!="particle-bounds")throw Error("invalid_arguments","Unknown classic regression case");
            regression=particle_bounds();
        } else tests();
        Json result=Json::Object{{"ok",true},{"checks",checks},{"scope","classic native assets only; no renderer acceptance"}};
        if(selected)result["particle_classifications"]=std::move(regression);
        else if(argc==4){FrozenRootProvider provider(path_from_utf8(argv[2]));result["actual"]=asset_to_json(load_skyrim_se_classic_asset(provider,argv[3]));}
        std::cout<<result.dump()<<'\n';return 0;
    }catch(const Error& e){std::cout<<Json(Json::Object{{"ok",false},{"error",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<'\n';return 1;}
    catch(const std::exception& e){std::cout<<Json(Json::Object{{"ok",false},{"assertion",e.what()}}).dump()<<'\n';return 1;}
}
