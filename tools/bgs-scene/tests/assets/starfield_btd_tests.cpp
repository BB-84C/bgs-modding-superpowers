#include "bgs_scene/starfield_btd.hpp"
#include <bit>
#include <iostream>
#include <zlib.h>

using namespace bgs::scene;
namespace {
void need(bool p,const char* why){if(!p) throw std::runtime_error(why);}
void u32(std::vector<uint8_t>& b,uint32_t x){for(unsigned i=0;i<4;++i)b.push_back(static_cast<uint8_t>(x>>(8*i)));}
void f32(std::vector<uint8_t>& b,float x){u32(b,std::bit_cast<uint32_t>(x));}
constexpr std::string_view key="terrain/test.btd";
constexpr size_t directory=48+25*(8+32+256);
struct Memory:ResourceProvider {
    std::shared_ptr<FileData> f=std::make_shared<FileData>();
    std::shared_ptr<const FileData> read(std::string_view k) override {need(k==key,"only exact BTD key requested");return f;}
    std::string scope()const override{return "memory";}
};
Memory fixture(size_t decoded=65536,bool trailing=false){
    Memory p;auto& b=p.f->bytes;b={'B','T','D','B'};u32(b,6);f32(b,-500);f32(b,1000);u32(b,640);u32(b,640);
    for(int i=0;i<4;++i)u32(b,0);u32(b,1);u32(b,0xf0123456u);
    for(int i=0;i<25;++i){f32(b,0);f32(b,15);}
    const auto quadrant_base=b.size();
    b.resize(directory,0);
    for(size_t row=0;row<100;++row)b[quadrant_base+8*row]=static_cast<uint8_t>(128+row);
    std::vector<uint8_t> frame(decoded,0);frame[0]=1;
    if(decoded>=32768){frame[32766]=0xff;frame[32767]=0xff;}
    if(decoded>=32770){frame[32768]=1;frame[32769]=0x80;}
    if(decoded>=65536){frame[65534]=0xff;frame[65535]=0xff;}
    std::vector<uint8_t> z(compressBound(static_cast<uLong>(frame.size())));uLongf zn=static_cast<uLongf>(z.size());
    need(compress2(z.data(),&zn,frame.data(),static_cast<uLong>(frame.size()),1)==Z_OK,"fixture compression");z.resize(zn);if(trailing)z.push_back(0);
    const auto count=static_cast<uint32_t>(z.size());for(uint32_t i=0;i<39;++i){u32(b,i*count);u32(b,count);}
    for(int i=0;i<39;++i)b.insert(b.end(),z.begin(),z.end());
    p.f->source={std::string(key),{},b.size(),sha256(b)};return p;
}
void refuses(Memory& p,int32_t x,int32_t y,std::string_view code,std::string_view field={}){
    for(bool surface:{false,true}) {
        try{if(surface)(void)inspect_starfield_btd_surface_cell(p,key,x,y);else (void)inspect_starfield_btd_cell(p,key,x,y);}
        catch(const Error& e){need(e.code()==code,"unexpected error code");if(!field.empty())need(e.context().dump().find(field)!=std::string::npos,"unexpected error field");continue;}
        throw std::runtime_error("bad input admitted");
    }
}
}
int main(){try{
    auto p=fixture();auto v=inspect_starfield_btd_cell(p,key,-2,2);const auto& xy=v["file_cell_xy"];
    need(xy==Json(Json::Array{size_t(0),size_t(4)})&&v["cell_xy"]==Json(Json::Array{-2,2}),"signed selected cell / row-major directory selection");
    need(v["location"]["chunk_index"]==Json(size_t(34)),"asymmetric cell uses Y-major directory index");
    Json::Array expected(16384,Json(uint16_t(0)));expected.front()=Json(uint16_t(1));expected.back()=Json(uint16_t(65535));
    need(v["height_codes"]==Json(std::move(expected)),"complete ordered unsigned height words");
    auto s=inspect_starfield_btd_surface_cell(p,key,-2,2);
    Json::Array surface(16384,Json(uint16_t(0)));surface.front()=Json(uint16_t(0x8001));surface.back()=Json(uint16_t(0xffff));
    need(s["surface_codes"]==Json(std::move(surface)),"raw second plane retains high bits and order");
    need(s["ltex_form_ids"]==Json(Json::Array{0xf0123456u}),"raw LTEX IDs retain high bits");
    Json::Array q;
    for(size_t i=0;i<4;++i){const size_t qx=i%2,qy=i/2,row=(8+qy)*10+qx;
        Json::Array b(8,Json(uint8_t(0)));b[0]=Json(static_cast<uint8_t>(128+row));
        q.emplace_back(Json::Object{{"cell_quadrant_xy",Json::Array{qx,qy}},{"file_quadrant_xy",Json::Array{qx,8+qy}},
            {"source_offset",248+8*row},{"raw_bytes",Json(std::move(b))}});}
    need(s["quadrants"]==Json(std::move(q)),"raw noncontiguous quadrant rows use file row order");
    need(s["compressed_sha256"]==v["compressed_sha256"]&&s["source"]==v["source"],"two planes share exact source and compressed frame");
    refuses(p,3,0,"cell_out_of_range");refuses(p,-3,0,"cell_out_of_range");refuses(p,0,3,"cell_out_of_range");
    auto gap=fixture();gap.f->bytes[directory+8]^=1;refuses(gap,1,0,"malformed_input","zlib_directory");
    auto version=fixture();version.f->bytes[4]=5;refuses(version,0,0,"unsupported_format");
    auto wide=fixture();wide.f->bytes[16]^=1;refuses(wide,0,0,"unsupported_feature");
    auto truncated=fixture();truncated.f->bytes.pop_back();refuses(truncated,0,0,"malformed_input","zlib_directory");
    auto extra=fixture();extra.f->bytes.push_back(0);refuses(extra,0,0,"malformed_input","zlib_directory");
    auto short_frame=fixture(65535);refuses(short_frame,0,0,"malformed_input","lod0_zlib_stream");
    auto long_frame=fixture(65537);refuses(long_frame,0,0,"malformed_input","lod0_zlib_stream");
    auto trailing=fixture(65536,true);refuses(trailing,0,0,"malformed_input","lod0_zlib_stream");
    std::cout<<"Starfield BTDB raw words and strict bounds passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
