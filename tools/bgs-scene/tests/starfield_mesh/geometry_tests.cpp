// Native acceptance driver for the BS173 selected-geometry binding.
// Synthetic NIFs are private fixtures; the optional raw path binds a frozen NIF
// and reads its declared external mesh, with no research JSON as runtime input.

#include "bgs_scene/core.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_mesh.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace bgs::scene;
namespace {
constexpr uint32_t no_ref = 0xffffffffu;
size_t checks = 0;
std::string current_case = "startup";

void check(bool condition, const std::string& what) {
    ++checks;
    if (!condition) throw std::runtime_error(current_case + ": " + what);
}

template<class F>
void rejects(std::string_view name, std::string_view code, F action) {
    try {
        action();
    } catch (const Error& error) {
        ++checks;
        if (error.code() != code) {
            throw std::runtime_error(std::string(name) + ": wrong typed error, expected " +
                                     std::string(code) + " got " + error.code());
        }
        return;
    }
    throw std::runtime_error(std::string(name) + ": expected typed error " + std::string(code));
}

double determinant3(const Mat4& matrix) {
    const double a = matrix.m[0], b = matrix.m[1], c = matrix.m[2];
    const double d = matrix.m[4], e = matrix.m[5], f = matrix.m[6];
    const double g = matrix.m[8], h = matrix.m[9], i = matrix.m[10];
    return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
}

std::string lower_hex(std::string value) {
    for (char& c : value) {
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
    }
    return value;
}

std::vector<uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + path_to_utf8(path));
    std::vector<uint8_t> bytes;
    char value{};
    while (input.get(value)) bytes.push_back(static_cast<uint8_t>(value));
    if (!input.eof()) throw std::runtime_error("read failed " + path_to_utf8(path));
    return bytes;
}

struct OwnedDirectory {
    std::filesystem::path path;
    ~OwnedDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

FileData as_file(const std::vector<uint8_t>& bytes, std::string logical) {
    FileData file;
    file.bytes = bytes;
    file.source.logical_path = std::move(logical);
    file.source.physical_path.clear();
    file.source.size = bytes.size();
    file.source.sha256 = sha256(bytes);
    return file;
}

struct Wire {
    std::vector<uint8_t> bytes;
    std::map<std::string, size_t> marks;
    void mark(const std::string& name) { marks[name] = bytes.size(); }
    void u8(uint8_t value) { bytes.push_back(value); }
    void u16(uint16_t value) { u8(uint8_t(value & 0xff)); u8(uint8_t(value >> 8)); }
    void u32(uint32_t value) { u16(uint16_t(value & 0xffff)); u16(uint16_t(value >> 16)); }
    void f32(float value) { u32(std::bit_cast<uint32_t>(value)); }
    void raw(std::string_view text) { bytes.insert(bytes.end(), text.begin(), text.end()); }
    size_t offset(const std::string& name) const {
        const auto found = marks.find(name);
        if (found == marks.end()) throw std::runtime_error("missing fixture mark " + name);
        return found->second;
    }
    void patch_u8(const std::string& name, uint8_t value) {
        const size_t at = offset(name);
        if (at >= bytes.size()) throw std::runtime_error("fixture patch out of range");
        bytes[at] = value;
    }
    void patch_u32(const std::string& name, uint32_t value) {
        const size_t at = offset(name);
        if (at + 4 > bytes.size()) throw std::runtime_error("fixture patch out of range");
        for (int i = 0; i < 4; ++i) bytes[at + i] = uint8_t(value >> (i * 8));
    }
    void patch_f32(const std::string& name, size_t index, float value) {
        const size_t at = offset(name) + index * 4;
        const uint32_t bits = std::bit_cast<uint32_t>(value);
        if (at + 4 > bytes.size()) throw std::runtime_error("fixture patch out of range");
        for (int i = 0; i < 4; ++i) bytes[at + i] = uint8_t(bits >> (i * 8));
    }
};

struct SlotSpec {
    uint8_t present{};
    uint32_t index_count{}, vertex_count{}, mesh_flags{};
    std::string path;
};

struct NifBuilder {
    std::vector<std::string> types{"NiNode", "BSGeometry", "BSLightingShaderProperty"};
    std::vector<std::string> strings;
    std::vector<std::string> block_types;
    std::vector<Wire> blocks;
    std::vector<uint32_t> roots{0};
    std::vector<uint8_t> tail;
    std::vector<uint32_t> size_override;
    std::vector<int> type_index_override;
    uint32_t file_version = 0x14020007u;
    uint8_t endian = 1;
    uint32_t user = 12;
    uint32_t bs = 173;
    std::string magic = "Gamebryo File Format, Version 20.2.0.7\n";
    std::string creator, export0, export1;
    uint32_t unk_int1 = 3;
    uint32_t max_string_length_override{};

    uint32_t str(std::string value) {
        strings.push_back(std::move(value));
        return static_cast<uint32_t>(strings.size() - 1);
    }
    uint32_t type_index(const std::string& type) {
        const auto found = std::find(types.begin(), types.end(), type);
        if (found != types.end()) return static_cast<uint32_t>(found - types.begin());
        types.push_back(type);
        return static_cast<uint32_t>(types.size() - 1);
    }
    uint32_t add_block(std::string type, Wire wire) {
        (void)type_index(type);
        block_types.push_back(std::move(type));
        blocks.push_back(std::move(wire));
        return static_cast<uint32_t>(blocks.size() - 1);
    }
    Wire net(uint32_t name, uint32_t controller = no_ref) {
        Wire wire;
        wire.mark("name");
        wire.u32(name);
        wire.mark("extras");
        wire.u32(0);
        wire.mark("controller");
        wire.u32(controller);
        return wire;
    }
    Wire node(uint32_t name, uint32_t flags, const std::array<float, 13>& transform,
              const std::vector<uint32_t>& children, uint32_t controller = no_ref,
              uint32_t collision = no_ref) {
        Wire wire = net(name, controller);
        wire.mark("flags");
        wire.u32(flags);
        wire.mark("transform");
        for (float value : transform) wire.f32(value);
        wire.mark("collision");
        wire.u32(collision);
        wire.mark("children_count");
        wire.u32(static_cast<uint32_t>(children.size()));
        wire.mark("children");
        for (uint32_t child : children) wire.u32(child);
        return wire;
    }
    Wire geom(uint32_t name, uint32_t flags, const std::array<float, 13>& transform,
              uint32_t shader, const std::array<SlotSpec, 4>& slots,
              uint32_t controller = no_ref, uint32_t collision = no_ref,
              uint32_t skin = no_ref, uint32_t alpha = no_ref,
              const std::array<float, 4>& sphere = {0, 0, 0, 1},
              const std::array<float, 6>& bound = {0, 0, 0, 1, 1, 1}) {
        Wire wire = net(name, controller);
        wire.mark("flags");
        wire.u32(flags);
        wire.mark("transform");
        for (float value : transform) wire.f32(value);
        wire.mark("collision");
        wire.u32(collision);
        wire.mark("sphere");
        for (float value : sphere) wire.f32(value);
        wire.mark("bound");
        for (float value : bound) wire.f32(value);
        wire.mark("skin");
        wire.u32(skin);
        wire.mark("shader");
        wire.u32(shader);
        wire.mark("alpha");
        wire.u32(alpha);
        for (size_t i = 0; i < slots.size(); ++i) {
            const std::string prefix = "slot" + std::to_string(i);
            wire.mark(prefix + "_presence");
            wire.u8(slots[i].present);
            if (!slots[i].present) continue;
            wire.mark(prefix + "_decl");
            wire.u32(slots[i].index_count);
            wire.u32(slots[i].vertex_count);
            wire.u32(slots[i].mesh_flags);
            wire.mark(prefix + "_name");
            wire.u32(static_cast<uint32_t>(slots[i].path.size()));
            wire.raw(slots[i].path);
        }
        return wire;
    }
    Wire shader(uint32_t name, uint32_t controller = no_ref) { return net(name, controller); }

    static void text_u8(Wire& wire, std::string_view text) {
        if (text.size() > 255) throw std::runtime_error("fixture u8 string too long");
        wire.u8(static_cast<uint8_t>(text.size()));
        wire.raw(text);
    }
    static void text_u32(Wire& wire, std::string_view text) {
        wire.u32(static_cast<uint32_t>(text.size()));
        wire.raw(text);
    }
    std::vector<uint8_t> build() {
        std::vector<uint16_t> indices(blocks.size());
        for (size_t i = 0; i < blocks.size(); ++i) {
            if (i < type_index_override.size() && type_index_override[i] >= 0) {
                indices[i] = static_cast<uint16_t>(type_index_override[i]);
            } else {
                indices[i] = static_cast<uint16_t>(type_index(block_types[i]));
            }
        }
        Wire wire;
        wire.raw(magic);
        wire.u32(file_version);
        wire.u8(endian);
        wire.u32(user);
        wire.u32(static_cast<uint32_t>(blocks.size()));
        wire.u32(bs);
        text_u8(wire, creator);
        wire.u32(unk_int1);
        text_u8(wire, export0);
        text_u8(wire, export1);
        wire.u16(static_cast<uint16_t>(types.size()));
        for (const std::string& type : types) text_u32(wire, type);
        for (uint16_t index : indices) wire.u16(index);
        for (size_t i = 0; i < blocks.size(); ++i) {
            const uint32_t size = i < size_override.size() && size_override[i] != 0
                                      ? size_override[i]
                                      : static_cast<uint32_t>(blocks[i].bytes.size());
            wire.u32(size);
        }
        uint32_t max_string_length = max_string_length_override;
        if (!max_string_length) {
            for (const std::string& value : strings) {
                max_string_length = std::max(max_string_length, static_cast<uint32_t>(value.size()));
            }
        }
        wire.u32(static_cast<uint32_t>(strings.size()));
        wire.u32(max_string_length);
        for (const std::string& value : strings) text_u32(wire, value);
        wire.u32(0); // group count
        for (const Wire& block : blocks) wire.bytes.insert(wire.bytes.end(), block.bytes.begin(),
                                                           block.bytes.end());
        wire.u32(static_cast<uint32_t>(roots.size()));
        for (uint32_t root : roots) wire.u32(root);
        wire.bytes.insert(wire.bytes.end(), tail.begin(), tail.end());
        return wire.bytes;
    }
};

enum class Shape { Base, Unreachable, Ambiguous, Cycle, Frontier };

struct Fixture {
    NifBuilder builder;
    uint32_t root{}, parent{}, shader{}, geom{}, other{};
    uint32_t s_root{}, s_parent{}, s_geom{}, s_mat{}, s_other{}, s_parent_b{};
    const std::array<float, 13> identity{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
    const std::array<float, 13> parent_transform{0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
    const std::array<float, 13> geom_transform{0, 0, 2, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};

    explicit Fixture(Shape shape = Shape::Base, std::string mesh_path = "aa\\bb",
                     std::string material = "Materials\\Synthetic\\Test.mat") {
        s_root = builder.str("root");
        s_parent = builder.str("parent");
        s_geom = builder.str("geom");
        s_mat = builder.str(material);
        s_other = builder.str("other");
        s_parent_b = builder.str("parentB");
        std::array<SlotSpec, 4> slots{};
        slots[0] = SlotSpec{1, 6, 3, 64, std::move(mesh_path)};
        std::array<SlotSpec, 4> empty{};
        std::vector<uint32_t> root_children;
        std::vector<uint32_t> parent_children{3};
        if (shape == Shape::Base || shape == Shape::Cycle || shape == Shape::Frontier) {
            root_children = {1};
        } else if (shape == Shape::Ambiguous) {
            root_children = {1, 4};
        }
        if (shape == Shape::Cycle) parent_children = {0, 3};
        root = builder.add_block("NiNode", builder.node(s_root, 0xE, identity, root_children));
        if (shape == Shape::Frontier) {
            parent = builder.add_block("BSFadeNode",
                                       builder.node(s_parent, 0xE, parent_transform, {3}));
        } else {
            parent = builder.add_block("NiNode",
                                       builder.node(s_parent, 0xE, parent_transform, parent_children));
        }
        shader = builder.add_block("BSLightingShaderProperty", builder.shader(s_mat));
        geom = builder.add_block("BSGeometry",
                                 builder.geom(s_geom, 0xE, geom_transform, shader, slots));
        if (shape == Shape::Ambiguous) {
            other = builder.add_block("NiNode",
                                      builder.node(s_parent_b, 0xE, parent_transform, {3}));
            other = builder.add_block("BSGeometry",
                                      builder.geom(s_other, 0xE, identity, shader, empty));
        } else {
            other = builder.add_block("BSGeometry",
                                      builder.geom(s_other, 0xE, identity, shader, empty));
        }
        builder.roots = {0};
    }
};

struct CustomFixture {
    NifBuilder builder;
    uint32_t geom{};
};

CustomFixture mixed_frontier_fixture() {
    CustomFixture fixture;
    NifBuilder& b = fixture.builder;
    const uint32_t s_root = b.str("root");
    const uint32_t s_parent = b.str("parent");
    const uint32_t s_front = b.str("frontier");
    const uint32_t s_geom = b.str("geom");
    const uint32_t s_mat = b.str("Materials\\Synthetic\\Test.mat");
    const std::array<float, 13> identity{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
    const std::array<float, 13> translation{0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
    std::array<SlotSpec, 4> slots{};
    slots[0] = SlotSpec{1, 6, 3, 64, "aa\\bb"};
    (void)b.add_block("NiNode", b.node(s_root, 0xE, identity, {1, 2}));
    (void)b.add_block("NiNode", b.node(s_parent, 0xE, translation, {3}));
    (void)b.add_block("BSFadeNode", b.node(s_front, 0xE, translation, {3}));
    fixture.geom = b.add_block("BSGeometry", b.geom(s_geom, 0xE, identity, 4, slots));
    (void)b.add_block("BSLightingShaderProperty", b.shader(s_mat));
    b.roots = {0};
    return fixture;
}

CustomFixture root_sibling_fixture() {
    CustomFixture fixture;
    NifBuilder& b = fixture.builder;
    const uint32_t s_geom = b.str("geom");
    const uint32_t s_mat = b.str("Materials\\Synthetic\\Test.mat");
    const uint32_t s_front = b.str("frontier");
    const std::array<float, 13> identity{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
    std::array<SlotSpec, 4> slots{};
    slots[0] = SlotSpec{1, 6, 3, 64, "aa\\bb"};
    fixture.geom = b.add_block("BSGeometry", b.geom(s_geom, 0xE, identity, 1, slots));
    (void)b.add_block("BSLightingShaderProperty", b.shader(s_mat));
    (void)b.add_block("BSFadeNode", b.node(s_front, 0xE, identity, {0}));
    b.roots = {0, 2};
    return fixture;
}

CustomFixture geometry_sibling_fixture() {
    CustomFixture fixture;
    NifBuilder& b = fixture.builder;
    const uint32_t s_root = b.str("root");
    const uint32_t s_parent = b.str("parent");
    const uint32_t s_geom = b.str("geom");
    const uint32_t s_other = b.str("other");
    const uint32_t s_mat = b.str("Materials\\Synthetic\\Test.mat");
    const std::array<float, 13> identity{0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
    const std::array<float, 13> translation{0, 1, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
    std::array<SlotSpec, 4> slots{};
    slots[0] = SlotSpec{1, 6, 3, 64, "aa\\bb"};
    std::array<SlotSpec, 4> empty{};
    (void)b.add_block("NiNode", b.node(s_root, 0xE, identity, {1, 4}));
    (void)b.add_block("NiNode", b.node(s_parent, 0xE, translation, {3}));
    (void)b.add_block("BSLightingShaderProperty", b.shader(s_mat));
    fixture.geom = b.add_block("BSGeometry", b.geom(s_geom, 0xE, identity, 2, slots));
    (void)b.add_block("BSGeometry", b.geom(s_other, 0xE, identity, 2, empty));
    b.roots = {0};
    return fixture;
}

void test_mixedfrontier(const std::filesystem::path&) {
    current_case = "mixedfrontier";
    CustomFixture fixture = mixed_frontier_fixture();
    rejects("mixedfrontier.unsupported", "unsupported_parent_frontier", [&] {
        (void)read_starfield_geometry_binding(as_file(fixture.builder.build(), "mixed.nif"),
                                              fixture.geom, 0);
    });
}

void test_rootsibling(const std::filesystem::path&) {
    current_case = "rootsibling";
    CustomFixture fixture = root_sibling_fixture();
    rejects("rootsibling.unsupported", "unsupported_parent_frontier", [&] {
        (void)read_starfield_geometry_binding(as_file(fixture.builder.build(), "rootsibling.nif"),
                                              fixture.geom, 0);
    });
}

void test_geometrysibling(const std::filesystem::path&) {
    current_case = "geometry-sibling";
    CustomFixture fixture = geometry_sibling_fixture();
    const auto binding = read_starfield_geometry_binding(
        as_file(fixture.builder.build(), "geometry-sibling.nif"), fixture.geom, 0);
    check(binding.static_lighting_property,
          "unselected BSGeometry leaf is not treated as a parent frontier");
    check(binding.mesh_slots[0].present && binding.mesh_slots[0].index_count == 6,
          "selected path survives an unselected BSGeometry sibling");
}

void test_binding(const std::filesystem::path& scratch) {
    current_case = "binding";
    Fixture fixture;
    const auto bytes = fixture.builder.build();
    const auto fixture_path = scratch / "synthetic.nif";
    {
        std::ofstream output(fixture_path, std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
    }
    check(read_file(fixture_path) == bytes, "synthetic NIF roundtrips through the owned directory");
    FileData file = as_file(bytes, "synthetic/bs173.nif");
    file.source.physical_path = fixture_path;
    const StarfieldGeometryBinding binding =
        read_starfield_geometry_binding(file, fixture.geom, 0);
    check(binding.geometry_block == fixture.geom, "selected geometry block");
    check(binding.mesh_slot == 0, "selected mesh slot");
    check(binding.shader_block == fixture.shader, "selected shader block");
    check(binding.name == "geom", "selected geometry name");
    check(binding.logical_material == "materials/synthetic/test.mat", "normalized material path");
    check(binding.mesh_slots[0].present && binding.mesh_slots[0].index_count == 6 &&
              binding.mesh_slots[0].vertex_count == 3 &&
              binding.mesh_slots[0].mesh_flags == 64 &&
              binding.mesh_slots[0].logical_mesh == "geometries/aa/bb.mesh",
          "slot 0 declaration and geometry path");
    for (size_t i = 1; i < binding.mesh_slots.size(); ++i) {
        check(!binding.mesh_slots[i].present, "other slots are absent");
    }
    check(binding.static_lighting_property, "static BSLighting path");
    check(binding.nif_root_transform.m[3] == 0.0f &&
              binding.nif_root_transform.m[7] == 1.0f &&
              binding.nif_root_transform.m[11] == 2.0f &&
              binding.nif_root_transform.m[15] == 1.0f,
          "NIF-root parent-chain matrix");
    const std::string json = starfield_geometry_binding_to_json(binding).dump();
    check(json.find("\"parent_path\":[0,1,3]") != std::string::npos, "JSON parent path");
    check(json.find("\"geometry_block\":3") != std::string::npos, "JSON selected block");
    check(json.find("\"unselected_draws\":[4]") != std::string::npos, "JSON unselected draw");
    check(json.find("\"static_lighting_property\":true") != std::string::npos,
          "JSON static lighting property");
    check(json.find("\"sha256\":\"" + file.source.sha256 + "\"") != std::string::npos,
          "JSON source SHA-256");
    const StarfieldGeometryBinding again = read_starfield_geometry_binding(file, fixture.geom, 0);
    check(starfield_geometry_binding_to_json(again).dump() == json, "typed roundtrip is stable");
}

void test_header(const std::filesystem::path&) {
    current_case = "header";
    {
        Fixture f;
        f.builder.magic = "Gamebryo File Format, Version 20.2.0.6\n";
        rejects("header.magic", "unsupported_format", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.file_version = 0x14020006u;
        rejects("header.file_version", "unsupported_format", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.bs = 172;
        rejects("header.bs", "unsupported_format", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.endian = 0;
        rejects("header.endian", "unsupported_format", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.type_index_override.assign(f.builder.blocks.size(), -1);
        f.builder.type_index_override[0] = 9999;
        rejects("header.type_index", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.max_string_length_override = 1;
        rejects("header.string_length", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.size_override.assign(f.builder.blocks.size(), 0);
        f.builder.size_override[0] = 0xfffffff0u;
        rejects("header.block_size", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.tail = {0};
        rejects("header.eof_tail", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        auto bytes = f.builder.build();
        bytes.resize(bytes.size() - 10);
        rejects("header.truncated", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(bytes, "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.roots = {no_ref};
        rejects("header.root_none", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
}

void test_selection(const std::filesystem::path&) {
    current_case = "selection";
    {
        Fixture f;
        rejects("selection.block_out_of_range", "invalid_arguments", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), 999, 0);
        });
    }
    {
        Fixture f;
        rejects("selection.not_geometry", "invalid_arguments", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.root, 0);
        });
    }
    {
        Fixture f;
        rejects("selection.slot_out_of_range", "invalid_arguments", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 4);
        });
    }
    {
        Fixture f;
        std::array<SlotSpec, 4> empty{};
        f.builder.blocks[f.geom] =
            f.builder.geom(f.s_geom, 0xE, f.geom_transform, f.shader, empty);
        rejects("selection.slot_absent", "missing_geometry_slot", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
}

void test_slots(const std::filesystem::path&) {
    current_case = "slots";
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_u8("slot0_presence", 2);
        rejects("slots.presence", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_u32("slot0_decl", 5);
        rejects("slots.count", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f(Shape::Base, "..\\evil");
        rejects("slots.mesh_path", "unsafe_path", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
}

void test_inline(const std::filesystem::path&) {
    current_case = "inline";
    Fixture f;
    f.builder.blocks[f.geom].patch_u32("flags", 0xE | 0x200u);
    rejects("inline.unsupported", "unsupported_inline_geometry", [&] {
        (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
    });
}

void test_paths(const std::filesystem::path&) {
    current_case = "paths";
    {
        Fixture f(Shape::Unreachable);
        rejects("paths.unreachable", "unreachable_geometry", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f(Shape::Ambiguous);
        rejects("paths.ambiguous", "ambiguous_geometry_path", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f(Shape::Cycle);
        rejects("paths.cycle", "geometry_cycle", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f(Shape::Frontier);
        rejects("paths.frontier", "unsupported_parent_frontier", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_u32("name", 9999);
        rejects("paths.geometry_name_ref", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.root].patch_u32("flags", 0xE | 0x1u);
        rejects("paths.hidden_parent", "hidden_geometry", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_u32("flags", 0xE | 0x1u);
        rejects("paths.hidden_selected", "hidden_geometry", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.root].patch_u32("controller", 1);
        rejects("paths.parent_controller", "unsupported_controller", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_u32("controller", 1);
        rejects("paths.geometry_controller", "unsupported_controller", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.shader].patch_u32("controller", 1);
        rejects("paths.shader_controller", "unsupported_controller", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_u32("skin", 2);
        rejects("paths.skin", "unsupported_skin", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_u32("alpha", 2);
        rejects("paths.alpha", "unsupported_alpha", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.shader].patch_u32("name", no_ref);
        rejects("paths.missing_material", "missing_material", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f(Shape::Base, "aa\\bb", "Synthetic/Test.mat");
        rejects("paths.material_no_materials", "unsafe_path", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.block_types[f.shader] = "BSShaderProperty";
        rejects("paths.shader_type", "unsupported_shader", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_f32("transform", 12, -1.0f);
        rejects("paths.determinant", "negative_determinant", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].patch_f32("transform", 0,
                                           std::numeric_limits<float>::quiet_NaN());
        rejects("paths.nonfinite", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.geom].bytes.push_back(0);
        rejects("paths.geometry_trailing", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
    {
        Fixture f;
        f.builder.blocks[f.root].bytes.push_back(0);
        rejects("paths.node_trailing", "malformed_input", [&] {
            (void)read_starfield_geometry_binding(as_file(f.builder.build(), "x"), f.geom, 0);
        });
    }
}

void test_raw(const std::filesystem::path& nif_path, const std::filesystem::path& mesh_path,
              const std::filesystem::path& work_root, std::string_view expected_nif_sha,
              std::string_view expected_mesh_sha, uint32_t geometry_block, uint32_t mesh_slot) {
    current_case = "raw";
    const auto nif_bytes = read_file(nif_path);
    FileData nif = as_file(nif_bytes, "frozen/selected.nif");
    nif.source.physical_path = nif_path;
    if (!expected_nif_sha.empty()) {
        check(lower_hex(nif.source.sha256) == lower_hex(std::string(expected_nif_sha)),
              "frozen NIF SHA-256");
    }
    const StarfieldGeometryBinding binding =
        read_starfield_geometry_binding(nif, geometry_block, mesh_slot);
    check(binding.geometry_block == geometry_block, "raw geometry block");
    check(binding.mesh_slot == mesh_slot, "raw mesh slot");
    check(!binding.name.empty(), "raw selected geometry name");
    check(binding.logical_material.starts_with("materials/") &&
              binding.logical_material.ends_with(".mat"),
          "raw normalized material");
    check(binding.mesh_slots[mesh_slot].present, "raw selected slot present");
    check(binding.mesh_slots[mesh_slot].logical_mesh.starts_with("geometries/") &&
              binding.mesh_slots[mesh_slot].logical_mesh.ends_with(".mesh"),
          "raw normalized external geometry path");
    check(binding.static_lighting_property, "raw static lighting property");
    bool finite = true;
    for (float value : binding.nif_root_transform.m) finite = finite && std::isfinite(value);
    check(finite && binding.nif_root_transform.m[15] == 1.0f, "raw NIF-root matrix finite");
    const double determinant = determinant3(binding.nif_root_transform);
    check(std::isfinite(determinant) && determinant > 0.0, "raw positive determinant");
    const std::string json = starfield_geometry_binding_to_json(binding).dump();
    check(json.find("\"parent_path\":[") != std::string::npos, "raw parent path");
    check(json.find("\"blocks\":[") != std::string::npos, "raw complete block inventory");
    check(json.find("\"determinant\":") != std::string::npos, "raw determinant evidence");

    const auto mesh_bytes = read_file(mesh_path);
    FileData mesh_file = as_file(mesh_bytes, "frozen/external.mesh");
    mesh_file.source.physical_path = mesh_path;
    if (!expected_mesh_sha.empty()) {
        check(lower_hex(mesh_file.source.sha256) == lower_hex(std::string(expected_mesh_sha)),
              "frozen mesh SHA-256");
    }
    const StarfieldMesh mesh = read_starfield_mesh(mesh_file);
    check(!mesh.vertices.empty(), "raw mesh vertex count");
    check(mesh.indices.size() % 3 == 0, "raw mesh index count");
    check(mesh.uv1_count == mesh.vertices.size(), "raw mesh typed UV1 count");
    check(binding.mesh_slots[mesh_slot].index_count == mesh.indices.size(),
          "declared index count matches external mesh");
    check(binding.mesh_slots[mesh_slot].vertex_count == mesh.vertices.size(),
          "declared vertex count matches external mesh");

    Json report = starfield_geometry_binding_to_json(binding);
    report["mesh"] = Json::Object{
        {"logical_path", mesh_file.source.logical_path},
        {"physical_path", path_to_utf8(mesh_path)},
        {"size", mesh_file.source.size},
        {"sha256", mesh_file.source.sha256},
        {"vertex_count", mesh.vertices.size()},
        {"index_count", mesh.indices.size()},
        {"uv1_count", mesh.uv1_count},
        {"uv2_count", mesh.uv2_count},
        {"color_count", mesh.color_count}};
    const auto directory = work_root / "native";
    std::filesystem::create_directories(directory);
    const auto report_path = directory / "geometry-report.json";
    {
        std::ofstream output(report_path, std::ios::binary);
        output << report.dump() << '\n';
        if (!output) throw std::runtime_error("cannot write native geometry report");
    }
    check(read_file(report_path).size() == report.dump().size() + 1,
          "native geometry report is readable");
}

struct Arguments {
    std::filesystem::path work_root, nif, mesh;
    std::string nif_sha, mesh_sha;
    std::string only_case;
    uint32_t geometry_block = 0xffffffffu;
    uint32_t mesh_slot = 0;
    bool have_geometry_block = false;
};

Arguments parse(int argc, char** argv) {
    Arguments args;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("missing value for " + std::string(flag));
            return argv[++i];
        };
        if (flag == "--work-root") args.work_root = path_from_utf8(value());
        else if (flag == "--nif") args.nif = path_from_utf8(value());
        else if (flag == "--nif-sha") args.nif_sha = value();
        else if (flag == "--mesh") args.mesh = path_from_utf8(value());
        else if (flag == "--mesh-sha") args.mesh_sha = value();
        else if (flag == "--geometry-block") {
            args.geometry_block = static_cast<uint32_t>(std::stoul(value()));
            args.have_geometry_block = true;
        } else if (flag == "--mesh-slot") {
            args.mesh_slot = static_cast<uint32_t>(std::stoul(value()));
        } else if (flag == "--case") args.only_case = value();
        else throw std::runtime_error("unknown argument " + std::string(flag));
    }
    if (args.work_root.empty()) throw std::runtime_error("--work-root is required");
    if (!args.work_root.is_absolute() || !args.work_root.has_parent_path()) {
        throw std::runtime_error("work root must be an existing absolute owned directory");
    }
    if (!std::filesystem::is_directory(args.work_root)) {
        throw std::runtime_error("work root does not exist");
    }
    if (!args.nif.empty()) {
        if (!args.have_geometry_block) {
            throw std::runtime_error("--geometry-block is required with --nif");
        }
        if (args.mesh.empty()) throw std::runtime_error("--mesh is required with --nif");
    }
    return args;
}
} // namespace

int main(int argc, char** argv) {
    try {
        const Arguments args = parse(argc, argv);
        const auto token = unique_token();
        OwnedDirectory scratch{args.work_root / ("scratch-" + token)};
        std::filesystem::create_directories(scratch.path);
        const bool all = args.only_case.empty();
        if (all || args.only_case == "binding") test_binding(scratch.path);
        if (all || args.only_case == "header") test_header(scratch.path);
        if (all || args.only_case == "selection") test_selection(scratch.path);
        if (all || args.only_case == "slots") test_slots(scratch.path);
        if (all || args.only_case == "inline") test_inline(scratch.path);
        if (all || args.only_case == "paths") test_paths(scratch.path);
        if (all || args.only_case == "mixedfrontier") test_mixedfrontier(scratch.path);
        if (all || args.only_case == "rootsibling") test_rootsibling(scratch.path);
        if (all || args.only_case == "geometry-sibling") test_geometrysibling(scratch.path);
        const bool raw = !args.nif.empty();
        if (raw && (all || args.only_case == "raw")) {
            test_raw(args.nif, args.mesh, args.work_root, args.nif_sha, args.mesh_sha,
                     args.geometry_block, args.mesh_slot);
        }
        std::cout << "{\"ok\":true,\"checks\":" << checks << ",\"raw\":" << (raw ? "true" : "false")
                  << "}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
