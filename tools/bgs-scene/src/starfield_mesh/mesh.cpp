#include "bgs_scene/starfield_mesh.hpp"
#include "bgs_scene/lit_asset.hpp"

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bgs::scene {
namespace {
// The whole reader is bounded: no recursion, no unbounded count before a
// remaining-byte check, and no absolute-offset or fixture constant.
constexpr uint64_t kMaxFileBytes = 64ULL * 1024 * 1024;
constexpr uint64_t kMaxIndices = 12'000'000;
constexpr uint64_t kMaxVertices = 4'000'000;
constexpr uint64_t kMaxAttributes = 4'000'000;
constexpr uint64_t kMaxLods = 64;
constexpr uint64_t kMaxMeshlets = 1'000'000;
constexpr uint64_t kMaxCull = 1'000'000;

constexpr std::string_view kScope =
    "static v2 external mesh with complete UV1 and zero weights; "
    "positions are asset-local q/32767*scale source policy stored as f32; "
    "no engine-world units, handedness, front-face/cull runtime contract, animation, "
    "NIF parent binding, material evaluation, geometry LOD selection or rendering claim";

[[noreturn]] void fail(std::string_view code, std::string_view message, Json context = Json::object()) {
    throw Error(std::string(code), std::string(message), std::move(context));
}

uint16_t le16(const uint8_t* p) {
    return static_cast<uint16_t>(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
}
uint32_t le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
int16_t le_i16(const uint8_t* p) { return std::bit_cast<int16_t>(le16(p)); }
float le_f32(const uint8_t* p) { return std::bit_cast<float>(le32(p)); }

struct Section {
    std::string name;
    size_t start{};
    size_t end{};
    std::string encoding;
    uint64_t count{};
    size_t item_bytes{};
};

struct Parser {
    Reader reader;
    std::vector<Section> sections;

    explicit Parser(std::span<const uint8_t> bytes) : reader(bytes, "starfield external mesh") {}

    std::span<const uint8_t> take(std::string name, std::string encoding, size_t item_bytes,
                                  uint64_t count, uint64_t limit) {
        if (count > limit) {
            fail("resource_limit", "Section count exceeds the reader budget",
                 Json::Object{{"section", name}, {"count", count}, {"limit", limit}});
        }
        const size_t bytes = checked_multiply(static_cast<size_t>(count), item_bytes, name);
        const size_t start = reader.offset();
        if (bytes > reader.remaining()) {
            fail("malformed_input", "Section is truncated",
                 Json::Object{{"section", name}, {"source_offset", start}, {"count", count},
                              {"item_bytes", item_bytes}, {"remaining", reader.remaining()}});
        }
        const auto data = reader.bytes(bytes);
        sections.push_back(Section{std::move(name), start, reader.offset(), std::move(encoding), count, item_bytes});
        return data;
    }
    uint32_t u32(std::string name) {
        const auto data = take(std::move(name), "u32", 4, 1, 1);
        return le32(data.data());
    }
    float f32(std::string name) {
        const auto data = take(std::move(name), "f32", 4, 1, 1);
        return le_f32(data.data());
    }
};

Json float3(float x, float y, float z) { return Json::Array{x, y, z}; }
Json uv2_json(float u, float v) { return Json::Array{u, v}; }

Json source_json(const SourceFile& source) {
    return Json::Object{{"logical_path", source.logical_path},
                        {"physical_path", path_to_utf8(source.physical_path)},
                        {"size", source.size},
                        {"sha256", source.sha256}};
}

// Current sample family only: 10:10:10:2, normalized to -1..1 with u/511.5-1.
// The 2-bit W is retained raw; its runtime sign mapping is not established.
std::array<float, 3> unpack_udec3(uint32_t word) {
    return {static_cast<float>(static_cast<double>(word & 1023u) / 511.5 - 1.0),
            static_cast<float>(static_cast<double>((word >> 10) & 1023u) / 511.5 - 1.0),
            static_cast<float>(static_cast<double>((word >> 20) & 1023u) / 511.5 - 1.0)};
}
uint32_t udec3_w(uint32_t word) { return (word >> 30) & 3u; }

void validate_index_range(std::span<const uint8_t> bytes, uint32_t vertex_count,
                          std::string_view section, size_t base_offset) {
    const size_t count = bytes.size() / 2;
    for (size_t i = 0; i < count; ++i) {
        const uint16_t value = le16(bytes.data() + i * 2);
        if (value >= vertex_count) {
            fail("index_out_of_range", "Index is not below the vertex count",
                 Json::Object{{"section", section}, {"index", value},
                              {"vertex_count", vertex_count}, {"source_offset", base_offset + i * 2}});
        }
    }
}
// Spans borrow the caller's FileData for the duration of the public call. Both
// APIs share one wire parse and the exact legacy projection/error ordering.
struct ParsedMesh {
    StarfieldMesh mesh;
    std::span<const uint8_t> normals, tangents, uv2, colors, weights;
    uint32_t weights_per_vertex{};
};

ParsedMesh parse_mesh(const FileData& file,const StarfieldSurfaceMeshAdmission& admission={},bool bind_preview=false) {
    if (file.bytes.size() > kMaxFileBytes) {
        fail("resource_limit", "External mesh exceeds the representation budget",
             Json::Object{{"size", file.bytes.size()}, {"limit", kMaxFileBytes}});
    }
    Parser parser(file.bytes);
    StarfieldMesh out;
    out.source = file.source;

    const uint32_t version = parser.u32("version");
    if (version != 2) {
        fail("unsupported_version", "Only external mesh version 2 is covered",
             Json::Object{{"version", version}});
    }
    const uint32_t index_count = parser.u32("index_count");
    if (index_count % 3 != 0) {
        fail("malformed_input", "Index count is not divisible by three",
             Json::Object{{"section", "index_count"}, {"count", index_count}});
    }
    const auto index_bytes = parser.take("indices", "u16", 2, index_count, kMaxIndices);
    const size_t index_section_offset = parser.sections.back().start;

    const float scale = parser.f32("scale");
    if (!std::isfinite(scale) || scale <= 0.0f) {
        fail("malformed_input", "Scale must be finite and positive",
             Json::Object{{"section", "scale"}, {"value_bits", std::bit_cast<uint32_t>(scale)}});
    }
    const uint32_t weights_per_vertex = parser.u32("weights_per_vertex");
    if (weights_per_vertex != 0 && !bind_preview) {
        fail("unsupported_weights", "Nonzero weights per vertex are not covered",
             Json::Object{{"section", "weights_per_vertex"}, {"weights_per_vertex", weights_per_vertex},
                          {"remaining", parser.reader.remaining()}});
    }
    const uint32_t vertex_count = parser.u32("vertex_count");
    if (vertex_count == 0) {
        fail("malformed_input", "Zero vertices are rejected",
             Json::Object{{"section", "vertex_count"}});
    }
    if (vertex_count > kMaxVertices) {
        fail("resource_limit", "Vertex count exceeds the reader budget",
             Json::Object{{"section", "vertex_count"}, {"count", vertex_count}, {"limit", kMaxVertices}});
    }
    validate_index_range(index_bytes, vertex_count, "indices", index_section_offset);

    const auto position_bytes = parser.take("positions", "i16x3", 6, vertex_count, kMaxVertices);
    const auto uv1_count = parser.u32("uv1_count");
    if (uv1_count != vertex_count) {
        fail("malformed_input", "UV1 must be complete for every vertex",
             Json::Object{{"section", "uv1"}, {"uv1_count", uv1_count}, {"vertex_count", vertex_count}});
    }
    const auto uv1_bytes = parser.take("uv1", "half2", 4, uv1_count, kMaxAttributes);

    const auto uv2_count = parser.u32("uv2_count");
    const auto uv2_bytes = parser.take("uv2", "half2", 4, uv2_count, kMaxAttributes);
    const auto color_count = parser.u32("colors_count");
    const auto color_bytes = parser.take("colors", "u32", 4, color_count, kMaxAttributes);
    const auto normal_count = parser.u32("normals_count");
    const auto normal_bytes = parser.take("normals", "u32", 4, normal_count, kMaxAttributes);
    const auto tangent_count = parser.u32("tangents_count");
    const auto tangent_bytes = parser.take("tangents", "u32", 4, tangent_count, kMaxAttributes);

    const auto weights_count = parser.u32("weights_count");
    if (!bind_preview&&weights_count!=0)
        fail("unsupported_weights", "Nonzero weight entries are not covered",
             Json::Object{{"section", "weights"}, {"weights_count", weights_count},
                          {"weights_per_vertex", weights_per_vertex}});
    if(bind_preview&&uint64_t(vertex_count)*weights_per_vertex!=weights_count)
        fail("malformed_input","Skin weights do not cover the declared vertices and influences");
    const auto weights=parser.take("weights",weights_count?"u16x2":"u16",weights_count?4:2,
        weights_count,kMaxAttributes);

    const auto lod_count = parser.u32("lod_count");
    if (lod_count > kMaxLods) {
        fail("resource_limit", "LOD count exceeds the reader budget",
             Json::Object{{"section", "lod_count"}, {"count", lod_count}, {"limit", kMaxLods}});
    }
    // At most kMaxLods borrowed spans. Do not expand raw LOD payload into
    // vectors before export admission; the JSON below reads the same u16 words.
    std::vector<std::span<const uint8_t>> lods;
    lods.reserve(static_cast<size_t>(lod_count));
    for (uint32_t lod = 0; lod < lod_count; ++lod) {
        const std::string count_name = "lod_" + std::to_string(lod) + "_count";
        const auto lod_index_count = parser.u32(count_name);
        if (lod_index_count % 3 != 0) {
            fail("malformed_input", "LOD index count is not divisible by three",
                 Json::Object{{"section", count_name}, {"count", lod_index_count}, {"lod", lod}});
        }
        const std::string section = "lod_" + std::to_string(lod) + "_indices";
        const auto bytes = parser.take(section, "u16", 2, lod_index_count, kMaxIndices);
        validate_index_range(bytes, vertex_count, section, parser.sections.back().start);
        lods.push_back(bytes);
    }

    const auto meshlet_count = parser.u32("meshlets_count");
    const auto meshlet_bytes = parser.take("meshlets", "u32x4", 16, meshlet_count, kMaxMeshlets);
    const auto cull_count = parser.u32("cull_count");
    const auto cull_bytes = parser.take("cull", "f32x6", 24, cull_count, kMaxCull);

    if (parser.reader.remaining() != 0) {
        fail("malformed_input", "Unconsumed bytes after the last known section",
             Json::Object{{"section", "tail"}, {"source_offset", parser.reader.offset()},
                          {"remaining", parser.reader.remaining()}});
    }

    // The same parse has now checked every raw section, LOD index and EOF. No
    // decoded geometry/frames/streams or per-element Json exists yet. Legacy
    // callers leave admission empty; source qualification/domain is unchanged.
    if(admission)admission({vertex_count,index_count,uv1_count,uv2_count,color_count,normal_count,tangent_count});

    // Typed decode into the generic draw form and retained raw arrays. Attribute
    // counts are assigned from the wire, never reparsed from output metadata.
    out.uv1_count = uv1_count;
    out.uv2_count = uv2_count;
    out.color_count = color_count;
    out.vertices.resize(vertex_count);
    out.indices.resize(index_count);
    Json positions_quantized = Json::array();
    Json uv1_bits = Json::array();
    Json uv2_bits = Json::array();
    Json colors = Json::array();
    Json normals_packed = Json::array();
    Json tangents_packed = Json::array();
    Json normals_unpacked = Json::array();
    Json tangents_unpacked = Json::array();

    for (size_t i = 0; i < vertex_count; ++i) {
        const uint8_t* p = position_bytes.data() + i * 6;
        const int16_t qx = le_i16(p), qy = le_i16(p + 2), qz = le_i16(p + 4);
        const auto project = [scale](int16_t q) {
            return static_cast<float>(static_cast<double>(q) / 32767.0 * static_cast<double>(scale));
        };
        const float x = project(qx), y = project(qy), z = project(qz);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
            fail("malformed_input", "Projected position is not finite",
                 Json::Object{{"section", "positions"}, {"vertex", i}});
        }
        const uint8_t* uv = uv1_bytes.data() + i * 4;
        const float u = half_to_float(le16(uv));
        const float v = half_to_float(le16(uv + 2));
        if (!std::isfinite(u) || !std::isfinite(v)) {
            fail("malformed_input", "UV1 contains a nonfinite half value",
                 Json::Object{{"section", "uv1"}, {"vertex", i}});
        }
        out.vertices[i] = Vertex{Vec3{x, y, z}, Vec2{u, v}};
        positions_quantized.push_back(Json::Array{qx, qy, qz});
        uv1_bits.push_back(Json::Array{le16(uv), le16(uv + 2)});
    }
    for (size_t i = 0; i < index_count; ++i) out.indices[i] = le16(index_bytes.data() + i * 2);

    for (size_t i = 0; i < uv2_count; ++i) {
        const uint8_t* uv = uv2_bytes.data() + i * 4;
        const float u = half_to_float(le16(uv));
        const float v = half_to_float(le16(uv + 2));
        if (!std::isfinite(u) || !std::isfinite(v)) {
            fail("malformed_input", "UV2 contains a nonfinite half value",
                 Json::Object{{"section", "uv2"}, {"vertex", i}});
        }
        uv2_bits.push_back(Json::Array{le16(uv), le16(uv + 2)});
    }
    for (size_t i = 0; i < color_count; ++i) colors.push_back(le32(color_bytes.data() + i * 4));
    for (size_t i = 0; i < normal_count; ++i) {
        const uint32_t word = le32(normal_bytes.data() + i * 4);
        normals_packed.push_back(word);
        const auto xyz = unpack_udec3(word);
        normals_unpacked.push_back(Json::Object{
            {"xyz", float3(xyz[0], xyz[1], xyz[2])}, {"w_raw", udec3_w(word)}});
    }
    for (size_t i = 0; i < tangent_count; ++i) {
        const uint32_t word = le32(tangent_bytes.data() + i * 4);
        tangents_packed.push_back(word);
        const auto xyz = unpack_udec3(word);
        tangents_unpacked.push_back(Json::Object{
            {"xyz", float3(xyz[0], xyz[1], xyz[2])}, {"w_raw", udec3_w(word)}});
    }

    Json lod_json = Json::array();
    for (const auto& lod : lods) {
        Json values = Json::array();
        for (size_t i=0;i<lod.size();i+=2) values.push_back(le16(lod.data()+i));
        lod_json.push_back(std::move(values));
    }
    Json meshlets = Json::array();
    for (size_t i = 0; i < meshlet_count; ++i) {
        const uint8_t* p = meshlet_bytes.data() + i * 16;
        meshlets.push_back(Json::Object{{"vert_count", le32(p)},
                                        {"vert_offset", le32(p + 4)},
                                        {"prim_count", le32(p + 8)},
                                        {"prim_offset", le32(p + 12)}});
    }
    Json culls = Json::array();
    for (size_t i = 0; i < cull_count; ++i) {
        const uint8_t* p = cull_bytes.data() + i * 24;
        Json raw = Json::array();
        float words[6]{};
        bool finite = true;
        for (int word = 0; word < 6; ++word) {
            const uint32_t bits = le32(p + word * 4);
            raw.push_back(bits);
            words[word] = std::bit_cast<float>(bits);
            if (!std::isfinite(words[word])) finite = false;
        }
        Json entry = Json::Object{{"raw_u32", std::move(raw)}};
        if (finite) {
            entry["center"] = float3(words[0], words[1], words[2]);
            entry["expand"] = float3(words[3], words[4], words[5]);
            entry["derived"] = "source-float";
        } else {
            entry["derived"] = "omitted-nonfinite";
        }
        culls.push_back(std::move(entry));
    }

    Json sections = Json::array();
    for (const auto& section : parser.sections) {
        sections.push_back(Json::Object{{"name", section.name},
                                        {"start", section.start},
                                        {"end", section.end},
                                        {"encoding", section.encoding},
                                        {"count", section.count},
                                        {"item_bytes", section.item_bytes}});
    }
    Json unconsumed = Json::array();
    for (const char* note : {
             "meshlet vert_offset/prim_offset are retained as source words; primitive-to-index mapping is not interpreted",
             "cull_data is retained as raw float bits; runtime culling is not interpreted",
             "vertex colors and UV2 are retained as raw arrays; material/shader semantics are not interpreted",
             "packed normal/tangent xyz use the source 10:10:10:2 u/511.5-1 derivation; 2-bit W is raw and its sign mapping is unverified",
             "LOD index lists are read only when present; no LOD is selected or rendered",
             "skinning weights remain unsupported in this slice"}) {
        unconsumed.push_back(note);
    }

    out.metadata = Json::Object{
        {"format", "starfield-external-mesh/v2"},
        {"sections", std::move(sections)},
        {"header", Json::Object{{"version", version},
                                {"index_count", index_count},
                                {"scale", scale},
                                {"weights_per_vertex", weights_per_vertex},
                                {"vertex_count", vertex_count}}},
        {"attribute_counts", Json::Object{{"positions", vertex_count},
                                          {"uv1", uv1_count},
                                          {"uv2", uv2_count},
                                          {"colors", color_count},
                                          {"normals", normal_count},
                                          {"tangents", tangent_count},
                                          {"weights", weights_count},
                                          {"lods", lod_count},
                                          {"meshlets", meshlet_count},
                                          {"cull", cull_count}}},
        {"positions_quantized", std::move(positions_quantized)},
        {"uv1_half_bits", std::move(uv1_bits)},
        {"uv2_half_bits", std::move(uv2_bits)},
        {"colors_u32", std::move(colors)},
        {"normals_packed_u32", std::move(normals_packed)},
        {"tangents_packed_u32", std::move(tangents_packed)},
        {"weights_u16", Json::array()},
        {"normals_source_unpack", std::move(normals_unpacked)},
        {"tangents_source_unpack", std::move(tangents_unpacked)},
        {"lods", std::move(lod_json)},
        {"meshlets", std::move(meshlets)},
        {"cull_data", std::move(culls)},
        {"policies", Json::Object{
             {"position", "f64(q/32767*scale) -> f32; asset-local source policy; no 69.969 conversion"},
             {"uv", "original half2 bits and numeric values; no flip or derivation"},
             {"packed", "10:10:10:2 xyz u/511.5-1; w raw 2 bits; not FO4 u8"},
             {"cull", "six raw f32 bit patterns; no center/expand runtime semantics claimed"},
             {"lod", "source order preserved; no LOD selection"},
             {"indices", "u16 widened to u32 without reordering; degenerate triangles retained"}}},
        {"unconsumed", std::move(unconsumed)},
        {"scope", std::string(kScope)}};
    return {std::move(out), normal_bytes, tangent_bytes, uv2_bytes, color_bytes,weights,weights_per_vertex};
}
} // namespace

StarfieldMesh read_starfield_mesh(const FileData& file) {
    return parse_mesh(file).mesh;
}

namespace {
StarfieldShadingMesh shading_mesh(ParsedMesh parsed,const FileData& file) {
    const auto vertices = parsed.mesh.vertices.size();
    const auto normal_count = parsed.normals.size() / 4;
    const auto tangent_count = parsed.tangents.size() / 4;
    if (normal_count != vertices || tangent_count != vertices) {
        fail("unsupported_shading_frame", "Shading requires one source normal and tangent per vertex",
             Json::Object{{"vertex_count", vertices}, {"normal_count", normal_count},
                          {"tangent_count", tangent_count}});
    }
    StarfieldShadingMesh out;
    out.frames.reserve(vertices);
    const auto valid = [](const std::array<float, 3>& v) {
        return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]) &&
               (v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f);
    };
    std::array<uint64_t, 4> normal_w_counts{}, tangent_w_counts{};
    for (size_t i = 0; i < vertices; ++i) {
        const auto normal_word = le32(parsed.normals.data() + i * 4);
        const auto tangent_word = le32(parsed.tangents.data() + i * 4);
        const auto n = unpack_udec3(normal_word), t = unpack_udec3(tangent_word);
        const auto nw = udec3_w(normal_word), tw = udec3_w(tangent_word);
        if (!valid(n) || !valid(t) || (tw != 0 && tw != 3)) {
            fail("unsupported_shading_frame", "Nonfinite/zero XYZ or unsupported tangent W in source frame",
                 Json::Object{{"vertex", i}, {"normal_word", normal_word},
                              {"tangent_word", tangent_word}, {"normal_w_raw", nw}, {"tangent_w_raw", tw}});
        }
        ++normal_w_counts[nw]; ++tangent_w_counts[tw];
        out.frames.push_back({Vec3{n[0], n[1], n[2]}, Vec3{t[0], t[1], t[2]}, tw == 0 ? -1.0f : 1.0f});
    }
    out.evidence = Json::Object{
        {"source", source_json(file.source)}, {"frame_count", out.frames.size()},
        {"normal_count", normal_count}, {"tangent_count", tangent_count},
        {"normal_w_raw_counts", Json::Array{normal_w_counts[0], normal_w_counts[1], normal_w_counts[2], normal_w_counts[3]}},
        {"tangent_w_raw_counts", Json::Array{tangent_w_counts[0], tangent_w_counts[1], tangent_w_counts[2], tangent_w_counts[3]}},
        {"xyz_policy", "source 10:10:10:2 u/511.5-1; unnormalized; no averaging or axis flip"},
        {"handedness_policy", "tangent W raw 0 -> -1, raw 3 -> +1; other values unsupported; normal W unused"},
        {"raw_words", "mesh.metadata.normals_packed_u32 and tangents_packed_u32 retain original words"},
        {"indices_policy", "original indices and degenerates retained; no face-disagreement correction"}};
    out.mesh = std::move(parsed.mesh);
    return out;
}
} // namespace

StarfieldShadingMesh read_starfield_shading_mesh(const FileData& file) {
    return shading_mesh(parse_mesh(file),file);
}

StarfieldShadingMesh read_starfield_surface_mesh(const FileData& file) {
    return read_starfield_surface_mesh_admitted(file,{});
}

static StarfieldShadingMesh surface_mesh(const FileData& file,const StarfieldSurfaceMeshAdmission& admission,
    bool bind_preview,std::span<const Mat4> palette) {
    auto parsed=parse_mesh(file,admission,bind_preview);
    const auto weights=parsed.weights;
    const auto per_vertex=parsed.weights_per_vertex;
    const auto uv2=parsed.uv2,colors=parsed.colors;
    auto out=shading_mesh(std::move(parsed),file);
    out.surface_streams.uv2.reserve(uv2.size()/4);
    for(size_t i=0;i<uv2.size();i+=4)
        out.surface_streams.uv2.push_back({half_to_float(le16(uv2.data()+i)),half_to_float(le16(uv2.data()+i+2))});
    out.surface_streams.rgba8.reserve(colors.size()/4);
    for(size_t i=0;i<colors.size();i+=4)
        out.surface_streams.rgba8.push_back({colors[i+2],colors[i+1],colors[i],colors[i+3]});
    if(bind_preview) {
        // Resolve every nonzero influence before modifying anything. Some NIFs
        // bind an external skeleton: in that case retain the raw mesh, not a
        // mixture of skin-space and model-space vertices.
        bool usable=!palette.empty()&&per_vertex!=0;
        for(size_t i=0;usable&&i<weights.size();i+=4)
            if(le16(weights.data()+i+2)&&le16(weights.data()+i)>=palette.size())usable=false;
        for(size_t j=0;usable&&j<out.mesh.vertices.size();++j) {
            uint64_t sum=0;
            for(size_t i=0;i<per_vertex;++i)sum+=le16(weights.data()+4*(j*per_vertex+i)+2);
            if(!sum)usable=false;
        }
        if(usable) {
            auto direction=[](const Mat4& t,Vec3 p) {const auto& m=t.m;return Vec3{
                m[0]*p.x+m[1]*p.y+m[2]*p.z,m[4]*p.x+m[5]*p.y+m[6]*p.z,m[8]*p.x+m[9]*p.y+m[10]*p.z};};
            auto unit=[](const std::array<double,3>& a) {const auto length=std::hypot(a[0],a[1],a[2]);
                return length>0&&std::isfinite(length)?Vec3{float(a[0]/length),float(a[1]/length),float(a[2]/length)}:Vec3{};};
            for(size_t j=0;j<out.mesh.vertices.size();++j) {
                auto& v=out.mesh.vertices[j]; auto& f=out.frames[j];
                std::array<double,3> pos{},n{},t{}; double sum=0;
                auto add=[](auto& a,Vec3 x,double w){a[0]+=w*x.x;a[1]+=w*x.y;a[2]+=w*x.z;};
                for(size_t i=0;i<per_vertex;++i) {
                    const auto* entry=weights.data()+4*(j*per_vertex+i);
                    const double w=le16(entry+2); if(w==0)continue;
                    const auto& m=palette[le16(entry)];sum+=w;
                    add(pos,transform_point(m,v.position),w);add(n,direction(m,f.normal),w);add(t,direction(m,f.tangent),w);
                }
                v.position={float(pos[0]/sum),float(pos[1]/sum),float(pos[2]/sum)};f.normal=unit(n);f.tangent=unit(t);
            }
        }
        out.bind_pose_applied=usable;
        out.evidence["skinned_bind_pose_approx"]=usable?"serialized_bones_times_skin_to_bone":"authored_positions_no_resolved_palette";
    }
    return out;
}
StarfieldShadingMesh read_starfield_surface_mesh_admitted(const FileData& file,const StarfieldSurfaceMeshAdmission& admission) {
    return surface_mesh(file,admission,false,{});
}
StarfieldShadingMesh read_starfield_bind_pose_mesh(const FileData& file,const StarfieldSurfaceMeshAdmission& admission,
    std::span<const Mat4> palette) {return surface_mesh(file,admission,true,palette);}

Json starfield_mesh_to_json(const StarfieldMesh& mesh) {
    Json positions = Json::array();
    Json uvs = Json::array();
    Json indices = Json::array();
    for (const auto& vertex : mesh.vertices) {
        positions.push_back(float3(vertex.position.x, vertex.position.y, vertex.position.z));
        uvs.push_back(uv2_json(vertex.uv.x, vertex.uv.y));
    }
    for (uint32_t index : mesh.indices) indices.push_back(index);
    return Json::Object{
        {"source", source_json(mesh.source)},
        {"counts", Json::Object{{"vertices", mesh.vertices.size()},
                                {"indices", mesh.indices.size()},
                                {"triangles", mesh.indices.size() / 3}}},
        {"positions", std::move(positions)},
        {"uvs", std::move(uvs)},
        {"indices", std::move(indices)},
        {"metadata", mesh.metadata},
        {"scope", std::string(kScope)}};
}
} // namespace bgs::scene
