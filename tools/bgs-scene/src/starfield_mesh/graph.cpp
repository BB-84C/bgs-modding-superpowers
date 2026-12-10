#include "bgs_scene/starfield_graph.hpp"

namespace bgs::scene {
namespace {
Json range_json(const StarfieldGraphRange& range) {
    return Json::Object{{"offset", range.offset}, {"bytes", range.bytes}};
}
Json source_json(const SourceFile& source) {
    return Json::Object{{"logical_path", source.logical_path},
                        {"physical_path", path_to_utf8(source.physical_path)},
                        {"size", source.size}, {"sha256", source.sha256}};
}
Json refs_json(const std::vector<uint32_t>& refs) {
    Json result = Json::array();
    for (uint32_t ref : refs) result.push_back(ref == starfield_graph_no_ref ? Json(nullptr) : Json(ref));
    return result;
}
Json bytes_json(const std::vector<uint8_t>& bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(bytes.size() * 2);
    for (uint8_t value : bytes) {
        hex += digits[value >> 4];
        hex += digits[value & 0xf];
    }
    return hex;
}
} // namespace

Json starfield_raw_graph_to_json(const StarfieldRawGraph& graph) {
    Json strings = Json::array();
    for (const auto& value : graph.strings) {
        strings.push_back(Json::Object{
            {"index", value.index}, {"length", value.raw.size()},
            {"length_offset", value.length_offset}, {"content_offset", value.content_offset},
            {"raw_hex", bytes_json(value.raw)}, {"valid_utf8", value.valid_utf8},
            {"text", value.valid_utf8 ? Json(std::string(value.raw.begin(), value.raw.end())) : Json(nullptr)}});
    }
    Json blocks = Json::array();
    for (const auto& block : graph.blocks) {
        const char* coverage = "opaque_body";
        if (block.type == "NiNode" || block.type == "BSXFlags" || block.type == "NiIntegerExtraData")
            coverage = "complete_supported_body";
        else if (block.type == "BSGeometry") coverage = "commonAV_prefix_only";
        blocks.push_back(Json::Object{{"index", block.index}, {"type", block.type},
                                      {"range", range_json(block.range)}, {"body_coverage", coverage}});
    }
    Json roots = Json::array();
    for (uint32_t root : graph.footer_roots) roots.push_back(root);
    Json objects = Json::array();
    for (const auto& object : graph.objects) {
        Json bits = Json::array();
        for (uint32_t value : object.local_transform_bits) bits.push_back(value);
        objects.push_back(Json::Object{
            {"block", object.block},
            {"kind", object.kind == StarfieldGraphObjectKind::NiNode ? "NiNode" : "BSGeometry"},
            {"name_index", object.name_index == starfield_graph_no_ref ? Json(nullptr) : Json(object.name_index)},
            {"extra_refs", refs_json(object.extra_refs)},
            {"controller", object.controller == starfield_graph_no_ref ? Json(nullptr) : Json(object.controller)},
            {"flags", object.flags}, {"local_transform_bits", std::move(bits)},
            {"collision", object.collision == starfield_graph_no_ref ? Json(nullptr) : Json(object.collision)},
            {"child_slots", refs_json(object.child_slots)}, {"prefix", range_json(object.prefix)},
            {"opaque_tail", range_json(object.opaque_tail)},
            {"body_complete", object.kind == StarfieldGraphObjectKind::NiNode}});
    }
    Json extras = Json::array();
    for (const auto& extra : graph.integer_extras) {
        extras.push_back(Json::Object{{"block", extra.block},
                                      {"name_index", extra.name_index == starfield_graph_no_ref
                                                         ? Json(nullptr) : Json(extra.name_index)},
                                      {"value", extra.value}, {"range", range_json(extra.range)}});
    }
    return Json::Object{
        {"format", "starfield-bs173-bs175-raw-prefix-graph/v1"}, {"source", source_json(graph.source)},
        {"header", Json::Object{{"file_version", graph.file_version}, {"endian", graph.endian},
                                 {"user", graph.user}, {"bs_version", graph.bs_version},
                                 {"block_count", graph.blocks.size()}}},
        {"strings", std::move(strings)}, {"blocks", std::move(blocks)}, {"footer_roots", std::move(roots)},
        {"objects", std::move(objects)}, {"integer_extras", std::move(extras)},
        {"export_data_sf", Json::Object{{"encoding", "raw_bytes"},
                                         {"range", range_json(graph.export_data_sf_range)},
                                         {"raw_hex", bytes_json(graph.export_data_sf)}}},
        {"world_transform_computed", false}, {"render_qualified", false},
        {"coverage", Json::Object{{"block_directory", "complete"},
                                   {"supported_object_classes", Json::Array{"NiNode", "BSGeometry"}},
                                   {"supported_integer_extras", Json::Array{"BSXFlags", "NiIntegerExtraData"}},
                                   {"other_bodies", "opaque_ranges_only"}}},
        {"scope", "conditional-membership raw serialized prefix only; opaque geometry tails and unsupported classes are not decoded"}};
}
} // namespace bgs::scene
