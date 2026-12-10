#pragma once
#include "bgs_scene/asset.hpp"
#include "bgs_scene/preview_limits.hpp"
#include <optional>

namespace bgs::scene {
struct Camera {
    float yaw_degrees{35}, pitch_degrees{25};
    std::optional<Vec3> target; std::optional<float> vertical_span;
};
struct RenderOptions { uint32_t width{1280}, height{720}; Camera camera; std::string device{"warp"}; };
struct RenderResult { uint32_t width{}, height{}; std::vector<uint8_t> rgba; Json metadata; };
// Render lane owns definitions. No device or file interpretation in foundation.
RenderResult render_warp(const LoadedAsset&, const RenderOptions&);
// Borrows material-backed draw surfaces for this call; no aggregate NIF needed.
RenderResult render_warp_surfaces(std::span<const Surface>, const RenderOptions&);
void write_png_rgba(const std::filesystem::path&, const RenderResult&);
} // namespace bgs::scene
