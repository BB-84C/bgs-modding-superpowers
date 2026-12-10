#pragma once
#include "bgs_scene/asset.hpp"
#include "bgs_scene/preview_limits.hpp"

namespace bgs::scene {
struct AssetPlacement {
    std::string id;
    Mat4 transform;
};
struct PlacedSurfaceSource {
    uint32_t instance_index{}, source_surface_index{};
    Mat4 source_world;
};
struct InstancedAssetPreview {
    LoadedAsset asset;
    std::vector<AssetPlacement> placements;
    std::vector<PlacedSurfaceSource> surface_sources;
    uint32_t source_surface_count{};
};
// Caller preview space: column vectors, T*Rz*Ry*Rx*S, degrees, uniform scale>0.
// This is not a conversion of BGS/REFR coordinates, Euler angles or units.
Mat4 make_preview_placement(Vec3 translation, Vec3 euler_degrees, float uniform_scale);
// Validate the explicit nonempty list (IDs, count and placement matrices) before
// opening inputs. Source/composed matrix checks additionally occur in expansion.
void validate_asset_placements(std::span<const AssetPlacement>);
// CPU-only, same already-loaded asset. All source/placement/composed matrices
// must be finite positive-determinant affine transforms. Validate budgets before
// copying draw arrays. Texture ownership stays shared, GPU uploads are not cached.
InstancedAssetPreview instantiate_asset(const LoadedAsset&, std::span<const AssetPlacement>);
Json instance_preview_to_json(const InstancedAssetPreview&);
} // namespace bgs::scene
