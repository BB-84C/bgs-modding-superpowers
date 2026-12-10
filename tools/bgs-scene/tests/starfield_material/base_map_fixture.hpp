#pragma once
#include "fixture.hpp"
#include <algorithm>

namespace base_fixture {
using namespace fixture;
inline Bytes string(std::string_view s) {Bytes b;put(b,s.size(),2);b.insert(b.end(),s.begin(),s.end());return b;}
inline Bytes floats(std::initializer_list<float> values) {Bytes b;for(float v:values)put(b,std::bit_cast<uint32_t>(v));return b;}
struct Tiny {
    Fixture f;struct Entry {uint32_t db,key,ref;Bytes bytes;bool diff;};std::vector<Entry> entries;
    uint32_t layer,blender,material,set,uv,shader,param,alpha,vec2,vec4,color,mode,flip,address,channel,scale,offset,texture,blend_mode,opacity,effect,decal,replacement,controller;
    explicit Tiny(bool two_layers=false,bool inherited_root=false,bool unsupported_normal=false,bool inherited_blender=false) {
        f.indices();auto id=f.cls("BSComponentDB2::ID",{{"Value",0xffffff0d}});
        layer=f.cls("BSMaterial::LayerID",{{"ID",id}});blender=f.cls("BSMaterial::BlenderID",{{"ID",id}});
        material=f.cls("BSMaterial::MaterialID",{{"ID",id}});set=f.cls("BSMaterial::TextureSetID",{{"ID",id}});uv=f.cls("BSMaterial::UVStreamID",{{"ID",id}});
        shader=f.cls("BSMaterial::ShaderModelComponent",{{"FileName",0xffffff02}});param=f.cls("BSMaterial::ParamBool",{{"Value",0xffffff10}});
        auto alpha_blend=f.cls("BSMaterial::AlphaBlenderSettings",{});
        alpha=f.cls("BSMaterial::AlphaSettingsComponent",{{"HasOpacity",0xffffff10},{"AlphaTestThreshold",0xffffff11},{"OpacitySourceLayer",0xffffff02},{"Blender",alpha_blend},{"UseDitheredTransparency",0xffffff10}});
        vec2=f.cls("XMFLOAT2",{{"x",0xffffff11},{"y",0xffffff11}});vec4=f.cls("XMFLOAT4",{{"x",0xffffff11},{"y",0xffffff11},{"z",0xffffff11},{"w",0xffffff11}});
        color=f.cls("BSMaterial::Color",{{"Value",vec4}});mode=f.cls("BSMaterial::MaterialOverrideColorTypeComponent",{{"Value",0xffffff02}});
        flip=f.cls("BSMaterial::FlipbookComponent",{{"IsAFlipbook",0xffffff10}});
        scale=f.cls("BSMaterial::Scale",{{"Value",vec2}});offset=f.cls("BSMaterial::Offset",{{"Value",vec2}});
        address=f.cls("BSMaterial::TextureAddressModeComponent",{{"Value",0xffffff02}});channel=f.cls("BSMaterial::Channel",{{"Value",0xffffff02}});
        texture=f.cls("BSMaterial::TextureFile",{{"FileName",0xffffff02}});blend_mode=f.cls("BSMaterial::BlendModeComponent",{{"Value",0xffffff02}});
        opacity=f.cls("BSMaterial::OpacityComponent",{});effect=f.cls("BSMaterial::EffectSettingsComponent",{});
        decal=f.cls("BSMaterial::DecalSettingsComponent",{{"Enabled",0xffffff10}});
        replacement=f.cls("BSMaterial::TextureReplacement",{{"Enabled",0xffffff10},{"Color",color}},unsupported_normal?4:0);
        controller=f.cls("BSBind::ControllerComponent",{});
        auto name=f.cls("BSComponentDB::CTName",{{"Name",0xffffff02}});
        std::vector<Bytes> rows{Fixture::object(terminal(),1),Fixture::object(terminal(0x8ebe84ff),2),Fixture::object(terminal(0x574a4cf3),3),Fixture::object(terminal(0x7d1e021b),4),Fixture::object(terminal(0x06f52154),5),Fixture::object(terminal(0x4298bb09),6)};
        if(inherited_root)rows.push_back(Fixture::object({90,8,9},90,1));
        if(inherited_blender)rows.push_back(Fixture::object({91,8,9},91,2));
        for(auto [id_value,base]:std::vector<std::pair<uint32_t,uint32_t>>{{100,inherited_root?90U:1U},{101,3},{102,4},{103,5},{104,6},{105,inherited_blender?91U:2U},{106,3},{107,6}})rows.push_back(Fixture::object(id_value==100?resource_id(query):Identity{id_value,8,9},id_value,base));
        f.list(object_info,rows);
        add(100,layer,word(101));add(101,material,word(102));add(102,set,word(103));add(101,uv,word(104));add(103,texture,string("textures/tests/diffuse.dds"));add(104,name,string("UV ctor defaults only"));
        if(two_layers) {add(100,layer,word(106),1);add(100,blender,word(105));add(105,blend_mode,string("Linear"));add(106,uv,word(107));add(107,scale,floats({1.5f,1.5f}));}
    }
    void add(uint32_t db,uint32_t ref,Bytes bytes,uint16_t slot=0,bool diff=false) {entries.push_back({db,slot,ref,std::move(bytes),diff});}
    void null_value(uint32_t db,uint32_t ref,uint16_t slot=0) {add(db,ref,word(0xffff,2),slot,true);}
    void bool_value(uint32_t db,bool value) {add(db,param,word(value,1));}
    void shader_value(std::string_view s="2LayerStandard") {add(100,shader,string(s));}
    void has_opacity(bool value) {Bytes b;put(b,0,2);put(b,value,1);put(b,1,2);put(b,0);put(b,0xffff,2);add(100,alpha,b,0,true);}
    FileData build() {
        std::vector<std::pair<uint32_t,uint32_t>> rows;for(const auto& e:entries)rows.emplace_back(e.db,e.key);f.components(rows);
        for(const auto& e:entries)f.event(e.ref,e.bytes,e.diff);return f.build();
    }
};
inline StarfieldBaseMapContext context() {return {3,3,0,0,true};}
inline Tiny copy_timing_fixture(bool initial_rgb=true,bool late_rgb=false,bool unsupported_trigger=false) {
    Tiny t(true,false,unsupported_trigger,true);
    // The first derived event is intentionally not consumed for RGB. It still
    // triggers source copyBaseObject BEFORE its payload, before the late base
    // update. Move Linear after that update so filtering the early event is
    // observably wrong, not hidden by another earlier consumed event.
    t.entries.erase(std::remove_if(t.entries.begin(),t.entries.end(),[](const Tiny::Entry& e){return e.db==105;}),t.entries.end());
    t.bool_value(91,initial_rgb);
    if(unsupported_trigger)t.add(105,t.replacement,{},1); // payload may be USER; structural event still counts
    else t.add(105,t.param,word(0,1),1);
    t.bool_value(91,late_rgb);
    t.add(105,t.blend_mode,string("Linear"));t.shader_value();return t;
}
}
