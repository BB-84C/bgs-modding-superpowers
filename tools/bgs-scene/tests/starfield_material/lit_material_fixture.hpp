#pragma once
#include "base_map_fixture.hpp"

// Private, memory-only CDB controls. No files, real IDs or installation paths.
namespace lit_fixture {
using namespace base_fixture;
struct LitTiny : Tiny {
    uint32_t mr,float_param,emissive,layered_emissive;
    explicit LitTiny(bool two_layers=false) : Tiny(two_layers) {
        mr=f.cls("BSMaterial::MRTextureFile",{{"FileName",0xffffff02}});
        float_param=f.cls("BSMaterial::MaterialParamFloat",{{"Value",0xffffff11}});
        emissive=f.cls("BSMaterial::EmissiveSettingsComponent",{{"Enabled",0xffffff10}});
        layered_emissive=f.cls("BSMaterial::LayeredEmissivityComponent",{{"Enabled",0xffffff10}});
    }
    void path(uint16_t slot,std::string_view value,bool replace=true) {
        add(103,replace?mr:texture,string(value),slot);
    }
    void replacement_value(uint16_t slot,bool enabled,std::initializer_list<float> rgba) {
        Bytes bytes=word(enabled,1);append(bytes,floats(rgba));add(103,replacement,bytes,slot);
    }
    // Fresh null Enabled with observed Color, not a raw false.
    void null_enabled(uint16_t slot,std::initializer_list<float> rgba) {
        Bytes bytes=word(1,2);put(bytes,0,2);uint16_t field=0;
        for(float value:rgba) {put(bytes,field++,2);append(bytes,floats({value}));}
        put(bytes,0xffff,2);put(bytes,0xffff,2);put(bytes,0xffff,2);
        add(103,replacement,bytes,slot,true);
    }
    void strength(float value,uint16_t slot=0) {add(103,float_param,floats({value}),slot);}
    // The MAST materials supply a slot-2 opacity page, not colour alpha.
    void decal_settings(uint32_t mask,std::optional<float> overall,bool active=true) {
        std::erase_if(f.declarations,[&](const auto& row){
            const auto& b=row.second;
            return row.first=="CLAS"&&b.size()>=4&&std::equal(b.begin(),b.begin()+4,word(decal).begin());
        });
        f.cls("BSMaterial::DecalSettingsComponent",{{"IsDecal",0xffffff10},{"MaterialOverallAlpha",0xffffff11},{"WriteMask",0xffffff0d}});
        Bytes data=word(0,2);put(data,active,1);
        if(overall){put(data,1,2);append(data,floats({*overall}));}
        put(data,2,2);put(data,mask);put(data,0xffff,2);add(100,decal,data,0,true);
        shader_value("1LayerStandardDecal");has_opacity(true);
    }
};
}
