#pragma once

#include "bgs_scene/asset.hpp"

namespace bgs::scene {
// One Starfield external-mesh object (static v2 wire family).
// Vertex remains the generic 20-byte position/UV draw DTO. Raw quantized and
// packed attribute data, LOD lists, meshlets and cull words are retained in
// metadata; this inspection selects no LOD and claims no world/NIF binding.
struct StarfieldMesh {
    SourceFile source;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    uint32_t uv1_count{}, uv2_count{}, color_count{};
    Json metadata;
};
// Consumes raw external-mesh bytes only. Unknown wire layouts are unsupported;
// invalid known counts/ranges/indices are malformed. No device, renderer or IO.
StarfieldMesh read_starfield_mesh(const FileData&);
Json starfield_mesh_to_json(const StarfieldMesh&);
} // namespace bgs::scene
