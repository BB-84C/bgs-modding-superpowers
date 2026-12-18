#include "detail.hpp"
#include "bgs_scene/lit_asset.hpp"
#include "../export/export_profile.hpp"
#include <array>

namespace bgs::scene::assets {
namespace {
// One header/mip/EOF parser. The legacy entry always uses its original strict
// policy; only the opt-in lit entry recognizes these two additional fourCCs.
std::shared_ptr<const DdsTexture> parse_dds(std::shared_ptr<const FileData> file, bool lit = false, bool environment = false) {
    Reader r(file->bytes,"DDS header");r.require(128);
    if(r.string(4)!="DDS ")fail("malformed_input","DDS magic",0,"Invalid DDS signature");
    if(r.u32()!=124)fail("malformed_input","DDS header size",4,"DDS header must be 124 bytes");
    auto flags=r.u32(), height=r.u32(), width=r.u32(), pitch=r.u32(), depth=r.u32(), mip_count=r.u32();
    if((flags&0x1007)!=0x1007)fail("malformed_input","DDS flags",8,"Required DDS header flags absent");
    if(!width||!height)fail("malformed_input","DDS dimensions",12,"Zero texture dimension");
    if(width>16384||height>16384)fail("resource_limit","DDS dimensions",12,"Texture exceeds first-slice dimension budget");
    if(depth>1||(flags&0x800000))fail("unsupported_format","DDS depth",24,"Only single-layer 2D DDS is covered");
    if(!mip_count) {
        if(flags&0x20000)fail("malformed_input","DDS mip count",28,"Mip count flag with zero mip levels");
        mip_count=1;
    }
    uint32_t max_mips=1;for(uint32_t size=std::max(width,height);size>1;size>>=1)++max_mips;
    if(mip_count>max_mips)fail("malformed_input","DDS mip count",28,"Mip count exceeds dimensions");
    r.skip(44);
    if(r.u32()!=32)fail("malformed_input","DDS pixel format",76,"Invalid DDS pixel-format size");
    auto pf=r.u32(),fourcc=r.u32(),bits=r.u32(),red=r.u32(),green=r.u32(),blue=r.u32(),alpha=r.u32();
    auto caps=r.u32(),caps2=r.u32(),caps3=r.u32(),caps4=r.u32(),reserved=r.u32();
    if(!(caps&0x1000))fail("malformed_input","DDS caps",108,"DDS texture cap missing");
    // A cube or volume texture is projected from the slice the dump starts with, and a
    // header whose extended caps are not interpretable is read the same way: the mip
    // chain is still validated against the declared format and dimensions below, so a
    // payload that does not fit its own header is refused.
    constexpr uint32_t cube_or_volume_caps=0x200|0x400|0x800|0x1000|0x2000|0x4000|0x8000|0x200000;
    const bool cube_or_volume=(caps2&cube_or_volume_caps)!=0;
    const bool unknown_caps=(!cube_or_volume&&(caps2||caps3||caps4||reserved))!=0;
    auto t=std::make_shared<DdsTexture>();t->file=std::move(file);t->width=width;t->height=height;t->srgb_tagged=false;
    t->cube_or_volume=cube_or_volume;t->unknown_caps=unknown_caps;
    uint32_t block_bytes=0, pixel_bytes=4;
    bool unsupported_auxiliary=false;
    // Byte lane of each output channel and whether the payload must be repacked: an
    // explicit-channel 32-bit header may place R,G,B,A in any byte order.
    std::array<int,4> swizzle{0,1,2,3};
    bool repack=false;
    if(pf&4) {
        if(fourcc==0x31545844)t->format=TextureFormat::Bc1,block_bytes=8;
        else if(fourcc==0x33545844)t->format=TextureFormat::Bc2,block_bytes=16;
        else if(fourcc==0x35545844)t->format=TextureFormat::Bc3,block_bytes=16;
        else if(lit&&fourcc==0x55344342)t->format=TextureFormat::Bc4Unorm,block_bytes=8;
        else if(lit&&fourcc==0x53354342)t->format=TextureFormat::Bc5Snorm,block_bytes=16;
        else if(fourcc==0x55354342)t->format=TextureFormat::Bc5Unorm,block_bytes=16; // legacy BC5U
        else if(fourcc==0x32495441)t->format=TextureFormat::Bc5Snorm,block_bytes=16;
        else if(fourcc==0x30315844) {
            // Read the entire extension before classifying support. A short DX10
            // header is malformed even if its partial format field is unknown.
            r.require(20);
            auto format=r.u32(),dimension=r.u32(),misc=r.u32(),array_size=r.u32(),alpha_mode=r.u32();
            if(bits||red||green||blue||alpha)fail("malformed_input","DDS DX10 pixel format",88,"DX10 pixel format has conflicting legacy channel declarations");
            // BC1/2/3/4/5/6H/7, UNORM and SRGB: the payload is the authored slice,
            // so the pair only differs in the sRGB tag.
            switch(format) {
                case 28: case 29: t->format=TextureFormat::Rgba8;break;
                case 71: case 72: t->format=TextureFormat::Bc1;block_bytes=8;break;
                case 74: case 75: t->format=TextureFormat::Bc2;block_bytes=16;break;
                case 77: case 78: t->format=TextureFormat::Bc3;block_bytes=16;break;
                case 80: case 81: t->format=TextureFormat::Bc4Unorm;block_bytes=8;break;
                case 83: case 84: t->format=TextureFormat::Bc5Snorm;block_bytes=16;break;
                case 95: case 96: t->format=TextureFormat::Bc6h;block_bytes=16;break;
                case 98: case 99: t->format=TextureFormat::Bc7;block_bytes=16;break;
                default: fail("unsupported_format","DDS DXGI format",128,"Unclassified DXGI format");
            }
            t->srgb_tagged=(format==29||format==72||format==75||format==78||format==99);
            if(dimension!=3)fail("unsupported_format","DDS resource dimension",132,"Only DX10 TEXTURE2D (3) is covered");
            if(misc)fail("unsupported_format","DDS misc flags",136,"DX10 cubes and unknown resource misc flags are not covered");
            if(array_size!=1)fail("unsupported_format","DDS array size",140,"Only one DX10 2D resource is covered");
            // Unknown (0), straight (1), and opaque (3) need no RGB unpremultiply
            // or custom-alpha interpretation. Preserve encoded block alpha in
            // CPU probes; LocalMaterial still owns the preview's opaque output.
            // Reject reserved bits as well as premultiplied/custom alpha modes.
            if(alpha_mode!=0&&alpha_mode!=1&&alpha_mode!=3)
                fail("unsupported_format","DDS alpha mode",144,"Only unknown, straight or opaque DX10 alpha modes are covered");
            t->header_bytes=148;t->dxgi_format=format;
        }
        else fail("unsupported_format","DDS fourCC",84,"Unclassified legacy compressed fourCC");
        if(pf&~5u)fail("unsupported_format","DDS pixel flags",80,"Unknown compressed pixel-format flags");
    } else if(lit&&!fourcc&&red==0xff&&
              ((pf==0x80000&&bits==32&&green==0xff00&&blue==0xff0000&&alpha==0xff000000)||
               (pf==0x20000&&bits==8&&!green&&!blue&&!alpha))) {
        // Character chargen uses legacy BUMPDUDV and LUMINANCE pages. Neither
        // is BC5/BC4: validate every byte, then let the exporter's existing
        // channel-role fallback unbind it without losing the real color page.
        pixel_bytes=bits/8;
        unsupported_auxiliary=true;
    } else {
        if(pf!=0x41||bits!=32)
            fail("unsupported_format","DDS channel layout",80,"Only 32-bit explicit-channel DDS is covered");
        // Each mask must select one whole byte lane; the lanes must be distinct, and a
        // missing alpha lane reads as opaque. The byte order is then applied as a
        // repack below, so an authored BGRX-style header decodes to the canonical
        // R,G,B,A payload every consumer expects.
        auto lane=[](uint32_t mask,int& out) {
            if(!mask)return false;
            if(mask!=0xffu&&mask!=0xff00u&&mask!=0xff0000u&&mask!=0xff000000u)return false;
            out=mask==0xffu?0:mask==0xff00u?1:mask==0xff0000u?2:3;
            return true;
        };
        int lr=-1,lg=-1,lb=-1,la=-1;
        if(!lane(red,lr)||!lane(green,lg)||!lane(blue,lb)||(alpha&&!lane(alpha,la))||
            lr==lg||lr==lb||lg==lb||(alpha&&(la==lr||la==lg||la==lb)))
            fail("unsupported_format","DDS channel layout",80,"DDS channel masks are not a byte permutation");
        const bool identity=lr==0&&lg==1&&lb==2&&la==3;
        if(fourcc)fail("malformed_input","DDS fourCC",84,"Explicit-channel layout has nonzero fourCC");
        t->format=TextureFormat::Rgba8;
        swizzle={lr,lg,lb,la};
        repack=!identity;
    }
    if(!block_bytes&&(flags&8)&&pitch!=checked_multiply(width,pixel_bytes,"DDS row pitch"))
        fail("unsupported_format","DDS row pitch",20,"Padded uncompressed rows not covered");
    size_t end=t->header_bytes;uint32_t w=width,h=height;
    for(uint32_t level=0;level<mip_count;++level) {
        const size_t row=block_bytes?checked_multiply((w+3)/4,block_bytes,"DDS block row"):checked_multiply(w,pixel_bytes,"DDS pixel row");
        const size_t size=checked_multiply(row,block_bytes?(h+3)/4:h,"DDS mip bytes");
        if(level==0&&block_bytes&&(flags&0x80000)&&pitch!=size)fail("malformed_input","DDS linear size",20,"Top mip linear size disagrees with payload layout");
        r.require(size);t->mips.push_back({w,h,uint32_t(row),end,size});r.skip(size);end+=size;
        w=std::max(1u,w/2);h=std::max(1u,h/2);
    }
    if(environment) {
        if(caps2!=0xfe00||!(caps&8)||caps3||caps4||reserved||width!=height||
           t->header_bytes!=128||t->format!=TextureFormat::Bc3)
            fail("unsupported_format","DDS environment cube",112,"Expected a complete square legacy DXT5 cube");
        // All faces have identical layout. Validate the other five chains as a
        // single checked interval; the ordinary 2D path still requires exact EOF.
        r.skip(checked_multiply(end-t->header_bytes,5,"DDS environment faces"));
    }
    if(r.remaining())fail("malformed_input","DDS EOF",r.offset(),"Bytes remain after the declared mip chain");
    if(unsupported_auxiliary)throw Error("unsupported_format","DDS format does not match the lit channel role",
        Json::Object{{"pixel_flags",pf},{"bits",bits}});
    if(repack) {
        // The package ships the authored bytes with their own source identity, so the
        // byte order is a decode-time property rather than a rewrite.
        t->swizzle=swizzle;
        t->swizzled=true;
        t->unknown_caps=true;
    }
    return t;
}
using Color=std::array<uint32_t,4>;
Color rgb565(uint16_t v) {
    uint32_t r=(v>>11)&31,g=(v>>5)&63,b=v&31;
    return {(r<<3)|(r>>2),(g<<2)|(g>>4),(b<<3)|(b>>2),255};
}
uint32_t address(double uv,uint32_t size,bool wrap) {
    if(!std::isfinite(uv))throw Error("malformed_input","Nonfinite transformed texture coordinate");
    double v=wrap?uv-std::floor(uv):std::clamp(uv,0.0,1.0);
    return std::min(size-1,static_cast<uint32_t>(std::floor(v*size)));
}
// Shared encoded-color decode, independent of JSON output and UV addressing.
Color encoded_texel(const DdsTexture& t,const MipLevel& mip,uint32_t x,uint32_t y,size_t& offset) {
    Color color{};
    if(t.format==TextureFormat::Rgba8) {
        offset=mip.offset+size_t(y)*mip.row_pitch+x*4;Reader r(std::span(t.file->bytes).subspan(offset,4));
        std::array<uint8_t,4> lanes{};
        for(auto& lane:lanes)lane=r.u8();
        for(unsigned channel=0;channel<4;++channel) {
            const auto lane=t.swizzled?size_t(std::clamp(t.swizzle[channel],0,3)):channel;
            color[channel]=t.swizzled&&t.swizzle[channel]<0&&channel==3?255:lanes[lane];
        }
    } else {
        const bool bc3=t.format==TextureFormat::Bc3;const uint32_t bytes=bc3?16:8;
        offset=mip.offset+size_t(y/4)*mip.row_pitch+(x/4)*bytes;
        Reader r(std::span(t.file->bytes).subspan(offset,bytes),"DDS probe block");
        std::array<uint32_t,8> ap{};uint64_t ai{};
        if(bc3) {
            ap[0]=r.u8();ap[1]=r.u8();for(unsigned i=0;i<6;++i)ai|=uint64_t(r.u8())<<(8*i);
            if(ap[0]>ap[1])for(unsigned i=2;i<8;++i)ap[i]=((8-i)*ap[0]+(i-1)*ap[1])/7;
            else {for(unsigned i=2;i<6;++i)ap[i]=((6-i)*ap[0]+(i-1)*ap[1])/5;ap[6]=0;ap[7]=255;}
        }
        auto c0=r.u16(),c1=r.u16();auto selectors=r.u32();std::array<Color,4> palette{rgb565(c0),rgb565(c1),Color{},Color{}};
        const bool four=bc3||c0>c1;
        for(unsigned c=0;c<3;++c) {
            palette[2][c]=four?(2*palette[0][c]+palette[1][c])/3:(palette[0][c]+palette[1][c])/2;
            palette[3][c]=four?(palette[0][c]+2*palette[1][c])/3:0;
        }
        palette[2][3]=255;palette[3][3]=four?255:0;
        const uint32_t pixel=(y%4)*4+x%4;color=palette[(selectors>>(pixel*2))&3];
        if(bc3)color[3]=ap[(ai>>(pixel*3))&7];
    }
    return color;
}

void validate_role(LitRole role) {
    switch(role) {
    case LitRole::color: case LitRole::normal: case LitRole::roughness:
    case LitRole::metalness: case LitRole::occlusion: return;
    }
    throw Error("invalid_arguments","Unknown lit texture role");
}
void require_role(TextureFormat format,LitRole role) {
    validate_role(role);
    const bool color = format==TextureFormat::Bc1||format==TextureFormat::Bc3||format==TextureFormat::Rgba8;
    const bool allowed = role==LitRole::color ? color : role==LitRole::normal ?
        format==TextureFormat::Bc5Snorm : format==TextureFormat::Bc4Unorm;
    if(!allowed)throw Error("unsupported_format","DDS format does not match the lit channel role",
        Json::Object{{"role",uint32_t(role)},{"format",uint32_t(format)}});
}

// DirectXTex BC4BC5.cpp, c66874e710decc60718ea0bd191477f50b6ce199.
// Interpolate floats, not the rounded eight-bit alpha palette used for BC3.
float rgtc_texel(std::span<const uint8_t> bytes,uint32_t pixel,bool signed_channel) {
    Reader r(bytes,"BC4/BC5 channel");
    const auto raw0=r.u8(), raw1=r.u8();
    const int e0=signed_channel&&raw0>=128?int(raw0)-256:int(raw0);
    const int e1=signed_channel&&raw1>=128?int(raw1)-256:int(raw1);
    const float denominator=signed_channel?127.0f:255.0f;
    const float a=float(signed_channel?std::max(-127,e0):e0)/denominator;
    const float b=float(signed_channel?std::max(-127,e1):e1)/denominator;
    std::array<float,8> palette{a,b};
    // Branch on ORIGINAL signed endpoints. (-127,-128) is implementation-
    // dependent across GPU decoders: this is the declared CPU authority, not
    // an assertion of GPU equality. DdsTexture.file retains both original bytes.
    if(e0>e1)for(unsigned i=2;i<8;++i)palette[i]=((8-i)*a+(i-1)*b)/7.0f;
    else {
        for(unsigned i=2;i<6;++i)palette[i]=((6-i)*a+(i-1)*b)/5.0f;
        palette[6]=signed_channel?-1.0f:0.0f;palette[7]=1.0f;
    }
    uint64_t selectors{};for(unsigned i=0;i<6;++i)selectors|=uint64_t(r.u8())<<(8*i);
    return palette[(selectors>>(pixel*3))&7];
}
float srgb_linear(uint32_t channel) {
    const double v=double(channel)/255.0;
    return float(v<=0.04045?v/12.92:std::pow((v+0.055)/1.055,2.4));
}
} // namespace

std::shared_ptr<const DdsTexture> read_dds(std::shared_ptr<const FileData> file) {
    return parse_dds(std::move(file));
}
std::shared_ptr<const Tes5Cube> read_tes5_environment(std::shared_ptr<const FileData> file) {
    auto cube=std::make_shared<Tes5Cube>();
    auto first=parse_dds(std::move(file),false,true);
    const auto stride=(first->file->bytes.size()-first->header_bytes)/cube->size();
    (*cube)[0]=first;
    for(size_t face=1;face<cube->size();++face) {
        auto view=std::make_shared<DdsTexture>(*first);
        for(auto& mip:view->mips)mip.offset+=face*stride;
        (*cube)[face]=std::move(view);
    }
    return cube;
}
Json sample_probe(const DdsTexture& t,Vec2 uv,const LocalMaterial& m) {
    const double u=double(uv.x)*m.uv_scale.x+m.uv_offset.x,v=double(uv.y)*m.uv_scale.y+m.uv_offset.y;
    auto x=address(u,t.width,m.wrap_u),y=address(v,t.height,m.wrap_v);auto& mip=t.mips.at(0);
    size_t offset{};const auto color=encoded_texel(t,mip,x,y,offset);
    return Json::Object{{"source_uv",uv_json(uv)},{"material_uv",Json::Array{u,v}},{"texel",Json::Array{x,y}},
        {"source_offset",offset},{"encoded_rgba",Json::Array{color[0],color[1],color[2],color[3]}},
        {"method","mip0 nearest CPU probe; wrap/clamp; no V flip; encoded sRGB-role bytes, not rendered pixels"},{"opaque_output_alpha",255}};
}
} // namespace bgs::scene::assets

namespace bgs::scene {
namespace {
void validate_mask_purpose(ScalarMaskPurpose purpose) {
    if(purpose!=ScalarMaskPurpose::blender&&purpose!=ScalarMaskPurpose::global_detail&&purpose!=ScalarMaskPurpose::decal_opacity)
        throw Error("invalid_arguments","Unknown scalar mask purpose");
}
}
DdsTexture read_scalar_mask_dds(std::shared_ptr<const FileData> file,ScalarMaskPurpose purpose) {
    validate_mask_purpose(purpose);
    if(!file)throw Error("missing_asset","Scalar mask requires actual immutable file bytes");
    auto texture=assets::parse_dds(std::move(file),true);
    if(texture->format!=TextureFormat::Bc4Unorm||texture->srgb_tagged)
        throw Error("unsupported_format","Scalar masks require linear BC4_UNORM",Json::Object{{"purpose",uint32_t(purpose)}});
    return *texture;
}
float probe_scalar_mask_texel(const DdsTexture& t,ScalarMaskPurpose purpose,uint32_t level,uint32_t x,uint32_t y) {
    validate_mask_purpose(purpose);
    if(t.format!=TextureFormat::Bc4Unorm||t.srgb_tagged)
        throw Error("unsupported_format","Scalar mask probe requires linear BC4_UNORM");
    if(level>=t.mips.size())throw Error("invalid_arguments","Scalar mask mip index out of range");
    const auto& mip=t.mips[level];
    if(x>=mip.width||y>=mip.height)throw Error("invalid_arguments","Scalar mask texel coordinate out of range");
    if(!t.file)throw Error("malformed_input","Scalar mask lost its retained source");
    const size_t row=checked_multiply((size_t(mip.width)+3)/4,8,"scalar mask block row");
    const size_t bytes=checked_multiply(row,(size_t(mip.height)+3)/4,"scalar mask mip bytes");
    if(mip.row_pitch!=row||mip.size_bytes!=bytes||mip.offset>t.file->bytes.size()||bytes>t.file->bytes.size()-mip.offset)
        throw Error("malformed_input","Scalar mask mip disagrees with retained source range");
    const size_t offset=mip.offset+size_t(y/4)*mip.row_pitch+size_t(x/4)*8;
    const auto block=std::span<const uint8_t>(t.file->bytes).subspan(offset,8);
    return assets::rgtc_texel(block,(y%4)*4+x%4,false);
}
DdsTexture read_lit_dds(const FileData& file,LitRole role) {
    export_profile::Scope phase(export_profile::Phase::texture_verify);
    assets::validate_role(role);
    auto texture=assets::parse_dds(std::make_shared<FileData>(file),true);
    assets::require_role(texture->format,role);
    return *texture;
}

std::array<float,4> probe_lit_texel(const DdsTexture& t,LitRole role,uint32_t level,uint32_t x,uint32_t y) {
    const bool unorm_normal=role==LitRole::normal&&t.format==TextureFormat::Bc5Unorm;
    if(!unorm_normal)assets::require_role(t.format,role);
    if(level>=t.mips.size())throw Error("invalid_arguments","Lit DDS mip index out of range");
    const auto& mip=t.mips[level];
    if(x>=mip.width||y>=mip.height)throw Error("invalid_arguments","Lit DDS texel coordinate out of range");
    if(!t.file)throw Error("malformed_input","Lit DDS has no retained source file");
    const uint32_t block_bytes=t.format==TextureFormat::Bc1||t.format==TextureFormat::Bc4Unorm?8:
        t.format==TextureFormat::Rgba8?0:16;
    const size_t row=block_bytes?checked_multiply((size_t(mip.width)+3)/4,block_bytes,"lit DDS block row"):
        checked_multiply(mip.width,4,"lit DDS RGBA row");
    const size_t size=checked_multiply(row,block_bytes?(size_t(mip.height)+3)/4:mip.height,"lit DDS mip bytes");
    if(mip.row_pitch!=row||mip.size_bytes!=size||mip.offset>t.file->bytes.size()||size>t.file->bytes.size()-mip.offset)
        throw Error("malformed_input","Lit DDS mip view disagrees with retained source range");
    if(role==LitRole::color) {
        size_t offset{};const auto encoded=assets::encoded_texel(t,mip,x,y,offset);
        return {assets::srgb_linear(encoded[0]),assets::srgb_linear(encoded[1]),assets::srgb_linear(encoded[2]),float(encoded[3])/255.0f};
    }
    const size_t offset=mip.offset+size_t(y/4)*mip.row_pitch+size_t(x/4)*block_bytes;
    const auto block=std::span<const uint8_t>(t.file->bytes).subspan(offset,block_bytes);
    const uint32_t pixel=(y%4)*4+x%4;
    const bool normal=role==LitRole::normal;
    const float red=assets::rgtc_texel(block.first(8),pixel,normal&&!unorm_normal);
    const float green=normal?assets::rgtc_texel(block.subspan(8,8),pixel,!unorm_normal):0.0f;
    if(unorm_normal) {
        const float x=red*2-1,y=green*2-1;
        return {x,y,std::sqrt(std::max(0.f,1-x*x-y*y)),1};
    }
    return {red,green,0,1};
}
} // namespace bgs::scene
