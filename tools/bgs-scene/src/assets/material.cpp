#include "detail.hpp"
#include <algorithm>
#include <map>

namespace bgs::scene::assets {
namespace {
// BGSM v2 wire order cross-checked against Material/ShaderMaterial::readFile
// (NifSkope materialfile.cpp) and the nine-slot BGSM schema. No external code
// is linked or executed. Every serialized field is retained, including floats
// not consumed by the local base-color projection.
class Fields {
public:
    Reader r;Json fields=Json::array();std::map<std::string,uint32_t> integers;
    std::map<std::string,float> floats;
    explicit Fields(std::span<const uint8_t> data):r(data,"BGSMv2"){}
    uint32_t integer(std::string key,bool byte=false) {
        size_t at=r.offset();auto value=byte?r.u8():r.u32();
        fields.push_back(Json::Object{{"name",key},{"source_offset",at},{"width",byte?1:4},{"type",byte?"u8":"u32"},{"value",value}});
        integers[key]=value;return value;
    }
    // BGSM stores quint8, not a canonical 0/1 encoding. Preserve the raw byte
    // above; known Boolean consumers (including conditional fields) use != 0.
    bool flag(std::string key) {return integer(std::move(key),true)!=0;}
    float number(std::string key) {
        size_t at=r.offset();auto bits=r.u32();auto value=std::bit_cast<float>(bits);
        Json v=std::isfinite(value)?Json(value):Json(std::isnan(value)?"NaN":value<0?"-Infinity":"+Infinity");
        fields.push_back(Json::Object{{"name",key},{"source_offset",at},{"width",4},{"type","f32"},{"raw_bits",bits},{"value",std::move(v)}});
        floats[key]=value;return value;
    }
    std::string text(std::string key) {
        size_t at=r.offset();auto length=r.u32();
        if(length>1024*1024)fail("resource_limit",key,at,"BGSM string exceeds budget");
        auto bytes=r.bytes(length);std::string value;
        if(length) {
            if(bytes.back()!=0)fail("malformed_input",key,at,"BGSM string lacks its terminal NUL");
            value=std::string(bytes.begin(),bytes.end()-1);
        }
        if(value.find('\0')!=std::string::npos||!is_valid_utf8(value))fail("unsupported_feature",key,at,"String encoding or embedded NUL not covered");
        fields.push_back(Json::Object{{"name",key},{"source_offset",at},{"width",4+length},{"type","string"},{"wire_length",length},{"payload_hex",hex(bytes)},
            {"termination",length?"terminal-nul":"length-zero"},{"value",value}});return value;
    }
};
}
LocalMaterial read_material(const FileData& file,std::vector<std::string>& unsupported,std::vector<std::string>& unconsumed) {
    Fields f(file.bytes);auto magic=f.r.string(4);
    if(magic!="BGSM"&&magic!="BGEM")fail("unsupported_format","magic",0,"Only BGSM/BGEM materials are covered");
    f.fields.push_back(Json::Object{{"name","magic"},{"source_offset",0},{"width",4},{"type","magic"},{"value",magic}});
    if(f.integer("version")!=2)fail("unsupported_format","version",4,"Only BGSM version 2 is covered");
    LocalMaterial m;m.source=file.source;
    auto tile=f.integer("tileFlags");
    if(tile&~3u)feature(unsupported,"BGSM unknown tile flags: "+file.source.logical_path);
    // Serialized bits are U=2, V=1 (not the order of the member names).
    m.wrap_u=(tile&2)!=0;m.wrap_v=(tile&1)!=0;
    m.uv_offset.x=f.number("fUOffset");m.uv_offset.y=f.number("fVOffset");
    m.uv_scale.x=f.number("fUScale");m.uv_scale.y=f.number("fVScale");m.alpha=f.number("fAlpha");
    for(float value:{m.uv_offset.x,m.uv_offset.y,m.uv_scale.x,m.uv_scale.y,m.alpha})
        if(!std::isfinite(value))fail("malformed_input","local UV/alpha",12,"Nonfinite local material state");
    m.alpha_blend=f.flag("bAlphaBlend");f.integer("iAlphaSrc");f.integer("iAlphaDst");
    const auto alpha_test_ref=f.integer("iAlphaTestRef",true);
    m.alpha_test=f.flag("bAlphaTest");m.z_write=f.flag("bZBufferWrite");m.z_test=f.flag("bZBufferTest");
    if(m.alpha_test) {
        // The authored cutout reference is a byte, not a 0/1 flag: hair uses 90, lashes
        // 128. Carrying it lets the consumer trim at the authored value instead of a
        // fixed 0.5, which is what decides whether a hair card loses its edge pixels.
        m.alpha_test_ref_authored=true;
        m.alpha_test_ref=static_cast<uint8_t>(std::min<uint32_t>(alpha_test_ref,255));
    }
    f.flag("bScreenSpaceReflections");f.flag("bWetnessControl_ScreenSpaceReflections");
    f.flag("bDecal");m.two_sided=f.flag("bTwoSided");f.flag("bDecalNoFade");f.flag("bNonOccluder");
    f.flag("bRefraction");f.flag("bRefractionFalloff");f.number("fRefractionPower");
    f.flag("bEnvironmentMapping");f.number("fEnvironmentMappingMaskScale");f.flag("bGrayscaleToPaletteColor");
    // Palette bindings are optional. Never replace a missing/bad lookup with a
    // different material's palette, or reject the shape for an unused slot.
    auto palette=[&](const std::string& path,float row,bool alpha) {
        if(path.empty()||!std::isfinite(row))return;
        try {m.fo4_palette=Fo4Palette{texture_path(path),std::clamp(row,0.f,1.f),alpha};}
        catch(const Error&){feature(unconsumed,"FO4 invalid optional palette: "+file.source.logical_path);}
    };
    if(magic=="BGEM") {
        // FO4 v2 effect preview: source RGB and BaseColorScale. Other effect
        // controls are parsed for extent, not interpreted as emission.
        const auto base=f.text("BaseTexture");
        const auto gradient=f.text("GrayscaleTexture");
        for(auto key:{"EnvmapTexture","NormalTexture","EnvmapMaskTexture"})f.text(key);
        const bool blood=f.flag("BloodEnabled"),lit=f.flag("EffectLightingEnabled");
        for(auto key:{"FalloffEnabled","FalloffColorEnabled","GrayscaleToPaletteAlpha","SoftEnabled"})f.flag(key);
        LocalEmission e{{f.number("BaseColor.R"),f.number("BaseColor.G"),f.number("BaseColor.B")},f.number("BaseColorScale"),{}};
        for(auto key:{"FalloffStartAngle","FalloffStopAngle","FalloffStartOpacity","FalloffStopOpacity","LightingInfluence"})f.number(key);
        f.integer("EnvmapMinLOD",true);f.number("SoftDepth");
        if(f.r.remaining())fail("unsupported_feature","BGEM tail",f.r.offset(),"Uninterpreted trailing effect material bytes");
        if(!valid_emission(e))fail("malformed_input","BGEM emission",0,"Invalid effect RGB or intensity");
        m.metadata=Json::Object{{"version",2},{"fields",std::move(f.fields)}};
        // Stain decals have an authored blend factor of one *and* a coverage
        // texture. They are not opaque white geometry or a glow layer.
        if(!base.empty()&&!lit&&!blood&&f.integers["bDecal"]&&m.alpha_blend&&!m.alpha_test&&
           f.integers["iAlphaSrc"]==6&&f.integers["iAlphaDst"]==7&&m.z_test&&!m.z_write&&m.alpha>=0&&m.alpha<=1) {
            m.diffuse_logical=texture_path(base);
            m.preview_alpha_blend=true;
            if(f.integers["GrayscaleToPaletteAlpha"])palette(gradient,.5f,true);
            feature(unconsumed,"BGEM_source_over_decal_approx:"+file.source.logical_path);
        } else if(lit||blood) {
            // Only authenticated unlit sources may use the emission arm. A
            // lit/blood effect with a base page keeps that page as diffuse.
            if(base.empty())fail("unsupported_feature","BGEM base",0,"A lit effect without base colour is not drawable in the static preview");
            m.diffuse_logical=texture_path(base);
            feature(unsupported,"BGEM_lit_effect_as_diffuse:"+file.source.logical_path);
        } else {
            if(!base.empty())e.logical_texture=texture_path(base);
            m.emissive=std::move(e);
            feature(unconsumed,"BGEM_emission_projected_approx:"+file.source.logical_path);
        }
        return m;
    }
    constexpr const char* roles[]={"Diffuse","Normal","SmoothSpec","Greyscale","Envmap","Glow","InnerLayer","Wrinkles","Displacement"};
    Json slots=Json::array();std::string glow,gradient;
    for(unsigned i=0;i<9;++i) {
        auto at=f.r.offset();auto value=f.text("texture["+std::to_string(i)+"]");
        slots.push_back(Json::Object{{"ordinal",i},{"declared_role",roles[i]},{"source_offset",at},{"path",value},{"consumed",i==0}});
        if(i==0) {
            if(value.empty())throw Error("missing_asset","Material has no local diffuse slot 0",Json::Object{{"logical_path",file.source.logical_path},{"source_offset",at}});
            m.diffuse_logical=texture_path(value);
        } else if(i==3&&f.integers["bGrayscaleToPaletteColor"]) {
            gradient=value;
        } else if(!value.empty()) {
            if(i==5)glow=value;
            feature(unconsumed,"BGSM lighting slot "+std::to_string(i)+": "+value);
        }
    }
    f.flag("bEnableEditorAlphaRef");f.flag("bRimLighting");f.number("fRimPower");f.number("fBacklightPower");
    f.flag("bSubsurfaceLighting");f.number("fSubsurfaceLightingRolloff");f.flag("bSpecularEnabled");
    for(unsigned i=0;i<3;++i)f.number("cSpecularColor["+std::to_string(i)+"]");
    for(auto key:{"fSpecularMult","fSmoothness","fFresnelPower","fWetnessControl_SpecScale","fWetnessControl_SpecPowerScale",
        "fWetnessControl_SpecMinvar","fWetnessControl_EnvMapScale","fWetnessControl_FresnelPower","fWetnessControl_Metalness"})f.number(key);
    m.root_template=f.text("sRootMaterialPath");
    if(!m.root_template.empty())feature(unconsumed,"unconsumed_by_base_color_local_v1: root wet-template "+m.root_template);
    f.flag("bAnisoLighting");
    LocalEmission e;const bool emit=f.flag("bEmitEnabled");
    if(emit)e.color={f.number("cEmittanceColor[0]"),f.number("cEmittanceColor[1]"),f.number("cEmittanceColor[2]")};
    e.multiplier=f.number("fEmittanceMult");f.flag("bModelSpaceNormals");f.flag("bExternalEmittance");f.flag("bBackLighting");
    for(auto key:{"bReceiveShadows","bHideSecret","bCastShadows","bDissolveFade","bAssumeShadowmask","bGlowmap","bEnvironmentMappingWindow","bEnvironmentMappingEye","bHair"})f.flag(key);
    for(unsigned i=0;i<3;++i)f.number("cHairTintColor["+std::to_string(i)+"]");
    for(auto key:{"bTree","bFacegen","bSkinTint","bTessellate"})f.flag(key);
    for(auto key:{"fDisplacementTextureBias","fDisplacementTextureScale","fTessellationPnScale","fTessellationBaseFactor","fTessellationFadeDistance","fGrayscaleToPaletteScale"})f.number(key);
    f.flag("bSkewSpecularAlpha");
    palette(gradient,f.floats["fGrayscaleToPaletteScale"],false);
    if(f.integers["bGlowmap"]&&!glow.empty())e.logical_texture=texture_path(glow);
    if((emit||!e.logical_texture.empty())&&valid_emission(e))m.emissive=std::move(e);
    if(f.r.remaining())fail("unsupported_feature","BGSM tail",f.r.offset(),"Uninterpreted trailing material bytes");
    for(auto key:{"bAlphaBlend","bAlphaTest","bRefraction","bGrayscaleToPaletteColor","bDecal","bTree","bSkinTint","bFacegen","bHair","bTessellate","bDissolveFade","bHideSecret"})
        if(f.integers[key])feature(unsupported,std::string("BGSM ")+key+": "+file.source.logical_path);
    if(m.alpha!=1)feature(unsupported,"BGSM nonopaque alpha: "+file.source.logical_path);
    if(!m.z_write||!m.z_test)feature(unsupported,"BGSM nonstandard depth state: "+file.source.logical_path);
    feature(unconsumed,"serialized local color only; lighting/weather/root inheritance/PBR not evaluated");
    m.metadata=Json::Object{{"version",2},{"fields",std::move(f.fields)},{"texture_slots",std::move(slots)},
        {"root_template_status","unconsumed_by_base_color_local_v1"},{"diffuse_tint","none serialized in BGSMv2; specular and hair colors are not albedo multipliers"},
        {"policy","valid local BGSM supplies UV, alpha, tile and depth state; bAlphaTest is projected as a cutout and its authored iAlphaTestRef is carried as raster.alpha_test_ref; no NIF-state fallback"},{"source_bytes_consumed",f.r.offset()}};
    return m;
}
std::vector<std::string> read_fo4_material_texture_slots(const FileData& file) {
    // Dependency-only prefix of the BGSM/BGEM wire format. BodySlide's
    // MaterialFile::Read corroborates the versioned shared header and slot count.
    // This does not opt these versions or BGEM into rendering.
    Fields f(file.bytes);const auto magic=f.r.string(4);const auto version=f.r.u32();
    if((magic!="BGSM"&&magic!="BGEM")||version>22)
        fail("unsupported_format","material header",0,"Unknown BGSM/BGEM dependency layout");
    if((file.source.logical_path.ends_with(".bgsm")&&magic!="BGSM")||
       (file.source.logical_path.ends_with(".bgem")&&magic!="BGEM"))
        fail("malformed_input","material magic",0,"Material signature does not match its extension");
    // Remaining common header: tile/UV/alpha, blending, depth, refraction;
    // environment mapping occupies 5 bytes before v10, then depth bias is 1.
    f.r.skip(49+(version<10?5:1)+1+(version>=6?1:0));
    const unsigned count=magic=="BGSM" ? (version>=17?10:9) : (version>=21?10:version>=11?8:5);
    std::vector<std::string> result;result.reserve(count);
    for(unsigned i=0;i<count;++i) {
        auto path=f.text("texture["+std::to_string(i)+"]");
        if(!path.empty())result.push_back(std::move(path));
    }
    return result;
}
} // namespace bgs::scene::assets
