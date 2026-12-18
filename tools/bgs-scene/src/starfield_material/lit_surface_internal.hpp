#pragma once
#include "internal.hpp"
#include "bgs_scene/lit_asset.hpp"

namespace bgs::scene::sfmat::lit_surface {
enum class Route { legacy_single, opaque_two_layer };
struct Selection {
    Route route;
    uint32_t root{};
    std::array<uint32_t,2> layers{};
    uint32_t blender{};
    uint32_t layer2{},blender1{}; // export-only third layer and its ordered input
};
// Selection and both projections share the caller's Database and object-purpose
// v2 replay. No inspection-JSON routing or catch-and-retry legacy fallback.
Selection select(Database&,const StarfieldLitMaterialRequest&);
StarfieldLitMaterial project_legacy_object_request(Database&,
    const StarfieldLitMaterialRequest&);
OpaqueTwoLayerProjection project_two_layer(Database&,
    const StarfieldLitMaterialRequest&,const Selection&);
} // namespace bgs::scene::sfmat::lit_surface
