#include "bgs_scene/fo4_precombined.hpp"
#include <algorithm>
#include <cmath>
#include <map>

namespace bgs::scene {
namespace {
struct Geometry {Fo4SharedLocator locator;uint64_t length;std::vector<Vec3> positions;};
Json vec(Vec3 v){return Json::Array{v.x,v.y,v.z};}
std::string hex64(uint64_t n){std::string s(16,'0');for(auto i=s.rbegin();i!=s.rend();++i){*i="0123456789abcdef"[n&15];n>>=4;}return s;}
}
void Fo4PrecombinedBudget::validate() const {
    if(!max_windows||max_windows>absolute_windows)
        throw Error("invalid_arguments","Precombined window ceiling must be between 1 and 16",Json::Object{{"field","--max-windows"}});
    if(!max_psg_bytes||max_psg_bytes>absolute_psg_bytes)
        throw Error("invalid_arguments","Precombined PSG byte ceiling must be between 1 and 327680",Json::Object{{"field","--max-psg-bytes"}});
}
Json inspect_fo4_precombined(const FileData& file,std::istream& stream,const std::filesystem::path& path,Fo4PrecombinedBudget budget){
    budget.validate();
    Fo4PrecombinedExcludedPhysics excluded;
    const auto original=read_fo4_precombined_locators(file,&excluded);
    const auto basename=path_to_utf8(path.filename());
    std::map<std::pair<uint32_t,uint32_t>,size_t> keys;
    std::vector<Geometry> shapes;std::vector<size_t> associations;
    uint64_t selected=0;
    for(const auto& item:original){
        const auto& l=item.geometry;const auto key=std::pair{l.filename_hash,l.psg_offset};
        auto [where,added]=keys.emplace(key,shapes.size());associations.push_back(where->second);
        if(!added){if(shapes[where->second].locator!=l)throw Error("malformed_input","Conflicting geometry declarations for one locator");continue;}
        const auto stride=fo4_psg_stride(l.vertex_desc);
        if(!stride)throw Error("unsupported_feature","Unknown PSG vertex stride");
        const uint64_t length=uint64_t(l.vertices)*stride+uint64_t(l.triangles)*6;
        if(shapes.size()>=budget.max_windows||length>budget.max_psg_bytes-selected)
            throw Error("resource_limit","Precombined geometry budget exceeded");
        for(const auto& old:shapes){
            if(old.locator.filename_hash!=l.filename_hash)throw Error("unsupported_feature","Precombined packet refers to multiple filename hashes");
            if(uint64_t(l.psg_offset)+length>old.locator.psg_offset&&uint64_t(old.locator.psg_offset)+old.length>l.psg_offset)
                throw Error("malformed_input","Distinct PSG locators overlap");
        }
        selected+=length;shapes.push_back({l,length,{}});
    }
    auto geometries=Json::array(),instances=Json::array(),blocks=Json::array();
    uint64_t directory_bytes=0,packed_bytes=0,inflated_bytes=0,file_bytes=0;std::string directory_hash;
    // No payload reads begin until every distinct interval passes preflight.
    // The budget counts selected bytes, not repeated directories or compressed chunks.
    for(size_t id=0;id<shapes.size();++id){
        auto& shape=shapes[id];const auto& l=shape.locator;
        const auto range=read_fo4_csg_range(stream,basename,l.filename_hash,l.psg_offset,shape.length);
        if(id&&(file_bytes!=range.file_bytes||directory_hash!=range.directory_sha256))throw Error("io_error","CSG directory changed between reads");
        file_bytes=range.file_bytes;directory_hash=range.directory_sha256;directory_bytes+=range.directory_bytes_read;packed_bytes+=range.packed_bytes_read;inflated_bytes+=range.inflated_bytes;
        for(const auto& b:range.blocks)blocks.push_back(Json::Object{{"geometry_id",id},{"index",b.index},{"file_offset",b.file_offset},{"psg_offset",b.psg_offset},
            {"packed_bytes",b.packed_bytes},{"inflated_bytes",b.inflated_bytes},{"packed_sha256",b.packed_sha256},{"inflated_sha256",b.inflated_sha256}});
        const auto stride=fo4_psg_stride(l.vertex_desc);
        Reader r(range.bytes,"FO4 PSG geometry");auto points=Json::array(),indices=Json::array(),bands=Json::array();shape.positions.reserve(l.vertices);
        for(uint32_t i=0;i<l.vertices;++i){
            Vec3 v{r.f16(),r.f16(),r.f16()};r.skip(stride-6);
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z))throw Error("malformed_input","Nonfinite PSG position");
            shape.positions.push_back(v);points.push_back(vec(v));
        }
        std::vector<int> used(l.vertices,-1);
        for(size_t j=0;j<3;++j){
            const auto b=l.bands[j];bands.push_back(Json::Object{{"band",j},{"index_start",b.index_start},{"triangle_count",b.triangle_count}});
            for(uint32_t i=0;i<3*b.triangle_count;++i){
                auto index=r.u16();
                if(index>=l.vertices)throw Error("malformed_input","PSG index exceeds vertex array",Json::Object{{"geometry_id",id},{"band",j},{"index",index}});
                if(used[index]!=-1&&used[index]!=static_cast<int>(j))throw Error("unsupported_feature","PSG bands share vertex rows outside the qualified profile");
                used[index]=static_cast<int>(j);indices.push_back(index);
            }
        }
        if(r.remaining()||std::find(used.begin(),used.end(),-1)!=used.end())throw Error("unsupported_feature","PSG index domain or byte coverage not closed");
        auto geometry=Json::Object{{"id",id},{"filename_hash_u32",l.filename_hash},{"psg_offset",l.psg_offset},{"range_bytes",shape.length},
            {"range_sha256",sha256(range.bytes)},{"vertex_desc_hex",hex64(l.vertex_desc)},{"vertex_count",l.vertices},{"triangle_count",l.triangles},
            {"positions",std::move(points)},{"indices",std::move(indices)},{"bands",std::move(bands)}};
        if(stride==20)geometry.emplace("vertex_stride_bytes",stride);
        geometries.push_back(std::move(geometry));
    }
    for(size_t i=0;i<original.size();++i){
        const auto& t=original[i];const auto id=associations[i];auto rot=Json::array(),matrix=Json::array();
        for(float v:t.rotation)rot.push_back(v);
        const std::array<double,3> x{t.translation.x,t.translation.y,t.translation.z};
        for(size_t a=0;a<3;++a){for(size_t b=0;b<3;++b)matrix.push_back(double(t.rotation[a*3+b])*t.scale);matrix.push_back(x[a]);}
        for(int v:{0,0,0,1})matrix.push_back(v);
        auto row=Json::Object{{"geometry_id",id},{"shape_block",t.shape_block},{"extra_block",t.extra_block},{"combined_source_offset",t.combined_source_offset},
            {"rotation_row_major",std::move(rot)},{"translation",vec(t.translation)},{"scale",t.scale},{"grayscale_to_palette_scale",t.palette_scale},
            {"bounding_sphere_center",vec(t.bounding_sphere_center)},{"bounding_sphere_radius",t.bounding_sphere_radius},{"matrix_row_major",std::move(matrix)}};
        if(t.has_packed_flags_raw)row.emplace("packed_flags_raw",Json::Array{t.packed_flags_raw[0],t.packed_flags_raw[1]});
        if(t.ordinary_shape)row.emplace("shape_kind","BSTriShape");
        if(t.has_descriptor_source){
            row.emplace("descriptor_ordinal",t.descriptor_ordinal);
            row.emplace("locator_source_offset",t.locator_source_offset);
            row.emplace("object_data_source_offset",t.object_data_source_offset);
        }
        instances.push_back(std::move(row));
    }
    auto result=Json::Object{{"schema","bgs-scene-fo4-precombined-shared/v1"},{"game","fallout4"},{"bs_version",130},{"scope","archival_geometry_only"},
        {"source_nif",Json::Object{{"path",path_to_utf8(file.source.physical_path)},{"bytes",file.bytes.size()},{"sha256",sha256(file.bytes)}}},
        {"source_csg",Json::Object{{"path",path_to_utf8(path)},{"bytes",file_bytes},{"filename_hash_u32",original.front().geometry.filename_hash},{"directory_sha256",directory_hash}}},
        {"geometries",std::move(geometries)},{"instances",std::move(instances)},
        {"read_statistics",Json::Object{{"range_calls",shapes.size()},{"selected_psg_bytes",selected},{"header_and_chunk_directory_bytes_read",directory_bytes},
            {"packed_bytes_read",packed_bytes},{"input_bytes_requested",directory_bytes+packed_bytes},{"inflated_bytes",inflated_bytes},{"blocks",std::move(blocks)}}}};
    if(!excluded.payloads.empty()){
        auto ranges=Json::array();size_t total=0;
        for(const auto& p:excluded.payloads){
            total+=p.bytes;
            ranges.push_back(Json::Object{{"owner_block",p.owner},{"collision_block",p.collision},{"system_block",p.system},
                {"nif_offset",p.offset},{"bytes",p.bytes},{"sha256",p.sha256}});
        }
        result.emplace("excluded_physics",Json::Object{{"mode","verified_opaque_not_drawn"},
            {"bsx_block",excluded.metadata_block},{"physics_branch",excluded.branch_block},{"owner_count",excluded.payloads.size()},
            {"payload_bytes",total},{"payload_ranges",std::move(ranges)}});
    }
    return result;
}
}
