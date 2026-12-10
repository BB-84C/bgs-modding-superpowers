#include "bgs_scene/lit_asset.hpp"
#include "lit_material_fixture.hpp"
#include <cmath>
#include <iostream>
#include <type_traits>

using namespace lit_fixture;
namespace {
size_t checks{};
void require(bool ok,const char* why) {++checks;if(!ok)throw std::runtime_error(why);}
// Not named near/far: Windows SDK headers define those as macros.
bool close_to(float a,float b) {return std::abs(a-b)<0.000002f;}
StarfieldLitMaterial project(LitTiny& t,StarfieldBaseMapContext ctx=context()) {
    auto input=t.build();auto out=project_starfield_lit_material(input,query,ctx);
    require(out.base.source.sha256==input.source.sha256,"CDB source identity lost");return out;
}
template<class F>void rejects(F&& f,std::string_view code="unsupported_starfield_lit_material") {
    try {f();}catch(const Error& e){require(e.code()==code,"lit rejection used the wrong typed error code");return;}
    throw std::runtime_error("unsupported lit projection accepted");
}
void roles_defaults_and_raw() {
    LitTiny t;t.path(1,"tests/normal.dds");t.path(3,"tests/rough.dds");
    t.path(9,"");t.strength(0.33f);t.replacement_value(4,true,{1,1,1,1});
    t.null_enabled(0,{1,1,1,1});t.null_enabled(1,{0.501961f,0.501961f,1,1});
    t.add(100,t.layered_emissive,word(0,1));auto out=project(t);
    require(out.bindings[0].kind==LitBindingKind::texture&&out.base.diffuse_logical==out.bindings[0].logical_path,"actual color path required");
    require(out.bindings[1].logical_path=="textures/tests/normal.dds"&&out.bindings[2].logical_path=="textures/tests/rough.dds","wire slots 1 and 3 must map to roles 1 and 2");
    require(close_to(out.normal_strength,0.33f),"normal strength must come from floatParam");
    require(out.bindings[3].kind==LitBindingKind::authored_constant&&out.bindings[3].constant[0]==1,"metalness comes from enabled white bits, not asset name");
    require(out.bindings[4].kind==LitBindingKind::reference_default&&out.bindings[4].constant[0]==1,"AO1 must remain a reference default");
    const auto evidence=out.evidence.dump();
    require(evidence.find("reference-not-game")!=std::string::npos&&evidence.find("normal_strength")!=std::string::npos,"reference scope and scalar provenance missing");
    require(out.bindings[3].evidence.dump().find("value_bits")!=std::string::npos,"replacement raw float bits missing");
    LitTiny d;auto defaults=project(d);
    require(defaults.normal_strength==1&&defaults.bindings[1].constant==std::array<float,4>{0,0,1,1},"explicit reference flat normal/strength defaults");
    require(defaults.bindings[2].constant[0]==0&&defaults.bindings[3].constant[0]==0,"rough and metal reference zero");
    for(size_t i=1;i<5;++i)require(defaults.bindings[i].kind==LitBindingKind::reference_default&&defaults.bindings[i].logical_path.empty(),"no fabricated default texture files");
}
void nulls_replacements_and_packing() {
    LitTiny null;null.null_enabled(4,{1,1,1,1});require(project(null).bindings[3].kind==LitBindingKind::reference_default,"null Enabled must not enable a replacement");
    LitTiny yes;yes.replacement_value(4,true,{1,1,1,1});yes.null_value(103,yes.replacement,4);
    require(project(yes).bindings[3].constant[0]==1,"null DIFF must retain prior true");
    LitTiny no;no.replacement_value(4,false,{1,1,1,1});no.null_value(103,no.replacement,4);
    require(project(no).bindings[3].kind==LitBindingKind::reference_default,"null DIFF must retain prior false");
    LitTiny clear;clear.replacement_value(4,true,{1,1,1,1});clear.replacement_value(4,false,{1,1,1,1});
    require(project(clear).bindings[3].kind==LitBindingKind::reference_default,"observed false clears enabled bit");
    LitTiny scalar;scalar.replacement_value(3,true,{0.5f,-2,4,1});scalar.replacement_value(4,true,{0.5f,0,0,1});
    auto out=project(scalar);require(close_to(out.bindings[2].constant[0],128.0f/255)&&close_to(out.bindings[3].constant[0],128.0f/255),"scalar conversion must pack first and stay linear");
    LitTiny normal;normal.replacement_value(1,true,{0.5f,0.25f,1,1});auto n=project(normal).bindings[1];
    require(close_to(n.constant[0],2*128.0f/255-1)&&close_to(n.constant[1],2*64.0f/255-1),"normal replacement XY must unpack to signed, no sRGB");
    LitTiny priority;priority.path(1,"tests/real.dds");priority.replacement_value(1,true,{0,0,1,1});
    auto p=project(priority).bindings[1];require(p.kind==LitBindingKind::texture&&p.logical_path=="textures/tests/real.dds","nonnull file always wins; loading is an assembler obligation");
    LitTiny lo;lo.strength(-1);require(project(lo).normal_strength==0,"strength lower clamp");
    LitTiny hi;hi.strength(2,2);require(project(hi).normal_strength==1,"TextureSet floatParam has one destination even for nonzero component slot");
}
void component_order_and_copy() {
    LitTiny a;a.path(1,"tests/first.dds",false);a.path(1,"tests/replacement.dds");a.path(1,"tests/late.dds",false);
    require(project(a).bindings[1].logical_path=="textures/tests/replacement.dds","MR overwrites file in insertion order, not event-last");
    LitTiny b;b.path(1,"tests/mr.dds");b.path(1,"tests/ignored.dds",false);
    require(project(b).bindings[1].logical_path=="textures/tests/mr.dds","TextureFile cannot overwrite nonempty MR");
    LitTiny empty;empty.path(1,"tests/first.dds",false);empty.path(1,"");empty.replacement_value(1,true,{0.5f,0.5f,1,1});
    require(project(empty).bindings[1].kind==LitBindingKind::authored_constant,"MR empty clears prior file and exposes enabled constant");
    // Give TextureSet103 a derived base108. An unconsumed event must trigger
    // its copy before the late base update (same structural rule as old RGB).
    LitTiny copy;
    auto& objects=copy.f.body.front().second;
    // LIST prefix is type+count; all Tiny object rows have 21-byte stride.
    // Database resolves a raw base only when that base was allocated EARLIER
    // (container.cpp base_resolution), so insert 108 before 103's row.
    size_t row103=0;
    for(size_t row=8;row+21<=objects.size();row+=21) {
        uint32_t id=0;for(unsigned i=0;i<4;++i)id|=uint32_t(objects[row+12+i])<<(8*i);
        if(id==103) {row103=row;for(unsigned i=0;i<4;++i)objects[row+16+i]=uint8_t(108U>>(8*i));}
    }
    require(row103!=0,"fixture object 103 row not found");
    uint32_t rows=0;for(unsigned i=0;i<4;++i)rows|=uint32_t(objects[4+i])<<(8*i);
    for(unsigned i=0;i<4;++i)objects[4+i]=uint8_t((rows+1)>>(8*i));
    const auto base_row=Fixture::object({108,8,9},108,5);
    objects.insert(objects.begin()+std::ptrdiff_t(row103),base_row.begin(),base_row.end());
    copy.entries.erase(std::remove_if(copy.entries.begin(),copy.entries.end(),[](const Tiny::Entry& e){return e.db==103;}),copy.entries.end());
    Bytes white=word(1,1);append(white,floats({1,1,1,1}));copy.add(108,copy.replacement,white,4);
    auto ignored=copy.f.cls("BSMaterial::MipBiasSetting",{});copy.add(103,ignored,{});
    Bytes black=word(0,1);append(black,floats({0,0,0,1}));copy.add(108,copy.replacement,black,4);
    copy.path(0,"tests/diffuse.dds");
    require(project(copy).bindings[3].constant[0]==1,"early skipped event must snapshot base replacement before late update");
}
void strict_negative_and_old_seams() {
    LitTiny later(true);later.bool_value(105,false);
    auto old_input=later.build();require(!project_starfield_base_map(old_input,query,context()).material.diffuse_logical.empty(),"old RGB-disabled layer reduction regressed");
    LitTiny lit_later(true);lit_later.bool_value(105,false);rejects([&]{project(lit_later);});
    for(unsigned slot:{1U,2U,3U,6U}) {LitTiny t(true);t.bool_value(105,false);t.add(105,t.param,word(1,1),uint16_t(slot));rejects([&]{project(t);});}
    LitTiny sparse;sparse.add(100,sparse.layer,word(106),2);rejects([&]{project(sparse);});
    LitTiny none;none.path(0,"");none.replacement_value(0,true,{1,1,1,1});rejects([&]{project(none);});
    for(auto name:{"Unknown","FutureShader","Skin5Layer"}) {LitTiny t;t.shader_value(name);rejects([&]{project(t);});}
    for(auto ref_kind:{0,1}) {LitTiny t;t.add(100,ref_kind?t.emissive:t.layered_emissive,word(1,1));rejects([&]{project(t);});}
    LitTiny tint;tint.add(102,tint.color,floats({0.5f,0.5f,0.5f,1}));rejects([&]{project(tint);});
    LitTiny uv;uv.add(104,uv.channel,string("Two"));rejects([&]{project(uv);});
    LitTiny flip;flip.add(102,flip.flip,word(1,1));rejects([&]{project(flip);});
    // Owner ruling 2026-12-10: opacity-flagged materials are admitted as an opaque projection
    // and recorded; the consumer decides alpha from the DDS alpha channel.
    LitTiny alpha;alpha.has_opacity(true);auto alpha_out=project(alpha);
    require(alpha_out.evidence.dump().find("\"opacity_admitted_as_opaque\":true")!=std::string::npos,
            "admitted opacity was not recorded");
    // Extra TextureSet channels are recorded and ignored instead of rejecting the material; the
    // five sampled roles must keep binding exactly as before (slice 5 relaxation).
    for(int variant=0;variant<3;++variant) {
        LitTiny t;t.path(1,"tests/normal.dds");
        if(variant==0)t.path(6,"tests/height.dds");
        if(variant==1)t.path(9,"tests/curvature.dds");
        if(variant==2)t.replacement_value(7,true,{1,1,1,1});
        auto out=project(t);const auto evidence=out.evidence.dump();
        require(evidence.find("ignored_unconsumed_channels")!=std::string::npos&&
                evidence.find("unconsumed extra channel")!=std::string::npos,"ignored extra channel was not recorded");
        require(!out.bindings[0].logical_path.empty()&&out.bindings[1].logical_path=="textures/tests/normal.dds",
                "ignored extra channel changed a sampled binding");
    }
    // Typed replay rejects controller semantics before the lit projector runs.
    LitTiny controller;controller.add(103,controller.controller,{});rejects([&]{project(controller);},"unsupported_selected_type");
    LitTiny nan;nan.add(103,nan.float_param,word(0x7fc00001));rejects([&]{project(nan);});
    LitTiny null_link;null_link.null_value(102,null_link.set);require(!project(null_link).base.diffuse_logical.empty(),"null typed link DIFF retains previous ID");
    LitTiny zero_link;zero_link.add(102,zero_link.set,word(0));rejects([&]{project(zero_link);});
    LitTiny no_static;auto ctx=context();ctx.static_lighting_property=false;rejects([&]{project(no_static,ctx);});
    // Public function signatures are exercised without inspecting private DTOs.
    static_assert(std::is_same_v<decltype(&project_starfield_lit_material),StarfieldLitMaterial(*)(const FileData&,std::string_view,const StarfieldBaseMapContext&)>);
}
}
int main() {try {roles_defaults_and_raw();nulls_replacements_and_packing();component_order_and_copy();strict_negative_and_old_seams();std::cout<<"PASS "<<checks<<" lit material controls\n";return 0;}catch(const std::exception& e){std::cerr<<"FAIL lit material: "<<e.what()<<'\n';return 1;}}
