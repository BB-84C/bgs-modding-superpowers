#include "../../src/assets/detail.hpp"
#include "bgs_scene/lit_asset.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

using namespace bgs::scene;
namespace {
using Bytes=std::vector<uint8_t>;
size_t checks{};
void check(bool v,const char* m) {++checks;if(!v)throw std::runtime_error(m);}
void near(float a,float b) {check(std::abs(a-b)<2e-7f,"shader-domain float mismatch");}
template<class F> void rejects(std::string_view code,F action) {
    try{action();}catch(const Error& e){check(e.code()==code,"wrong typed DDS error");return;}
    throw std::runtime_error("expected DDS rejection");
}
void put(Bytes& b,size_t at,uint32_t v) {
    if(at>b.size()||b.size()-at<4)throw std::runtime_error("fixture patch bounds");
    for(unsigned i=0;i<4;++i)b[at+i]=uint8_t(v>>(8*i));
}
FileData file(Bytes b) {FileData f;f.bytes=std::move(b);f.source={"generated/lit.dds",{},f.bytes.size(),sha256(f.bytes)};return f;}
constexpr uint32_t bc4=0x55344342,bc5=0x53354342,bc1=0x31545844,bc3=0x35545844,dx10=0x30315844;
Bytes fixture(uint32_t format=bc4,uint32_t w=4,uint32_t h=4,uint32_t levels=1) {
    Bytes b(format==dx10?148:128);put(b,0,0x20534444);put(b,4,124);put(b,8,0xa1007);
    put(b,12,h);put(b,16,w);put(b,28,levels);put(b,76,32);put(b,80,4);put(b,84,format);put(b,108,0x401008);
    const uint32_t stride=(format==bc5||format==bc3)?16:8;
    put(b,20,((w+3)/4)*((h+3)/4)*stride);
    if(format==dx10){put(b,128,72);put(b,132,3);put(b,140,1);}
    for(uint32_t i=0;i<levels;++i){b.resize(b.size()+((w+3)/4)*((h+3)/4)*stride);w=std::max(1u,w/2);h=std::max(1u,h/2);}
    return b;
}
void block(Bytes& b,size_t at,uint8_t a,uint8_t c,const std::array<uint8_t,16>& ids) {
    b.at(at)=a;b.at(at+1)=c;uint64_t selectors{};
    for(unsigned i=0;i<16;++i)selectors|=uint64_t(ids[i])<<(3*i);
    for(unsigned i=0;i<6;++i)b.at(at+2+i)=uint8_t(selectors>>(8*i));
}
std::array<uint8_t,16> all(uint8_t id) {std::array<uint8_t,16> a{};a.fill(id);return a;}
const std::array<uint8_t,16> selectors{0,1,2,3,4,5,6,7,7,6,5,4,3,2,1,0};
void palette_tests() {
    for(auto endpoints:std::array<std::array<unsigned,2>,3>{{{255,0},{10,210},{73,73}}}) {
        auto b=fixture();block(b,128,uint8_t(endpoints[0]),uint8_t(endpoints[1]),selectors);
        auto f=file(b);auto t=read_lit_dds(f,LitRole::roughness);
        const float a=float(endpoints[0])/255,bv=float(endpoints[1])/255;
        std::array<float,8> expected{a,bv};
        if(endpoints[0]>endpoints[1])for(unsigned i=2;i<8;++i)expected[i]=((8-i)*a+(i-1)*bv)/7;
        else {for(unsigned i=2;i<6;++i)expected[i]=((6-i)*a+(i-1)*bv)/5;expected[6]=0;expected[7]=1;}
        for(uint32_t y=0;y<4;++y)for(uint32_t x=0;x<4;++x) {
            const auto p=probe_lit_texel(t,LitRole::roughness,0,x,y);
            near(p[0],expected[selectors[y*4+x]]);check(p[1]==0&&p[2]==0&&p[3]==1,"BC4 R-only domain");
        }
        check(t.format==TextureFormat::Bc4Unorm&&!t.srgb_tagged&&t.file->bytes==f.bytes,"BC4 raw source retained linear");
        for(auto role:{LitRole::metalness,LitRole::occlusion})near(probe_lit_texel(read_lit_dds(f,role),role,0,0,0)[0],a);
        rejects("unsupported_format",[&]{assets::read_dds(std::make_shared<FileData>(f));});
    }
    // Both palette branches, exact extrema, -128 promotion, and the explicitly
    // implementation-dependent original-endpoint (-127,-128) ordering case.
    for(auto endpoints:std::array<std::array<int,2>,6>{{{127,-127},{-127,127},{-128,127},{127,-128},{-127,-128},{-128,-127}}}) {
        auto b=fixture(bc5);block(b,128,uint8_t(endpoints[0]),uint8_t(endpoints[1]),selectors);
        block(b,136,127,129,all(1));const auto f=file(b);const auto t=read_lit_dds(f,LitRole::normal);
        const float a=float(std::max(-127,endpoints[0]))/127,c=float(std::max(-127,endpoints[1]))/127;
        std::array<float,8> expected{a,c};
        if(endpoints[0]>endpoints[1])for(unsigned i=2;i<8;++i)expected[i]=((8-i)*a+(i-1)*c)/7;
        else {for(unsigned i=2;i<6;++i)expected[i]=((6-i)*a+(i-1)*c)/5;expected[6]=-1;expected[7]=1;}
        for(uint32_t y=0;y<4;++y)for(uint32_t x=0;x<4;++x) {
            const auto p=probe_lit_texel(t,LitRole::normal,0,x,y);
            near(p[0],expected[selectors[y*4+x]]);check(p[1]==-1&&p[2]==0&&p[3]==1,"signed RG without 2x-1");
        }
        check(t.format==TextureFormat::Bc5Snorm&&!t.srgb_tagged&&t.file->bytes==f.bytes,"signed raw endpoint facts retained");
        rejects("unsupported_format",[&]{assets::read_dds(std::make_shared<FileData>(f));});
    }
    auto legacy=fixture(bc5);put(legacy,84,0x55354342); // BC5U, same 16-byte storage
    block(legacy,128,64,0,all(0));block(legacy,136,160,0,all(0));
    const auto dds_file=std::make_shared<FileData>(file(legacy));const auto legacy_texture=assets::read_dds(dds_file);
    check(legacy_texture->format==TextureFormat::Bc5Unorm,"legacy unsigned BC5 remains distinct from signed BC5");
    const auto n=probe_lit_texel(*legacy_texture,LitRole::normal,0,0,0);
    const auto x=128.f/255-1,y=320.f/255-1;
    near(n[0],x);near(n[1],y);near(n[2],std::sqrt(1-x*x-y*y));
    rejects("unsupported_format",[&]{probe_lit_texel(*legacy_texture,LitRole::color,0,0,0);});
    auto b=fixture();block(b,128,255,0,all(2));
    near(probe_lit_texel(read_lit_dds(file(b),LitRole::roughness),LitRole::roughness,0,0,0)[0],6.0f/7);
    check(std::abs(6.0f/7-218.0f/255)>1e-4f,"interpolation discriminator excludes BC3 integer-alpha decoder");
}
void layout_tests() {
    for(uint32_t format:{bc4,bc5}) {
        const auto role=format==bc4?LitRole::roughness:LitRole::normal;const uint32_t stride=format==bc4?8:16;
        auto b=fixture(format,5,5,3);
        for(size_t i=128;i<b.size();i+=stride){block(b,i,255,127,all(0));if(stride==16)block(b,i+8,0,127,all(0));}
        block(b,128+3*stride,64,0,all(0));block(b,128+4*stride,32,0,all(0));block(b,128+5*stride,16,0,all(0));
        const auto t=read_lit_dds(file(b),role);
        check(t.header_bytes==128&&t.mips.size()==3,"legacy complete mip view");
        check(t.mips[0].row_pitch==2*stride&&t.mips[0].size_bytes==4*stride,"non-POT block rows");
        check(t.mips[1].width==2&&t.mips[1].height==2&&t.mips[1].offset==128+4*stride,"mip1 layout");
        check(t.mips[2].width==1&&t.mips[2].offset==128+5*stride&&t.mips.back().offset+t.mips.back().size_bytes==b.size(),"mip tail exact EOF");
        const float divisor=format==bc4?255.0f:127.0f;
        near(probe_lit_texel(t,role,0,4,4)[0],64/divisor);near(probe_lit_texel(t,role,1,1,1)[0],32/divisor);
        near(probe_lit_texel(t,role,2,0,0)[0],16/divisor);
        for(size_t n=0;n<b.size();++n){auto short_b=b;short_b.resize(n);rejects("malformed_input",[&]{read_lit_dds(file(short_b),role);});}
        auto extra=b;extra.push_back(0);rejects("malformed_input",[&]{read_lit_dds(file(extra),role);});
        rejects("invalid_arguments",[&]{probe_lit_texel(t,role,3,0,0);});
        rejects("invalid_arguments",[&]{probe_lit_texel(t,role,0,5,0);});
        rejects("invalid_arguments",[&]{probe_lit_texel(t,role,1,0,2);});
    }
    auto b=fixture(dx10);put(b,148,0x07e0f800);
    const auto t=read_lit_dds(file(b),LitRole::color);
    check(t.header_bytes==148&&t.mips[0].offset==148&&t.srgb_tagged,"color DX10 offset unchanged");
    const auto p=probe_lit_texel(t,LitRole::color,0,0,0);check(p==std::array<float,4>{1,0,0,1},"color sRGB endpoints");
    auto singleton=fixture();put(singleton,8,0x81007);put(singleton,28,0);
    check(read_lit_dds(file(singleton),LitRole::roughness).mips.size()==1,"zero mip count without flag defaults to exactly one");
    auto view=read_lit_dds(file(fixture()),LitRole::roughness);
    ++view.mips[0].row_pitch;rejects("malformed_input",[&]{probe_lit_texel(view,LitRole::roughness,0,0,0);});
    view=read_lit_dds(file(fixture()),LitRole::roughness);view.mips[0].offset=view.file->bytes.size();
    rejects("malformed_input",[&]{probe_lit_texel(view,LitRole::roughness,0,0,0);});
    view=read_lit_dds(file(fixture()),LitRole::roughness);view.file.reset();
    rejects("malformed_input",[&]{probe_lit_texel(view,LitRole::roughness,0,0,0);});
}
void color_tests() {
    for(uint32_t format:{bc1,bc3}) {
        auto b=fixture(format);size_t at=128;
        if(format==bc3){block(b,at,127,0,all(0));at+=8;}
        put(b,at,0xffff0000);put(b,at+4,0xffffffff); // selector3: transparent BC1, opaque interpolated BC3 RGB
        const auto f=file(b);const auto old=assets::read_dds(std::make_shared<FileData>(f));const auto t=read_lit_dds(f,LitRole::color);
        check(t.format==old->format&&t.mips[0].offset==old->mips[0].offset,"old color identity");
        const auto p=probe_lit_texel(t,LitRole::color,0,0,0);
        if(format==bc1)check(p==std::array<float,4>{0,0,0,0},"BC1 transparent selector unchanged");
        else near(p[3],127.0f/255);
    }
    auto b=fixture(bc1,1,1);b.resize(132);put(b,8,0x100f);put(b,20,4);put(b,80,0x41);put(b,84,0);put(b,88,32);
    put(b,92,0xff);put(b,96,0xff00);put(b,100,0xff0000);put(b,104,0xff000000);put(b,128,0xff80000a);
    const auto t=read_lit_dds(file(b),LitRole::color);const auto p=probe_lit_texel(t,LitRole::color,0,0,0);
    near(p[0],(10.0f/255)/12.92f);near(p[2],float(std::pow((128.0/255+0.055)/1.055,2.4)));check(p[3]==1,"linear color alpha");
    put(b,20,8);rejects("unsupported_format",[&]{read_lit_dds(file(b),LitRole::color);});
}
void character_color_tests() {
    auto rgba=fixture(dx10,2,1);put(rgba,8,0x2100f);put(rgba,20,8);put(rgba,128,29);
    put(rgba,148,0xff0000ff);put(rgba,152,0xffff0000);
    const auto t=read_lit_dds(file(rgba),LitRole::color);
    check(t.format==TextureFormat::Rgba8&&t.dxgi_format==29&&t.srgb_tagged&&t.header_bytes==148,
          "Starfield chargen RGBA8_SRGB keeps the DX10 identity");
    check(probe_lit_texel(t,LitRole::color,0,1,0)==std::array<float,4>{0,0,1,1},"byte-order and texel stride");
    put(rgba,20,12);rejects("unsupported_format",[&]{read_lit_dds(file(rgba),LitRole::color);});
    put(rgba,20,8);rgba.pop_back();rejects("malformed_input",[&]{read_lit_dds(file(rgba),LitRole::color);});
    for(bool normal:{true,false}) {
        auto page=fixture(bc1,2,1);page.resize(normal?136:130);
        put(page,8,0x2100f);put(page,20,normal?8:2);put(page,80,normal?0x80000:0x20000);
        put(page,84,0);put(page,88,normal?32:8);put(page,92,0xff);
        if(normal){put(page,96,0xff00);put(page,100,0xff0000);put(page,104,0xff000000);}
        auto role=normal?LitRole::normal:LitRole::roughness;
        try {read_lit_dds(file(page),role);throw std::runtime_error("auxiliary texture reinterpreted as BC");}
        catch(const Error& e) {check(e.code()=="unsupported_format"&&std::string_view(e.what())==
            "DDS format does not match the lit channel role","only role mismatch enters the channel fallback");}
        page.pop_back();rejects("malformed_input",[&]{read_lit_dds(file(page),role);});
    }
}
void negatives() {
    for(auto format:{bc4,bc5,bc1,bc3,dx10})for(auto role:{LitRole::color,LitRole::normal,LitRole::roughness,LitRole::metalness,LitRole::occlusion}) {
        const bool allowed=(format==bc5?role==LitRole::normal:format==bc4?uint32_t(role)>=2:role==LitRole::color);
        if(!allowed){const auto f=file(fixture(format));rejects("unsupported_format",[&]{read_lit_dds(f,role);});}
    }
    auto b=fixture();
    for(size_t at:{112u,116u,120u,124u}) {
        auto flagged=b;put(flagged,at,0x200);
        const auto first=read_lit_dds(file(flagged),LitRole::roughness);
        check(first.mips.size()==1&&first.mips[0].offset==128&&first.mips[0].size_bytes==8&&
            first.cube_or_volume==(at==112)&&first.unknown_caps==(at!=112),"DDS caps preserve one verified slice and report unsupported metadata");
        flagged.push_back(0);rejects("malformed_input",[&]{read_lit_dds(file(flagged),LitRole::roughness);});
    }
    for(uint32_t depth:{2u,0xffffffffu}){auto x=b;put(x,24,depth);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::roughness);});}
    auto x=b;put(x,8,0x8a1007);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::roughness);});
    x=b;put(x,16,16385);rejects("resource_limit",[&]{read_lit_dds(file(x),LitRole::roughness);});
    x=b;put(x,12,0);rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::roughness);});
    x=b;put(x,28,0);rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::roughness);});
    x=b;put(x,28,4);rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::roughness);});
    x=b;put(x,20,16);rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::roughness);});
    x=b;put(x,80,0x44);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::roughness);});
    for(uint32_t fmt:{80u,81u}){x=fixture(dx10);put(x,128,fmt);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::normal);});}
    x=fixture(dx10);put(x,128,84);put(x,20,16);
    rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::normal);});
    x.resize(148+16);x[148]=127;x[156]=129;
    const auto signed_dx10=read_lit_dds(file(x),LitRole::normal);
    check(signed_dx10.dxgi_format==84&&signed_dx10.mips[0].size_bytes==16&&
          probe_lit_texel(signed_dx10,LitRole::normal,0,0,0)[1]==-1,"authored DX10 BC5_SNORM reaches the signed normal decoder");
    for(uint32_t count:{0u,2u}){x=fixture(dx10);put(x,140,count);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::color);});}
    x=fixture(dx10);put(x,136,4);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::color);});
    x=fixture(dx10);put(x,132,4);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::color);});
    for(uint32_t mode:{2u,4u,8u}){x=fixture(dx10);put(x,144,mode);rejects("unsupported_format",[&]{read_lit_dds(file(x),LitRole::color);});}
    for(size_t at:{88u,92u,96u,100u,104u}){x=fixture(dx10);put(x,at,1);rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::color);});}
    for(size_t at:{0u,4u,8u,76u,108u}){x=b;put(x,at,0);rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::roughness);});}
    // Classification precedes role rejection only after a complete DDS view.
    x=fixture(bc5);x.pop_back();rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::color);});
    for(size_t n=128;n<148;++n){x=fixture(dx10);x.resize(n);rejects("malformed_input",[&]{read_lit_dds(file(x),LitRole::color);});}
    const auto t=read_lit_dds(file(b),LitRole::roughness);
    rejects("unsupported_format",[&]{probe_lit_texel(t,LitRole::normal,0,0,0);});
    rejects("invalid_arguments",[&]{read_lit_dds(file(b),static_cast<LitRole>(99));});
}
}
int main() {
    try{palette_tests();layout_tests();color_tests();character_color_tests();negatives();std::cout<<"lit DDS checks: "<<checks<<'\n';return 0;}
    catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
