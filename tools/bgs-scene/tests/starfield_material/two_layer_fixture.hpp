#pragma once
#include "bgs_scene/lit_asset.hpp"
#include "lit_material_fixture.hpp"

// Memory-only semantic fixtures. No actual model, DB-ID or provider whitelist.
namespace two_layer_fixture {
using namespace lit_fixture;
struct TwoLayerTiny : LitTiny {
    uint32_t source_texture,detail,detail_component,color_channel,blend_float;
    static constexpr uint32_t second_material=108,second_set=109,blender_uv=110,detail_uv=111;
    void object(uint32_t id,uint32_t terminal_base,Identity identity={}) {
        if(identity==Identity{})identity={id,8,9};
        auto& bytes=f.body.front().second;uint32_t count=0;
        for(size_t i=0;i<4;++i)count|=uint32_t(bytes[4+i])<<(8*i);
        for(size_t i=0;i<4;++i)bytes[4+i]=uint8_t((count+1)>>(8*i));
        append(bytes,Fixture::object(identity,id,terminal_base));
    }
    TwoLayerTiny() : LitTiny(true) {
        object(second_material,4);object(second_set,5);object(blender_uv,6);object(detail_uv,6);
        source_texture=f.cls("BSMaterial::SourceTextureWithReplacement",{{"Texture",mr},{"Replacement",replacement}});
        detail=f.cls("BSMaterial::DetailBlenderSettings",{{"IsDetailBlendMaskSupported",0xffffff10U},{"DetailBlendMask",source_texture},{"DetailBlendMaskUVStream",uv}});
        detail_component=f.cls("BSMaterial::DetailBlenderSettingsComponent",{{"DetailBlenderSettings",detail}});
        color_channel=f.cls("BSMaterial::ColorChannelTypeComponent",{{"Value",0xffffff02U}});
        blend_float=f.cls("BSMaterial::BlendParamFloat",{{"Value",0xffffff11U}});
        shader_value("2LayerStandard");add(105,blend_mode,string("PositionContrast"));
        add(106,material,word(second_material));add(second_material,set,word(second_set));
        // Wrong-owner IDs are real source events, not Layer disconnects.
        add(second_material,material,word(0));add(second_material,uv,word(0));
        path(0,"tests/l0-color.dds");path(1,"tests/l0-normal.dds");path(3,"tests/l0-rough.dds");
        add(second_set,mr,string(""),0);
        Bytes replacement_body=word(1,1);append(replacement_body,floats({0.619058013f,0.619058013f,0.619058013f,1}));
        add(second_set,replacement,std::move(replacement_body));
        add(second_set,mr,string("tests/l1-normal.dds"),1);add(second_set,mr,string("tests/l1-rough.dds"),3);
        add(105,mr,string("tests/blender-mask.dds"));add(105,uv,word(0));
        add(105,param,word(1,1),4);add(105,param,word(1,1),5);add(105,param,word(1,1),7);
        detail_value(true,"tests/detail-mask.dds",detail_uv);
        add(detail_uv,scale,floats({4,4}));
    }
    void detail_value(bool enabled,std::string_view path,uint32_t uv_id,bool replacement_enabled=false) {
        Bytes body=word(enabled,1);append(body,string(path));put(body,replacement_enabled,1);
        append(body,floats({1,1,1,1}));put(body,uv_id);add(100,detail_component,std::move(body));
    }
    void blender_bool(uint16_t slot,bool value) {add(105,param,word(value,1),slot);}
    void blender_float(uint16_t slot,float value) {add(105,float_param,floats({value}),slot);}
    void layer1_replacement(bool enabled,std::initializer_list<float> rgba) {
        Bytes body=word(enabled,1);append(body,floats(rgba));add(second_set,replacement,std::move(body));
    }
    void alias(std::string_view logical,uint32_t id) {
        object(id,1,resource_id(logical));add(id,layer,word(101));add(id,layer,word(106),1);
        add(id,blender,word(105));add(id,shader,string("2LayerStandard"));
    }
};
inline StarfieldBaseMapContext two_context() {return {3,3,0,3,true};}
inline std::vector<StarfieldSurfaceProjection> project(Tiny& fixture,StarfieldBaseMapContext ctx=two_context()) {
    auto file=fixture.build();const StarfieldLitMaterialRequest request{std::string(query),ctx};
    return project_starfield_object_surface_materials(file,std::span(&request,1));
}
} // namespace two_layer_fixture
