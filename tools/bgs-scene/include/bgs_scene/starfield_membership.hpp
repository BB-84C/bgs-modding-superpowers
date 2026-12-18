#pragma once

#include "bgs_scene/starfield_graph.hpp"

namespace bgs::scene {
struct StarfieldMembershipSlots {
    uint32_t block{};
    uint32_t derived_parent{starfield_graph_no_ref}, derived_index{starfield_graph_no_ref};
    std::vector<uint32_t> child_slots;
    uint32_t logical_size{}, nonnull_count{};
};
struct StarfieldMembershipDetach { uint32_t parent{}, slot{}, child{}; };
struct StarfieldMembershipView {
    SourceFile source;
    uint32_t root_block{};
    bool handled{}, bsx_found{};
    uint32_t bsx_block{starfield_graph_no_ref}, bsx_before{}, bsx_after{};
    std::vector<uint32_t> visited_blocks, retained_blocks;
    std::vector<StarfieldMembershipSlots> derived_nodes;
    std::vector<StarfieldMembershipDetach> detached_edges;
    // Export-preview only: raw block IDs skipped during root BSX lookup.
    std::vector<uint32_t> ignored_root_extras;
};
// Explicit footer root. Conditional normal/stable mode, canonical ASCII
// interning and the qualified NiNode detach path. Raw graph is immutable.
// No root-RST normalization or world/visibility/material policy is applied.
StarfieldMembershipView build_starfield_normal_membership(const StarfieldRawGraph& graph,
    uint32_t root_block, bool preview_ignore_root_extras = false);
Json starfield_membership_to_json(const StarfieldMembershipView& view);
} // namespace bgs::scene
