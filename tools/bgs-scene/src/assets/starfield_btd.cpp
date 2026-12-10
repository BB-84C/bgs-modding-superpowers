#include "bgs_scene/starfield_btd.hpp"

#include <array>
#include <cmath>
#include <zlib.h>

namespace bgs::scene {
namespace {
constexpr size_t grid = 5, side = 128, height_bytes = side * side * 2, frame_bytes = height_bytes * 2;
constexpr size_t parents = 1 + 4 + 9, cells = grid * grid;
struct Chunk { uint32_t offset, count; };
[[noreturn]] void malformed(std::string_view field, size_t offset, std::string message) {
    throw Error("malformed_input", std::move(message), Json::Object{{"field",field},{"source_offset",offset}});
}
enum class Plane { Height, Surface };
Json decode(const FileData& file, int32_t x, int32_t y, Plane plane) {
    if(file.bytes.size()>starfield_btd_file_cap) throw Error("resource_limit","BTD file exceeds 8 MiB");
    Reader r(file.bytes,"Starfield BTDB");
    if(r.string(4)!="BTDB" || r.u32()!=6) throw Error("unsupported_format","Expected Starfield BTDB version 6");
    const auto lo=r.f32(), hi=r.f32();
    if(!std::isfinite(lo)||!std::isfinite(hi)||lo>=hi) malformed("header_range",8,"Invalid BTDB header interval");
    const auto w=r.u32(), h=r.u32();
    const auto ox0=r.u32(), oy0=r.u32(), ox1=r.u32(), oy1=r.u32();
    if(w!=grid*side || h!=grid*side || ox0 || oy0 || ox1 || oy1)
        throw Error("unsupported_feature","Expected centered fixed 5x5 BTDB with four zero coordinate words");
    if(x < -2 || x > 2 || y < -2 || y > 2)
        throw Error("cell_out_of_range","BTDB cell is outside [-2,2] on an axis",Json::Object{{"x",x},{"y",y}});
    const auto n=r.u32();
    if(!n || n>2048) malformed("local_texture_directory",40,"Invalid bounded local texture table count");
    const auto ltex=r.bytes(4*n);const auto ranges=r.offset();
    const auto u=static_cast<size_t>(x+2), v=static_cast<size_t>(y+2), cell=v*grid+u;
    float cell_lo{},cell_hi{};
    for(size_t i=0;i<cells;++i){
        const auto at=r.offset();const auto a=r.f32(),b=r.f32();
        if(!std::isfinite(a)||!std::isfinite(b)||a>b||a<lo||b>hi) malformed("cell_header_range",at,"Invalid BTDB cell interval");
        if(i==cell){cell_lo=a;cell_hi=b;}
    }
    // Quadrant rows are opaque bytes in a 10x10 grid, not cell-major records.
    const auto quadrant_base=r.offset();const auto quadrants=r.bytes(32*cells);
    r.skip(2*128*cells);const auto directory=r.offset();
    std::array<Chunk,parents+cells> chunks{};
    for(auto& c:chunks)c={r.u32(),r.u32()};
    const auto streams=r.offset();const auto available=r.remaining();size_t end=0;
    for(size_t i=0;i<chunks.size();++i){
        const auto c=chunks[i];
        if(c.offset!=end || !c.count || c.count>frame_bytes+128 || c.count>available-end)
            malformed("zlib_directory",directory+8*i,"BTDB directory must tile the bounded compressed region exactly");
        end+=c.count;
    }
    if(end!=available) malformed("zlib_directory",streams+end,"BTDB compressed region does not end at EOF");
    const size_t index=parents+cell;const auto c=chunks[index];const auto offset=streams+c.offset;
    // Reserve one extra byte to distinguish an overlong decoded stream safely.
    std::array<uint8_t,frame_bytes+1> inflated{};
    auto size=static_cast<uLongf>(inflated.size());auto consumed=static_cast<uLong>(c.count);
    const auto z=uncompress2(inflated.data(),&size,file.bytes.data()+offset,&consumed);
    if(z!=Z_OK||size!=frame_bytes||consumed!=c.count)
        malformed("lod0_zlib_stream",offset,"Expected one exhausted zlib stream producing exactly 65536 bytes");
    const bool surface=plane==Plane::Surface;
    const auto raw=std::span<const uint8_t>(inflated).subspan(surface?height_bytes:0,height_bytes);
    Reader words(raw,"BTDB-LOD0-words");Json::Array codes;codes.reserve(side*side);
    while(words.remaining())codes.emplace_back(words.u16());
    if(surface) {
        Reader ids(ltex,"BTDB raw LTEX IDs");Json::Array ltex_ids;ltex_ids.reserve(n);
        while(ids.remaining())ltex_ids.emplace_back(ids.u32());
        std::array<uint8_t,32> selected{};Json::Array rows;rows.reserve(4);
        for(size_t qy=0;qy<2;++qy)for(size_t qx=0;qx<2;++qx){
            const size_t q=2*qy+qx, fx=2*u+qx, fy=2*v+qy;
            const auto at=(fy*(2*grid)+fx)*8;Json::Array bytes;bytes.reserve(8);
            for(size_t k=0;k<8;++k){const auto value=quadrants[at+k];selected[8*q+k]=value;bytes.emplace_back(value);}
            rows.emplace_back(Json::Object{{"cell_quadrant_xy",Json::Array{qx,qy}},{"file_quadrant_xy",Json::Array{fx,fy}},
                {"source_offset",quadrant_base+at},{"raw_bytes",Json(std::move(bytes))}});
        }
        return Json::Object{{"schema","bgs-scene-starfield-btd-surface-cell/v1"},{"game","starfield"},{"version",6},{"lod",0},
            {"cell_xy",Json::Array{x,y}},{"file_cell_xy",Json::Array{u,v}},{"file_cell_origin_xy",Json::Array{-2,-2}},
            {"sample_shape",Json::Array{side,side}},{"sample_order","row-major: increasing X in each row, increasing Y between rows"},
            {"location",Json::Object{{"directory_offset",directory},{"directory_entries",chunks.size()},{"chunk_index",index},
                {"compressed_offset",offset},{"compressed_bytes",c.count},{"inflated_bytes",frame_bytes},
                {"surface_plane_offset_in_frame",height_bytes},{"surface_plane_bytes",height_bytes},
                {"quadrant_table_offset",quadrant_base},{"ltex_table_offset",ranges-ltex.size()}}},
            {"compressed_sha256",sha256(std::span(file.bytes).subspan(offset,c.count))},{"surface_u16le_sha256",sha256(raw)},
            {"quadrant_u8_sha256",sha256(selected)},{"ltex_u32le_sha256",sha256(ltex)},
            {"surface_codes",Json(std::move(codes))},{"quadrants",Json(std::move(rows))},{"ltex_form_ids",Json(std::move(ltex_ids))},
            {"scope","Raw fixed-scene BTD second plane, quadrant rows and LTEX IDs only; no weights, slot binding, material or blending"}};
    }
    return Json::Object{{"schema","bgs-scene-starfield-btd-cell/v1"},{"game","starfield"},{"version",6},{"lod",0},
        {"cell_xy",Json::Array{x,y}},{"file_cell_xy",Json::Array{u,v}},{"file_cell_origin_xy",Json::Array{-2,-2}},
        {"sample_shape",Json::Array{side,side}},{"sample_order","row-major: increasing X in each row, increasing Y between rows"},
        {"header_range",Json::Array{lo,hi}},{"cell_header_range",Json::Array{cell_lo,cell_hi}},
        {"location",Json::Object{{"cell_header_range_offset",ranges+8*cell},{"directory_offset",directory},{"directory_entries",chunks.size()},
            {"chunk_index",index},{"compressed_offset",offset},{"compressed_bytes",c.count},{"inflated_bytes",frame_bytes},
            {"height_plane_offset_in_frame",0},{"height_plane_bytes",height_bytes}}},
        {"compressed_sha256",sha256(std::span(file.bytes).subspan(offset,c.count))},{"height_u16le_sha256",sha256(raw)},
        {"height_codes",Json(std::move(codes))},{"scope","Raw fixed-scene BTD height codes only; no world Z, placement, collision, material or blending"}};
}
Json inspect_cell(ResourceProvider& provider,std::string_view key,int32_t x,int32_t y,Plane plane) {
    const auto logical=normalize_logical_path(key);
    if(!logical.starts_with("terrain/")||!logical.ends_with(".btd"))
        throw Error("unsupported_format","Expected a logical terrain/... .btd key");
    const auto f=provider.read(logical);
    if(!f)throw Error("missing_asset","Resource provider returned no BTD",Json::Object{{"logical_path",logical}});
    auto result=decode(*f,x,y,plane);
    result["source"]=Json::Object{{"logical_path",f->source.logical_path},{"physical_path",path_to_utf8(f->source.physical_path)},
        {"size",f->source.size},{"sha256",f->source.sha256}};
    result["provider_scope"]=provider.scope();
    return result;
}
}
Json inspect_starfield_btd_cell(ResourceProvider& p,std::string_view key,int32_t x,int32_t y) {
    return inspect_cell(p,key,x,y,Plane::Height);
}
Json inspect_starfield_btd_surface_cell(ResourceProvider& p,std::string_view key,int32_t x,int32_t y) {
    return inspect_cell(p,key,x,y,Plane::Surface);
}
}
