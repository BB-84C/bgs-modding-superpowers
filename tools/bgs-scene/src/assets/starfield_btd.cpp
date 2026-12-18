#include "bgs_scene/starfield_btd.hpp"

#include <array>
#include <cmath>
#include <zlib.h>

namespace bgs::scene {
namespace {
constexpr size_t side = 128, height_bytes = side * side * 2, frame_bytes = height_bytes * 2;
struct Chunk { uint32_t offset, count; };
// Reject anything outside the supported centered 5x5 profile rather than extrapolating.
void require_file_cell(int32_t file_cell, std::string_view field) {
    if(file_cell < starfield_btd_file_cell_origin || file_cell > -starfield_btd_file_cell_origin)
        throw Error("cell_out_of_range","Signed file cell label is outside [-2,2]",
            Json::Object{{std::string(field),file_cell}});
}
void require_local_sample(int32_t local, std::string_view field) {
    if(local < 0 || local > starfield_btd_local_last_sample)
        throw Error("sample_out_of_range","Local sample index is outside [0,128]",
            Json::Object{{std::string(field),local}});
}
void require_header_range(double lo, double hi) {
    if(!std::isfinite(lo) || !std::isfinite(hi) || lo >= hi)
        throw Error("invalid_header_range","BTDB header interval must be finite and increasing");
}
// The native world frame of one cell, carried in the cell payload itself.
Json world_block(int32_t x, int32_t y, double lo, double hi, int32_t ox, int32_t oy) {
    auto frame=starfield_btd_world_frame();
    if (ox!=starfield_btd_file_cell_origin||oy!=starfield_btd_file_cell_origin) {
        frame["file_cell_origin"]=nullptr;
        frame["file_cell_origin_xy"]=Json::Array{ox,oy};
    }
    const auto coord=[](int32_t cell,int32_t sample){return starfield_btd_cell_units*cell+starfield_btd_sample_step()*sample;};
    return Json::Object{
        {"schema","bgs-scene-starfield-btd-world/v1"},
        {"cell_xy",Json::Array{x,y}},
        {"cell_world_origin_xy",Json::Array{coord(x,0),
            coord(y,0)}},
        {"cell_world_last_xy",Json::Array{
            coord(x,starfield_btd_local_last_sample),
            coord(y,starfield_btd_local_last_sample)}},
        {"sample_step",starfield_btd_sample_step()},
        {"height_code_span",starfield_btd_height_code_span},
        {"world_z_at_code_0",starfield_btd_height_world_z(lo,hi,0)},
        {"world_z_at_code_max",starfield_btd_height_world_z(lo,hi,
            static_cast<uint16_t>(starfield_btd_height_code_span))},
        {"horizontal_units","native world units of the owning WRLD, not metres"},
        {"frame",std::move(frame)}};
}
[[noreturn]] void malformed(std::string_view field, size_t offset, std::string message) {
    throw Error("malformed_input", std::move(message), Json::Object{{"field",field},{"source_offset",offset}});
}
enum class Plane { Height, Surface, Layout };
Json decode(std::span<const uint8_t> file,int32_t x,int32_t y,Plane plane,int32_t lod) {
    if(lod<0||lod>3) throw Error("invalid_arguments","BTDB LOD must be 0 through 3");
    Reader r(file,"Starfield BTDB");
    if(r.string(4)!="BTDB" || r.u32()!=6) throw Error("unsupported_format","Expected Starfield BTDB version 6");
    const auto lo=r.f32(), hi=r.f32();
    if(!std::isfinite(lo)||!std::isfinite(hi)||lo>=hi) malformed("header_range",8,"Invalid BTDB header interval");
    const auto w=r.u32(),h=r.u32();
    const auto x0=r.u32(),y0=r.u32(),x1=r.u32(),y1=r.u32();
    if(!w||!h||w%side||h%side||x0||y0||x1||y1)
        throw Error("unsupported_feature","Expected centered fixed BTDB with 128 samples per cell and zero coordinate words");
    const size_t gx=w/side,gy=h/side,cells=gx*gy;
    if(gx>starfield_btd_max_axis_cells||gy>starfield_btd_max_axis_cells)
        throw Error("resource_limit","BTDB grid exceeds fixed-world cell budget");
    const auto ox=-static_cast<int32_t>(gx/2),oy=-static_cast<int32_t>(gy/2);
    if(plane!=Plane::Layout&&(x<ox||x>=ox+static_cast<int32_t>(gx)||y<oy||y>=oy+static_cast<int32_t>(gy)))
        throw Error("cell_out_of_range","Cell is outside the centered BTDB grid",Json::Object{{"x",x},{"y",y}});
    const auto band=[&](size_t stride){return ((gx+stride-1)/stride)*((gy+stride-1)/stride);};
    const auto parents=band(8)+band(4)+band(2);
    const auto n=r.u32();
    if(!n || n>2048) malformed("local_texture_directory",40,"Invalid bounded local texture table count");
    const auto ltex=r.bytes(4*n);const auto ranges=r.offset();
    const auto u=static_cast<size_t>(x-ox), v=static_cast<size_t>(y-oy), cell=v*gx+u;
    float cell_lo{},cell_hi{};
    for(size_t i=0;i<cells;++i){
        const auto at=r.offset();const auto a=r.f32(),b=r.f32();
        if(!std::isfinite(a)||!std::isfinite(b)||a>b||a<lo||b>hi) malformed("cell_header_range",at,"Invalid BTDB cell interval");
        if(i==cell){cell_lo=a;cell_hi=b;}
    }
    // Quadrant rows are opaque bytes in a 10x10 grid, not cell-major records.
    const auto quadrant_base=r.offset();const auto quadrants=r.bytes(32*cells);
    r.skip(2*128*cells);const auto directory=r.offset();
    std::vector<Chunk> chunks(parents+cells);
    for(auto& c:chunks)c={r.u32(),r.u32()};
    const auto streams=r.offset();const auto available=r.remaining();size_t end=0;
    for(size_t i=0;i<chunks.size();++i){
        const auto c=chunks[i];
        if(c.offset!=end || !c.count || c.count>frame_bytes+128 || c.count>available-end)
            malformed("zlib_directory",directory+8*i,"BTDB directory must tile the bounded compressed region exactly");
        end+=c.count;
    }
    if(end!=available) malformed("zlib_directory",streams+end,"BTDB compressed region does not end at EOF");
    if(plane==Plane::Layout) return Json::Object{{"schema","bgs-scene-starfield-btd-layout/v1"},
        {"version",6},{"sample_shape",Json::Array{w,h}},{"cell_shape",Json::Array{gx,gy}},
        {"file_cell_origin_xy",Json::Array{ox,oy}},{"header_range",Json::Array{lo,hi}},
        {"directory_entries_by_lod",Json::Array{band(8),band(4),band(2),cells}}};
    const size_t stride=size_t{1}<<lod;
    size_t first=0;
    for(size_t s=8;s>stride;s/=2) first+=band(s);
    const size_t index=first+(v/stride)*((gx+stride-1)/stride)+u/stride;
    const auto c=chunks[index];const auto offset=streams+c.offset;
    // Reserve one extra byte to distinguish an overlong decoded stream safely.
    std::array<uint8_t,frame_bytes+1> inflated{};
    auto size=static_cast<uLongf>(inflated.size());auto consumed=static_cast<uLong>(c.count);
    const auto z=uncompress2(inflated.data(),&size,file.data()+offset,&consumed);
    if(z!=Z_OK||size!=frame_bytes||consumed!=c.count)
        malformed("lod0_zlib_stream",offset,"Expected one exhausted zlib stream producing exactly 65536 bytes");
    const bool surface=plane==Plane::Surface;
    const auto raw=std::span<const uint8_t>(inflated).subspan(surface?height_bytes:0,height_bytes);
    Reader words(raw,"BTDB-LOD0-words");Json::Array codes;codes.reserve(side*side);
    while(words.remaining())codes.emplace_back(words.u16());
    if(lod>0) {
        return Json::Object{{"schema","bgs-scene-starfield-btd-height-tile/v1"},{"game","starfield"},{"version",6},
            {"lod",lod},{"sample_stride",static_cast<int32_t>(stride)},
            {"sample_origin_xy",Json::Array{(u/stride)*stride*side,(v/stride)*stride*side}},
            {"header_range",Json::Array{lo,hi}},{"sample_shape",Json::Array{side,side}},
            {"location",Json::Object{{"chunk_index",index},{"compressed_offset",offset},{"compressed_bytes",c.count}}},
            {"height_codes",Json(std::move(codes))}};
    }
    if(surface) {
        Reader ids(ltex,"BTDB raw LTEX IDs");Json::Array ltex_ids;ltex_ids.reserve(n);
        while(ids.remaining())ltex_ids.emplace_back(ids.u32());
        std::array<uint8_t,32> selected{};Json::Array rows;rows.reserve(4);
        for(size_t qy=0;qy<2;++qy)for(size_t qx=0;qx<2;++qx){
            const size_t q=2*qy+qx, fx=2*u+qx, fy=2*v+qy;
            const auto at=(fy*(2*gx)+fx)*8;Json::Array bytes;bytes.reserve(8);
            for(size_t k=0;k<8;++k){const auto value=quadrants[at+k];selected[8*q+k]=value;bytes.emplace_back(value);}
            rows.emplace_back(Json::Object{{"cell_quadrant_xy",Json::Array{qx,qy}},{"file_quadrant_xy",Json::Array{fx,fy}},
                {"source_offset",quadrant_base+at},{"raw_bytes",Json(std::move(bytes))}});
        }
        return Json::Object{{"schema","bgs-scene-starfield-btd-surface-cell/v1"},{"game","starfield"},{"version",6},{"lod",0},
            {"cell_xy",Json::Array{x,y}},{"file_cell_xy",Json::Array{u,v}},{"file_cell_origin_xy",Json::Array{ox,oy}},
            {"sample_shape",Json::Array{side,side}},{"sample_order","row-major: increasing X in each row, increasing Y between rows"},
            {"location",Json::Object{{"directory_offset",directory},{"directory_entries",chunks.size()},{"chunk_index",index},
                {"compressed_offset",offset},{"compressed_bytes",c.count},{"inflated_bytes",frame_bytes},
                {"surface_plane_offset_in_frame",height_bytes},{"surface_plane_bytes",height_bytes},
                {"quadrant_table_offset",quadrant_base},{"ltex_table_offset",ranges-ltex.size()}}},
            {"compressed_sha256",sha256(file.subspan(offset,c.count))},{"surface_u16le_sha256",sha256(raw)},
            {"quadrant_u8_sha256",sha256(selected)},{"ltex_u32le_sha256",sha256(ltex)},
            {"surface_codes",Json(std::move(codes))},{"quadrants",Json(std::move(rows))},{"ltex_form_ids",Json(std::move(ltex_ids))},
            {"world",world_block(x,y,lo,hi,ox,oy)},
            {"scope","Raw fixed-scene BTD second plane, quadrant rows, LTEX IDs and the native world frame; no weights, slot binding, material or blending"}};
    }
    return Json::Object{{"schema","bgs-scene-starfield-btd-cell/v1"},{"game","starfield"},{"version",6},{"lod",0},
        {"cell_xy",Json::Array{x,y}},{"file_cell_xy",Json::Array{u,v}},{"file_cell_origin_xy",Json::Array{ox,oy}},
        {"sample_shape",Json::Array{side,side}},{"sample_order","row-major: increasing X in each row, increasing Y between rows"},
        {"header_range",Json::Array{lo,hi}},{"cell_header_range",Json::Array{cell_lo,cell_hi}},
        {"location",Json::Object{{"cell_header_range_offset",ranges+8*cell},{"directory_offset",directory},{"directory_entries",chunks.size()},
            {"chunk_index",index},{"compressed_offset",offset},{"compressed_bytes",c.count},{"inflated_bytes",frame_bytes},
            {"height_plane_offset_in_frame",0},{"height_plane_bytes",height_bytes}}},
        {"compressed_sha256",sha256(file.subspan(offset,c.count))},{"height_u16le_sha256",sha256(raw)},
        {"height_codes",Json(std::move(codes))},{"world",world_block(x,y,lo,hi,ox,oy)},
        {"scope","Raw fixed-scene BTD height codes with the native world frame; no placement, collision, material or blending"}};
}
Json inspect_cell(ResourceProvider& provider,std::string_view key,int32_t x,int32_t y,Plane plane,int32_t lod=0) {
    const auto logical=normalize_logical_path(key);
    if(!logical.starts_with("terrain/")||!logical.ends_with(".btd"))
        throw Error("unsupported_format","Expected a logical terrain/... .btd key");
    Json result;
    auto visit=[&](const SourceFile& source,std::span<const uint8_t> bytes){
        result=decode(bytes,x,y,plane,lod);
        result["source"]=Json::Object{{"logical_path",source.logical_path},{"physical_path",path_to_utf8(source.physical_path)},
             {"size",source.size},{"sha256",source.sha256}};
    };
    if(auto* frozen=dynamic_cast<FrozenRootProvider*>(&provider))frozen->with_mapped_resource(logical,visit);
    else {
        const auto f=provider.read(logical);
        if(!f)throw Error("missing_asset","Resource provider returned no BTD",Json::Object{{"logical_path",logical}});
        visit(f->source,f->bytes);
    }
    result["provider_scope"]=provider.scope();
    return result;
}
}
Json inspect_starfield_btd_layout(ResourceProvider& p,std::string_view key) {
    return inspect_cell(p,key,0,0,Plane::Layout);
}
Json inspect_starfield_btd_height_lod(ResourceProvider& p,std::string_view key,int32_t x,int32_t y,int32_t lod) {
    return inspect_cell(p,key,x,y,Plane::Height,lod);
}
Json inspect_starfield_btd_cell(ResourceProvider& p,std::string_view key,int32_t x,int32_t y) {
    return inspect_cell(p,key,x,y,Plane::Height);
}
Json inspect_starfield_btd_surface_cell(ResourceProvider& p,std::string_view key,int32_t x,int32_t y) {
    return inspect_cell(p,key,x,y,Plane::Surface);
}
double starfield_btd_sample_step() {
    return starfield_btd_cell_units / starfield_btd_quads_per_cell;
}
double starfield_btd_sample_world_x(int32_t file_cell_x, int32_t local_u) {
    require_file_cell(file_cell_x,"file_cell_x");
    require_local_sample(local_u,"local_u");
    return starfield_btd_cell_units * file_cell_x + starfield_btd_sample_step() * local_u;
}
double starfield_btd_sample_world_y(int32_t file_cell_y, int32_t local_v) {
    require_file_cell(file_cell_y,"file_cell_y");
    require_local_sample(local_v,"local_v");
    return starfield_btd_cell_units * file_cell_y + starfield_btd_sample_step() * local_v;
}
double starfield_btd_height_world_z(double header_lo, double header_hi, uint16_t code) {
    require_header_range(header_lo,header_hi);
    return header_lo + (header_hi - header_lo) * (static_cast<double>(code) / starfield_btd_height_code_span);
}
Json starfield_btd_world_frame() {
    return Json::Object{
        {"schema","bgs-scene-starfield-btd-world-frame/v1"},
        {"cell_units",starfield_btd_cell_units},
        {"quads_per_cell",starfield_btd_quads_per_cell},
        {"sample_step",starfield_btd_sample_step()},
        {"file_cell_origin",starfield_btd_file_cell_origin},
        {"local_last_sample",starfield_btd_local_last_sample},
        {"height_code_span",starfield_btd_height_code_span},
        {"height_range_source","the BTDB header interval of the file itself"},
        {"world_x","cell_units*file_cell_x + sample_step*local_u"},
        {"world_y","cell_units*file_cell_y + sample_step*local_v"},
        {"world_z","header_lo + (header_hi-header_lo)*code/65535"},
        {"file_cell_equals_cell_grid",true},
        {"provenance","WRLD 0x0017910E placed-reference fit 2026-12-09: r2 0.9352 vs <=0.008 for mirror/transpose/cell shift"}};
}
}

