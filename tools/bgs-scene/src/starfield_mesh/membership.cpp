#include "bgs_scene/starfield_membership.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <string_view>
#include <utility>

namespace bgs::scene {
namespace {
constexpr uint32_t kNoRef = starfield_graph_no_ref;
constexpr uint32_t kMarkerBit = 0x20u;
constexpr std::string_view kMarker = "editormarker";

[[noreturn]] void malformed(std::string_view message) {
    throw Error("malformed_graph", std::string(message));
}
[[noreturn]] void unsupported(std::string_view message) {
    throw Error("unsupported_membership", std::string(message));
}

struct GraphIndex {
    std::map<uint32_t, size_t> blocks, objects, extras, strings;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> parents;
};

GraphIndex index_graph(const StarfieldRawGraph& graph, bool export_preview) {
    GraphIndex index;
    for (size_t i = 0; i < graph.blocks.size(); ++i) {
        const auto id = graph.blocks[i].index;
        if (id == kNoRef || !index.blocks.emplace(id, i).second)
            malformed("invalid or duplicate block index");
    }
    for (size_t i = 0; i < graph.strings.size(); ++i) {
        const auto id = graph.strings[i].index;
        if (id == kNoRef || !index.strings.emplace(id, i).second)
            malformed("invalid or duplicate string index");
    }
    auto require_ref = [&](uint32_t ref) {
        if (ref != kNoRef && !index.blocks.contains(ref)) malformed("reference points outside the block inventory");
    };
    for (size_t i = 0; i < graph.objects.size(); ++i) {
        const auto& object = graph.objects[i];
        const auto block = index.blocks.find(object.block);
        if (block == index.blocks.end()) malformed("decoded object has no block");
        if (!index.objects.emplace(object.block, i).second) malformed("duplicate decoded object block");
        const auto& type = graph.blocks[block->second].type;
        const bool preview_node=export_preview && (type=="BSBlastNode"||type=="NiSwitchNode");
        if ((object.kind == StarfieldGraphObjectKind::NiNode && type != "NiNode" && !preview_node) ||
            (object.kind == StarfieldGraphObjectKind::BSGeometry && type != "BSGeometry") ||
            (object.kind != StarfieldGraphObjectKind::NiNode && object.kind != StarfieldGraphObjectKind::BSGeometry))
            malformed("object kind disagrees with its raw block type");
        if (object.kind != StarfieldGraphObjectKind::NiNode && !object.child_slots.empty())
            malformed("non-NiNode object declares child slots");
        if (object.child_slots.size() > 65535)
            unsupported("child slot count exceeds the qualified native index domain");
        for (uint32_t ref : object.extra_refs) require_ref(ref);
        require_ref(object.controller);
        require_ref(object.collision);
        for (uint32_t ref : object.child_slots) require_ref(ref);
    }
    for (size_t i = 0; i < graph.integer_extras.size(); ++i) {
        const auto& extra = graph.integer_extras[i];
        const auto block = index.blocks.find(extra.block);
        if (block == index.blocks.end()) malformed("decoded integer extra has no block");
        if (!index.extras.emplace(extra.block, i).second) malformed("duplicate integer extra block");
        const auto& type = graph.blocks[block->second].type;
        if (type != "NiIntegerExtraData" && type != "BSXFlags")
            malformed("integer extra disagrees with its raw block type");
    }
    for (const auto& object : graph.objects) {
        for (size_t slot = 0; slot < object.child_slots.size(); ++slot) {
            const uint32_t child = object.child_slots[slot];
            if (child == kNoRef) continue;
            if (index.extras.contains(child)) malformed("integer extra used as a scene child");
            if (!index.parents.emplace(child, std::make_pair(object.block, static_cast<uint32_t>(slot))).second)
                malformed("DAG or duplicate child slot has inconsistent parent/index");
        }
    }
    std::set<uint32_t> roots;
    for (uint32_t root : graph.footer_roots) {
        if (!index.blocks.contains(root)) malformed("footer root has no block");
        if (!roots.insert(root).second) malformed("duplicate footer root");
        if (index.parents.contains(root)) malformed("footer root also has an incoming child edge");
    }

    // Validate all decoded components, including ones unreachable from the
    // selected root. Opaque children keep their incoming edge but have no
    // invented children; they are rejected later only if membership needs them.
    std::vector<uint8_t> state(graph.objects.size());
    struct Frame { size_t object, next_slot; };
    std::vector<Frame> stack;
    for (size_t i = 0; i < graph.objects.size(); ++i) {
        if (state[i] != 0) continue;
        state[i] = 1;
        stack.push_back({i, 0});
        while (!stack.empty()) {
            auto& frame = stack.back();
            const auto& children = graph.objects[frame.object].child_slots;
            if (frame.next_slot == children.size()) {
                state[frame.object] = 2;
                stack.pop_back();
                continue;
            }
            const uint32_t child = children[frame.next_slot++];
            if (child == kNoRef) continue;
            const auto found = index.objects.find(child);
            if (found == index.objects.end()) continue;
            const size_t position = found->second;
            if (state[position] == 1) malformed("cycle in decoded object graph");
            if (state[position] == 2) continue;
            state[position] = 1;
            stack.push_back({position, 0});
        }
    }
    return index;
}

// File string lengths supply the terminating boundary if there is no stored
// NUL. Only the effective C prefix participates; bytes after a NUL stay raw.
std::string ascii_c_string(const StarfieldRawGraph& graph, const GraphIndex& index, uint32_t name) {
    const auto found = index.strings.find(name);
    if (name == kNoRef || found == index.strings.end())
        unsupported("required name is null or missing, not an empty-string no-match");
    const auto& raw = graph.strings[found->second].raw;
    const auto end = std::find(raw.begin(), raw.end(), uint8_t{0});
    for (auto byte = raw.begin(); byte != end; ++byte)
        if (*byte >= 0x80u) unsupported("non-ASCII effective C string is outside the canonical ASCII domain");
    return std::string(raw.begin(), end);
}

bool marker_name(const StarfieldRawGraph& graph, const GraphIndex& index, uint32_t name_index) {
    std::string name = ascii_c_string(graph, index, name_index);
    for (char& byte : name)
        if (byte >= 'A' && byte <= 'Z') byte = static_cast<char>(byte - 'A' + 'a');
    // Offset zero is a hit. Do not convert the offset itself to a bool.
    return name.find(kMarker) != std::string::npos;
}

size_t required_object(const GraphIndex& index, uint32_t block) {
    const auto found = index.objects.find(block);
    if (found == index.objects.end()) unsupported("necessary scene object has only an opaque body");
    return found->second;
}

std::vector<uint32_t> retained(const StarfieldMembershipView& view, const GraphIndex& index) {
    std::vector<uint32_t> result;
    std::vector<uint32_t> stack{view.root_block};
    while (!stack.empty()) {
        const uint32_t block = stack.back();
        stack.pop_back();
        const auto& node = view.derived_nodes[required_object(index, block)];
        result.push_back(block);
        for (size_t i = node.logical_size; i > 0; --i) {
            const uint32_t child = node.child_slots[i - 1];
            if (child != kNoRef) stack.push_back(child);
        }
    }
    return result;
}

Json uint_array(const std::vector<uint32_t>& values) {
    Json::Array result;
    for (uint32_t value : values) result.emplace_back(value);
    return result;
}
}

StarfieldMembershipView build_starfield_normal_membership(const StarfieldRawGraph& graph,
    uint32_t root_block, bool preview_ignore_root_extras) {
    const GraphIndex index = index_graph(graph,preview_ignore_root_extras);
    if (std::find(graph.footer_roots.begin(), graph.footer_roots.end(), root_block) == graph.footer_roots.end())
        malformed("selected block is not an explicit footer root");
    const size_t root_position = required_object(index, root_block);
    StarfieldMembershipView view;
    view.source = graph.source;
    view.root_block = root_block;
    view.derived_nodes.reserve(graph.objects.size());
    for (const auto& object : graph.objects) {
        StarfieldMembershipSlots node;
        node.block = object.block;
        node.child_slots = object.child_slots;
        node.logical_size = static_cast<uint32_t>(object.child_slots.size());
        node.nonnull_count = static_cast<uint32_t>(std::count_if(object.child_slots.begin(), object.child_slots.end(),
            [](uint32_t ref) { return ref != kNoRef; }));
        if (const auto parent = index.parents.find(object.block); parent != index.parents.end()) {
            node.derived_parent = parent->second.first;
            node.derived_index = parent->second.second;
        }
        view.derived_nodes.push_back(std::move(node));
    }

    // Model canonical interned ASCII keys without claiming native pointer
    // identity. Only root extra order is searched, and the first exact BSX wins.
    for (uint32_t ref : graph.objects[root_position].extra_refs) {
        if (ref == kNoRef) continue;
        const auto found = index.extras.find(ref);
        if (found == index.extras.end()) {
            // This is a root ExtraData slot only, never an alternate parent
            // path, child, or actual BSX decoder. Keep the guard for inspection
            // and for any block that doubles as a geometry/control reference.
            const auto& block = graph.blocks.at(index.blocks.at(ref));
            const bool geometry_or_control = index.objects.contains(ref)||index.parents.contains(ref)||
                std::find(graph.footer_roots.begin(),graph.footer_roots.end(),ref)!=graph.footer_roots.end()||
                std::any_of(graph.objects.begin(),graph.objects.end(),[&](const auto& o){return o.controller==ref||o.collision==ref;});
            if(!preview_ignore_root_extras||geometry_or_control||!block.type.ends_with("ExtraData"))
                unsupported("opaque extra before the first BSX may change first-match lookup");
            view.ignored_root_extras.push_back(ref);
            continue;
        }
        const auto& extra = graph.integer_extras[found->second];
        if (ascii_c_string(graph, index, extra.name_index) != "BSX") continue;
        view.bsx_found = true;
        view.bsx_block = ref;
        view.bsx_before = view.bsx_after = extra.value;
        break;
    }

    if (view.bsx_found && (view.bsx_before & kMarkerBit) != 0) {
        // A frame is resumed after each child returns. The loop reloads the
        // current logical size each time; it never caches a reverse child list.
        struct Frame { size_t object; uint32_t next_slot; bool entered; };
        std::vector<Frame> stack{{root_position, 0, false}};
        while (!stack.empty()) {
            auto& frame = stack.back();
            auto& node = view.derived_nodes[frame.object];
            if (!frame.entered) {
                frame.entered = true;
                view.visited_blocks.push_back(node.block);
                if (marker_name(graph, index, graph.objects[frame.object].name_index)) {
                    if (node.derived_parent != kNoRef) {
                        auto& parent = view.derived_nodes[required_object(index, node.derived_parent)];
                        const auto& raw_parent = graph.objects[required_object(index, node.derived_parent)];
                        if (raw_parent.kind != StarfieldGraphObjectKind::NiNode)
                            unsupported("detach parent is outside the qualified NiNode path");
                        const uint32_t slot = node.derived_index;
                        if (slot >= parent.logical_size || parent.child_slots[slot] != node.block || parent.nonnull_count == 0)
                            malformed("derived parent/index/slot disagreement during detach");
                        view.detached_edges.push_back({parent.block, slot, node.block});
                        parent.child_slots[slot] = kNoRef;
                        --parent.nonnull_count;
                        if (slot == parent.logical_size - 1) --parent.logical_size;
                        node.derived_parent = node.derived_index = kNoRef;
                    }
                    // Callback result 2: skip subtree, return 0 to the parent.
                    // A matching parentless root is retained with its children.
                    stack.pop_back();
                    continue;
                }
            }
            if (frame.next_slot >= node.logical_size) {
                stack.pop_back();
                continue;
            }
            const uint32_t child = node.child_slots[frame.next_slot++];
            if (child != kNoRef) stack.push_back({required_object(index, child), 0, false});
        }
        view.handled = true; // Entry was processed, not a count of detached edges.
        view.bsx_after = view.bsx_before & ~kMarkerBit;
    }
    view.retained_blocks = retained(view, index);
    return view;
}

Json starfield_membership_to_json(const StarfieldMembershipView& view) {
    Json::Array nodes, edges;
    for (const auto& node : view.derived_nodes)
        nodes.emplace_back(Json::Object{
            {"block", node.block}, {"derived", true}, {"parent", node.derived_parent}, {"index", node.derived_index},
            {"slots", uint_array(node.child_slots)}, {"logical_size", node.logical_size}, {"nonnull_count", node.nonnull_count}});
    for (const auto& edge : view.detached_edges)
        edges.emplace_back(Json::Object{{"parent", edge.parent}, {"slot", edge.slot}, {"child", edge.child}, {"derived", true}});
    return Json::Object{
        {"schema", "starfield-normal-membership-v1"}, {"rule", "conditional-membership"},
        {"scope", "static conditional Starfield membership; no world transform or rendering"},
        {"assumptions", Json::Array{"normal/stable mode only", "canonical ASCII interning", "qualified NiNode/Fade detach path"}},
        {"source", Json::Object{{"logical_path", view.source.logical_path}, {"sha256", view.source.sha256}, {"size", view.source.size}}},
        {"root_block", view.root_block}, {"handled", view.handled}, {"bsx_found", view.bsx_found}, {"bsx_block", view.bsx_block},
        {"bsx_before", view.bsx_before}, {"bsx_after", view.bsx_after},
        {"gate_open", view.bsx_found && (view.bsx_before & kMarkerBit) != 0},
        {"visited_blocks", uint_array(view.visited_blocks)}, {"retained_blocks", uint_array(view.retained_blocks)},
        {"derived_nodes", std::move(nodes)}, {"detached_edges", std::move(edges)},
        {"world_transform_computed", false}, {"render_qualified", false}, {"runtime_observed", false}, {"raw_graph_immutable", true}};
}
} // namespace bgs::scene
