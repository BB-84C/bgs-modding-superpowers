#include "base_map_fixture.hpp"
#include <iostream>

using namespace base_fixture;
namespace {
size_t controls=0;
void require(bool ok,const char* why) {++controls;if(!ok)throw std::runtime_error(why);}
template<class F>void rejects(F&& fn) {try{fn();}catch(const Error& e){require(e.code()=="unsupported_starfield_base_map","wrong guard failure code");return;}throw std::runtime_error("unsupported reduction accepted");}
StarfieldBaseMap project(Tiny& t,StarfieldBaseMapContext ctx=context()) {auto file=t.build();auto result=project_starfield_base_map(file,query,ctx);require(result.material.source.sha256==file.source.sha256,"actual input CDB source retained");return result;}
void defaults_and_context() {
    Tiny t;t.shader_value();auto out=project(t);
    require(out.material.diffuse_logical=="textures/tests/diffuse.dds","logical diffuse");
    require(out.material.uv_scale.x==1&&out.material.uv_offset.y==0&&out.material.wrap_u,"reference constructor UV defaults");
    require(out.material.alpha==1&&!out.material.alpha_blend&&!out.material.alpha_test&&out.material.z_write&&out.material.z_test,"static opaque depth/alpha");
    require(!out.material.two_sided,"model21 clears TwoSided, no invented root bool");
    auto evidence=out.evidence.dump();require(evidence.find("reference-constructor")!=std::string::npos&&evidence.find("NOT observed")!=std::string::npos,"default authority explicit");
    Tiny no_shader;require(!project(no_shader).material.two_sided,"absent shader uses explicit constructor31");
    Tiny bad;auto ctx=context();ctx.static_lighting_property=false;rejects([&]{project(bad,ctx);});
    Tiny missing_uv;ctx=context();ctx.uv1_count=0;rejects([&]{project(missing_uv,ctx);});
    Tiny incoherent;ctx=context();ctx.color_count=2;rejects([&]{project(incoherent,ctx);});
    Tiny unknown;unknown.shader_value("NotARealShaderModel");rejects([&]{project(unknown);});
    Tiny unsupported;unsupported.shader_value("Invisible");rejects([&]{project(unsupported);});
}
void source_order() {
    Tiny a;a.shader_value();a.bool_value(100,true);a.shader_value();require(project(a).material.two_sided,"updated ShaderModel keeps first insertion position, later ParamBool wins");
    Tiny b;b.bool_value(100,true);b.shader_value();b.bool_value(100,true);require(!project(b).material.two_sided,"updated ParamBool stays before ShaderModel; not last DIFF timestamp");
    Tiny inherited(false,true);inherited.entries.insert(inherited.entries.begin(),{90,0,inherited.param,word(1,1),false});inherited.shader_value();inherited.bool_value(100,true);
    require(!project(inherited).material.two_sided,"inherited ParamBool retains prefix component position");
    Tiny null_bool;null_bool.shader_value("TwoSided1Layer");null_bool.null_value(100,null_bool.param);require(project(null_bool).material.two_sided,"null root bool is no handler write, not false");
    Tiny false_bool;false_bool.shader_value("TwoSided1Layer");false_bool.bool_value(100,false);require(!project(false_bool).material.two_sided,"observed false root bool overrides");
}
void base_copy_timing_regression() {
    auto t=copy_timing_fixture();
    // Independent full replay is the preexisting source-order reference seam,
    // not the filtered consumer implementation under test.
    auto raw=t.build();Database db(raw);std::set<uint32_t> ids;db.add_bases(105,ids);
    auto events=db.events(ids);auto full=replay(db,ids,events);
    const auto& state=full.states.at(105);
    auto p=std::find_if(state.components.begin(),state.components.end(),[](const Component& x){return x.name=="BSMaterial::ParamBool"&&x.slot==0;});
    require(p!=state.components.end()&&p->value&&std::get<bool>(p->value->children[0]->scalar),"full source replay snapshots initial base RGB=true at non-RGB derived event");
    auto partial=replay(db,ids,events,[](const Event& e){return !(e.name=="BSMaterial::ParamBool"&&uint16_t(e.key)==1);});
    require(partial.copies.size()==full.copies.size()&&!partial.copies.empty(),"selective payload decoding preserves base copy count");
    for(size_t i=0;i<full.copies.size();++i)require(copy_json(partial.copies[i])==copy_json(full.copies[i]),"selective replay base-copy source ordinal/from/native-base matches full replay");
    auto first=std::find_if(events.begin(),events.end(),[](const Event& e){return e.db==105;});
    require(first!=events.end()&&partial.copies.front().ordinal==first->ordinal,"first non-RGB derived root triggers snapshot before decode policy");
    const auto& selective_state=partial.states.at(105);
    require(selective_state.allocation_base==91&&selective_state.native_base==2,"allocation base and source-mutated base preserved under selective decode");
    require(selective_state.components.size()==state.components.size(),"unconsumed component still inserted");
    for(size_t i=0;i<state.components.size();++i)require(selective_state.components[i].name==state.components[i].name&&selective_state.components[i].slot==state.components[i].slot,"full source component insertion order retained");
    auto opaque=std::find_if(selective_state.components.begin(),selective_state.components.end(),[](const Component& x){return x.name=="BSMaterial::ParamBool"&&x.slot==1;});
    require(opaque!=selective_state.components.end()&&opaque->payload_skipped&&!opaque->value&&opaque->ordinals==std::vector<size_t>{first->ordinal},"unconsumed payload is explicit structural placeholder, not typed zero/default");
    require(partial.skipped_payload_events.size()==1&&full.skipped_payload_events.empty(),"full replay defaults to decoding every payload");
    // build() appends chunks, so use a fresh identical raw fixture for the API.
    auto actual=copy_timing_fixture();rejects([&]{project(actual);});
    auto inverse=copy_timing_fixture(false,true);
    require(!project(inverse).material.diffuse_logical.empty(),"initial RGB=false snapshot remains reducible despite late base RGB=true");
    auto user=copy_timing_fixture(false,true,true);
    auto user_result=project(user);
    require(!user_result.material.diffuse_logical.empty(),"skipped USER payload still triggers early base snapshot without being decoded");
    require(user_result.evidence.dump().find("opaque-unconsumed; NOT raw-zero or constructor default")!=std::string::npos,"structural evidence names skipped payload state explicitly");
    // A policy changing from skip to consume cannot silently apply a DIFF to
    // unknown prior data. Consumer policies are stable per component in a replay.
    auto mixed_t=copy_timing_fixture();auto mixed_raw=mixed_t.build();Database mixed_db(mixed_raw);auto mixed_events=mixed_db.events(ids);
    // Explicit same-key skip then consume fixture, independent of event-last
    // assumptions: first base bool event is opaque, second is requested.
    size_t first_base=0;for(const auto& e:mixed_events)if(e.db==91){first_base=e.ordinal;break;}
    bool failed=false;
    try {replay(mixed_db,ids,mixed_events,[&](const Event& e){return e.db!=91||e.ordinal!=first_base;});}
    catch(const Error& e){failed=e.code()=="unsupported_selected_payload";}
    require(failed,"changing selective policy never invents prior payload state");
}
void layering() {
    Tiny disabled(true);disabled.shader_value();disabled.bool_value(105,false);auto out=project(disabled);require(out.evidence.dump().find("decoded-unconsumed")!=std::string::npos,"later UV1.5 retained in unconsumed evidence");require(!out.material.two_sided,"Blender bool0 does not write root TwoSided");
    Tiny enabled(true);enabled.shader_value();enabled.bool_value(105,true);rejects([&]{project(enabled);});
    Tiny null_blender(true);null_blender.shader_value();null_blender.null_value(105,null_blender.param);rejects([&]{project(null_blender);});
    Tiny root_false(true);root_false.shader_value();root_false.bool_value(100,false);rejects([&]{project(root_false);});
    Tiny material_false(true);material_false.shader_value();material_false.bool_value(102,false);rejects([&]{project(material_false);});
    Tiny none(true);none.shader_value();none.add(105,none.blend_mode,string("None"));require(!project(none).material.diffuse_logical.empty(),"None blend mode disables RGB even default bool true");
    Tiny unused(true);unused.shader_value();unused.bool_value(105,false);unused.add(107,unused.address,string("Border"));unused.add(107,unused.controller,{});require(!project(unused).material.diffuse_logical.empty(),"inactive layer unsupported UV/controller cannot reject RGB reduction");
    Tiny normals(false,false,true);normals.shader_value();normals.add(103,normals.replacement,{},1);require(!project(normals).material.diffuse_logical.empty(),"unused normal USER dependency is not decoded or loaded");
    Tiny fallback(false,false,true);fallback.shader_value();fallback.add(103,fallback.replacement,{},0);require(!project(fallback).material.diffuse_logical.empty(),"replacement fallback is not effective when actual diffuse bind is mandatory");
    Tiny irrelevant_mode(true);irrelevant_mode.shader_value();irrelevant_mode.bool_value(105,false);irrelevant_mode.add(105,irrelevant_mode.blend_mode,string("FutureModeNotSupported"));require(!project(irrelevant_mode).material.diffuse_logical.empty(),"mode is not an RGB dependency after bool0=false");
}
void tint_and_animation() {
    Tiny tint;tint.shader_value();tint.add(102,tint.color,floats({0.2f,0.3f,0.4f,0.5f}));rejects([&]{project(tint);});
    Tiny alpha_zero;alpha_zero.shader_value();alpha_zero.add(102,alpha_zero.color,floats({0.2f,0.3f,0.4f,0}));require(!project(alpha_zero).material.diffuse_logical.empty(),"Lerp alpha0 is identity independently of RGB");
    Tiny multiply;multiply.shader_value();multiply.add(102,multiply.mode,string("Multiply"));multiply.add(102,multiply.color,floats({1,1,1,0.7f}));require(!project(multiply).material.diffuse_logical.empty(),"Multiply white is identity");
    Tiny vertex;vertex.shader_value();vertex.bool_value(102,true);rejects([&]{project(vertex);});
    Tiny vertices_present;vertices_present.shader_value();vertices_present.bool_value(102,true);auto ctx=context();ctx.color_count=3;rejects([&]{project(vertices_present,ctx);});
    Tiny flip;flip.shader_value();flip.add(102,flip.flip,word(1,1));rejects([&]{project(flip);});
    Tiny noflip;noflip.shader_value();noflip.add(102,noflip.flip,word(0,1));require(!project(noflip).material.diffuse_logical.empty(),"disabled animation accepted");
}
void sampling_and_alpha() {
    Tiny uv;uv.shader_value();uv.add(104,uv.scale,floats({2,-1}));uv.add(104,uv.offset,floats({0.25f,0.5f}));uv.add(104,uv.address,string("Clamp"));auto out=project(uv);require(out.material.uv_scale.x==2&&out.material.uv_scale.y==-1&&out.material.uv_offset.x==0.25f&&!out.material.wrap_u&&!out.material.wrap_v,"finite scale/offset/Clamp transferred");
    for(auto name:{"Mirror","Border","UnknownAddress"}) {Tiny t;t.shader_value();t.add(104,t.address,string(name));rejects([&]{project(t);});}
    Tiny uv2;uv2.shader_value();uv2.add(104,uv2.channel,string("Two"));rejects([&]{project(uv2);});
    Tiny uv2_present;uv2_present.shader_value();uv2_present.add(104,uv2_present.channel,string("Two"));auto ctx=context();ctx.uv2_count=3;rejects([&]{project(uv2_present,ctx);});
    Tiny nonfinite;nonfinite.shader_value();Bytes nan=word(0x7fc00001);put(nan,std::bit_cast<uint32_t>(1.0f));nonfinite.add(104,nonfinite.scale,nan);rejects([&]{project(nonfinite);});
    Tiny transparent;transparent.shader_value();transparent.has_opacity(true);rejects([&]{project(transparent);});
    Tiny opaque;opaque.shader_value();opaque.has_opacity(false);require(!project(opaque).material.alpha_test,"observed HasOpacity false keeps opaque");
    Tiny rawnull;rawnull.shader_value();rawnull.null_value(100,rawnull.alpha);auto null_result=project(rawnull);require(!null_result.material.alpha_test&&null_result.evidence.dump().find("raw-null/absent; no handler write")!=std::string::npos,"null alpha fields preserve constructor with evidence");
    Tiny effect;effect.shader_value();effect.add(100,effect.effect,{});rejects([&]{project(effect);});
    Tiny opacity;opacity.shader_value();opacity.add(100,opacity.opacity,{});rejects([&]{project(opacity);});
    Tiny decal;decal.shader_value();decal.add(100,decal.decal,word(1,1));rejects([&]{project(decal);});
    Tiny nondecal;nondecal.shader_value();nondecal.add(100,nondecal.decal,word(0,1));require(!project(nondecal).material.alpha_blend,"disabled decal accepted");
    Tiny height;height.shader_value();height.add(103,height.texture,string("textures/tests/height.dds"),6);rejects([&]{project(height);});
    Tiny route;route.shader_value();auto ref=route.f.cls("BSMaterial::ShaderRouteComponent",{{"Route",0xffffff02}});route.add(100,ref,string("Effect"));rejects([&]{project(route);});
}
}
int main() {try {defaults_and_context();source_order();base_copy_timing_regression();layering();tint_and_animation();sampling_and_alpha();std::cout<<"PASS "<<controls<<" checked baseMap controls\n";return 0;}catch(const std::exception& e) {std::cerr<<"FAIL checked baseMap after "<<controls<<": "<<e.what()<<'\n';return 1;}}
