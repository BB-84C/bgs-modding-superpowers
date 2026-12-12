// Pure-memory acceptance cases. No argv, file writes, process launch or NIF IO.
// Expectations are handwritten from the conditional normal-mode contract.
#include "bgs_scene/starfield_membership.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

using namespace bgs::scene;
namespace {
constexpr uint32_t none = starfield_graph_no_ref;
size_t checks{};
std::string current_case;

void check(bool condition, std::string_view message) {
    ++checks;
    if (!condition) throw std::runtime_error(current_case + ": " + std::string(message));
}
template<class F> void rejects(std::string_view code, F action) {
    try { action(); }
    catch (const Error& error) {
        check(error.code() == code, std::string("expected ") + std::string(code) + ", got " + error.code());
        return;
    }
    throw std::runtime_error(current_case + ": expected rejection " + std::string(code));
}

uint32_t text(StarfieldRawGraph& graph, std::string_view bytes) {
    const auto id = static_cast<uint32_t>(graph.strings.size());
    graph.strings.push_back({id, 100 + id, 104 + id,
        std::vector<uint8_t>(bytes.begin(), bytes.end()), true});
    return id;
}
void block(StarfieldRawGraph& graph, uint32_t id, std::string type) {
    graph.blocks.push_back({id, std::move(type), {200 + id, 8}});
}
void object(StarfieldRawGraph& graph, uint32_t id, std::string_view name,
            std::vector<uint32_t> children = {},
            StarfieldGraphObjectKind kind = StarfieldGraphObjectKind::NiNode) {
    block(graph, id, kind == StarfieldGraphObjectKind::NiNode ? "NiNode" : "BSGeometry");
    StarfieldGraphObject value;
    value.block = id;
    value.kind = kind;
    value.name_index = text(graph, name);
    value.child_slots = std::move(children);
    value.flags = 0xa5a50020u;
    value.local_transform_bits = {0x80000000, 0x7fc01234, 0x3f800000, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    value.prefix = {200 + id, 3};
    value.opaque_tail = {203 + id, 5};
    graph.objects.push_back(std::move(value));
}
void extra(StarfieldRawGraph& graph, uint32_t id, std::string_view name, uint32_t bits) {
    block(graph, id, "NiIntegerExtraData");
    graph.integer_extras.push_back({id, text(graph, name), bits, {200 + id, 8}});
}
StarfieldRawGraph base(uint32_t bits = 0x2a) {
    StarfieldRawGraph graph;
    graph.source.logical_path = "synthetic.nif";
    graph.source.size = 1000;
    graph.source.sha256 = "memory-fixture";
    graph.file_version = 0x14020007;
    graph.endian = 1;
    graph.user = 12;
    graph.bs_version = 173;
    graph.export_data_sf = {0, 0xff, 0x80};
    graph.export_data_sf_range = {100, 3};
    graph.footer_roots = {0};
    object(graph, 0, "root");
    extra(graph, 100, "BSX", bits);
    graph.objects[0].extra_refs = {100};
    return graph;
}
const StarfieldMembershipSlots& node(const StarfieldMembershipView& view, uint32_t id) {
    const auto found = std::find_if(view.derived_nodes.begin(), view.derived_nodes.end(),
        [id](const auto& value) { return value.block == id; });
    if (found == view.derived_nodes.end()) throw std::runtime_error("missing derived node");
    return *found;
}
bool range_equal(StarfieldGraphRange lhs, StarfieldGraphRange rhs) {
    return lhs.offset == rhs.offset && lhs.bytes == rhs.bytes;
}
// Field-by-field independently of either product serializer. Includes fields
// the membership algorithm must not consume or normalize (including NaN bits).
void raw_equal(const StarfieldRawGraph& a, const StarfieldRawGraph& b) {
    check(a.source.logical_path == b.source.logical_path && a.source.physical_path == b.source.physical_path &&
          a.source.size == b.source.size && a.source.sha256 == b.source.sha256, "raw SourceFile changed");
    check(a.file_version == b.file_version && a.endian == b.endian && a.user == b.user &&
          a.bs_version == b.bs_version && a.footer_roots == b.footer_roots &&
          a.export_data_sf == b.export_data_sf && range_equal(a.export_data_sf_range, b.export_data_sf_range),
          "raw header/footer/export changed");
    check(a.strings.size() == b.strings.size() && a.blocks.size() == b.blocks.size() &&
          a.objects.size() == b.objects.size() && a.integer_extras.size() == b.integer_extras.size(),
          "raw inventory sizes changed");
    for (size_t i = 0; i < a.strings.size(); ++i) {
        const auto& x = a.strings[i]; const auto& y = b.strings[i];
        check(x.index == y.index && x.length_offset == y.length_offset && x.content_offset == y.content_offset &&
              x.raw == y.raw && x.valid_utf8 == y.valid_utf8, "raw string changed");
    }
    for (size_t i = 0; i < a.blocks.size(); ++i) {
        const auto& x = a.blocks[i]; const auto& y = b.blocks[i];
        check(x.index == y.index && x.type == y.type && range_equal(x.range, y.range), "raw block changed");
    }
    for (size_t i = 0; i < a.objects.size(); ++i) {
        const auto& x = a.objects[i]; const auto& y = b.objects[i];
        check(x.block == y.block && x.kind == y.kind && x.name_index == y.name_index &&
              x.extra_refs == y.extra_refs && x.controller == y.controller && x.flags == y.flags &&
              x.local_transform_bits == y.local_transform_bits && x.collision == y.collision &&
              x.child_slots == y.child_slots && range_equal(x.prefix, y.prefix) &&
              range_equal(x.opaque_tail, y.opaque_tail), "raw object field changed");
    }
    for (size_t i = 0; i < a.integer_extras.size(); ++i) {
        const auto& x = a.integer_extras[i]; const auto& y = b.integer_extras[i];
        check(x.block == y.block && x.name_index == y.name_index && x.value == y.value &&
              range_equal(x.range, y.range), "raw integer extra changed");
    }
}

// Executable counterfactuals, not prefilled wrong answers. This deliberately
// reduced flat-tree implementation reads the same fixture and makes one of
// four historical mistakes. It never calls the product adapter or serializer.
enum class Mutant { PrefixOnly, GeometryType, Unconditional, CompactAndIncrement };
struct FlatObservation { std::vector<uint32_t> slots, retained; };
FlatObservation wrong_flat_projection(const StarfieldRawGraph& graph, Mutant mutant) {
    FlatObservation result{graph.objects[0].child_slots, {0}};
    const bool callback = mutant == Mutant::Unconditional || (graph.integer_extras[0].value & 0x20) != 0;
    for (size_t i = 0; callback && i < result.slots.size(); ++i) {
        const uint32_t id = result.slots[i];
        if (id == none) continue;
        const auto object_it = std::find_if(graph.objects.begin(), graph.objects.end(),
            [id](const auto& item) { return item.block == id; });
        if (object_it == graph.objects.end()) throw std::runtime_error("bad flat mutant fixture");
        const auto name_it = std::find_if(graph.strings.begin(), graph.strings.end(),
            [&](const auto& item) { return item.index == object_it->name_index; });
        if (name_it == graph.strings.end()) throw std::runtime_error("missing flat mutant name");
        std::string name(name_it->raw.begin(), name_it->raw.end());
        const bool match = mutant == Mutant::GeometryType ? object_it->kind == StarfieldGraphObjectKind::BSGeometry :
            mutant == Mutant::PrefixOnly ? name.starts_with("EditorMarker") : name.find("EditorMarker") != std::string::npos;
        if (!match) continue;
        if (mutant == Mutant::CompactAndIncrement)
            result.slots.erase(result.slots.begin() + static_cast<std::ptrdiff_t>(i));
        else result.slots[i] = none;
    }
    for (uint32_t id : result.slots) if (id != none) result.retained.push_back(id);
    return result;
}
void executable_counterfactuals() {
    current_case = "four executable wrong mutants";
    auto graph = base();
    object(graph, 1, "xEditorMarkerx");
    object(graph, 2, "EditorMarker", {}, StarfieldGraphObjectKind::BSGeometry);
    object(graph, 3, "plain", {}, StarfieldGraphObjectKind::BSGeometry);
    graph.objects[0].child_slots = {1, 2, 3};
    const auto contract = [](const FlatObservation& observed) {
        return observed.slots == std::vector<uint32_t>({none, none, 3}) &&
               observed.retained == std::vector<uint32_t>({0, 3});
    };
    const auto correct = build_starfield_normal_membership(graph, 0);
    check(contract({node(correct, 0).child_slots, correct.retained_blocks}), "product satisfies hand-defined active fixture");
    check(!contract(wrong_flat_projection(graph, Mutant::PrefixOnly)), "prefix-only mutant is killed by interior substring");
    check(!contract(wrong_flat_projection(graph, Mutant::GeometryType)), "type-filter mutant is killed by marker node and plain geometry");
    check(!contract(wrong_flat_projection(graph, Mutant::CompactAndIncrement)), "compaction mutant is killed by holes and consecutive markers");

    graph.integer_extras[0].value = 0;
    const auto closed_contract = [](const FlatObservation& observed) {
        return observed.slots == std::vector<uint32_t>({1, 2, 3}) &&
               observed.retained == std::vector<uint32_t>({0, 1, 2, 3});
    };
    const auto closed = build_starfield_normal_membership(graph, 0);
    check(closed_contract({node(closed, 0).child_slots, closed.retained_blocks}), "product satisfies hand-defined closed fixture");
    check(!closed_contract(wrong_flat_projection(graph, Mutant::Unconditional)), "unconditional mutant is killed by clear BSX bit");
}

void gate_and_order() {
    current_case = "gate and ordered canonical BSX";
    auto graph = base(0x42);
    object(graph, 7, "EditorMarker");
    graph.objects[0].child_slots = {7};
    auto view = build_starfield_normal_membership(graph, 0);
    check(!view.handled && view.bsx_found && view.bsx_before == 0x42 && view.bsx_after == 0x42,
          "clear bit leaves value unchanged and does not handle callback");
    check(view.visited_blocks.empty() && view.retained_blocks == std::vector<uint32_t>({0, 7}),
          "clear bit retains root-reachable members regardless of names or root.flags");
    check(node(view, 7).derived_parent == 0 && node(view, 7).derived_index == 0, "ungated derived parent retained");
    graph.objects[0].extra_refs.clear();
    view = build_starfield_normal_membership(graph, 0);
    check(!view.handled && !view.bsx_found && view.detached_edges.empty(), "missing key does not run callback");
    extra(graph, 101, "MaterialID", 0x20);
    graph.objects[1].extra_refs = {101};
    view = build_starfield_normal_membership(graph, 0);
    check(!view.handled && view.visited_blocks.empty(), "child MaterialID is not an entry gate");

    extra(graph, 102, "BSX", 0x20);
    graph.objects[0].extra_refs = {none, 101, 100, 102};
    view = build_starfield_normal_membership(graph, 0);
    check(view.bsx_block == 100 && !view.handled && view.retained_blocks.size() == 2,
          "first duplicate with bit clear beats later set bit");
    graph.objects[0].extra_refs = {101, 102, 100};
    view = build_starfield_normal_membership(graph, 0);
    check(view.bsx_block == 102 && view.handled && view.bsx_after == 0 && view.detached_edges.size() == 1,
          "ordered root refs not integer inventory order determine first BSX");

    graph.strings.back().raw = {'b','s','x'};
    graph.objects[0].extra_refs = {102};
    view = build_starfield_normal_membership(graph, 0);
    check(!view.bsx_found, "canonical key equality is exact ASCII, not case folded");
    graph.strings.back().raw = {'B','S','X',0,0xff};
    view = build_starfield_normal_membership(graph, 0);
    check(view.bsx_found && view.handled, "BSX effective C prefix ignores non-ASCII after NUL");
    graph.strings.back().raw = {'B','S','X','x'};
    check(!build_starfield_normal_membership(graph, 0).bsx_found, "BSX lookup is not substring lookup");
    graph = base(0x20);
    graph.blocks[1].type = "BSXFlags";
    view = build_starfield_normal_membership(graph, 0);
    check(view.handled && view.detached_edges.empty() && view.bsx_after == 0,
          "BSXFlags body qualifies and zero matches still handles and clears gate");
}

void matching_and_counterfactuals() {
    current_case = "substring, type independence and mutation counterexamples";
    auto graph = base();
    object(graph, 1, "before-eDiToRmArKeR-after", {2});
    object(graph, 2, "not visited");
    object(graph, 3, "EditorMarker", {}, StarfieldGraphObjectKind::BSGeometry);
    object(graph, 4, "plain", {}, StarfieldGraphObjectKind::BSGeometry);
    graph.objects[0].child_slots = {1, 3, 4};
    const auto before = graph;
    auto view = build_starfield_normal_membership(graph, 0);
    // Prefix-only mutant would retain 1/2. Geometry-type mutant would retain
    // marker NiNode 1, or remove non-marker geometry 4. Both are wrong here.
    check(view.visited_blocks == std::vector<uint32_t>({0, 1, 3, 4}), "preorder skips matched subtree, keeps later siblings");
    check(view.retained_blocks == std::vector<uint32_t>({0, 4}), "substring and name, not object type, define removal");
    check(view.detached_edges.size() == 2 && view.detached_edges[0].parent == 0 &&
          view.detached_edges[0].slot == 0 && view.detached_edges[0].child == 1 &&
          view.detached_edges[1].slot == 1 && view.detached_edges[1].child == 3, "detach event order and original slots");
    check(node(view, 1).derived_parent == none && node(view, 1).derived_index == none &&
          node(view, 3).derived_parent == none && node(view, 3).derived_index == none,
          "detached node and leaf clear their derived parent/index");
    check(node(view, 2).derived_parent == 1, "unvisited child remains attached inside detached subtree");
    check(view.bsx_before == 42 && view.bsx_after == 10, "clear only bit 0x20 in selected view value");
    raw_equal(before, graph);
    const auto again = build_starfield_normal_membership(graph, 0);
    check(starfield_membership_to_json(again) == starfield_membership_to_json(view), "raw repeat is deterministic, not stateful");
    auto consumed = graph;
    consumed.integer_extras[0].value = view.bsx_after;
    const auto second = build_starfield_normal_membership(consumed, 0);
    check(!second.handled && second.visited_blocks.empty() && second.bsx_after == 10 &&
          second.retained_blocks == std::vector<uint32_t>({0, 1, 2, 3, 4}), "already-cleared gate performs no callback");

    auto ungated = graph;
    ungated.objects[0].extra_refs.clear();
    const auto no_key = build_starfield_normal_membership(ungated, 0);
    check(no_key.retained_blocks == std::vector<uint32_t>({0, 1, 2, 3, 4}) && no_key.detached_edges.empty(),
          "unconditional-removal mutant is rejected by a missing-key marker fixture");

    const std::vector<std::pair<std::string, bool>> names{
        {"EditorMarker", true}, {"xxEDITORmarkerYY", true}, {"editormarker", true},
        {"EditorMarke", false}, {"Editor Marker", false}, {"", false},
        {std::string("plain\0EditorMarker", 18), false},
        {std::string("EditorMarker\0\xff", 14), true}};
    for (const auto& [name, match] : names) {
        auto sample = base();
        object(sample, 1, name);
        sample.objects[0].child_slots = {1};
        const auto result = build_starfield_normal_membership(sample, 0);
        check(result.detached_edges.size() == (match ? 1u : 0u), "ASCII/C-string matcher handwritten case");
    }
}

void root_skip_nested_and_holes() {
    current_case = "root skip versus retained and single-step size";
    auto graph = base();
    object(graph, 1, "EditorMarker", {2});
    object(graph, 2, "EditorMarker");
    object(graph, 3, "later");
    graph.objects[0].child_slots = {1, 3};
    graph.objects[0].name_index = graph.objects[1].name_index;
    auto view = build_starfield_normal_membership(graph, 0);
    check(view.visited_blocks == std::vector<uint32_t>({0}) && view.detached_edges.empty(), "no-parent root is not removed");
    check(view.retained_blocks == std::vector<uint32_t>({0, 1, 2, 3}) && node(view, 1).derived_parent == 0,
          "root-skipped descendants remain retained, not detached");
    graph.objects[0].name_index = 0;
    view = build_starfield_normal_membership(graph, 0);
    check(view.visited_blocks == std::vector<uint32_t>({0, 1, 3}) && view.retained_blocks == std::vector<uint32_t>({0, 3}),
          "matched parent suppresses nested callback but not later sibling");

    auto holes = base();
    object(holes, 10, "EditorMarker");
    object(holes, 11, "EditorMarker");
    object(holes, 12, "EditorMarker");
    object(holes, 13, "last stable");
    holes.objects[0].child_slots = {10, 11, 12, 13, none};
    view = build_starfield_normal_membership(holes, 0);
    // A compaction + increment mutant skips 11; a compaction-without-skip
    // mutant renumbers 13. Neither matches this original-index result.
    check(view.visited_blocks == std::vector<uint32_t>({0, 10, 11, 12, 13}), "all consecutive markers and later sibling visited");
    check(node(view, 0).child_slots == std::vector<uint32_t>({none, none, none, 13, none}) &&
          node(view, 0).logical_size == 5 && node(view, 0).nonnull_count == 1 && node(view, 13).derived_index == 3,
          "compaction and preexisting-tail-trimming mutants violate original slots/size");
    holes.objects[0].child_slots = {13, 10, none, 11, 12};
    view = build_starfield_normal_membership(holes, 0);
    check(node(view, 0).child_slots == std::vector<uint32_t>({13, none, none, none, none}) &&
          node(view, 0).logical_size == 4 && node(view, 0).nonnull_count == 1,
          "removing old last index shrinks once, not through prior holes");

    auto nested = base();
    object(nested, 1, "branch", {2, 3});
    object(nested, 2, "EditorMarker");
    object(nested, 3, "EditorMarker");
    object(nested, 4, "sibling");
    nested.objects[0].child_slots = {1, 4};
    view = build_starfield_normal_membership(nested, 0);
    check(view.visited_blocks == std::vector<uint32_t>({0, 1, 2, 3, 4}) &&
          node(view, 1).logical_size == 1 && node(view, 1).nonnull_count == 0 &&
          view.retained_blocks == std::vector<uint32_t>({0, 1, 4}), "nested mutable logical-size frame resumes parent sibling");
}

void unsupported_and_validation() {
    current_case = "necessary unknowns and malformed graph";
    auto graph = base();
    object(graph, 1, "plain");
    graph.objects[0].child_slots = {1};
    graph.objects[1].name_index = none;
    const auto frozen = graph;
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });
    raw_equal(frozen, graph);
    graph.objects[1].name_index = 999;
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });
    graph.objects[0].extra_refs.clear();
    check(build_starfield_normal_membership(graph, 0).retained_blocks.size() == 2, "gate closed does not access missing name");
    graph = base(); object(graph, 1, std::string("\xc3\xa9", 2)); graph.objects[0].child_slots = {1};
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });

    graph = base(); block(graph, 9, "OpaqueExtra"); graph.objects[0].extra_refs = {9, 100};
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });
    auto extra_only=base(); block(extra_only,9,"UnknownExtraData"); extra_only.objects[0].extra_refs={9,100};
    rejects("unsupported_membership",[&]{build_starfield_normal_membership(extra_only,0);});
    const auto projected=build_starfield_normal_membership(extra_only,0,true);
    check(projected.handled&&projected.bsx_block==100&&projected.ignored_root_extras==std::vector<uint32_t>{9},
        "export records ignored ExtraData and still applies the first actual BSX");
    extra_only.objects[0].child_slots={9};
    rejects("unsupported_membership",[&]{build_starfield_normal_membership(extra_only,0,true);});
    graph.objects[0].extra_refs = {100, 9};
    check(build_starfield_normal_membership(graph, 0).handled, "opaque extra after first BSX cannot change first match");
    graph.objects[0].extra_refs = {9};
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.integer_extras[0].name_index = none;
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.strings[1].raw = {0xff};
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });

    graph = base(); block(graph, 9, "UnknownSceneObject"); graph.objects[0].child_slots = {9};
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); block(graph, 9, "UnknownSceneObject"); object(graph, 1, "EditorMarker", {9});
    graph.objects[0].child_slots = {1};
    check(build_starfield_normal_membership(graph, 0).retained_blocks == std::vector<uint32_t>({0}),
          "opaque object inside removed/skipped subtree is not needed for retained membership");

    graph = base();
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 100); });
    graph.footer_roots = {999};
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 999); });
    graph = base(); block(graph, 9, "UnknownSceneObject"); graph.footer_roots = {9};
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 9); });
    graph = base(); graph.blocks.push_back(graph.blocks[0]);
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.objects.push_back(graph.objects[0]);
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.integer_extras.push_back(graph.integer_extras[0]);
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.strings.push_back(graph.strings[0]);
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.footer_roots.push_back(0);
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.objects[0].child_slots = {999};
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.objects[0].extra_refs.push_back(999);
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.objects[0].controller = 999;
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.objects[0].collision = 999;
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); object(graph, 1, "child"); graph.objects[0].child_slots = {1, 1};
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); object(graph, 1, "left", {3}); object(graph, 2, "right", {3}); object(graph, 3, "shared");
    graph.objects[0].child_slots = {1, 2};
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); object(graph, 1, "child", {0}); graph.objects[0].child_slots = {1};
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); object(graph, 1, "parent", {0});
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); object(graph, 1, "other", {2}); object(graph, 2, "cycle", {1});
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); object(graph, 1, "leaf", {0}, StarfieldGraphObjectKind::BSGeometry);
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.objects[0].kind = StarfieldGraphObjectKind::BSGeometry;
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.blocks[1].type = "OpaqueExtra";
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph = base(); graph.objects[0].child_slots.assign(65536, none);
    rejects("unsupported_membership", [&] { build_starfield_normal_membership(graph, 0); });
    graph.objects[0].child_slots.pop_back();
    check(node(build_starfield_normal_membership(graph, 0), 0).logical_size == 65535,
          "maximum native slot domain is accepted without shrinking null tail");
}

void mapping_depth_ownership_and_json() {
    current_case = "non-positional indices, depth, ownership and output claims";
    auto graph = base();
    object(graph, 42, "stable");
    graph.objects[0].child_slots = {none, 42};
    graph.footer_roots.push_back(42); // A footer root with an incoming edge is inconsistent.
    rejects("malformed_graph", [&] { build_starfield_normal_membership(graph, 0); });
    graph.footer_roots.pop_back();
    std::reverse(graph.objects.begin(), graph.objects.end());
    std::reverse(graph.blocks.begin(), graph.blocks.end());
    std::reverse(graph.strings.begin(), graph.strings.end());
    auto owned = build_starfield_normal_membership(graph, 0);
    check(owned.retained_blocks == std::vector<uint32_t>({0, 42}) && node(owned, 42).derived_index == 1,
          "block/string mappings do not assume vector index equals id");
    graph.objects.clear(); graph.strings.clear(); graph.blocks.clear();
    check(owned.retained_blocks == std::vector<uint32_t>({0, 42}) && node(owned, 0).child_slots[1] == 42,
          "view owns all returned member state");

    const auto serialized = starfield_membership_to_json(owned);
    Json expected = Json::Object{
        {"schema", "starfield-normal-membership-v1"}, {"rule", "conditional-membership"},
        {"scope", "static conditional Starfield membership; no world transform or rendering"},
        {"assumptions", Json::Array{"normal/stable mode only", "canonical ASCII interning", "qualified NiNode/Fade detach path"}},
        {"source", Json::Object{{"logical_path", "synthetic.nif"}, {"sha256", "memory-fixture"}, {"size", uint64_t{1000}}}},
        {"root_block", uint32_t{0}}, {"handled", true}, {"bsx_found", true}, {"bsx_block", uint32_t{100}},
        {"bsx_before", uint32_t{42}}, {"bsx_after", uint32_t{10}}, {"gate_open", true},
        {"visited_blocks", Json::Array{uint32_t{0}, uint32_t{42}}},
        {"retained_blocks", Json::Array{uint32_t{0}, uint32_t{42}}},
        {"derived_nodes", Json::Array{
            Json::Object{{"block", uint32_t{42}}, {"derived", true}, {"parent", uint32_t{0}}, {"index", uint32_t{1}},
                         {"slots", Json::Array{}}, {"logical_size", uint32_t{0}}, {"nonnull_count", uint32_t{0}}},
            Json::Object{{"block", uint32_t{0}}, {"derived", true}, {"parent", none}, {"index", none},
                         {"slots", Json::Array{none, uint32_t{42}}}, {"logical_size", uint32_t{2}}, {"nonnull_count", uint32_t{1}}}}},
        {"detached_edges", Json::Array{}}, {"world_transform_computed", false}, {"render_qualified", false},
        {"runtime_observed", false}, {"raw_graph_immutable", true}};
    check(serialized == expected, "exact semantic JSON projection, including explicit false claims");
    check(!serialized.dump().empty(), "JSON serialization consumes the value tree");

    auto deep = base();
    constexpr uint32_t depth = 8192; // Frozen adversarial-depth test, not an operational budget.
    // Reuse one valid string to avoid making this a quadratic fixture builder.
    for (uint32_t i = 1; i <= depth; ++i) {
        const uint32_t id = 1000 + i;
        block(deep, id, "NiNode");
        StarfieldGraphObject value;
        value.block = id; value.name_index = 0;
        if (i < depth) value.child_slots = {id + 1};
        deep.objects.push_back(std::move(value));
    }
    deep.objects[0].child_slots = {1001};
    const auto view = build_starfield_normal_membership(deep, 0);
    check(view.visited_blocks.size() == depth + 1 && view.retained_blocks.size() == depth + 1 &&
          view.retained_blocks.back() == 1000 + depth, "deep graph uses bounded explicit traversal frames");
}
}

int main() {
    try {
        executable_counterfactuals();
        gate_and_order();
        matching_and_counterfactuals();
        root_skip_nested_and_holes();
        unsupported_and_validation();
        mapping_depth_ownership_and_json();
        std::cout << "membership checks passed: " << checks << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
