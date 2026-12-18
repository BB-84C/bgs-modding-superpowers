#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_graph.hpp"
#include "bgs_scene/starfield_diagnostic_geometry.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bgs::scene {
namespace {
constexpr uint32_t kNoRef = 0xffffffffu;
constexpr uint32_t kAvHidden = 0x1u;
constexpr uint32_t kAvInlineGeometry = 0x200u;
constexpr uint64_t kMaxNifBytes = 32ULL * 1024 * 1024;
constexpr uint32_t kMaxBlocks = 200000;
constexpr uint32_t kMaxTypes = 65535;
constexpr uint32_t kMaxStrings = 200000;
constexpr uint32_t kMaxGroups = 200000;
constexpr uint32_t kMaxChildren = 200000;
constexpr uint32_t kMaxVertices = 4000000;
constexpr uint32_t kMaxIndices = 12000000;
constexpr uint64_t kMaxPathExpansions = 2000000;
constexpr std::string_view kMagic = "Gamebryo File Format, Version 20.2.0.7\n";
constexpr std::string_view kScope =
    "selected BS173 geometry binding; NIF-root transform, not REFR/world; "
    "no resource IO, default-first selection, shader evaluation, controller execution, "
    "skinning, inline geometry or whole-weapon claim";

[[noreturn]] void fail(std::string_view code, std::string_view message, Json context = Json::object()) {
    throw Error(std::string(code), std::string(message), std::move(context));
}

std::string hex(std::span<const uint8_t> bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (uint8_t byte : bytes) {
        out += digits[byte >> 4];
        out += digits[byte & 15];
    }
    return out;
}

struct Text {
    std::string value;
    std::string raw_hex;
    bool valid_utf8{};
    size_t length_offset{};
    size_t content_offset{};
    uint32_t length{};
};

Text read_text(Reader& reader, size_t width, size_t limit, bool require_utf8, std::string_view field) {
    const size_t length_offset = reader.offset();
    const uint32_t length = width == 1 ? reader.u8() : reader.u32();
    if (length > limit) {
        fail("resource_limit", "NIF string length exceeds the reader budget",
             Json::Object{{"section", field}, {"length", length}, {"limit", limit}});
    }
    const auto raw = reader.bytes(length);
    std::string value(raw.begin(), raw.end());
    if (!value.empty() && value.back() == '\0') value.pop_back();
    const bool valid = is_valid_utf8(value);
    if (require_utf8 && !valid) {
        fail("unsupported_string", "NIF string is not valid UTF-8",
             Json::Object{{"section", field}, {"source_offset", length_offset}});
    }
    if (value.find('\0') != std::string::npos) {
        fail("malformed_input", "Embedded NUL in a consumed NIF string",
             Json::Object{{"section", field}, {"source_offset", length_offset}});
    }
    return Text{value, hex(raw), valid, length_offset, reader.offset() - length, length};
}

struct Block {
    uint32_t index{};
    std::string type;
    size_t offset{};
    size_t size{};
    size_t end{};
};

struct Header {
    uint32_t file_version{}, endian{}, user{}, block_count{}, bs{}, unk_int1{};
    Text creator, export0, export1;
    StarfieldGraphRange export_data_sf_range;
    std::vector<uint8_t> export_data_sf;
    std::vector<std::string> types;
    std::vector<std::string> strings;
    std::vector<StarfieldGraphString> raw_strings;
    std::vector<Block> blocks;
    std::vector<uint32_t> roots;
    uint32_t type_count{}, string_count{}, max_string_length{}, group_count{};
    size_t blocks_start{}, footer_offset{}, eof{};
};

struct RefInfo {
    uint32_t value{kNoRef};
    size_t offset{};
};

RefInfo read_ref(Reader& reader, size_t base, uint32_t block_count, std::string_view field, bool allow_none = true) {
    const size_t at = base + reader.offset();
    const uint32_t value = reader.u32();
    if (value != kNoRef && value >= block_count) {
        fail("malformed_input", "NIF reference exceeds the block table",
             Json::Object{{"section", field}, {"value", value}, {"block_count", block_count},
                          {"source_offset", at}});
    }
    if (value == kNoRef && !allow_none) {
        fail("malformed_input", "NIF reference is empty where this version requires a block",
             Json::Object{{"section", field}, {"source_offset", at}});
    }
    return RefInfo{value, at};
}

void require_finite(float value, std::string_view field, size_t absolute_offset) {
    if (!std::isfinite(value)) {
        fail("malformed_input", "Nonfinite NIF transform or bounds value",
             Json::Object{{"section", field}, {"source_offset", absolute_offset}});
    }
}

struct Net {
    uint32_t name_index{kNoRef};
    std::string name;
    std::vector<uint32_t> extras;
    uint32_t controller{kNoRef};
    size_t name_index_offset{}, extras_start{}, controller_offset{};
};

void claim_graph_references(uint32_t count, uint64_t& used) {
    if (count > kMaxPathExpansions - used)
        fail("resource_limit", "Structural graph exceeds the reference budget");
    used += count;
}

Net read_net(Reader& reader, size_t base, const Header& header,
             uint64_t* graph_reference_count = nullptr) {
    Net net;
    net.name_index_offset = base + reader.offset();
    net.name_index = reader.u32();
    if (net.name_index != kNoRef && net.name_index >= header.string_count) {
        fail("malformed_input", "NIF Name string index is out of range",
             Json::Object{{"section", "name"}, {"index", net.name_index},
                          {"string_count", header.string_count},
                          {"source_offset", net.name_index_offset}});
    }
    if (net.name_index != kNoRef && !graph_reference_count) net.name = header.strings[net.name_index];
    const auto extra_count = reader.u32();
    if (extra_count > kMaxChildren) {
        fail("resource_limit", "NIF extra-data count exceeds the reader budget",
             Json::Object{{"section", "extra_data"}, {"count", extra_count}});
    }
    net.extras_start = base + reader.offset();
    if (graph_reference_count) {
        reader.require(checked_multiply(extra_count, 4, "extra_data"));
        claim_graph_references(extra_count, *graph_reference_count);
    }
    net.extras.reserve(extra_count);
    for (uint32_t i = 0; i < extra_count; ++i) {
        net.extras.push_back(read_ref(reader, base, header.block_count, "extra_data").value);
    }
    net.controller_offset = base + reader.offset();
    net.controller = read_ref(reader, base, header.block_count, "controller").value;
    return net;
}

struct Node {
    uint32_t index{};
    Net net;
    uint32_t flags{};
    std::array<float, 13> raw{};
    Mat4 local;
    uint32_t collision{kNoRef};
    std::vector<uint32_t> children;
    size_t flags_offset{}, transform_offset{}, collision_offset{}, children_offset{};
};

// Only the export preview accepts these NiNode-derived bodies. Decode their
// declared child roster before projecting the static state; never infer tree
// membership from names or from the position of a following geometry block.
bool preview_node(std::string_view type) { return type=="NiSwitchNode" || type=="BSBlastNode"; }
void static_node_tail(Reader& r, const Block& block, std::vector<uint32_t>& children) {
    if(block.type=="BSBlastNode") {
        if(!children.empty() || r.remaining()!=3)
            fail("unsupported_membership","Only an empty BSBlastNode with its three-byte metadata tail is covered");
        r.skip(3);
    } else if(block.type=="NiSwitchNode") {
        if(r.remaining()!=6)fail("malformed_input","NiSwitchNode needs flags and an active-child index");
        (void)r.u16();const auto selected=r.u32();
        if(selected>=children.size()||children[selected]==kNoRef)
            fail("unsupported_membership","NiSwitchNode does not select a live child");
        for(size_t i=0;i<children.size();++i)if(i!=selected)children[i]=kNoRef;
    }
}
Node read_node(Reader& reader, size_t base, const Block& block, const Header& header, bool preview) {
    Node node;
    node.index = block.index;
    node.net = read_net(reader, base, header);
    node.flags_offset = base + reader.offset();
    node.flags = reader.u32();
    node.transform_offset = base + reader.offset();
    for (size_t i = 0; i < node.raw.size(); ++i) {
        node.raw[i] = reader.f32();
        require_finite(node.raw[i], "NiNode.transform", node.transform_offset + i * 4);
    }
    node.local = make_nif_transform(Vec3{node.raw[0], node.raw[1], node.raw[2]},
                                    std::array<float, 9>{node.raw[3], node.raw[4], node.raw[5],
                                                         node.raw[6], node.raw[7], node.raw[8],
                                                         node.raw[9], node.raw[10], node.raw[11]},
                                    node.raw[12]);
    node.collision_offset = base + reader.offset();
    node.collision = read_ref(reader, base, header.block_count, "collision").value;
    const auto child_count = reader.u32();
    if (child_count > kMaxChildren) {
        fail("resource_limit", "NiNode child count exceeds the reader budget",
             Json::Object{{"section", "children"}, {"count", child_count}});
    }
    node.children_offset = base + reader.offset();
    node.children.reserve(child_count);
    for (uint32_t i = 0; i < child_count; ++i) {
        node.children.push_back(read_ref(reader, base, header.block_count, "child", preview).value);
    }
    if(preview)static_node_tail(reader,block,node.children);
    if (reader.remaining() != 0) {
        fail("malformed_input", "NiNode does not consume its declared block size",
             Json::Object{{"section", "NiNode"}, {"block", block.index},
                          {"remaining", reader.remaining()}});
    }
    return node;
}

std::string normalize_geometry_path(std::string_view authored) {
    if (authored.empty()) {
        fail("malformed_input", "External geometry path is empty");
    }
    std::string text;
    text.reserve(authored.size());
    for (unsigned char c : authored) {
        if (c < 0x20 || c > 0x7e) {
            fail("unsafe_path", "External geometry path is not printable ASCII",
                 Json::Object{{"authored", std::string(authored)}});
        }
        text.push_back(c == '\\' ? '/' : static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
    }
    if (text.find('\0') != std::string::npos) {
        fail("unsafe_path", "External geometry path contains NUL");
    }
    // Match the source gamemanager full_path("geometries/", ".mesh") behavior:
    // keep the component named geometries when present, otherwise prefix it.
    size_t start = 0;
    bool found = false;
    while (start < text.size()) {
        const size_t end = text.find('/', start);
        const std::string_view part(text.data() + start,
                                    (end == std::string::npos ? text.size() : end) - start);
        if (part == "geometries") {
            found = true;
            break;
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (found) text = text.substr(start);
    else text = "geometries/" + text;
    const size_t slash = text.rfind('/');
    const size_t dot = text.rfind('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) text.erase(dot);
    text += ".mesh";
    return normalize_logical_path(text);
}

struct Slot {
    bool present{};
    uint32_t index_count{}, vertex_count{}, mesh_flags{};
    std::string logical_mesh, authored_mesh;
    size_t presence_offset{}, declaration_offset{}, name_offset{}, end_offset{};
};

struct Geometry {
    uint32_t index{};
    Net net;
    uint32_t flags{};
    std::array<float, 13> raw{};
    Mat4 local;
    uint32_t collision{kNoRef}, skin{kNoRef}, shader{kNoRef}, alpha{kNoRef};
    std::array<float, 4> sphere{};
    std::array<float, 6> bound{};
    std::array<Slot, 4> slots;
    size_t flags_offset{}, transform_offset{}, collision_offset{}, sphere_offset{}, bound_offset{};
    size_t skin_offset{}, shader_offset{}, alpha_offset{}, slots_offset{};
};

Geometry read_geometry(Reader& reader, size_t base, const Block& block, const Header& header) {
    Geometry geometry;
    geometry.index = block.index;
    geometry.net = read_net(reader, base, header);
    geometry.flags_offset = base + reader.offset();
    geometry.flags = reader.u32();
    if ((geometry.flags & kAvInlineGeometry) != 0) {
        fail("unsupported_inline_geometry", "Inline BSGeometry mesh data is not covered",
             Json::Object{{"geometry_block", block.index}, {"flags", geometry.flags},
                          {"source_offset", geometry.flags_offset}});
    }
    geometry.transform_offset = base + reader.offset();
    for (size_t i = 0; i < geometry.raw.size(); ++i) {
        geometry.raw[i] = reader.f32();
        require_finite(geometry.raw[i], "BSGeometry.transform", geometry.transform_offset + i * 4);
    }
    geometry.local = make_nif_transform(
        Vec3{geometry.raw[0], geometry.raw[1], geometry.raw[2]},
        std::array<float, 9>{geometry.raw[3], geometry.raw[4], geometry.raw[5],
                             geometry.raw[6], geometry.raw[7], geometry.raw[8],
                             geometry.raw[9], geometry.raw[10], geometry.raw[11]},
        geometry.raw[12]);
    geometry.collision_offset = base + reader.offset();
    geometry.collision = read_ref(reader, base, header.block_count, "collision").value;
    geometry.sphere_offset = base + reader.offset();
    for (float& value : geometry.sphere) {
        value = reader.f32();
        require_finite(value, "BSGeometry.bounding_sphere", geometry.sphere_offset);
    }
    geometry.bound_offset = base + reader.offset();
    for (size_t i = 0; i < geometry.bound.size(); ++i) {
        geometry.bound[i] = reader.f32();
        require_finite(geometry.bound[i], "BSGeometry.bounding_box", geometry.bound_offset + i * 4);
        if (i >= 3 && geometry.bound[i] < 0.0f) {
            fail("malformed_input", "BSGeometry bounding box half extent is negative",
                 Json::Object{{"geometry_block", block.index},
                              {"source_offset", geometry.bound_offset + i * 4}});
        }
    }
    geometry.skin_offset = base + reader.offset();
    geometry.skin = read_ref(reader, base, header.block_count, "skin").value;
    geometry.shader_offset = base + reader.offset();
    geometry.shader = read_ref(reader, base, header.block_count, "shader").value;
    geometry.alpha_offset = base + reader.offset();
    geometry.alpha = read_ref(reader, base, header.block_count, "alpha").value;
    geometry.slots_offset = base + reader.offset();
    for (uint32_t slot = 0; slot < 4; ++slot) {
        Slot& info = geometry.slots[slot];
        info.presence_offset = base + reader.offset();
        const uint8_t presence = reader.u8();
        if (presence > 1) {
            fail("malformed_input", "BSGeometry slot presence is not zero or one",
                 Json::Object{{"geometry_block", block.index}, {"slot", slot},
                              {"presence", presence}, {"source_offset", info.presence_offset}});
        }
        info.present = presence == 1;
        if (!info.present) {
            info.end_offset = base + reader.offset();
            continue;
        }
        info.declaration_offset = base + reader.offset();
        info.index_count = reader.u32();
        info.vertex_count = reader.u32();
        info.mesh_flags = reader.u32();
        if (info.index_count == 0 || info.index_count % 3 != 0 || info.index_count > kMaxIndices) {
            fail("malformed_input", "BSGeometry slot index count is invalid",
                 Json::Object{{"geometry_block", block.index}, {"slot", slot},
                              {"index_count", info.index_count},
                              {"source_offset", info.declaration_offset}});
        }
        if (info.vertex_count == 0 || info.vertex_count > kMaxVertices) {
            fail("malformed_input", "BSGeometry slot vertex count is invalid",
                 Json::Object{{"geometry_block", block.index}, {"slot", slot},
                              {"vertex_count", info.vertex_count},
                              {"source_offset", info.declaration_offset + 4}});
        }
        info.name_offset = base + reader.offset();
        const Text name = read_text(reader, 4, 1024 * 1024, true, "slot.mesh_path");
        if (name.value.empty()) {
            fail("malformed_input", "Present BSGeometry slot has an empty mesh path",
                 Json::Object{{"geometry_block", block.index}, {"slot", slot},
                              {"source_offset", info.name_offset}});
        }
        info.authored_mesh = name.value;
        info.logical_mesh = normalize_geometry_path(name.value);
        info.end_offset = base + reader.offset();
    }
    if (reader.remaining() != 0) {
        fail("malformed_input", "Selected BSGeometry does not consume its declared block size",
             Json::Object{{"geometry_block", block.index}, {"remaining", reader.remaining()}});
    }
    return geometry;
}

struct Shader {
    uint32_t block{};
    Net net;
    std::string material;
    size_t opaque_start{}, opaque_bytes{};
};

Shader read_shader(Reader& reader, size_t base, const Block& block, const Header& header,
                   bool preview_allow_unnamed_material) {
    Shader shader;
    shader.block = block.index;
    shader.net = read_net(reader, base, header);
    if (shader.net.controller != kNoRef) {
        fail("unsupported_controller", "Selected shader has a time controller",
             Json::Object{{"shader_block", block.index}, {"controller", shader.net.controller}});
    }
    if (shader.net.name_index == kNoRef || shader.net.name.empty()) {
        if(!preview_allow_unnamed_material)
            fail("missing_material", "Selected BSLightingShaderProperty has no material Name",
                 Json::Object{{"shader_block", block.index}});
    } else shader.material = normalize_authored_material_path(shader.net.name);
    shader.opaque_start = base + reader.offset();
    shader.opaque_bytes = block.size - reader.offset();
    return shader;
}

Json text_json(const Text& text) {
    Json result = Json::Object{{"length", text.length},
                               {"length_offset", text.length_offset},
                               {"content_offset", text.content_offset},
                               {"raw_hex", text.raw_hex},
                               {"valid_utf8", text.valid_utf8}};
    if (text.valid_utf8) result["value"] = text.value;
    else result["value"] = nullptr;
    return result;
}

Json matrix_json(const Mat4& matrix) {
    Json values = Json::array();
    for (float value : matrix.m) values.push_back(value);
    return values;
}

double determinant3(const Mat4& matrix) {
    const double a = matrix.m[0], b = matrix.m[1], c = matrix.m[2];
    const double d = matrix.m[4], e = matrix.m[5], f = matrix.m[6];
    const double g = matrix.m[8], h = matrix.m[9], i = matrix.m[10];
    return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
}

Json source_json(const SourceFile& source) {
    return Json::Object{{"logical_path", source.logical_path},
                        {"physical_path", path_to_utf8(source.physical_path)},
                        {"size", source.size},
                        {"sha256", source.sha256}};
}

void add_unique(std::vector<uint32_t>& values, uint32_t value) {
    if (std::find(values.begin(), values.end(), value) == values.end()) values.push_back(value);
}

// The selected consumer keeps its strict text and BS173 admission. GraphPrefix
// changes only the qualified structural/string projection, not render support.
enum class HeaderUse { Selected173, GraphPrefix };

void read_export_data_sf(Reader& reader, Header& header) {
    const uint32_t length = reader.u8();
    header.export_data_sf_range = {reader.offset(), length};
    const auto raw = reader.bytes(length);
    header.export_data_sf.assign(raw.begin(), raw.end());
}

StarfieldGraphString read_raw_string(Reader& reader, uint32_t index) {
    StarfieldGraphString text;
    text.index = index;
    text.length_offset = reader.offset();
    const uint32_t length = reader.u32();
    if (length > 1024 * 1024) {
        fail("resource_limit", "NIF string length exceeds the reader budget",
             Json::Object{{"section", "string"}, {"length", length}, {"limit", 1024 * 1024}});
    }
    text.content_offset = reader.offset();
    const auto raw = reader.bytes(length);
    text.raw.assign(raw.begin(), raw.end());
    text.valid_utf8 = is_valid_utf8(std::string(raw.begin(), raw.end()));
    return text;
}

Header read_header(const FileData& nif, HeaderUse use = HeaderUse::Selected173) {
    if (nif.bytes.size() > kMaxNifBytes) {
        fail("resource_limit", "NIF exceeds the representation budget",
             Json::Object{{"size", nif.bytes.size()}, {"limit", kMaxNifBytes}});
    }
    Reader reader(nif.bytes, "Starfield NIF");
    std::string magic_line;
    while (magic_line.size() < 128) {
        const uint8_t c = reader.u8();
        magic_line.push_back(static_cast<char>(c));
        if (c == '\n') break;
    }
    if (magic_line != kMagic) {
        fail("unsupported_format", use == HeaderUse::GraphPrefix
                 ? "Structural graph requires the BS173/175 Starfield header"
                 : "Only the BS173 Starfield NIF header is covered",
             Json::Object{{"header_line", magic_line}});
    }
    Header header;
    header.file_version = reader.u32();
    header.endian = reader.u8();
    header.user = reader.u32();
    header.block_count = reader.u32();
    header.bs = reader.u32();
    if (header.file_version != 0x14020007u || header.endian != 1 || header.user != 12) {
        fail("unsupported_format", "Unsupported NIF file/endian/user tuple",
             Json::Object{{"file_version", header.file_version}, {"endian", header.endian},
                          {"user", header.user}});
    }
    // BS175 shares the BS173 header layout (the export slot is a length-prefixed byte run
    // in both, and the string/block tables are the same widths); only the block bodies can
    // differ. GraphPrefix keeps accepting 175 for the structural projection.
    if (header.bs != 173 && header.bs != 175) {
        fail("unsupported_format", "NIF BS version is neither 173 nor 175",
             Json::Object{{"bs_version", header.bs}});
    }
    if (header.block_count > kMaxBlocks) {
        fail("resource_limit", "NIF block count exceeds the reader budget",
             Json::Object{{"block_count", header.block_count}, {"limit", kMaxBlocks}});
    }
    header.creator = read_text(reader, 1, 1024 * 1024, false, "creator");
    header.unk_int1 = reader.u32();
    header.export0 = read_text(reader, 1, 1024 * 1024, false, "export_info[0]");
    if (use == HeaderUse::GraphPrefix) read_export_data_sf(reader, header);
    else header.export1 = read_text(reader, 1, 1024 * 1024, false, "export_info[1]");
    header.type_count = reader.u16();
    if (header.type_count == 0 || header.type_count > kMaxTypes) {
        fail("malformed_input", "Invalid NIF type count",
             Json::Object{{"type_count", header.type_count}});
    }
    if (use == HeaderUse::GraphPrefix)
        reader.require(checked_multiply(header.type_count, 4, "types"));
    header.types.reserve(header.type_count);
    for (uint32_t i = 0; i < header.type_count; ++i) {
        Text type = read_text(reader, 4, 1024 * 1024, true, "type");
        if (type.value.empty()) {
            fail("malformed_input", "Empty NIF block type name",
                 Json::Object{{"type_index", i}});
        }
        header.types.push_back(std::move(type.value));
    }
    if (use == HeaderUse::GraphPrefix)
        reader.require(checked_multiply(header.block_count, 2, "block_type_indices"));
    std::vector<uint16_t> type_indices(header.block_count);
    for (uint32_t i = 0; i < header.block_count; ++i) {
        type_indices[i] = reader.u16();
        if (type_indices[i] >= header.type_count) {
            fail("malformed_input", "NIF block type index is out of range",
                 Json::Object{{"block", i}, {"type_index", type_indices[i]},
                              {"type_count", header.type_count}});
        }
    }
    if (use == HeaderUse::GraphPrefix)
        reader.require(checked_multiply(header.block_count, 4, "block_sizes"));
    std::vector<uint32_t> sizes(header.block_count);
    for (uint32_t i = 0; i < header.block_count; ++i) sizes[i] = reader.u32();
    header.string_count = reader.u32();
    header.max_string_length = reader.u32();
    if (header.string_count > kMaxStrings) {
        fail("resource_limit", "NIF string count exceeds the reader budget",
             Json::Object{{"string_count", header.string_count}, {"limit", kMaxStrings}});
    }
    if (use == HeaderUse::GraphPrefix) {
        reader.require(checked_multiply(header.string_count, 4, "strings"));
        header.raw_strings.reserve(header.string_count);
    } else header.strings.reserve(header.string_count);
    for (uint32_t i = 0; i < header.string_count; ++i) {
        uint64_t length;
        if (use == HeaderUse::GraphPrefix) {
            auto text = read_raw_string(reader, i);
            length = text.raw.size();
            header.raw_strings.push_back(std::move(text));
        } else {
            Text text = read_text(reader, 4, 1024 * 1024, true, "string");
            length = text.length;
            header.strings.push_back(std::move(text.value));
        }
        if (length > header.max_string_length) {
            fail("malformed_input", "NIF string exceeds the declared maximum length",
                 Json::Object{{"string_index", i}, {"length", length},
                              {"max_string_length", header.max_string_length}});
        }
    }
    header.group_count = reader.u32();
    if (header.group_count > kMaxGroups) {
        fail("resource_limit", "NIF group count exceeds the reader budget",
             Json::Object{{"group_count", header.group_count}, {"limit", kMaxGroups}});
    }
    if (use == HeaderUse::GraphPrefix)
        reader.require(checked_multiply(header.group_count, 4, "groups"));
    for (uint32_t i = 0; i < header.group_count; ++i) (void)reader.u32();
    header.blocks_start = reader.offset();
    uint64_t total = 0;
    for (uint32_t size : sizes) total += size;
    if (total > nif.bytes.size() || header.blocks_start > nif.bytes.size() - total) {
        fail("malformed_input", "NIF block sizes exceed the remaining bytes",
             Json::Object{{"blocks_start", header.blocks_start}, {"total", total},
                          {"file_size", nif.bytes.size()}});
    }
    header.blocks.reserve(header.block_count);
    uint64_t graph_type_bytes = 0;
    for (uint32_t i = 0; i < header.block_count; ++i) {
        Block block;
        block.index = i;
        if (use == HeaderUse::GraphPrefix) {
            // A short table can repeat a long type name across many blocks.
            // Bound the owned directory before copying those strings.
            const size_t length = header.types[type_indices[i]].size();
            if (length > kMaxNifBytes - graph_type_bytes)
                fail("resource_limit", "Structural graph type directory exceeds the representation budget");
            graph_type_bytes += length;
        }
        block.type = header.types[type_indices[i]];
        block.offset = reader.offset();
        block.size = sizes[i];
        block.end = block.offset + sizes[i];
        if (block.end > nif.bytes.size()) {
            fail("malformed_input", "NIF block range exceeds the file",
                 Json::Object{{"block", i}, {"offset", block.offset}, {"size", block.size}});
        }
        header.blocks.push_back(block);
        reader.skip(block.size);
    }
    header.footer_offset = reader.offset();
    const auto root_count = reader.u32();
    if (root_count > kMaxBlocks) {
        fail("resource_limit", "NIF root count exceeds the reader budget",
             Json::Object{{"root_count", root_count}});
    }
    if (use == HeaderUse::GraphPrefix)
        reader.require(checked_multiply(root_count, 4, "roots"));
    header.roots.reserve(root_count);
    for (uint32_t i = 0; i < root_count; ++i) {
        const uint32_t root = reader.u32();
        if (root == kNoRef || root >= header.block_count) {
            fail("malformed_input", "NIF root reference is empty or out of range",
                 Json::Object{{"root", i}, {"value", root}, {"block_count", header.block_count}});
        }
        header.roots.push_back(root);
    }
    if (reader.remaining() != 0) {
        fail("malformed_input", "NIF footer does not end at EOF",
             Json::Object{{"source_offset", reader.offset()}, {"remaining", reader.remaining()}});
    }
    header.eof = reader.offset();
    return header;
}

// A Starfield garment's Instance carries null references. SkinAttach stores
// names in BoneData order; these refer to RACE's third-person skeleton, not
// to the garment's node table. Resolve one complete, unambiguous palette.
std::vector<Mat4> race_bones(const FileData& rig, const FileData& part, const Header& header,
                             const Geometry& geometry, uint32_t count,
                             const std::map<std::string,Mat4>* idle) {
    const Block* attachment = nullptr;
    for (const auto extra : geometry.net.extras) {
        if (extra == kNoRef || header.blocks[extra].type != "SkinAttach") continue;
        if (attachment) fail("unsupported_skin", "Multiple SkinAttach tables");
        attachment = &header.blocks[extra];
    }
    if (!attachment) fail("unsupported_skin", "Missing SkinAttach");
    Reader reader(std::span(part.bytes).subspan(attachment->offset, attachment->size), "SkinAttach");
    const auto key = reader.u32();
    if (key >= header.strings.size() || header.strings[key] != "SkinBMP" || reader.u32() != count)
        fail("unsupported_skin", "SkinAttach header does not match the bone palette");
    std::map<std::string, size_t, std::less<>> slots;
    for (uint32_t i = 0; i < count; ++i) {
        const auto name = read_text(reader, 4, 1024, true, "SkinAttach bone").value;
        if (name.empty() || !slots.emplace(name, i).second) fail("unsupported_skin", "Invalid SkinAttach bone name");
    }
    if (reader.remaining()) fail("unsupported_skin", "Unexpected SkinAttach tail");
    const auto tree = read_header(rig);
    if (tree.roots.size() != 1) fail("unsupported_skin", "Expected one race skeleton root");
    struct Step { uint32_t id; Mat4 parent; };
    std::vector<Step> todo{{tree.roots.front(), Mat4{}}};
    std::vector<bool> visited(tree.block_count), found(count);
    std::vector<Mat4> result(count);
    size_t resolved = 0;
    while (!todo.empty()) {
        const auto step = todo.back(); todo.pop_back();
        const auto& block = tree.blocks[step.id];
        if (block.type != "NiNode") continue; // e.g. the skeleton's NiCamera
        if (visited[step.id]) fail("unsupported_skin", "Ambiguous skeleton hierarchy");
        visited[step.id] = true;
        Reader bytes(std::span(rig.bytes).subspan(block.offset, block.size), "NiNode");
        // The skeleton walk indexes every child, so keep the strict non-null reference contract.
        const auto node = read_node(bytes, block.offset, block, tree, false);
        auto local = node.local;
        if (idle) {
            const auto track = idle->find(node.net.name);
            if (track != idle->end()) {
                // AF v5 is additive in the local rotation basis. Its offsets
                // are in parent space, not in the rotated bone's axes.
                local = multiply(node.local, track->second);
                for (const size_t i : {3,7,11}) local.m[i] = node.local.m[i] + track->second.m[i];
            }
        }
        const auto world = multiply(step.parent, local);
        if (const auto it = slots.find(node.net.name); it != slots.end()) {
            if (found[it->second]) fail("unsupported_skin", "Ambiguous skeleton bone name");
            found[it->second] = true; result[it->second] = world; ++resolved;
        }
        if (todo.size() + node.children.size() > tree.block_count) fail("unsupported_skin", "Invalid skeleton tree");
        for (const auto id : node.children) todo.push_back({id, world});
    }
    if (resolved != count) fail("unsupported_skin", "Missing skeleton bone");
    return result;
}

// Decode precisely the supported common AV prefix. No Mat4 is constructed;
// finite serialized bits remain file facts, including signed zero/subnormals.
StarfieldGraphObject read_graph_object(Reader& reader, const Block& block, const Header& header,
                                      uint64_t& reference_count) {
    StarfieldGraphObject object;
    object.block = block.index;
    object.kind = block.type == "BSGeometry" ? StarfieldGraphObjectKind::BSGeometry
                                            : StarfieldGraphObjectKind::NiNode;
    Net net = read_net(reader, block.offset, header, &reference_count);
    object.name_index = net.name_index;
    object.extra_refs = std::move(net.extras);
    object.controller = net.controller;
    object.flags = reader.u32();
    for (auto& bits : object.local_transform_bits) {
        const size_t offset = block.offset + reader.offset();
        bits = reader.u32();
        require_finite(std::bit_cast<float>(bits), "commonAV.transform", offset);
    }
    object.collision = read_ref(reader, block.offset, header.block_count, "collision").value;
    if (object.kind == StarfieldGraphObjectKind::NiNode) {
        const uint32_t count = reader.u32();
        if (count > kMaxChildren) {
            fail("resource_limit", "NiNode child count exceeds the reader budget",
                 Json::Object{{"section", "children"}, {"count", count}});
        }
        reader.require(checked_multiply(count, 4, "children"));
        claim_graph_references(count, reference_count);
        object.child_slots.reserve(count);
        for (uint32_t i = 0; i < count; ++i)
            object.child_slots.push_back(read_ref(reader, block.offset, header.block_count, "child").value);
        static_node_tail(reader,block,object.child_slots);
        if (reader.remaining() != 0) {
            fail("malformed_input", "NiNode does not consume its declared block size",
                 Json::Object{{"section", "NiNode"}, {"block", block.index},
                              {"remaining", reader.remaining()}});
        }
    }
    object.prefix = {block.offset, reader.offset()};
    object.opaque_tail = {block.offset + reader.offset(), reader.remaining()};
    return object;
}
} // namespace

static StarfieldRawGraph decode_graph(const FileData& nif, bool preview) {
    Header header = read_header(nif, HeaderUse::GraphPrefix);
    StarfieldRawGraph graph;
    graph.source = nif.source;
    graph.file_version = header.file_version;
    graph.endian = header.endian;
    graph.user = header.user;
    graph.bs_version = header.bs;
    graph.strings = std::move(header.raw_strings);
    graph.footer_roots = std::move(header.roots);
    graph.export_data_sf_range = header.export_data_sf_range;
    graph.export_data_sf = std::move(header.export_data_sf);
    graph.blocks.reserve(header.blocks.size());
    uint64_t reference_count = 0;
    for (const Block& block : header.blocks) {
        graph.blocks.push_back({block.index, block.type, {block.offset, block.size}});
        const bool node=block.type=="NiNode" || (preview && preview_node(block.type));
        if (!node && block.type != "BSGeometry" &&
            block.type != "BSXFlags" && block.type != "NiIntegerExtraData") continue;
        Reader reader(std::span<const uint8_t>(nif.bytes).subspan(block.offset, block.size), block.type);
        if (node || block.type == "BSGeometry") {
            graph.objects.push_back(read_graph_object(reader, block, header, reference_count));
        } else {
            if (block.size != 8) {
                fail("malformed_input", "Integer extra data requires an exact eight-byte body",
                     Json::Object{{"block", block.index}, {"type", block.type}, {"size", block.size}});
            }
            const uint32_t name_index = reader.u32();
            if (name_index != kNoRef && name_index >= header.string_count) {
                fail("malformed_input", "Integer extra data Name string index is out of range",
                     Json::Object{{"block", block.index}, {"index", name_index},
                                  {"string_count", header.string_count}});
            }
            graph.integer_extras.push_back({block.index, name_index, reader.u32(),
                                           {block.offset, block.size}});
        }
    }
    return graph;
}

StarfieldRawGraph read_starfield_raw_graph(const FileData& nif) { return decode_graph(nif,false); }

StarfieldGeometryBinding read_starfield_geometry_binding(const FileData& nif,
                                                        uint32_t geometry_block,
                                                        uint32_t mesh_slot,
                                                        bool preview_allow_unnamed_material,
                                                        const FileData* race_skeleton,
                                                        const std::map<std::string,Mat4>* idle) {
    const Header header = read_header(nif);
    if (header.roots.empty()) {
        fail("unreachable_geometry", "NIF has no roots");
    }
    if (geometry_block >= header.block_count) {
        fail("invalid_arguments", "geometry_block is out of range",
             Json::Object{{"geometry_block", geometry_block}, {"block_count", header.block_count}});
    }
    if (header.blocks[geometry_block].type != "BSGeometry") {
        fail("invalid_arguments", "Selected block is not a BSGeometry",
             Json::Object{{"geometry_block", geometry_block},
                          {"block_type", header.blocks[geometry_block].type}});
    }
    if (mesh_slot >= 4) {
        fail("invalid_arguments", "mesh_slot must be in [0,3]",
             Json::Object{{"mesh_slot", mesh_slot}});
    }

    // Parse every NiNode so the parent graph is complete, not just the selected branch.
    std::vector<Node> nodes(header.block_count);
    std::vector<uint8_t> is_node(header.block_count, 0);
    for (const Block& block : header.blocks) {
        if (block.type != "NiNode" && !(preview_allow_unnamed_material&&preview_node(block.type))) continue;
        Reader block_reader(std::span<const uint8_t>(nif.bytes).subspan(block.offset, block.size),block.type);
        nodes[block.index] = read_node(block_reader, block.offset, block, header,preview_allow_unnamed_material);
        is_node[block.index] = 1;
    }

    const Block& geometry_block_data = header.blocks[geometry_block];
    Reader geometry_reader(
        std::span<const uint8_t>(nif.bytes).subspan(geometry_block_data.offset,
                                                    geometry_block_data.size),
        "BSGeometry");
    Geometry geometry = read_geometry(geometry_reader, geometry_block_data.offset,
                                      geometry_block_data, header);
    if (geometry.net.controller != kNoRef) {
        fail("unsupported_controller", "Selected geometry has a time controller",
             Json::Object{{"geometry_block", geometry_block},
                          {"controller", geometry.net.controller}});
    }
    if (geometry.skin != kNoRef && (!preview_allow_unnamed_material||
        header.blocks[geometry.skin].type!="BSSkin::Instance")) {
        fail("unsupported_skin", "Selected geometry has a skin reference",
             Json::Object{{"geometry_block", geometry_block}, {"skin", geometry.skin}});
    }
    if (geometry.alpha != kNoRef) {
        fail("unsupported_alpha", "Selected geometry has an alpha property",
             Json::Object{{"geometry_block", geometry_block}, {"alpha", geometry.alpha}});
    }
    if (geometry.shader == kNoRef) {
        fail("missing_shader", "Selected geometry has no shader property",
             Json::Object{{"geometry_block", geometry_block}});
    }

    // Unique root-to-selected simple path through supported NiNode parents.
    std::vector<std::vector<uint32_t>> paths;
    std::vector<uint32_t> opaque_frontier;
    std::vector<uint8_t> on_path(header.block_count, 0);
    uint64_t expansions = 0;
    for (uint32_t root : header.roots) {
        if (root == geometry_block) {
            paths.push_back({root});
            if (paths.size() > 1) {
                fail("ambiguous_geometry_path", "Selected geometry has more than one root path");
            }
            continue;
        }
        if (!is_node[root]) {
            if (header.blocks[root].type != "BSGeometry") add_unique(opaque_frontier, root);
            continue;
        }
        std::vector<uint32_t> stack_nodes{root};
        std::vector<size_t> stack_next{0};
        std::vector<uint32_t> path{root};
        on_path[root] = 1;
        while (!stack_nodes.empty()) {
            const uint32_t node_index = stack_nodes.back();
            const auto& children = nodes[node_index].children;
            if (stack_next.back() >= children.size()) {
                on_path[node_index] = 0;
                stack_nodes.pop_back();
                stack_next.pop_back();
                path.pop_back();
                continue;
            }
            const uint32_t child = children[stack_next.back()++];
            if(child==kNoRef)continue;
            if (++expansions > kMaxPathExpansions) {
                fail("resource_limit", "NIF parent-path search exceeded the traversal budget");
            }
            if (child == geometry_block) {
                path.push_back(child);
                paths.push_back(path);
                path.pop_back();
                if (paths.size() > 1) {
                    fail("ambiguous_geometry_path", "Selected geometry has more than one root path");
                }
                continue;
            }
            if (!is_node[child]) {
                if (header.blocks[child].type != "BSGeometry") add_unique(opaque_frontier, child);
                continue;
            }
            if (on_path[child]) {
                fail("geometry_cycle", "NIF parent graph contains a cycle",
                     Json::Object{{"node", child}, {"path_length", path.size()}});
            }
            on_path[child] = 1;
            stack_nodes.push_back(child);
            stack_next.push_back(0);
            path.push_back(child);
        }
    }
    // A supported path does not prove uniqueness while an unknown parent frontier
    // remains reachable: the frontier may also contain the selected geometry.
    // Known unselected BSGeometry leaves are not frontiers. Any other unresolved
    // reachable parent frontier is conservatively rejected before matrix/static
    // evaluation.
    if (!opaque_frontier.empty()) {
        Json frontier = Json::array();
        for (uint32_t index : opaque_frontier) frontier.push_back(index);
        fail("unsupported_parent_frontier",
             "Selected geometry cannot exclude an unknown parent frontier",
             Json::Object{{"geometry_block", geometry_block},
                          {"frontier", std::move(frontier)},
                          {"supported_paths", paths.size()}});
    }
    if (paths.empty()) {
        fail("unreachable_geometry", "Selected geometry is not reachable from any root",
             Json::Object{{"geometry_block", geometry_block}});
    }
    const std::vector<uint32_t>& path = paths.front();
    Mat4 root_transform; // identity
    for (uint32_t node_index : path) {
        if (node_index == geometry_block) {
            if ((geometry.flags & kAvHidden) != 0) {
                fail("hidden_geometry", "Selected geometry is hidden",
                     Json::Object{{"geometry_block", geometry_block}, {"flags", geometry.flags}});
            }
            root_transform = multiply(root_transform, geometry.local);
            continue;
        }
        const Node& node = nodes[node_index];
        if ((node.flags & kAvHidden) != 0) {
            fail("hidden_geometry", "Selected geometry has a hidden parent",
                 Json::Object{{"node", node_index}, {"flags", node.flags}});
        }
        if (node.net.controller != kNoRef) {
            fail("unsupported_controller", "Selected geometry has a controlled parent",
                 Json::Object{{"node", node_index}, {"controller", node.net.controller}});
        }
        root_transform = multiply(root_transform, node.local);
    }
    bool finite_matrix = true;
    for (float value : root_transform.m) finite_matrix = finite_matrix && std::isfinite(value);
    if (!finite_matrix) {
        fail("malformed_input", "NIF-root transform is not finite",
             Json::Object{{"geometry_block", geometry_block}});
    }
    const double determinant = determinant3(root_transform);
    if (!std::isfinite(determinant)) {
        fail("malformed_input", "NIF-root determinant is not finite",
             Json::Object{{"geometry_block", geometry_block}});
    }
    if (determinant <= 0.0) {
        fail("negative_determinant", "Selected geometry has a non-positive NIF-root determinant",
             Json::Object{{"geometry_block", geometry_block}, {"determinant", determinant}});
    }

    const Block& shader_block_data = header.blocks[geometry.shader];
    if (shader_block_data.type != "BSLightingShaderProperty") {
        fail("unsupported_shader", "Selected shader is not a BSLightingShaderProperty",
             Json::Object{{"shader_block", geometry.shader},
                          {"block_type", shader_block_data.type}});
    }
    Reader shader_reader(
        std::span<const uint8_t>(nif.bytes).subspan(shader_block_data.offset,
                                                    shader_block_data.size),
        "BSLightingShaderProperty");
    Shader shader = read_shader(shader_reader, shader_block_data.offset, shader_block_data, header,
        preview_allow_unnamed_material);

    if (!geometry.slots[mesh_slot].present) {
        fail("missing_geometry_slot", "Selected mesh slot is absent",
             Json::Object{{"geometry_block", geometry_block}, {"mesh_slot", mesh_slot}});
    }

    StarfieldGeometryBinding binding;
    binding.source = nif.source;
    binding.geometry_block = geometry_block;
    binding.mesh_slot = mesh_slot;
    binding.shader_block = geometry.shader;
    binding.name = geometry.net.name;
    binding.logical_material = shader.material;
    binding.nif_root_transform = root_transform;
    for (size_t i = 0; i < geometry.slots.size(); ++i) {
        const Slot& slot = geometry.slots[i];
        binding.mesh_slots[i] = StarfieldMeshSlot{slot.present, slot.index_count,
                                                  slot.vertex_count, slot.mesh_flags,
                                                  slot.logical_mesh};
    }
    binding.static_lighting_property = true;
    if(geometry.skin!=kNoRef) {
        // BSSkin::Instance / BoneData: local node refs or an external SkinAttach
        // name table. Both use the same NiBound + skin-to-bone matrix layout.
        try {
            auto reader_for=[&](const Block& b){return Reader(std::span(nif.bytes).subspan(b.offset,b.size),b.type);};
            const auto nr=header.block_count;
            const auto& instance=header.blocks[geometry.skin];auto sr=reader_for(instance);
            const auto skeleton=read_ref(sr,instance.offset,nr,"skeleton root").value;
            const auto data=read_ref(sr,instance.offset,nr,"bone data").value;
            const auto count=sr.u32();
            if(skeleton==kNoRef||data==kNoRef||!is_node[skeleton]||
               header.blocks[data].type!="BSSkin::BoneData"||!count||count>4096)throw Error("unsupported_skin","unresolved local skeleton");
            std::vector<uint32_t> bones;bones.reserve(count);
            for(uint32_t k=0;k<count;++k)bones.push_back(read_ref(sr,instance.offset,nr,"bone").value);
            if(sr.u32()!=0||sr.remaining()!=0)throw Error("unsupported_skin","separate bone scales unsupported");
            auto br=reader_for(header.blocks[data]);
            if(br.u32()!=count||br.remaining()!=uint64_t(count)*68)throw Error("unsupported_skin","bone transform extent unknown");
            std::vector<uint32_t> parent(nr,kNoRef);
            for(const auto& node:nodes)for(auto child:node.children)if(child!=kNoRef) {
                if(parent[child]!=kNoRef)throw Error("unsupported_skin","ambiguous local bone hierarchy");
                parent[child]=node.index;
            }
            const auto& m=root_transform.m;const double det=determinant3(root_transform);
            Mat4 inv;
            for(unsigned row=0;row<3;++row)for(unsigned col=0;col<3;++col) {
                const unsigned a=(col+1)%3,b=(col+2)%3,c=(row+1)%3,d=(row+2)%3;
                inv.m[4*row+col]=float((double(m[4*a+c])*m[4*b+d]-double(m[4*a+d])*m[4*b+c])/det);
            }
            for(unsigned k=0;k<3;++k)inv.m[4*k+3]=-(inv.m[4*k]*m[3]+inv.m[4*k+1]*m[7]+inv.m[4*k+2]*m[11]);
            const bool external=race_skeleton&&std::all_of(bones.begin(),bones.end(),[](auto b){return b==kNoRef;});
            const auto rig=external?race_bones(*race_skeleton,nif,header,geometry,count,idle):std::vector<Mat4>{};
            auto local_bone=[&](uint32_t bone) {
                std::vector<uint32_t> turns;bool under_skeleton=false;
                for(auto node=bone;node!=kNoRef;node=parent[node]) {
                    if(!is_node[node]||turns.size()>=256)throw Error("unsupported_skin","local bone path not resolved");
                    under_skeleton|=node==skeleton;turns.push_back(node);
                }
                if(!under_skeleton||turns.back()!=path.front())throw Error("unsupported_skin","bone uses an external root");
                Mat4 bone_world;for(auto i=turns.rbegin();i!=turns.rend();++i)bone_world=multiply(bone_world,nodes[*i].local);
                return bone_world;
            };
            std::vector<Mat4> palette;palette.reserve(count);
            for(uint32_t index=0;index<count;++index) {
                const auto bone_world=external?rig[index]:local_bone(bones[index]);
                br.skip(16);std::array<float,9> rotation;for(float& f:rotation)f=br.f32();
                const Vec3 translation{br.f32(),br.f32(),br.f32()};const float scale=br.f32();
                if(!std::isfinite(scale)||scale<=0)throw Error("unsupported_skin","invalid bind scale");
                auto remap=multiply(multiply(inv,bone_world),make_nif_transform(translation,rotation,scale));
                if(determinant3(remap)<=0)throw Error("unsupported_skin","invalid bind transform");
                palette.push_back(remap);
            }
            binding.bind_skin_transforms=std::move(palette);
            binding.race_skeleton_bound=external;
        } catch(const Error&) { /* no partial palette escapes */ }
    }

    // The export and discovery callers consume the typed binding, not the
    // selected-geometry diagnostic directory. Keeping a copy on every surface
    // turns large room shells into O(geometries * blocks) retained JSON.
    if (preview_allow_unnamed_material) return binding;

    Json blocks_json = Json::array();
    for (const Block& block : header.blocks) {
        blocks_json.push_back(Json::Object{{"index", block.index}, {"type", block.type},
                                           {"offset", block.offset}, {"size", block.size}});
    }
    Json export_info = Json::array();
    export_info.push_back(text_json(header.export0));
    export_info.push_back(text_json(header.export1));
    Json path_nodes = Json::array();
    for (uint32_t node_index : path) {
        if (node_index == geometry_block) continue;
        const Node& node = nodes[node_index];
        Json raw = Json::array();
        for (float value : node.raw) raw.push_back(value);
        Json children = Json::array();
        for (uint32_t child : node.children) children.push_back(child);
        path_nodes.push_back(Json::Object{
            {"index", node.index}, {"name", node.net.name}, {"flags", node.flags},
            {"controller", node.net.controller}, {"collision", node.collision},
            {"children", std::move(children)}, {"transform", std::move(raw)},
            {"matrix", matrix_json(node.local)}});
    }
    Json slots_json = Json::array();
    for (size_t i = 0; i < geometry.slots.size(); ++i) {
        const Slot& slot = geometry.slots[i];
        slots_json.push_back(Json::Object{
            {"slot", i}, {"present", slot.present}, {"index_count", slot.index_count},
            {"vertex_count", slot.vertex_count}, {"mesh_flags", slot.mesh_flags},
            {"authored_mesh", slot.authored_mesh}, {"logical_mesh", slot.logical_mesh},
            {"presence_offset", slot.presence_offset},
            {"declaration_offset", slot.declaration_offset},
            {"mesh_name_offset", slot.name_offset}, {"end_offset", slot.end_offset}});
    }
    Json unselected = Json::array();
    for (const Block& block : header.blocks) {
        if (block.type == "BSGeometry" && block.index != geometry_block) {
            unselected.push_back(block.index);
        }
    }
    Json unconsumed = Json::array();
    for (const char* note : {
             "other BSGeometry draw blocks are inventoried but not decoded",
             "the BSLightingShaderProperty body after its NiObjectNET prefix is not consumed",
             "collision references are recorded but not consumed or executed",
             "shader material evaluation, textures, layers and rendering are outside this binding"}) {
        unconsumed.push_back(note);
    }
    Json raw = Json::array();
    for (float value : geometry.raw) raw.push_back(value);
    Json sphere = Json::array();
    for (float value : geometry.sphere) sphere.push_back(value);
    Json bound = Json::array();
    for (float value : geometry.bound) bound.push_back(value);
    Json selected = Json::Object{
        {"geometry_block", geometry_block},
        {"mesh_slot", mesh_slot},
        {"name_index", geometry.net.name_index},
        {"name", geometry.net.name},
        {"flags", geometry.flags},
        {"inline_geometry", (geometry.flags & kAvInlineGeometry) != 0},
        {"transform", std::move(raw)},
        {"matrix", matrix_json(geometry.local)},
        {"sphere", std::move(sphere)},
        {"bound_center_half_extent", std::move(bound)},
        {"collision", geometry.collision},
        {"skin", geometry.skin},
        {"shader", geometry.shader},
        {"alpha", geometry.alpha},
        {"slots", std::move(slots_json)},
        {"block_offset", geometry_block_data.offset},
        {"block_size", geometry_block_data.size},
        {"flags_offset", geometry.flags_offset},
        {"transform_offset", geometry.transform_offset},
        {"collision_offset", geometry.collision_offset},
        {"sphere_offset", geometry.sphere_offset},
        {"bound_offset", geometry.bound_offset},
        {"skin_offset", geometry.skin_offset},
        {"shader_offset", geometry.shader_offset},
        {"alpha_offset", geometry.alpha_offset},
        {"slots_offset", geometry.slots_offset}};
    Json shader_json = Json::Object{
        {"block", shader.block},
        {"type", shader_block_data.type},
        {"name_index", shader.net.name_index},
        {"name", shader.net.name},
        {"material", shader.material},
        {"controller", shader.net.controller},
        {"extra_data", Json::array()},
        {"opaque_start", shader.opaque_start},
        {"opaque_bytes", shader.opaque_bytes},
        {"alpha_state", "not serialized in the consumed NiObjectNET prefix"},
        {"skin_state", "not serialized on BSLightingShaderProperty"}};
    {
        Json extras = Json::array();
        for (uint32_t extra : shader.net.extras) extras.push_back(extra);
        shader_json["extra_data"] = std::move(extras);
    }
    binding.metadata = Json::Object{
        {"format", "starfield-bs173-selected-geometry-binding/v1"},
        {"header", Json::Object{
             {"file_version", header.file_version},
             {"endian", header.endian},
             {"user", header.user},
             {"bs_version", header.bs},
             {"block_count", header.block_count},
             {"creator", text_json(header.creator)},
             {"unk_int1", header.unk_int1},
             {"export_info", std::move(export_info)},
             {"type_count", header.type_count},
             {"string_count", header.string_count},
             {"max_string_length", header.max_string_length},
             {"group_count", header.group_count},
             {"blocks_start", header.blocks_start},
             {"footer_offset", header.footer_offset},
             {"eof", header.eof},
             {"roots", Json::Array(header.roots.begin(), header.roots.end())}}},
        {"blocks", std::move(blocks_json)},
        {"selected", std::move(selected)},
        {"parent_path", Json::Array(path.begin(), path.end())},
        {"path_nodes", std::move(path_nodes)},
        {"shader", std::move(shader_json)},
        {"unselected_draws", std::move(unselected)},
        {"nif_root_transform", matrix_json(root_transform)},
        {"determinant", determinant},
        {"static_lighting_property", true},
        {"unconsumed", std::move(unconsumed)},
        {"scope", std::string(kScope)}};
    return binding;
}

Json starfield_geometry_binding_to_json(const StarfieldGeometryBinding& binding) {
    Json slots = Json::array();
    for (const auto& slot : binding.mesh_slots) {
        slots.push_back(Json::Object{{"present", slot.present},
                                     {"index_count", slot.index_count},
                                     {"vertex_count", slot.vertex_count},
                                     {"mesh_flags", slot.mesh_flags},
                                     {"logical_mesh", slot.logical_mesh}});
    }
    return Json::Object{
        {"source", source_json(binding.source)},
        {"geometry_block", binding.geometry_block},
        {"mesh_slot", binding.mesh_slot},
        {"shader_block", binding.shader_block},
        {"name", binding.name},
        {"logical_material", binding.logical_material},
        {"nif_root_transform", matrix_json(binding.nif_root_transform)},
        {"mesh_slots", std::move(slots)},
        {"static_lighting_property", binding.static_lighting_property},
        {"metadata", binding.metadata},
        {"scope", std::string(kScope)}};
}

namespace {
[[noreturn]] void diagnostic_error(const Error& error, const FileData& nif, uint32_t root,
                                  uint32_t block, uint32_t slot, std::string_view stage) {
    fail(error.code(), error.what(), Json::Object{
        {"logical_nif", nif.source.logical_path}, {"nif_sha256", nif.source.sha256},
        {"root_block", root}, {"geometry_block", block == kNoRef ? Json(nullptr) : Json(block)},
        {"mesh_slot", slot}, {"stage", stage}, {"cause", error.context()}});
}

Mat4 diagnostic_local(const StarfieldGraphObject& object) {
    std::array<float,13> raw;
    for (size_t i = 0; i < raw.size(); ++i) raw[i] = std::bit_cast<float>(object.local_transform_bits[i]);
    return make_nif_transform({raw[0], raw[1], raw[2]},
        {raw[3], raw[4], raw[5], raw[6], raw[7], raw[8], raw[9], raw[10], raw[11]}, raw[12]);
}

void validate_diagnostic_transform(const Mat4& matrix) {
    for (float value : matrix.m) {
        if (!std::isfinite(value)) fail("malformed_input", "Diagnostic serialized transform is not finite");
    }
    if (matrix.m[12] != 0 || matrix.m[13] != 0 || matrix.m[14] != 0 || matrix.m[15] != 1)
        fail("malformed_input", "Diagnostic serialized transform is not affine");
    const double determinant = determinant3(matrix);
    if (!std::isfinite(determinant)) fail("malformed_input", "Diagnostic serialized determinant is not finite");
    if (determinant <= 0)
        fail("negative_determinant", "Diagnostic serialized transform has a non-positive determinant",
             Json::Object{{"determinant", determinant}});
}

// Read only the range AFTER the recorded common-AV prefix. The structural
// reader has already validated the header, Name table and prefix references;
// its raw string table is not the legacy selected Header::strings container.
Geometry read_diagnostic_tail(const FileData& nif, const StarfieldRawGraph& graph,
                               const StarfieldGraphBlock& block, const StarfieldGraphObject& object,
                               uint32_t& error_slot,bool export_preview) {
    const auto& range = block.range;
    if (range.offset > nif.bytes.size() || range.bytes > nif.bytes.size() - range.offset ||
        object.prefix.offset != range.offset || object.prefix.bytes > range.bytes ||
        object.opaque_tail.offset != range.offset + object.prefix.bytes ||
        object.opaque_tail.bytes != range.bytes - object.prefix.bytes)
        fail("malformed_input", "Recorded diagnostic geometry ranges disagree with the input");
    if ((object.flags & kAvInlineGeometry) != 0)
        fail("unsupported_inline_geometry", "Retained diagnostic geometry has inline mesh data");
    Reader reader(std::span<const uint8_t>(nif.bytes).subspan(
                      static_cast<size_t>(range.offset), static_cast<size_t>(range.bytes)), "diagnostic BSGeometry tail");
    reader.seek(static_cast<size_t>(object.prefix.bytes));
    const size_t base = static_cast<size_t>(range.offset);
    Geometry geometry;
    geometry.index = block.index;
    geometry.flags = object.flags;
    geometry.collision = object.collision;
    geometry.sphere_offset = base + reader.offset();
    for (float& value : geometry.sphere) {
        const size_t at = base + reader.offset(); value = reader.f32();
        require_finite(value, "BSGeometry.bounding_sphere", at);
    }
    geometry.bound_offset = base + reader.offset();
    for (size_t i = 0; i < geometry.bound.size(); ++i) {
        const size_t at = base + reader.offset(); geometry.bound[i] = reader.f32();
        require_finite(geometry.bound[i], "BSGeometry.bounding_box", at);
        if (i >= 3 && geometry.bound[i] < 0)
            fail("malformed_input", "Diagnostic bounding box half extent is negative",
                 Json::Object{{"source_offset", at}});
    }
    const auto count = static_cast<uint32_t>(graph.blocks.size());
    geometry.skin_offset = base + reader.offset();
    geometry.skin = read_ref(reader, base, count, "skin").value;
    geometry.shader_offset = base + reader.offset();
    geometry.shader = read_ref(reader, base, count, "shader").value;
    geometry.alpha_offset = base + reader.offset();
    geometry.alpha = read_ref(reader, base, count, "alpha").value;
    if (geometry.skin != kNoRef && (!export_preview||graph.blocks[geometry.skin].type!="BSSkin::Instance"))
        fail("unsupported_skin", "Retained diagnostic geometry has a skin reference");
    geometry.slots_offset = base + reader.offset();
    for (uint32_t slot = 0; slot < geometry.slots.size(); ++slot) {
        error_slot = slot;
        Slot& info = geometry.slots[slot];
        info.presence_offset = base + reader.offset();
        const uint8_t present = reader.u8();
        if (present > 1)
            fail("malformed_input", "Diagnostic mesh slot presence is not zero or one",
                 Json::Object{{"source_offset", info.presence_offset}, {"presence", present}});
        info.present = present == 1;
        if (info.present) {
            info.declaration_offset = base + reader.offset();
            info.index_count = reader.u32(); info.vertex_count = reader.u32(); info.mesh_flags = reader.u32();
            if (!info.index_count || info.index_count % 3 != 0 || info.index_count > kMaxIndices)
                fail("malformed_input", "Diagnostic slot index count is invalid",
                     Json::Object{{"index_count", info.index_count}, {"source_offset", info.declaration_offset}});
            if (!info.vertex_count || info.vertex_count > kMaxVertices)
                fail("malformed_input", "Diagnostic slot vertex count is invalid",
                     Json::Object{{"vertex_count", info.vertex_count}, {"source_offset", info.declaration_offset + 4}});
            info.name_offset = base + reader.offset();
            const Text text = read_text(reader, 4, 1024 * 1024, true, "slot.mesh_path");
            if (text.value.empty()) fail("malformed_input", "Present diagnostic slot has an empty mesh path");
            info.authored_mesh = text.value;
            info.logical_mesh = normalize_geometry_path(text.value);
        }
        info.end_offset = base + reader.offset();
    }
    error_slot = 0;
    if (reader.remaining())
        fail("malformed_input", "Diagnostic geometry tail does not consume its declared block",
             Json::Object{{"remaining", reader.remaining()}, {"source_offset", base + reader.offset()}});
    if (!geometry.slots[0].present)
        fail("missing_geometry_slot", "Retained diagnostic geometry has no slot zero");
    return geometry;
}

Json diagnostic_tail_facts(const FileData& nif, const StarfieldGraphBlock& block, const StarfieldGraphObject& object,
                            const Geometry& tail, const std::vector<uint32_t>& path) {
    Json slots = Json::array();
    for (size_t i = 0; i < tail.slots.size(); ++i) {
        const auto& slot = tail.slots[i];
        slots.push_back(Json::Object{{"slot", i}, {"present", slot.present},
            {"index_count", slot.index_count}, {"vertex_count", slot.vertex_count}, {"mesh_flags", slot.mesh_flags},
            {"authored_mesh", slot.authored_mesh}, {"logical_mesh", slot.logical_mesh},
            {"mesh_path_raw_hex", slot.present
                 ? Json(hex(std::span<const uint8_t>(nif.bytes).subspan(
                       slot.name_offset + 4, slot.end_offset - slot.name_offset - 4))) : Json(nullptr)},
            {"presence_offset", slot.presence_offset}, {"declaration_offset", slot.declaration_offset},
            {"mesh_name_offset", slot.name_offset}, {"end_offset", slot.end_offset}});
    }
    return Json::Object{
        {"block_offset", block.range.offset}, {"block_size", block.range.bytes},
        {"prefix_end", object.opaque_tail.offset}, {"tail_bytes", object.opaque_tail.bytes},
        {"name_index", object.name_index == kNoRef ? Json(nullptr) : Json(object.name_index)},
        {"extra_refs", Json::Array(object.extra_refs.begin(), object.extra_refs.end())},
        {"collision", object.collision}, {"skin", tail.skin}, {"shader", tail.shader}, {"alpha", tail.alpha},
        {"sphere", Json::Array(tail.sphere.begin(), tail.sphere.end())},
        {"bound_center_half_extent", Json::Array(tail.bound.begin(), tail.bound.end())},
        {"sphere_offset", tail.sphere_offset}, {"bound_offset", tail.bound_offset},
        {"skin_offset", tail.skin_offset}, {"shader_offset", tail.shader_offset}, {"alpha_offset", tail.alpha_offset},
        {"slots_offset", tail.slots_offset}, {"slots", std::move(slots)},
        {"serialized_path", Json::Array(path.begin(), path.end())},
        {"tail_complete", true}, {"shader_evaluated", false}, {"material_qualified", false}};
}
} // namespace

StarfieldDiagnosticBinding read_starfield_diagnostic_binding(const FileData& nif, uint32_t root_block,
    bool preview_ignore_root_extras) {
    StarfieldDiagnosticBinding binding;
    binding.source = nif.source; binding.root_block = root_block;
    try {
        binding.raw_graph = decode_graph(nif,preview_ignore_root_extras);
        binding.membership = build_starfield_normal_membership(binding.raw_graph, root_block, preview_ignore_root_extras);
    } catch (const Error& error) {
        diagnostic_error(error, nif, root_block, kNoRef, 0, "structure-membership");
    }
    const auto& graph = binding.raw_graph;
    const size_t count = graph.blocks.size();
    std::vector<const StarfieldGraphObject*> objects(count, nullptr);
    for (const auto& object : graph.objects) objects[object.block] = &object;
    std::vector<uint32_t> parents(count, kNoRef);
    for (const auto& node : binding.membership.derived_nodes) parents[node.block] = node.derived_parent;
    std::vector<uint8_t> retained(count, 0), composed(count, 0);
    for (uint32_t block : binding.membership.retained_blocks) retained[block] = 1;
    std::vector<Mat4> matrices(count);
    uint64_t path_steps = 0;
    // The raw directory is in stable block order; membership traversal order is
    // not a draw selector. In particular visited_blocks is NOT the retained set.
    for (const auto& block : graph.blocks) {
        if (!retained[block.index] || block.type != "BSGeometry") continue;
        uint32_t error_slot = 0;
        try {
            const auto& object = *objects[block.index];
            std::vector<uint32_t> path;
            for (uint32_t current = block.index; current != kNoRef; current = parents[current]) {
                if (++path_steps > kMaxPathExpansions)
                    fail("resource_limit", "Diagnostic serialized paths exceed the traversal budget");
                if (current >= count || !retained[current] || !objects[current])
                    fail("malformed_graph", "Retained diagnostic path has no decoded object");
                const auto& ancestor = *objects[current];
                if (ancestor.controller != kNoRef)
                    fail("unsupported_controller", "Retained diagnostic geometry has a controlled path",
                         Json::Object{{"path_block", current}, {"controller", ancestor.controller}});
                path.push_back(current);
            }
            if (path.empty() || path.back() != root_block)
                fail("malformed_graph", "Retained diagnostic geometry has no path to the explicit root");
            std::reverse(path.begin(), path.end());
            for (uint32_t current : path) {
                if (composed[current]) continue;
                const Mat4 local = diagnostic_local(*objects[current]);
                const uint32_t parent = parents[current];
                matrices[current] = parent == kNoRef ? local : multiply(matrices[parent], local);
                composed[current] = 1;
            }
            validate_diagnostic_transform(matrices[block.index]);
            const Geometry tail = read_diagnostic_tail(nif, graph, block, object, error_slot, preview_ignore_root_extras);
            StarfieldDiagnosticGeometry geometry;
            geometry.block = block.index; geometry.mesh_slot = 0;
            geometry.serialized_transform = matrices[block.index];
            geometry.flags = object.flags; geometry.controller = object.controller;
            geometry.skin = tail.skin; geometry.shader = tail.shader; geometry.alpha = tail.alpha;
            geometry.source_facts = diagnostic_tail_facts(nif, block, object, tail, path);
            if (object.name_index != kNoRef) {
                const auto& name = graph.strings[object.name_index];
                geometry.source_facts["name_raw_hex"] = hex(name.raw);
                geometry.source_facts["name_valid_utf8"] = name.valid_utf8;
                if (name.valid_utf8) geometry.name.assign(name.raw.begin(), name.raw.end());
            }
            for (size_t i = 0; i < tail.slots.size(); ++i) {
                const auto& slot = tail.slots[i];
                geometry.mesh_slots[i] = {slot.present, slot.index_count, slot.vertex_count,
                                          slot.mesh_flags, slot.logical_mesh};
            }
            binding.geometries.push_back(std::move(geometry));
        } catch (const Error& error) {
            diagnostic_error(error, nif, root_block, block.index, error_slot, "retained-geometry");
        }
    }
    return binding;
}

Json starfield_diagnostic_binding_to_json(const StarfieldDiagnosticBinding& binding) {
    Json geometries = Json::array();
    for (const auto& geometry : binding.geometries) {
        Json slots = Json::array();
        for (const auto& slot : geometry.mesh_slots)
            slots.push_back(Json::Object{{"present", slot.present}, {"index_count", slot.index_count},
                {"vertex_count", slot.vertex_count}, {"mesh_flags", slot.mesh_flags}, {"logical_mesh", slot.logical_mesh}});
        geometries.push_back(Json::Object{{"block", geometry.block}, {"mesh_slot", geometry.mesh_slot},
            {"name", geometry.name}, {"serialized_transform", matrix_json(geometry.serialized_transform)},
            {"flags", geometry.flags}, {"controller", geometry.controller}, {"skin", geometry.skin},
            {"shader", geometry.shader}, {"alpha", geometry.alpha}, {"mesh_slots", std::move(slots)},
            {"source_facts", geometry.source_facts}});
    }
    return Json::Object{{"schema", "starfield-diagnostic-binding-v1"}, {"mode", "geometry-diagnostic-v1"},
        {"source", source_json(binding.source)}, {"root_block", binding.root_block},
        {"raw_graph", starfield_raw_graph_to_json(binding.raw_graph)},
        {"membership", starfield_membership_to_json(binding.membership)}, {"geometries", std::move(geometries)},
        {"scope", "all retained static external slot0 declarations; serialized root included once; no runtime reset, REFR/world or material evaluation"},
        {"material_qualified", false}, {"world_transform_computed", false}, {"runtime_observed", false}};
}
} // namespace bgs::scene

