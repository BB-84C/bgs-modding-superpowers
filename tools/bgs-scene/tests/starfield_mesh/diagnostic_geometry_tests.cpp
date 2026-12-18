// Pure-memory batch-tail tests. No file/provider/device/process IO.
#include "bgs_scene/starfield_diagnostic_geometry.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

using namespace bgs::scene;
namespace {
constexpr uint32_t none = starfield_graph_no_ref;
constexpr std::array<float, 13> identity{0,0,0, 1,0,0, 0,1,0, 0,0,1, 1};
constexpr std::array<float, 13> root_transform{10,20,30, 0,-1,0, 1,0,0, 0,0,1, 2};
constexpr std::array<float, 13> parent_transform{1,0,0, 0,-1,0, 1,0,0, 0,0,1, 3};
constexpr std::array<float, 13> geometry_transform{0,1,0, 1,0,0, 0,1,0, 0,0,1, 1};
size_t cases{}, checks{};
void check(bool ok, const char* what) {
    ++checks; if (!ok) throw std::runtime_error(what);
}
void point(const Mat4& matrix, Vec3 input, Vec3 expected) {
    const Vec3 value = transform_point(matrix, input);
    check(std::abs(value.x - expected.x) < 1e-5f && std::abs(value.y - expected.y) < 1e-5f &&
          std::abs(value.z - expected.z) < 1e-5f, "independent expected transformed point");
}
template<class F> void rejects(std::string_view code, F action, uint32_t block = none, uint32_t slot = 0) {
    try { action(); }
    catch (const Error& error) {
        check(error.code() == code, "unexpected typed rejection");
        Json context = error.context();
        check(context["root_block"] == Json(0u), "error includes explicit root");
        check(context["logical_nif"] == Json("meshes/synthetic/batch.nif"), "error includes NIF identity");
        check(context["mesh_slot"] == Json(slot), "error includes slot");
        if (block != none) check(context["geometry_block"] == Json(block), "error includes offending draw block");
        return;
    }
    throw std::runtime_error("expected rejection " + std::string(code));
}

struct Wire {
    std::vector<uint8_t> bytes;
    std::map<std::string, size_t> marks;
    void mark(const std::string& key) { marks[key] = bytes.size(); }
    void u8(uint8_t v) { bytes.push_back(v); }
    void u16(uint16_t v) { u8(uint8_t(v)); u8(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)); u16(uint16_t(v >> 16)); }
    void f32(float v) { u32(std::bit_cast<uint32_t>(v)); }
    void raw(std::string_view s) { bytes.insert(bytes.end(), s.begin(), s.end()); }
    void append(const Wire& w) { bytes.insert(bytes.end(), w.bytes.begin(), w.bytes.end()); }
    void patch(const std::string& key, uint32_t v) {
        const size_t at = marks.at(key);
        if (at + 4 > bytes.size()) throw std::runtime_error("fixture patch out of range");
        for (size_t i = 0; i < 4; ++i) bytes[at + i] = uint8_t(v >> (8 * i));
    }
    static void text(Wire& w, std::string_view s) { w.u32(static_cast<uint32_t>(s.size())); w.raw(s); }
};
Wire net(uint32_t name, const std::vector<uint32_t>& extras = {}) {
    Wire w; w.mark("name"); w.u32(name); w.u32(static_cast<uint32_t>(extras.size()));
    for (auto e : extras) w.u32(e);
    w.mark("controller"); w.u32(none); return w;
}
Wire av(uint32_t name, const std::array<float,13>& transform = identity,
        const std::vector<uint32_t>& extras = {}) {
    Wire w = net(name, extras); w.mark("flags"); w.u32(0xEu);
    w.mark("transform");
    for (size_t i = 0; i < transform.size(); ++i) {
        if (i == 12) w.mark("scale");
        w.f32(transform[i]);
    }
    w.mark("collision"); w.u32(none); return w;
}
Wire node(uint32_t name, const std::vector<uint32_t>& children,
          const std::array<float,13>& transform = identity, const std::vector<uint32_t>& extras = {}) {
    Wire w = av(name, transform, extras); w.u32(static_cast<uint32_t>(children.size()));
    for (auto child : children) w.u32(child); return w;
}
Wire geom(uint32_t name, std::string path = "geometries/synthetic/a.mesh",
          const std::array<float,13>& transform = identity, bool all_slots = false,
          const std::vector<uint32_t>& extras = {}) {
    Wire w = av(name, transform, extras);
    w.mark("tail"); for (float value : std::array<float,4>{0,0,0,1}) w.f32(value);
    w.mark("bounds"); for (float value : std::array<float,6>{0,0,0,1,1,1}) w.f32(value);
    w.mark("skin"); w.u32(none); w.mark("shader"); w.u32(5); w.mark("alpha"); w.u32(none);
    for (uint32_t i = 0; i < 4; ++i) {
        const std::string key = "slot" + std::to_string(i);
        w.mark(key); w.u8(i == 0 || all_slots ? 1 : 0);
        if (i != 0 && !all_slots) continue;
        w.mark(key + ".indices"); w.u32(3); w.mark(key + ".vertices"); w.u32(3);
        w.u32(64); w.mark(key + ".path"); Wire::text(w, path);
    }
    return w;
}
struct NifBuilder {
    std::vector<std::string> types, strings;
    std::vector<uint16_t> type_indices;
    std::vector<Wire> blocks;
    std::vector<uint32_t> roots{0};
    uint32_t bs{173};
    std::string export_data;
    void add(std::string type, Wire w) {
        auto found = std::find(types.begin(), types.end(), type);
        if (found == types.end()) { types.push_back(std::move(type)); found = types.end() - 1; }
        type_indices.push_back(static_cast<uint16_t>(found - types.begin())); blocks.push_back(std::move(w));
    }
    Wire build() const {
        Wire w; w.raw("Gamebryo File Format, Version 20.2.0.7\n");
        w.mark("version"); w.u32(0x14020007u); w.u8(1); w.u32(12);
        w.u32(static_cast<uint32_t>(blocks.size())); w.u32(bs);
        w.u8(0); w.u32(3); w.u8(0); w.u8(static_cast<uint8_t>(export_data.size())); w.raw(export_data);
        w.u16(static_cast<uint16_t>(types.size())); for (const auto& type : types) Wire::text(w, type);
        for (auto type : type_indices) w.u16(type);
        for (const auto& block : blocks) w.u32(static_cast<uint32_t>(block.bytes.size()));
        w.u32(static_cast<uint32_t>(strings.size())); uint32_t longest = 0;
        for (const auto& value : strings) longest = std::max(longest, static_cast<uint32_t>(value.size()));
        w.u32(longest); for (const auto& value : strings) Wire::text(w, value); w.u32(0);
        for (size_t i = 0; i < blocks.size(); ++i) { w.mark("block" + std::to_string(i)); w.append(blocks[i]); }
        w.u32(static_cast<uint32_t>(roots.size())); for (auto root : roots) w.u32(root); return w;
    }
};
FileData file(const Wire& wire) {
    FileData f; f.bytes = wire.bytes; f.source.logical_path = "meshes/synthetic/batch.nif";
    f.source.size = f.bytes.size(); return f;
}
NifBuilder fixture() {
    NifBuilder b; b.strings = {"root", "keepA", "keepB", "EditorMarker", "BSX",
                              "materials/synthetic/one.mat", "deep", "removed", "keepC"};
    b.add("NiNode", node(0, {3,2,1,6}, root_transform, {4}));
    b.add("BSGeometry", geom(1));
    b.add("BSGeometry", geom(2, "GEOMETRIES\\Synthetic\\B.MESH"));
    b.add("NiNode", node(3, {7}));
    Wire extra; extra.u32(4); extra.mark("value"); extra.u32(0x20); b.add("BSXFlags", extra);
    b.add("BSLightingShaderProperty", net(5));
    b.add("NiNode", node(6, {8}, parent_transform));
    Wire bad = av(7); bad.u8(0xff); b.add("BSGeometry", bad);
    b.add("BSGeometry", geom(8, "geometries/synthetic/c.mesh", geometry_transform));
    return b;
}

void static_preview_nodes() {
    NifBuilder b;b.bs=175;
    b.strings={"root","a","b","switch","meta","materials/synthetic/one.mat"};
    b.add("NiNode",node(0,{3,none,4}));b.add("BSGeometry",geom(1));b.add("BSGeometry",geom(2));
    auto sw=node(3,{1,2});sw.u16(3);sw.u32(1);b.add("NiSwitchNode",sw);
    auto empty=node(4,{});empty.u8(1);empty.u8(1);empty.u8(0);b.add("BSBlastNode",empty);
    b.add("BSLightingShaderProperty",net(5));const auto f=file(b.build());
    const auto draw=read_starfield_diagnostic_binding(f,0,true);
    check(draw.geometries.size()==1&&draw.geometries[0].block==2,"active switch keeps exactly its authored geometry");
    check(read_starfield_geometry_binding(f,2,0,true).geometry_block==2,"selected and retained node walks agree");
    rejects("unsupported_membership",[&]{read_starfield_diagnostic_binding(f,0);});
    b.blocks[4].bytes.pop_back();rejects("unsupported_membership",[&]{read_starfield_diagnostic_binding(file(b.build()),0,true);});
}
void retained_batch_and_old_control() {
    static_preview_nodes();
    ++cases; auto b = fixture(); const auto f = file(b.build()); const auto bytes = f.bytes;
    const auto old = read_starfield_geometry_binding(f, 1, 0);
    const Json old_json = starfield_geometry_binding_to_json(old);
    const auto compact = read_starfield_geometry_binding(f, 1, 0, true);
    check(compact.metadata.dump().size() < 128 && compact.name == old.name &&
          compact.logical_material == old.logical_material && compact.nif_root_transform.m == old.nif_root_transform.m,
          "export binding preserves typed facts without copying the whole block table per geometry");
    const auto binding = read_starfield_diagnostic_binding(f, 0);
    check(binding.geometries.size() == 3, "all retained draws, not first draw");
    check(binding.geometries[0].block == 1 && binding.geometries[1].block == 2 && binding.geometries[2].block == 8,
          "stable block order, not raw traversal or unfiltered inventory");
    check(binding.membership.retained_blocks == std::vector<uint32_t>({0,2,1,6,8}), "accepted retained set");
    check(binding.membership.visited_blocks == std::vector<uint32_t>({0,3,2,1,6,8}), "visited is not retained");
    check(binding.raw_graph.blocks.size() == 9 && binding.raw_graph.objects.size() == 7, "removed objects stay raw");
    check(binding.geometries[1].mesh_slots[0].logical_mesh == "geometries/synthetic/b.mesh", "independent slot path");
    check(binding.geometries[0].serialized_transform.m == old.nif_root_transform.m, "old path matrix parity");
    check(old.name == "keepA" && old.logical_material == "materials/synthetic/one.mat" &&
          old.mesh_slots[0].logical_mesh == "geometries/synthetic/a.mesh" &&
          old.mesh_slots[0].index_count == 3 && old.mesh_slots[0].vertex_count == 3,
          "legacy selected independent expected fields");
    check(starfield_geometry_binding_to_json(read_starfield_geometry_binding(f, 1, 0)) == old_json,
          "old selected output unchanged after batch reading");
    check(f.bytes == bytes, "raw input unchanged");
    check(binding.geometries[0].mesh_slot == 0 && binding.geometries[1].mesh_slot == 0, "fixed slot zero");
    const Wire wire = b.build(); Json facts = binding.geometries[0].source_facts;
    check(facts["block_offset"] == Json(wire.marks.at("block1")) &&
          facts["block_size"] == Json(b.blocks[1].bytes.size()), "source tail attribution");
    const auto encoded = starfield_diagnostic_binding_to_json(binding).dump();
    check(encoded.find("geometry-diagnostic-v1") != std::string::npos, "diagnostic scope explicit");
    b.blocks[7].patch("flags", 0x200u); b.blocks[7].patch("controller", 5);
    check(read_starfield_diagnostic_binding(file(b.build()), 0).geometries.size() == 3,
          "unretained inline/controlled malformed tail does not poison the retained batch");
    b.bs = 175; b.export_data = std::string("\0\xff\0", 3);
    const auto newer = read_starfield_diagnostic_binding(file(b.build()), 0);
    check(newer.raw_graph.bs_version == 175 && newer.geometries.size() == 3, "175 actual geometry tails");
    // Slice 3 admitted BS175 in the selected binding, so the version gate must no longer fire.
    try { (void)read_starfield_geometry_binding(file(b.build()), 1, 0); }
    catch (const Error& error) { check(error.code() != "unsupported_format", "selected 175 no longer refused by version"); }
    b.strings[1] = std::string("keepA\0\xff", 7);
    const auto raw_names = read_starfield_diagnostic_binding(file(b.build()), 0);
    Json raw_facts = raw_names.geometries[0].source_facts;
    check(raw_names.geometries.size() == 3 && raw_facts["name_raw_hex"] == Json("6b6565704100ff") &&
          raw_facts["name_valid_utf8"] == Json(false), "raw Name table never fed to strict legacy NET reader");
}

void transforms_and_retained_not_visited() {
    ++cases; auto b = fixture(); auto binding = read_starfield_diagnostic_binding(file(b.build()), 0);
    const std::array<float,16> expected{-6,0,0,10, 0,-6,0,16, 0,0,6,30, 0,0,0,1};
    check(binding.geometries[2].serialized_transform.m == expected, "noncommuting root-parent-local matrix");
    point(binding.geometries[2].serialized_transform, {1,0,0}, {4,16,30});
    point(binding.geometries[0].serialized_transform, {0,0,0}, {10,20,30});
    b.blocks[0] = node(3, {3,1,none,2,6}, root_transform, {4});
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 7);
    b.blocks[7] = geom(7, "geometries/synthetic/retained.mesh");
    binding = read_starfield_diagnostic_binding(file(b.build()), 0);
    check(binding.membership.visited_blocks == std::vector<uint32_t>{0} && binding.geometries.size() == 4,
          "parentless root skip retains unvisited descendants and nullable slots");
    check(binding.geometries[2].block == 7 && binding.geometries[3].block == 8, "all retained sorted");
    b = fixture(); b.blocks[0] = node(0, {3}, identity, {4});
    binding = read_starfield_diagnostic_binding(file(b.build()), 0);
    check(binding.geometries.empty() && binding.membership.retained_blocks == std::vector<uint32_t>{0},
          "empty membership is a legitimate zero-draw binding");
    b = fixture(); b.blocks[0] = node(0, {3,1,2}, root_transform, {4}); b.roots = {0,6};
    binding = read_starfield_diagnostic_binding(file(b.build()), 6);
    check(binding.root_block == 6 && binding.geometries.size() == 1 && binding.geometries[0].block == 8,
          "explicit second footer root, not first root fallback");
    point(binding.geometries[0].serialized_transform, {1,0,0}, {-2,3,0});
    NifBuilder root_geometry; root_geometry.strings = {"rootGeometry", "materials/synthetic/root.mat"};
    Wire root_body = geom(0, "geometries/synthetic/root.mesh", root_transform); root_body.patch("shader", 1);
    root_geometry.add("BSGeometry", root_body); root_geometry.add("BSLightingShaderProperty", net(1));
    binding = read_starfield_diagnostic_binding(file(root_geometry.build()), 0);
    check(binding.geometries.size() == 1 && binding.geometries[0].block == 0, "geometry can be explicit root");
    point(binding.geometries[0].serialized_transform, {1,0,0}, {10,22,30});
}

void necessary_failures() {
    ++cases;
    for (const auto& item : std::vector<std::pair<std::string,uint32_t>>{
             {"slot0.indices", 0}, {"slot0.indices", 4}, {"slot0.indices", 12000003},
             {"slot0.vertices", 0}, {"slot0.vertices", 4000001}, {"skin", 5},
             {"shader", 99}, {"alpha", 99}}) {
        auto b = fixture(); b.blocks[2].patch(item.first, item.second);
        rejects(item.first == "skin" ? "unsupported_skin" : "malformed_input", [&] {
            (void)read_starfield_diagnostic_binding(file(b.build()), 0);
        }, 2);
    }
    for (const char* field : {"slot0", "slot1", "slot2", "slot3"}) {
        auto b = fixture(); const auto at = b.blocks[2].marks.at(field); b.blocks[2].bytes[at] = 2;
        rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2,
                static_cast<uint32_t>(field[4] - '0'));
    }
    for (const auto& path : {"../escape", "C:/outside/mesh", "geometries/../escape", "", "geometries/a\x01.mesh"}) {
        auto b = fixture(); b.blocks[2] = geom(2, path);
        rejects(std::string_view(path).empty() ? "malformed_input" : "unsafe_path", [&] {
            (void)read_starfield_diagnostic_binding(file(b.build()), 0);
        }, 2);
    }
    auto b = fixture(); b.blocks[2] = geom(2, std::string("a\0b", 3));
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); b.blocks[2] = geom(2, std::string("\xff", 1));
    rejects("unsupported_string", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); b.blocks[2].patch("skin", 99);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); b.blocks[2].patch("flags", 0x200u);
    rejects("unsupported_inline_geometry", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); b.blocks[4].patch("value", 0);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 7);
    for (uint32_t controller_block : {0u, 6u, 8u}) {
        b = fixture(); b.blocks[controller_block].patch("controller", 5);
        rejects("unsupported_controller", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); },
                controller_block == 0 ? 1u : 8u);
    }
    b = fixture(); b.blocks[2].bytes.push_back(0);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); const Wire full = b.blocks[2];
    for (size_t length = full.marks.at("tail"); length < full.bytes.size(); ++length) {
        b.blocks[2] = full; b.blocks[2].bytes.resize(length);
        uint32_t expected_slot = 0;
        for (uint32_t i = 1; i < 4; ++i)
            if (length >= full.marks.at("slot" + std::to_string(i))) expected_slot = i;
        rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2, expected_slot);
    }
    b = fixture(); b.blocks[2].patch("bounds", 0x7f800000u);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); b.blocks[2].marks["half_extent"] = b.blocks[2].marks.at("bounds") + 12;
    b.blocks[2].patch("half_extent", 0xbf800000u);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); b.blocks[2].patch("scale", 0x7f7fffffu);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    b = fixture(); b.blocks[2].patch("transform", 0x7fc00000u);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); });
    for (uint32_t scale : {0u, 0xbf800000u}) {
        b = fixture(); b.blocks[2].patch("scale", scale);
        rejects("negative_determinant", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
    }
    b = fixture(); b.blocks[0] = node(0, {5}, identity, {4});
    rejects("unsupported_membership", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); });
    try { (void)read_starfield_diagnostic_binding(file(fixture().build()), 6); check(false, "nonfooter root admitted"); }
    catch (const Error& error) { check(error.code() == "malformed_graph", "explicit root required"); }
}

void external_actor_palette() {
    ++cases; NifBuilder rig; rig.bs = 175;
    rig.strings = {"Root", "L_Hand", "R_Hand"};
    auto left = identity, right = identity; left[0] = -1; right[0] = 1;
    rig.add("NiNode", node(0, {1, 2}, root_transform));
    rig.add("NiNode", node(1, {}, left)); rig.add("NiNode", node(2, {}, right));
    const auto skeleton = file(rig.build());
    NifBuilder garment; garment.bs = 175;
    garment.strings = {"Root", "Sleeves", "SkinBMP", "materials/test.mat"};
    garment.add("NiNode", node(0, {1}));
    auto surface = geom(1, "sleeve", geometry_transform, false, {2}); surface.patch("skin", 3);
    garment.add("BSGeometry", surface);
    Wire names; names.u32(2); names.u32(2); Wire::text(names, "R_Hand"); Wire::text(names, "L_Hand");
    garment.add("SkinAttach", names);
    Wire skin; for (auto v : {0u, 4u, 2u, none, none, 0u}) skin.u32(v);
    garment.add("BSSkin::Instance", skin);
    Wire data; data.u32(2);
    for (float delta : {0.5f, -0.5f}) {
        for (int i=0;i<4;++i) data.f32(0);
        for (int i=3;i<12;++i) data.f32(identity[i]);
        data.f32(delta); data.f32(0); data.f32(0); data.f32(1);
    }
    garment.add("BSSkin::BoneData", data); garment.add("BSLightingShaderProperty", net(3));
    const auto nif = file(garment.build());
    const auto b = read_starfield_geometry_binding(nif, 1, 0, true, &skeleton);
    check(b.race_skeleton_bound && b.bind_skin_transforms.size() == 2, "SkinAttach resolves both external bones");
    // Reversed palette order, non-identity root, per-bone translations, and
    // non-identity mesh transform: no guessed lift or double placement passes.
    point(multiply(b.nif_root_transform, b.bind_skin_transforms[0]), {}, {10,23,30});
    point(multiply(b.nif_root_transform, b.bind_skin_transforms[1]), {}, {10,17,30});
    check(read_starfield_geometry_binding(nif, 1, 0, true).bind_skin_transforms.empty(), "no invented rig");
    // Apply one parent-space translation and an additive local rotation;
    // the opposite sleeve keeps the original authored bind despite palette order.
    Mat4 shift; shift.m[3]=1;shift.m[0]=0;shift.m[1]=-1;shift.m[4]=1;shift.m[5]=0;
    const std::map<std::string,Mat4> idle{{"R_Hand",shift}};
    const auto posed=read_starfield_geometry_binding(nif,1,0,true,&skeleton,&idle);
    check(posed.race_skeleton_bound&&posed.bind_skin_transforms.size()==2,"pose retains the race palette");
    point(multiply(posed.nif_root_transform,posed.bind_skin_transforms[0]),{},{9,24,30});
    point(multiply(posed.nif_root_transform,posed.bind_skin_transforms[1]),{},{10,17,30});
    for (const auto replacement : {"Missing", "R_Hand"}) {
        rig.strings[1] = replacement; const auto other = file(rig.build());
        const auto unresolved = read_starfield_geometry_binding(nif, 1, 0, true, &other);
        check(!unresolved.race_skeleton_bound && unresolved.bind_skin_transforms.empty(),
              "unresolved or ambiguous race bone never leaves a partial palette");
    }
}

void material_independence_and_tail_completeness() {
    ++cases; auto b = fixture();
    b.blocks[2].patch("flags", 0xFu); b.blocks[2].patch("shader", none); b.blocks[2].patch("alpha", 5);
    b.blocks[5].bytes = {0xff}; // unsupported shader body is not consumed
    auto binding = read_starfield_diagnostic_binding(file(b.build()), 0);
    check(binding.geometries.size() == 3 && binding.geometries[1].flags == 0xFu &&
          binding.geometries[1].shader == none && binding.geometries[1].alpha == 5,
          "hidden/shader/alpha facts never silently filter draws");
    b.blocks[2] = geom(2, "geometries/synthetic/all.mesh", identity, true);
    binding = read_starfield_diagnostic_binding(file(b.build()), 0);
    for (const auto& slot : binding.geometries[1].mesh_slots)
        check(slot.present && slot.index_count == 3 && slot.vertex_count == 3, "all four slot declarations");
    b.blocks[2].patch("slot3.vertices", 0);
    rejects("malformed_input", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2, 3);
    b = fixture(); b.blocks[2] = av(2);
    for (size_t i = 0; i < 10; ++i) b.blocks[2].f32(i == 3 || i >= 7 ? 1.0f : 0.0f);
    b.blocks[2].u32(none); b.blocks[2].u32(none); b.blocks[2].u32(none);
    for (size_t i = 0; i < 4; ++i) b.blocks[2].u8(0);
    rejects("missing_geometry_slot", [&] { (void)read_starfield_diagnostic_binding(file(b.build()), 0); }, 2);
}
} // namespace

int main() {
    try {
        retained_batch_and_old_control(); transforms_and_retained_not_visited();
        necessary_failures(); material_independence_and_tail_completeness(); external_actor_palette();
        std::cout << "{\"ok\":true,\"cases\":" << cases << ",\"checks\":" << checks << "}\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL cases=" << cases << " checks=" << checks << " " << error.what() << '\n'; return 1;
    }
}
