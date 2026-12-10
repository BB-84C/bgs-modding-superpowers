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
};
}
