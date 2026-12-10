// In-memory wire fixtures only. No filesystem, provider, device or process IO.
#include "bgs_scene/starfield_graph.hpp"
#include "bgs_scene/starfield_geometry.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

using namespace bgs::scene;
namespace {
constexpr uint32_t none = starfield_graph_no_ref;
constexpr std::array<float, 13> identity{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
size_t checks{}, cases{};

void check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}
template<class F> void rejects(std::string_view code, F action) {
    try { action(); }
    catch (const Error& error) {
        check(error.code() == code, "unexpected typed rejection");
        return;
    }
    throw std::runtime_error("expected rejection: " + std::string(code));
}

struct Wire {
    std::vector<uint8_t> bytes;
    std::map<std::string, size_t> marks;
    void mark(const std::string& key) { marks[key] = bytes.size(); }
    void u8(uint8_t v) { bytes.push_back(v); }
    void u16(uint16_t v) { u8(uint8_t(v)); u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); }
    void f32(float v) { u32(std::bit_cast<uint32_t>(v)); }
    void raw(std::string_view text) { bytes.insert(bytes.end(), text.begin(), text.end()); }
    void append(const Wire& w) { bytes.insert(bytes.end(), w.bytes.begin(), w.bytes.end()); }
    void patch(const std::string& key, uint32_t v) {
        const size_t at = marks.at(key);
        if (at + 4 > bytes.size()) throw std::runtime_error("invalid fixture patch");
        for (size_t i = 0; i < 4; ++i) bytes[at + i] = uint8_t(v >> (8 * i));
    }
    static void text(Wire& w, std::string_view s, bool short_length = false) {
        if (short_length) {
            if (s.size() > 255) throw std::runtime_error("invalid short fixture string");
            w.u8(static_cast<uint8_t>(s.size()));
        } else w.u32(static_cast<uint32_t>(s.size()));
        w.raw(s);
    }
};

Wire av(uint32_t name, const std::vector<uint32_t>& extras = {}, uint32_t flags = 0xEu,
        uint32_t controller = none, uint32_t collision = none) {
    Wire w;
    w.mark("name"); w.u32(name);
    w.mark("extra_count"); w.u32(static_cast<uint32_t>(extras.size()));
    w.mark("extras"); for (uint32_t v : extras) w.u32(v);
    w.mark("controller"); w.u32(controller);
    w.mark("flags"); w.u32(flags);
    w.mark("transform"); for (float v : identity) w.f32(v);
    w.mark("collision"); w.u32(collision);
    return w;
}
Wire node(uint32_t name, const std::vector<uint32_t>& children,
          const std::vector<uint32_t>& extras = {}) {
    Wire w = av(name, extras);
    w.mark("child_count"); w.u32(static_cast<uint32_t>(children.size()));
    w.mark("children"); for (uint32_t v : children) w.u32(v);
    return w;
}
Wire integer(uint32_t name, uint32_t value) {
    Wire w; w.mark("name"); w.u32(name); w.u32(value); return w;
}
Wire selected_geometry(uint32_t name) {
    Wire w = av(name);
    for (float v : std::array<float, 4>{0, 0, 0, 1}) w.f32(v);
    for (float v : std::array<float, 6>{0, 0, 0, 1, 1, 1}) w.f32(v);
    w.u32(none); w.u32(2); w.u32(none); // skin, shader, alpha
    w.u8(1); w.u32(3); w.u32(3); w.u32(64);
    Wire::text(w, "synthetic/tri");
    w.u8(0); w.u8(0); w.u8(0);
    return w;
}

struct NifBuilder {
    uint32_t bs = 173;
    std::vector<std::string> types, strings;
    std::vector<uint16_t> indices;
    std::vector<Wire> blocks;
    std::vector<uint32_t> roots{0};
    std::string export_data;
    uint32_t max_length = none;
    void add(std::string type, Wire body) {
        auto found = std::find(types.begin(), types.end(), type);
        if (found == types.end()) { types.push_back(std::move(type)); found = types.end() - 1; }
        indices.push_back(static_cast<uint16_t>(found - types.begin()));
        blocks.push_back(std::move(body));
    }
    Wire build() const {
        Wire w;
        w.raw("Gamebryo File Format, Version 20.2.0.7\n");
        w.mark("version"); w.u32(0x14020007u);
        w.u8(1); w.mark("user"); w.u32(12);
        w.mark("block_count"); w.u32(static_cast<uint32_t>(blocks.size()));
        w.mark("bs"); w.u32(bs);
        Wire::text(w, "", true); w.u32(3); Wire::text(w, "", true);
        w.mark("export"); Wire::text(w, export_data, true);
        w.mark("type_count"); w.u16(static_cast<uint16_t>(types.size()));
        for (const auto& t : types) Wire::text(w, t);
        w.mark("type_indices"); for (uint16_t i : indices) w.u16(i);
        w.mark("block_sizes"); for (const auto& b : blocks) w.u32(static_cast<uint32_t>(b.bytes.size()));
        w.mark("string_count"); w.u32(static_cast<uint32_t>(strings.size()));
        uint32_t longest = 0;
        for (const auto& s : strings) longest = std::max(longest, static_cast<uint32_t>(s.size()));
        w.u32(max_length == none ? longest : max_length);
        for (size_t i = 0; i < strings.size(); ++i) {
            w.mark("string" + std::to_string(i)); Wire::text(w, strings[i]);
        }
        w.mark("group_count"); w.u32(0);
        for (size_t i = 0; i < blocks.size(); ++i) {
            w.mark("block" + std::to_string(i)); w.append(blocks[i]);
        }
        w.mark("root_count"); w.u32(static_cast<uint32_t>(roots.size()));
        w.mark("roots"); for (uint32_t r : roots) w.u32(r);
        return w;
    }
};

FileData file(const Wire& w) {
    FileData f;
    f.bytes = w.bytes;
    f.source.logical_path = "synthetic/graph.nif";
    f.source.size = f.bytes.size();
    return f;
}
NifBuilder fixture() {
    NifBuilder b;
    b.strings = {"root", "geometry", "materials/synthetic/test.mat"};
    b.add("NiNode", node(0, {1}));
    b.add("BSGeometry", selected_geometry(1));
    Wire shader; shader.u32(2); shader.u32(0); shader.u32(none);
    b.add("BSLightingShaderProperty", shader);
    return b;
}

void profiles_and_counterfactuals() {
    ++cases;
    auto b = fixture();
    auto f = file(b.build());
    check(read_starfield_geometry_binding(f, 1, 0).name == "geometry", "legacy positive control");
    const auto old_bytes = f.bytes;
    const auto graph = read_starfield_raw_graph(f);
    check(graph.bs_version == 173 && graph.objects.size() == 2, "173 prefix graph");
    check(graph.blocks.size() == 3 && graph.footer_roots == std::vector<uint32_t>{0}, "directory and roots");
    check(graph.objects[0].child_slots == std::vector<uint32_t>{1}, "ordered slots");
    check(graph.objects[1].opaque_tail.bytes == b.blocks[1].bytes.size() - 72, "geometry tail is opaque");
    check(f.bytes == old_bytes, "input not mutated");
    check(graph.source.logical_path == f.source.logical_path, "source identity retained");
    check(graph.blocks[0].range.offset == fixture().build().marks.at("block0") &&
          graph.objects[0].prefix.offset == graph.blocks[0].range.offset &&
          graph.objects[0].prefix.bytes == graph.blocks[0].range.bytes,
          "complete NiNode range is checked");
    b.bs = 175; f = file(b.build());
    check(read_starfield_raw_graph(f).bs_version == 175, "175 prefix admitted");
    // Slice 3 admitted BS175 in the selected binding, so the version gate must no longer fire.
    try { (void)read_starfield_geometry_binding(f, 1, 0); }
    catch (const Error& error) { check(error.code() != "unsupported_format", "175 must not be refused by the version gate"); }

    b = fixture(); b.strings[0] = std::string("root\0suffix", 11); f = file(b.build());
    check(read_starfield_raw_graph(f).strings[0].raw ==
          std::vector<uint8_t>({'r','o','o','t',0,'s','u','f','f','i','x'}), "NUL bytes retained");
    rejects("malformed_input", [&] { (void)read_starfield_geometry_binding(f, 1, 0); });

    b = fixture(); b.blocks[0] = node(0, {none, 1, none}); f = file(b.build());
    const auto nullable = read_starfield_raw_graph(f);
    check(nullable.objects[0].child_slots ==
          std::vector<uint32_t>({none, 1, none}), "null slot order retained");
    check(starfield_raw_graph_to_json(nullable).dump().find("\"child_slots\":[null,1,null]") !=
          std::string::npos, "JSON null slots preserve holes");
    rejects("malformed_input", [&] { (void)read_starfield_geometry_binding(f, 1, 0); });

    // A prefix-only graph does not promote the legacy selected renderer.
    b = fixture(); b.blocks[1] = av(1, {}, 0x201u, 0, 2); f = file(b.build());
    const auto prefix = read_starfield_raw_graph(f);
    check(prefix.objects[1].flags == 0x201u && prefix.objects[1].controller == 0 &&
          prefix.objects[1].collision == 2, "flags/controller/collision are raw facts");
    check(prefix.objects[1].opaque_tail.bytes == 0, "empty geometry tail still not complete body");
    rejects("unsupported_inline_geometry", [&] { (void)read_starfield_geometry_binding(f, 1, 0); });
}

void raw_bytes_and_names() {
    ++cases;
    auto b = fixture();
    for (unsigned value = 0; value < 255; ++value) b.export_data.push_back(static_cast<char>(value));
    b.strings = {std::string("x\0\xff\0", 4), "", std::string("\xc3\xa9", 2)};
    b.blocks[0] = node(none, {1});
    b.blocks[1] = av(1);
    const Wire w = b.build();
    auto f = file(w);
    auto graph = read_starfield_raw_graph(f);
    check(graph.export_data_sf == std::vector<uint8_t>(b.export_data.begin(), b.export_data.end()), "raw ExportDataSF");
    check(graph.export_data_sf_range.offset == w.marks.at("export") + 1 &&
          graph.export_data_sf_range.bytes == 255, "ExportDataSF content range");
    check(graph.strings[0].raw == std::vector<uint8_t>({'x',0,255,0}) &&
          !graph.strings[0].valid_utf8, "invalid UTF8 not normalized");
    check(graph.strings[1].raw.empty() && graph.strings[1].valid_utf8, "valid empty string");
    check(graph.objects[0].name_index == none && graph.objects[1].name_index == 1,
          "missing Name distinct from empty Name");
    for (size_t i = 0; i < graph.strings.size(); ++i) {
        const auto& s = graph.strings[i];
        check(s.index == i && s.length_offset == w.marks.at("string" + std::to_string(i)) &&
              s.content_offset == s.length_offset + 4, "string index and offsets");
        check(std::equal(s.raw.begin(), s.raw.end(), f.bytes.begin() + s.content_offset), "raw range matches input");
    }
    Json projection = starfield_raw_graph_to_json(graph);
    Json expected_strings = Json::array();
    const std::array<std::string, 3> expected_hex{"7800ff00", "", "c3a9"};
    for (size_t i = 0; i < b.strings.size(); ++i) {
        const uint64_t length_offset = w.marks.at("string" + std::to_string(i));
        expected_strings.push_back(Json::Object{
            {"index", i}, {"length", b.strings[i].size()}, {"length_offset", length_offset},
            {"content_offset", length_offset + 4}, {"raw_hex", expected_hex[i]},
            {"valid_utf8", i != 0}, {"text", i == 0 ? Json(nullptr) : Json(b.strings[i])}});
    }
    check(projection["strings"] == expected_strings, "raw string JSON and optional UTF8 text");
    check(projection.dump().find("\"name_index\":null") != std::string::npos,
          "missing Name serialized as null");
    check(projection == starfield_raw_graph_to_json(graph), "deterministic serializer");
    const auto encoded = projection.dump();
    check(is_valid_utf8(encoded), "invalid names never leak into JSON text");
    f.bytes.clear();
    check(starfield_raw_graph_to_json(graph) == projection, "graph independently owns data");

    b = fixture(); b.strings[0] = std::string("\xff", 1); f = file(b.build());
    check(!read_starfield_raw_graph(f).strings[0].valid_utf8, "invalid Name raw graph accepted");
    rejects("unsupported_string", [&] { (void)read_starfield_geometry_binding(f, 1, 0); });
    b = fixture(); b.strings[0] = std::string("root\0", 5);
    check(read_starfield_raw_graph(file(b.build())).strings[0].raw.back() == 0, "trailing NUL retained");
    b = fixture(); b.export_data = std::string("\0\xff\0\x80", 4); f = file(b.build());
    check(read_starfield_raw_graph(f).export_data_sf == std::vector<uint8_t>({0,255,0,128}),
          "interior/trailing binary ExportDataSF retained");
    rejects("malformed_input", [&] { (void)read_starfield_geometry_binding(f, 1, 0); });
}

void optional_types_and_integer_extras() {
    ++cases;
    NifBuilder b; b.strings = {"root", "BSX", "MaterialID"};
    b.add("NiNode", node(0, {}, {1, none, 2}));
    b.add("BSXFlags", integer(1, 0xffffffffu));
    b.add("NiIntegerExtraData", integer(2, 0x80000000u));
    auto graph = read_starfield_raw_graph(file(b.build()));
    check(graph.objects.size() == 1 && graph.integer_extras.size() == 2, "no geometry type required");
    check(graph.objects[0].extra_refs == std::vector<uint32_t>({1, none, 2}), "extra references preserved");
    check(graph.integer_extras[0].value == 0xffffffffu && graph.integer_extras[1].value == 0x80000000u,
          "integer raw unsigned bits");
    check(graph.integer_extras[1].name_index == 2 && graph.integer_extras[1].range.bytes == 8,
          "integer Name and exact body range");
    b.blocks[1] = integer(none, 7);
    check(read_starfield_raw_graph(file(b.build())).integer_extras[0].name_index == none,
          "integer missing Name retained");
    b.blocks[1].bytes.push_back(0);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    b.blocks[1].bytes.resize(7);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    b.blocks[1] = integer(3, 7);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    b.blocks[1] = integer(1, 7); b.blocks[2].bytes.push_back(0);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    b.blocks[2] = integer(3, 7);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });

    NifBuilder only_geometry;
    only_geometry.add("BSGeometry", av(none));
    graph = read_starfield_raw_graph(file(only_geometry.build()));
    check(graph.objects.size() == 1 && graph.strings.empty() && graph.integer_extras.empty(),
          "NiNode and integer types need not exist");

    NifBuilder opaque;
    Wire unknown; unknown.raw(std::string("\xff\0\x7f", 3));
    opaque.add("BSFadeNode", unknown);
    graph = read_starfield_raw_graph(file(opaque.build()));
    check(graph.objects.empty() && graph.integer_extras.empty(), "unknown type not inferred as NiNode");
    check(graph.blocks[0].type == "BSFadeNode" && graph.blocks[0].range.bytes == 3,
          "unknown body directory retained");
    opaque.roots.clear();
    check(read_starfield_raw_graph(file(opaque.build())).footer_roots.empty(), "raw empty footer accepted");
    opaque.roots = {0, 0};
    check(read_starfield_raw_graph(file(opaque.build())).footer_roots == std::vector<uint32_t>({0, 0}),
          "footer root occurrences retained without deriving parents");
}

void transform_bits_and_serialization() {
    ++cases;
    auto b = fixture();
    constexpr std::array<uint32_t, 13> bits{0x80000000u, 1, 0x7f7fffffu, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xbf800000u};
    const auto at = b.blocks[1].marks.at("transform");
    for (size_t i = 0; i < bits.size(); ++i) {
        for (size_t j = 0; j < 4; ++j) b.blocks[1].bytes[at + i * 4 + j] = uint8_t(bits[i] >> (8 * j));
    }
    const auto graph = read_starfield_raw_graph(file(b.build()));
    check(graph.objects[1].local_transform_bits == bits, "finite bits not recomputed or rounded");
    auto json = starfield_raw_graph_to_json(graph);
    Json expected_bits = Json::array(); for (auto value : bits) expected_bits.push_back(value);
    check(json != starfield_raw_graph_to_json(read_starfield_raw_graph(file(fixture().build()))),
          "changed bits affect raw serialization");
    Json expected_objects = Json::array();
    for (size_t index = 0; index < 2; ++index) {
        const auto& object = graph.objects[index];
        Json expected_transform = Json::array();
        if (index == 1) expected_transform = expected_bits;
        else for (float value : identity) expected_transform.push_back(std::bit_cast<uint32_t>(value));
        expected_objects.push_back(Json::Object{
            {"block", index}, {"kind", index == 0 ? "NiNode" : "BSGeometry"},
            {"name_index", index}, {"extra_refs", Json::array()}, {"controller", nullptr},
            {"flags", 0xEu}, {"local_transform_bits", std::move(expected_transform)},
            {"collision", nullptr}, {"child_slots", index == 0 ? Json(Json::Array{1u}) : Json::array()},
            {"prefix", Json::Object{{"offset", object.prefix.offset}, {"bytes", index == 0 ? 80u : 72u}}},
            {"opaque_tail", Json::Object{{"offset", object.opaque_tail.offset},
                                         {"bytes", object.opaque_tail.bytes}}},
            {"body_complete", index == 0}});
    }
    check(json["objects"] == expected_objects, "serializer exposes raw bits and exact body coverage");
    check(json["world_transform_computed"] == Json(false) && json["render_qualified"] == Json(false),
          "no world or rendering claim");
    check(json.dump().find("local_transform_bits") != std::string::npos &&
          json.dump().find("opaque_tail") != std::string::npos, "raw schema fields exposed");
    b.blocks[1].patch("transform", 0x7f800000u);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    b.blocks[1].patch("transform", 0x7fc00001u);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
}

void malformed_and_budgets() {
    ++cases;
    const Wire good = fixture().build();
    for (size_t length = 0; length < good.bytes.size(); ++length) {
        Wire truncated = good; truncated.bytes.resize(length);
        rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(truncated)); });
    }
    for (const auto& [mark, value, code] : std::array<std::tuple<const char*, uint32_t, const char*>, 10>{
             {{"version", 0, "unsupported_format"}, {"user", 0, "unsupported_format"},
              {"bs", 174, "unsupported_format"}, {"block_count", 200001, "resource_limit"},
              {"block_sizes", 0xffffffffu, "malformed_input"},
              {"string_count", 200001, "resource_limit"}, {"group_count", 200001, "resource_limit"},
              {"root_count", 200001, "resource_limit"}, {"roots", none, "malformed_input"},
              {"roots", 3, "malformed_input"}}}) {
        Wire w = good; w.patch(mark, value);
        rejects(code, [&] { (void)read_starfield_raw_graph(file(w)); });
    }
    Wire bad = good; bad.bytes[bad.marks.at("type_indices")] = 255;
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(bad)); });
    bad = good; bad.patch("string0", 1024 * 1024 + 1);
    rejects("resource_limit", [&] { (void)read_starfield_raw_graph(file(bad)); });
    bad = good; bad.bytes.push_back(0);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(bad)); });
    bad = good; bad.bytes.resize(32 * 1024 * 1024 + 1);
    rejects("resource_limit", [&] { (void)read_starfield_raw_graph(file(bad)); });
    auto b = fixture(); b.max_length = 1;
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    for (const char* field : {"name", "extras", "controller", "collision", "children"}) {
        b = fixture(); b.blocks[0] = node(0, {1}, {2}); b.blocks[0].patch(field, 3);
        rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    }
    for (const char* field : {"extra_count", "child_count"}) {
        b = fixture(); b.blocks[0].patch(field, 200001);
        rejects("resource_limit", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    }
    b = fixture(); b.blocks[0].bytes.push_back(0);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    b = fixture(); b.blocks[1].bytes.resize(71);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(b.build())); });
    b = fixture(); b.export_data.assign(255, '\0');
    bad = b.build(); bad.bytes.resize(bad.marks.at("export") + 255);
    rejects("malformed_input", [&] { (void)read_starfield_raw_graph(file(bad)); });

    NifBuilder repeated_types;
    for (size_t i = 0; i < 40; ++i) repeated_types.add(std::string(900000, 'X'), Wire{});
    rejects("resource_limit", [&] { (void)read_starfield_raw_graph(file(repeated_types.build())); });

    // Cumulative reference allocation stays bounded even across individually
    // valid slot arrays. This fixture is well inside the 32 MiB byte budget.
    NifBuilder many;
    const auto large = node(none, std::vector<uint32_t>(200000, none));
    for (size_t i = 0; i < 11; ++i) many.add("NiNode", large);
    rejects("resource_limit", [&] { (void)read_starfield_raw_graph(file(many.build())); });
}
} // namespace

int main() {
    try {
        profiles_and_counterfactuals();
        raw_bytes_and_names();
        optional_types_and_integer_extras();
        transform_bits_and_serialization();
        malformed_and_budgets();
        std::cout << "{\"ok\":true,\"cases\":" << cases << ",\"checks\":" << checks << "}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL cases=" << cases << " checks=" << checks << " " << error.what() << '\n';
        return 1;
    }
}
