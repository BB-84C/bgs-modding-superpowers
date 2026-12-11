#pragma once
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_membership.hpp"

namespace bgs::scene {
struct StarfieldDiagnosticGeometry {
    uint32_t block{}, mesh_slot{};
    std::string name;
    Mat4 serialized_transform;
    std::array<StarfieldMeshSlot, 4> mesh_slots;
    uint32_t flags{}, controller{starfield_graph_no_ref}, skin{starfield_graph_no_ref};
    uint32_t shader{starfield_graph_no_ref}, alpha{starfield_graph_no_ref};
    Json source_facts;
};
struct StarfieldDiagnosticBinding {
    SourceFile source;
    uint32_t root_block{};
    StarfieldRawGraph raw_graph;
    StarfieldMembershipView membership;
    std::vector<StarfieldDiagnosticGeometry> geometries;
};
// All retained static external geometries, slot zero. One structural parse;
// serialized root is included once. No material/shader/visibility evaluation,
// runtime root reset, REFR placement or engine LOD selection.
StarfieldDiagnosticBinding read_starfield_diagnostic_binding(const FileData&, uint32_t root_block,
    bool preview_ignore_root_extras = false);
Json starfield_diagnostic_binding_to_json(const StarfieldDiagnosticBinding&);
} // namespace bgs::scene
