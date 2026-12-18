#include "bgs_scene/starfield_btd.hpp"
#include <bit>
#include <cmath>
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
Memory fixture(size_t decoded=65536,bool trailing=false,uint32_t gx=5,uint32_t gy=5){
    const auto cells=gx*gy;const auto band=[&](uint32_t s){return ((gx+s-1)/s)*((gy+s-1)/s);};
    const auto chunks=band(8)+band(4)+band(2)+cells;
    Memory p;auto& b=p.f->bytes;b={'B','T','D','B'};u32(b,6);f32(b,-500);f32(b,1000);u32(b,gx*128);u32(b,gy*128);
    for(int i=0;i<4;++i)u32(b,0);u32(b,1);u32(b,0xf0123456u);
    for(uint32_t i=0;i<cells;++i){f32(b,0);f32(b,15);}
    const auto quadrant_base=b.size();
    b.resize(48+cells*296,0);
    for(size_t row=0;row<4*cells;++row)b[quadrant_base+8*row]=static_cast<uint8_t>(128+row);
    std::vector<uint8_t> frame(decoded,0);frame[0]=1;
    if(decoded>=32768){frame[32766]=0xff;frame[32767]=0xff;}
    if(decoded>=32770){frame[32768]=1;frame[32769]=0x80;}
    if(decoded>=65536){frame[65534]=0xff;frame[65535]=0xff;}
    std::vector<uint8_t> z(compressBound(static_cast<uLong>(frame.size())));uLongf zn=static_cast<uLongf>(z.size());
    need(compress2(z.data(),&zn,frame.data(),static_cast<uLong>(frame.size()),1)==Z_OK,"fixture compression");z.resize(zn);if(trailing)z.push_back(0);
    const auto count=static_cast<uint32_t>(z.size());for(uint32_t i=0;i<chunks;++i){u32(b,i*count);u32(b,count);}
    for(uint32_t i=0;i<chunks;++i)b.insert(b.end(),z.begin(),z.end());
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
    auto city=fixture(65536,false,9,14);
    auto layout=inspect_starfield_btd_layout(city,key);
    need(layout["file_cell_origin_xy"]==Json(Json::Array{-4,-7}),"larger rectangular grid origin");
    need(layout["directory_entries_by_lod"]==Json(Json::Array{size_t(4),size_t(12),size_t(35),size_t(126)}),"ceil per axis, per LOD");
    for (int level=1;level<=3;++level) {
        auto coarse=inspect_starfield_btd_height_lod(city,key,4,6,level);
        // The 9x14 grid's final partial block lies at a different offset per band.
        const size_t index=level==1?50:level==2?15:3;
        need(coarse["location"]["chunk_index"]==Json(index),"wrong parent band or tile");
        need(coarse["lod"]==Json(level)&&coarse["sample_stride"]==Json(1<<level),"wrong sample interval");
        need(coarse["height_codes"]==v["height_codes"],"raw parent samples changed");
    }
    auto last=inspect_starfield_btd_surface_cell(city,key,4,6);
    need(last["file_cell_xy"]==Json(Json::Array{size_t(8),size_t(13)})&&
         last["location"]["chunk_index"]==Json(size_t(176)),"rectangular last cell uses exact directory entry");
    refuses(city,-5,0,"cell_out_of_range");refuses(city,0,7,"cell_out_of_range");
    auto gap=fixture();gap.f->bytes[directory+8]^=1;refuses(gap,1,0,"malformed_input","zlib_directory");
    auto version=fixture();version.f->bytes[4]=5;refuses(version,0,0,"unsupported_format");
    auto wide=fixture();wide.f->bytes[16]^=1;refuses(wide,0,0,"unsupported_feature");
    auto truncated=fixture();truncated.f->bytes.pop_back();refuses(truncated,0,0,"malformed_input","zlib_directory");
    auto extra=fixture();extra.f->bytes.push_back(0);refuses(extra,0,0,"malformed_input","zlib_directory");
    auto short_frame=fixture(65535);refuses(short_frame,0,0,"malformed_input","lod0_zlib_stream");
    auto long_frame=fixture(65537);refuses(long_frame,0,0,"malformed_input","lod0_zlib_stream");
    auto trailing=fixture(65536,true);refuses(trailing,0,0,"malformed_input","lod0_zlib_stream");
    // ---- native world frame (2026-12-09 fit against WRLD 0x0017910E placed references)
    const auto step=starfield_btd_sample_step();
    need(std::abs(step-0.78125)<1e-12,"sample step is 100/128 of a cell");
    need(starfield_btd_sample_world_x(-2,0)==-200.0&&starfield_btd_sample_world_y(-2,0)==-200.0,
        "the 5x5 file starts at native -200 on both axes");
    need(starfield_btd_sample_world_x(2,128)==300.0&&starfield_btd_sample_world_y(2,128)==300.0,
        "the 5x5 file ends at native 300 on both axes");
    need(starfield_btd_sample_world_x(-2,128)==starfield_btd_sample_world_x(-1,0)&&
         starfield_btd_sample_world_y(-1,128)==starfield_btd_sample_world_y(0,0),
        "the sample lattice is continuous across a cell seam");
    // stock rock 00115B1B: native X,Y from its REFR DATA, physically inside CELL (1,0)
    constexpr double rock_x=101.4960708618164,rock_y=72.63805389404297;
    const auto file_cell_x=static_cast<int32_t>(std::floor(rock_x/starfield_btd_cell_units));
    const auto file_cell_y=static_cast<int32_t>(std::floor(rock_y/starfield_btd_cell_units));
    need(file_cell_x==1&&file_cell_y==0,"the stock rock falls inside CELL (1,0)");
    const auto back_x=starfield_btd_sample_world_x(file_cell_x,0)+
        step*((rock_x-starfield_btd_cell_units*file_cell_x)/step);
    const auto back_y=starfield_btd_sample_world_y(file_cell_y,0)+
        step*((rock_y-starfield_btd_cell_units*file_cell_y)/step);
    need(std::abs(back_x-rock_x)<1e-9&&std::abs(back_y-rock_y)<1e-9,
        "the frame reproduces the stock rock's native XY from its cell and local sample");
    // finished-BTD height decode, pinned by the r1846 typed read (exact x/4369 fractions)
    need(std::abs(starfield_btd_height_world_z(-500,1000,23489)-164400.0/4369.0)<1e-9,
        "height code 23489 decodes to the recorded finished-BTD height");
    need(std::abs(starfield_btd_height_world_z(-500,1000,22935)-109000.0/4369.0)<1e-9,
        "height code 22935 decodes to the recorded finished-BTD height");
    need(starfield_btd_height_world_z(-500,1000,0)==-500.0&&
         starfield_btd_height_world_z(-500,1000,65535)==1000.0,
        "the code span covers exactly the file's own header interval");
    auto refusal=[](auto&& fn)->std::string{try{fn();}catch(const Error& e){return e.code();}return "accepted";};
    need(refusal([]{(void)starfield_btd_sample_world_x(3,0);})=="cell_out_of_range","cell 3 refused");
    need(refusal([]{(void)starfield_btd_sample_world_y(-3,0);})=="cell_out_of_range","cell -3 refused");
    need(refusal([]{(void)starfield_btd_sample_world_x(0,129);})=="sample_out_of_range","local sample 129 refused");
    need(refusal([]{(void)starfield_btd_sample_world_y(0,-1);})=="sample_out_of_range","local sample -1 refused");
    need(refusal([]{return starfield_btd_height_world_z(1000,-500,0);})=="invalid_header_range",
        "an inverted header interval is refused");
    // the payload the CLI prints carries the same frame
    Json world=v["world"];
    need(world["schema"]==Json("bgs-scene-starfield-btd-world/v1"),"height cell carries a world block");
    need(world["cell_xy"]==Json(Json::Array{-2,2}),"world block repeats the signed cell");
    need(world["cell_world_origin_xy"]==Json(Json::Array{-200.0,200.0}),"cell (-2,2) starts at world (-200,200)");
    need(world["cell_world_last_xy"]==Json(Json::Array{-100.0,300.0}),"cell (-2,2) ends at world (-100,300)");
    need(world["sample_step"]==Json(0.78125),"world block exposes the sample step");
    need(world["world_z_at_code_0"]==Json(-500.0)&&world["world_z_at_code_max"]==Json(1000.0),
        "world block decodes with the file header interval");
    need(world["frame"]==starfield_btd_world_frame(),"world block and library frame agree");
    need(Json(s["world"])==world,"both planes report the same world frame");
    std::cout<<"Starfield BTDB raw words, strict bounds and native world frame passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}



