#include "../../src/assets/detail.hpp"
#include <iostream>

using namespace bgs::scene;
using namespace bgs::scene::assets;
namespace {
size_t checks=0;
void check(bool value,const char* message) {++checks;if(!value)throw std::runtime_error(message);}
using Bytes=std::vector<uint8_t>;
void put(Bytes& b,size_t at,uint32_t value) {
    if(at+4>b.size())throw std::runtime_error("fixture patch bounds");
    for(unsigned i=0;i<4;++i)b[at+i]=uint8_t(value>>(8*i));
}
std::shared_ptr<const DdsTexture> parse(Bytes bytes) {
    auto file=std::make_shared<FileData>();file->bytes=std::move(bytes);
    file->source={"textures/synthetic.dds",{},file->bytes.size(),sha256(file->bytes)};
    return read_dds(file);
}
Bytes fixture(bool dx10=true,uint32_t width=8,uint32_t height=4,uint32_t levels=4) {
    const size_t header=dx10?148:128;Bytes b(header);
    put(b,0,0x20534444);put(b,4,124);put(b,8,0xa1007);
    put(b,12,height);put(b,16,width);put(b,20,((width+3)/4)*((height+3)/4)*8);
    put(b,28,levels);put(b,76,32);put(b,80,4);put(b,84,dx10?0x30315844:0x31545844);put(b,108,0x401008);
    if(dx10){put(b,128,72);put(b,132,3);put(b,136,0);put(b,140,1);put(b,144,0);}
    for(uint32_t i=0;i<levels;++i) {
        const size_t start=b.size(),size=((width+3)/4)*((height+3)/4)*8;b.resize(start+size);
        for(size_t j=start;j<b.size();j+=8) {
            // Red/green endpoints, four distinct selectors across every row.
            put(b,j,0x07e0f800);put(b,j+4,0xe4e4e4e4);
        }
        width=std::max(1u,width/2);height=std::max(1u,height/2);
    }
    return b;
}
Json texture_json(const std::shared_ptr<const DdsTexture>& t) {
    LoadedAsset a;Surface s;s.diffuse=t;a.surfaces.push_back(std::move(s));
    // Json is deliberately output-only. The standalone verifier reads this
    // serialized asset through a real JSON parser to check texture metadata.
    return asset_to_json(a);
}
Json probe(const DdsTexture& t,Vec2 uv) {return sample_probe(t,uv,LocalMaterial{});}
void rejects(Bytes b,std::string_view code,std::string_view field={}) {
    try{parse(std::move(b));}
    catch(const Error& e) {
        check(e.code()==code,"wrong DDS error classification");
        auto context=e.context();if(!field.empty())check(context["field"]==Json(field),"wrong DDS rejection field");
        return;
    }
    throw std::runtime_error("DDS negative unexpectedly accepted");
}
Json positive() {
    auto t=parse(fixture());
    check(t->format==TextureFormat::Bc1&&t->srgb_tagged&&t->dxgi_format==72&&t->header_bytes==148,"DX10 BC1 sRGB identity");
    check(t->mips.size()==4,"DX10 mip count");
    const std::array<size_t,4> offsets{148,164,172,180},sizes{16,8,8,8};
    const std::array<uint32_t,4> widths{8,4,2,1},heights{4,2,1,1};
    for(size_t i=0;i<4;++i) {
        const auto& m=t->mips[i];
        check(m.offset==offsets[i]&&m.size_bytes==sizes[i]&&m.width==widths[i]&&m.height==heights[i],"DX10 exact mip range");
        check(m.row_pitch==(i?8u:16u),"DX10 row pitch");
    }
    check(t->mips.back().offset+t->mips.back().size_bytes==t->file->bytes.size(),"DX10 exact EOF");
    auto red=probe(*t,{0,0}),green=probe(*t,{.125f,0}),second=probe(*t,{.5f,0});
    check(red["source_offset"]==Json(148u)&&red["encoded_rgba"]==Json(Json::Array{255u,0u,0u,255u}),"DX10 mip0 probe reads payload, not extension");
    check(green["encoded_rgba"]==Json(Json::Array{0u,255u,0u,255u}),"DX10 selector decoding");
    check(second["source_offset"]==Json(156u)&&second["encoded_rgba"]==red["encoded_rgba"],"DX10 second block offset");
    auto meta=texture_json(t);
    auto odd=parse(fixture(true,5,3,3));
    check(odd->mips[0].size_bytes==16&&odd->mips[1].width==2&&odd->mips[1].height==1&&odd->mips[2].offset==172,"non-power-of-two block rounding");
    for(uint32_t mode:{0u,1u,3u}){auto b=fixture();put(b,144,mode);check(parse(b)->srgb_tagged,"unknown/straight/opaque alpha modes");}
    return Json::Object{{"asset",meta},{"probes",Json::Array{red,green,second}}};
}
void negatives() {
    auto b=fixture();
    // Every incomplete extension length remains malformed, not unsupported DXGI.
    for(size_t n=128;n<148;++n){auto short_header=b;short_header.resize(n);rejects(short_header,"malformed_input");}
    auto malformed=b;malformed.resize(127);rejects(malformed,"malformed_input");
    for(uint32_t format:{0u,71u,74u,77u,98u}){auto x=b;put(x,128,format);rejects(x,"unsupported_format","DDS DXGI format");}
    for(uint32_t dim:{0u,1u,2u,4u}){auto x=b;put(x,132,dim);rejects(x,"unsupported_format","DDS resource dimension");}
    for(uint32_t count:{0u,2u,0xffffffffu}){auto x=b;put(x,140,count);rejects(x,"unsupported_format","DDS array size");}
    for(uint32_t flags:{4u,1u,0x80000000u}){auto x=b;put(x,136,flags);rejects(x,"unsupported_format","DDS misc flags");}
    for(uint32_t mode:{2u,4u,5u,6u,7u,8u,0x80000000u}){auto x=b;put(x,144,mode);rejects(x,"unsupported_format","DDS alpha mode");}
    for(size_t at:{88u,92u,96u,100u,104u}){auto x=b;put(x,at,1);rejects(x,"malformed_input","DDS DX10 pixel format");}
    auto x=b;put(x,80,0x44);rejects(x,"unsupported_format","DDS pixel flags");
    x=b;put(x,112,0x200);rejects(x,"unsupported_format","DDS caps");
    x=b;put(x,24,2);rejects(x,"unsupported_format","DDS depth");
    x=b;put(x,20,8);rejects(x,"malformed_input","DDS linear size");
    x=b;put(x,28,5);rejects(x,"malformed_input","DDS mip count");
    for(size_t size:{148u,155u,163u,164u,171u,179u,187u}){x=b;x.resize(size);rejects(x,"malformed_input");}
    x=b;x.push_back(0);rejects(x,"malformed_input","DDS EOF");
}
Json legacy() {
    auto bc1=parse(fixture(false));
    check(bc1->header_bytes==128&&bc1->dxgi_format==0&&!bc1->srgb_tagged,"legacy identity unchanged");
    check(bc1->mips[0].offset==128&&bc1->mips[1].offset==144,"legacy mip offsets unchanged");
    auto p=probe(*bc1,{0,0});check(p["source_offset"]==Json(128u)&&p["encoded_rgba"]==Json(Json::Array{255u,0u,0u,255u}),"legacy BC1 probe");
    auto meta=texture_json(bc1);
    auto b=fixture(false,4,4,1);put(b,84,0x35545844);put(b,20,16);b.insert(b.begin()+128,8,0);b[128]=127;
    auto bc3=parse(b);p=probe(*bc3,{0,0});
    check(bc3->format==TextureFormat::Bc3&&bc3->mips[0].size_bytes==16&&!bc3->srgb_tagged,"legacy BC3 layout");
    check(p["encoded_rgba"]==Json(Json::Array{255u,0u,0u,127u}),"legacy BC3 alpha retained");
    b=fixture(false,1,1,1);b.resize(132);put(b,8,0x100f);put(b,20,4);put(b,80,0x41);put(b,84,0);put(b,88,32);
    put(b,92,0xff);put(b,96,0xff00);put(b,100,0xff0000);put(b,104,0xff000000);put(b,128,0x11223344);
    auto rgba=parse(b);p=probe(*rgba,{0,0});
    check(rgba->format==TextureFormat::Rgba8&&!rgba->srgb_tagged&&rgba->mips[0].offset==128,"legacy RGBA layout");
    check(p["encoded_rgba"]==Json(Json::Array{68u,51u,34u,17u}),"legacy RGBA byte order");
    auto transparent=fixture(false,4,4,1);put(transparent,128,0xffff0000);put(transparent,132,0xffffffff);
    p=probe(*parse(transparent),{0,0});check(p["encoded_rgba"]==Json(Json::Array{0u,0u,0u,0u}),"legacy BC1 three-color alpha");
    b=fixture(false);b.pop_back();rejects(b,"malformed_input");
    b=fixture(false);b.push_back(0);rejects(b,"malformed_input","DDS EOF");
    return meta;
}
Json actual(const char* root,const char* logical) {
    FrozenRootProvider provider(path_from_utf8(root));auto file=provider.read(logical);auto t=read_dds(file);
    auto probes=Json::array();for(Vec2 uv:std::array<Vec2,5>{{{0,0},{.125f,.25f},{.5f,.5f},{.75f,.875f},{1,1}}})probes.push_back(probe(*t,uv));
    check(provider.read(logical)->source.sha256==file->source.sha256,"actual DDS unchanged on fresh readback");
    return Json::Object{{"asset",texture_json(t)},{"probes",probes},{"source_unchanged",true}};
}
}
int main(int argc,char** argv) {
    try {
        Json result=Json::Object{{"ok",true},{"scope","native DDS CPU parser/probes and asset metadata; no renderer claim"}};
        if(argc==2&&std::string_view(argv[1])=="--positive")result["positive"]=positive();
        else if(argc==4&&std::string_view(argv[1])=="--actual")result["actual"]=actual(argv[2],argv[3]);
        else if(argc==1){result["positive"]=positive();negatives();result["legacy"]=legacy();}
        else throw Error("invalid_arguments","Use no arguments, --positive, or --actual ROOT LOGICAL_DDS");
        result["checks"]=checks;std::cout<<result.dump()<<'\n';return 0;
    } catch(const Error& e) {
        std::cout<<Json(Json::Object{{"ok",false},{"error",e.code()},{"message",e.what()},{"context",e.context()},{"checks",checks}}).dump()<<'\n';return 1;
    } catch(const std::exception& e) {
        std::cout<<Json(Json::Object{{"ok",false},{"assertion",e.what()},{"checks",checks}}).dump()<<'\n';return 1;
    }
}
