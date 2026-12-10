#include "bgs_scene/instances.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <set>

namespace bgs::scene {
namespace {
void validate_world(const Mat4& matrix,std::string_view code,std::string_view field) {
    const auto& m=matrix.m;
    for (float x:m) if (!std::isfinite(x))
        throw Error(std::string(code),"Instance transforms must be finite",Json::Object{{"field",field}});
    if (m[12]!=0 || m[13]!=0 || m[14]!=0 || m[15]!=1)
        throw Error(std::string(code),"Instance transforms must be affine",Json::Object{{"field",field}});
    // Widen before products: finite float inputs can overflow a float minor or
    // underflow a float determinant even when the transform is nonsingular.
    const double determinant=double(m[0])*(double(m[5])*m[10]-double(m[6])*m[9])
        -double(m[1])*(double(m[4])*m[10]-double(m[6])*m[8])
        +double(m[2])*(double(m[4])*m[9]-double(m[5])*m[8]);
    if (!std::isfinite(determinant) || determinant<=0)
        throw Error(std::string(code),"Instance transforms require a finite positive determinant",
            Json::Object{{"field",field}});
}
void validate_id(std::string_view id) {
    if (id.empty() || id.size()>instance_id_max_utf8_bytes || !is_valid_utf8(id))
        throw Error("invalid_arguments","Instance ID must be nonempty UTF-8 with at most 256 bytes");
    // UTF-8 was validated above. C0/DEL occupy single bytes; C1 code points
    // U+0080..U+009F have precisely the two-byte encoding C2 80..9F. Do not
    // apply locale-dependent isprint() to UTF-8 continuation bytes.
    for (size_t i=0;i<id.size();++i) {
        const auto c=static_cast<uint8_t>(id[i]);
        if (c<0x20 || c==0x7f || (c==0xc2 && i+1<id.size() &&
            static_cast<uint8_t>(id[i+1])>=0x80 && static_cast<uint8_t>(id[i+1])<=0x9f))
            throw Error("invalid_arguments","Instance ID cannot contain C0 or C1 controls");
    }
}
uint64_t product(uint64_t a,uint64_t b) {
    if (b && a>std::numeric_limits<uint64_t>::max()/b)
        throw Error("resource_limit","Instance draw size multiplication overflow");
    return a*b;
}
void charge(uint64_t& used,uint64_t bytes) {
    if (used>preview_upload_budget || bytes>preview_upload_budget-used)
        throw Error("resource_limit","Aggregate instance draw upload budget is 512 MiB");
    used+=bytes;
}
void texture_cost(const DdsTexture& t,uint64_t& bytes) {
    if (!t.file || !t.width || !t.height || t.mips.empty())
        throw Error("malformed_input","Instance diffuse texture lacks storage, dimensions or mips");
    if (t.width>16384 || t.height>16384 || t.mips.size()>15)
        throw Error("resource_limit","Instance texture exceeds preview dimensions or mip budget");
    uint64_t block_bytes{};
    switch (t.format) {
    case TextureFormat::Rgba8: break;
    case TextureFormat::Bc1: block_bytes=8; break;
    case TextureFormat::Bc3: block_bytes=16; break;
    default: throw Error("unsupported_format","Unsupported instance diffuse texture format");
    }
    if (block_bytes && (t.width%4 || t.height%4))
        throw Error("unsupported_format","BC texture base dimensions must be multiples of four");
    auto w=t.width,h=t.height;
    for (size_t i=0;i<t.mips.size();++i) {
        const auto& mip=t.mips[i];
        if (mip.width!=w || mip.height!=h)
            throw Error("malformed_input","Instance texture mip dimensions do not form a halving chain");
        const uint64_t row=block_bytes ? product((uint64_t(w)+3)/4,block_bytes) : product(w,4);
        const uint64_t rows=block_bytes ? (uint64_t(h)+3)/4 : h;
        const uint64_t required=product(mip.row_pitch,rows);
        if (mip.row_pitch<row || mip.size_bytes<required || mip.offset>t.file->bytes.size() ||
            mip.size_bytes>t.file->bytes.size()-mip.offset || required>UINT32_MAX)
            throw Error("malformed_input","Instance texture mip byte range or row pitch is invalid",
                Json::Object{{"mip",i}});
        // Account for actual uploaded rows, including padding, for EACH draw.
        // Shared CPU pointers do not imply deduplicated GPU upload.
        charge(bytes,required);
        if (w==1 && h==1 && i+1!=t.mips.size())
            throw Error("malformed_input","Extra instance texture mips after 1x1");
        w=std::max(1u,w/2); h=std::max(1u,h/2);
    }
}
Json matrix_json(const Mat4& matrix) {
    auto values=Json::array(); for (float x:matrix.m) values.push_back(x); return values;
}
}

Mat4 make_preview_placement(Vec3 translation,Vec3 euler_degrees,float uniform_scale) {
    for (float x:{translation.x,translation.y,translation.z,euler_degrees.x,euler_degrees.y,euler_degrees.z,uniform_scale})
        if (!std::isfinite(x)) throw Error("invalid_arguments","Preview placement numbers must be finite");
    if (uniform_scale<=0) throw Error("invalid_arguments","Preview placement scale must be positive");
    const auto radians=[](float degrees) {
        return std::remainder(double(degrees),360.0)*std::numbers::pi/180.0;
    };
    const double x=radians(euler_degrees.x),y=radians(euler_degrees.y),z=radians(euler_degrees.z);
    const float cx=float(std::cos(x)),sx=float(std::sin(x));
    const float cy=float(std::cos(y)),sy=float(std::sin(y));
    const float cz=float(std::cos(z)),sz=float(std::sin(z));
    Mat4 t,rx,ry,rz,s;
    t.m[3]=translation.x; t.m[7]=translation.y; t.m[11]=translation.z;
    rx.m={1,0,0,0, 0,cx,-sx,0, 0,sx,cx,0, 0,0,0,1};
    ry.m={cy,0,sy,0, 0,1,0,0, -sy,0,cy,0, 0,0,0,1};
    rz.m={cz,-sz,0,0, sz,cz,0,0, 0,0,1,0, 0,0,0,1};
    s.m[0]=s.m[5]=s.m[10]=uniform_scale;
    auto result=multiply(t,multiply(rz,multiply(ry,multiply(rx,s))));
    validate_world(result,"invalid_arguments","placement");
    return result;
}

void validate_asset_placements(std::span<const AssetPlacement> placements) {
    if (placements.empty()) throw Error("invalid_arguments","Explicit instance list must not be empty");
    if (placements.size()>controlled_instance_budget)
        throw Error("resource_limit","Controlled preview supports at most 64 instances");
    std::set<std::string_view,std::less<>> ids;
    for (const auto& placement:placements) {
        validate_id(placement.id);
        if (!ids.insert(placement.id).second) throw Error("invalid_arguments","Duplicate instance ID");
        validate_world(placement.transform,"invalid_arguments","placement");
    }
}

InstancedAssetPreview instantiate_asset(const LoadedAsset& source,std::span<const AssetPlacement> placements) {
    validate_asset_placements(placements);
    if (source.surfaces.empty()) throw Error("malformed_input","Instance source has no surfaces");
    const uint64_t surface_count=product(source.surfaces.size(),placements.size());
    if (surface_count>preview_surface_budget)
        throw Error("resource_limit","Flattened instance surface budget is 4096");
    uint64_t source_upload_bytes=0;
    for (const auto& s:source.surfaces) {
        validate_world(s.world,"malformed_input","source_world");
        charge(source_upload_bytes,product(s.vertices.size(),sizeof(Vertex)));
        charge(source_upload_bytes,product(s.indices.size(),sizeof(uint32_t)));
        if (!s.diffuse) throw Error("missing_asset","Instance source lacks a diffuse texture");
        texture_cost(*s.diffuse,source_upload_bytes);
    }
    uint64_t upload_bytes=0;
    charge(upload_bytes,product(source_upload_bytes,placements.size()));

    // A small matrix list and scalar bounds are the complete preflight result.
    // No Surface, vertex/index array, dependency or opaque JSON has been copied.
    std::vector<Mat4> worlds; worlds.reserve(size_t(surface_count));
    Aabb bounds;
    for (const auto& placement:placements) for (const auto& s:source.surfaces) {
        auto world=multiply(placement.transform,s.world);
        validate_world(world,"malformed_input","composed_world");
        worlds.push_back(world);
        for (const auto& v:s.vertices) {
            if (!std::isfinite(v.uv.x) || !std::isfinite(v.uv.y))
                throw Error("malformed_input","Instance source has nonfinite UV coordinates");
            expand_bounds(bounds,transform_point(world,v.position));
        }
    }

    InstancedAssetPreview result;
    result.source_surface_count=static_cast<uint32_t>(source.surfaces.size());
    result.placements.assign(placements.begin(),placements.end());
    result.asset.game=source.game; result.asset.nif=source.nif;
    result.asset.required_files=source.required_files;
    result.asset.unsupported_features=source.unsupported_features;
    result.asset.unconsumed_features=source.unconsumed_features;
    result.asset.world_bounds=bounds;
    result.asset.metadata=Json::Object{{"scope","controlled-asset-instances"},
        {"coordinate_authority","caller-defined-preview-space"},{"same_asset_repeated",true},
        {"source_metadata",source.metadata}};
    result.asset.surfaces.reserve(size_t(surface_count)); result.surface_sources.reserve(size_t(surface_count));
    for (size_t i=0;i<placements.size();++i) for (size_t j=0;j<source.surfaces.size();++j) {
        result.asset.surfaces.push_back(source.surfaces[j]);
        result.asset.surfaces.back().world=worlds[i*source.surfaces.size()+j];
        result.surface_sources.push_back({static_cast<uint32_t>(i),static_cast<uint32_t>(j),source.surfaces[j].world});
    }
    return result;
}

Json instance_preview_to_json(const InstancedAssetPreview& preview) {
    auto placements=Json::array(),sources=Json::array();
    for (size_t i=0;i<preview.placements.size();++i) {
        const auto& p=preview.placements[i];
        placements.push_back(Json::Object{{"instance_index",i},{"id",p.id},{"placement_matrix",matrix_json(p.transform)}});
    }
    if (preview.surface_sources.size()!=preview.asset.surfaces.size())
        throw Error("malformed_input","Instance preview source mapping size does not match draw surfaces");
    for (size_t i=0;i<preview.surface_sources.size();++i) {
        const auto& s=preview.surface_sources[i];
        if (s.instance_index>=preview.placements.size() || s.source_surface_index>=preview.source_surface_count)
            throw Error("malformed_input","Instance preview source mapping index is out of range");
        sources.push_back(Json::Object{{"surface_index",i},{"instance_index",s.instance_index},
            {"instance_id",preview.placements[s.instance_index].id},{"source_surface_index",s.source_surface_index},
            {"source_world",matrix_json(s.source_world)},{"world_matrix",matrix_json(preview.asset.surfaces[i].world)}});
    }
    return Json::Object{{"scope","controlled-asset-instances"},
        {"coordinate_authority","caller-defined-preview-space"},{"same_asset_repeated",true},
        {"matrix_convention","row-major storage, column vectors; world=placement*source_world; T*Rz*Ry*Rx*S"},
        {"instance_count",preview.placements.size()},{"source_surface_count",preview.source_surface_count},
        {"surface_count",preview.asset.surfaces.size()},{"placements",std::move(placements)},
        {"surface_sources",std::move(sources)}};
}
} // namespace bgs::scene
