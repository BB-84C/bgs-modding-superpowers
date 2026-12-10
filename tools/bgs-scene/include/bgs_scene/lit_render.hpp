#pragma once
#include "bgs_scene/render.hpp"
#include "bgs_scene/lit_asset.hpp"

namespace bgs::scene {
enum class LitView : uint32_t { final=0, base_color=1, world_normal=2, roughness=3, metalness=4 };
struct StudioLighting {
    Vec3 direction_to_light{0.4f,-0.6f,0.8f};
    Vec3 direct_radiance{3,3,3};
    float direct_strength{1};
    float environment_strength{1};
    float environment_yaw_degrees{};
    float exposure_ev{};
    uint32_t environment_samples{64};
};
struct LitOverrides {
    std::optional<float> normal_strength, roughness, metalness, occlusion;
};
struct LitLimits {
    uint64_t max_upload_bytes{512ULL*1024*1024};
    uint64_t max_target_readback_bytes{512ULL*1024*1024};
    // Two integrals, quad-aligned viewport, ONE fullscreen lighting pass.
    // Not a forward-overdraw or hardware-total-operations claim.
    uint64_t max_environment_evaluations{256ULL*1024*1024};
};
// Only the two-layer Blender Shape color factor, not Material vertex tint.
struct TwoLayerDisplaySettings { bool shape_colour_overlay{true}; };
struct LitRenderOptions {
    RenderOptions frame;
    StudioLighting studio;
    LitOverrides overrides;
    LitLimits limits;
    LitView view{LitView::final};
    // Null uses reference source RGBA for new draws; legacy draws are unchanged.
    std::optional<TwoLayerDisplaySettings> two_layer_display;
};
struct LitRenderResult {
    RenderResult display;
    // Each is width*height*4 IEEE float32, original GPU readback order.
    std::vector<float> linear_hdr, normal_roughness, diffuse, specular;
    Json metadata;
};
struct LitDrawView {
    const Surface* surface{};
    const LitSurfaceInputs* inputs{};
    // Effective draw world; the borrowed source Surface remains immutable.
    Mat4 world;
};
// Borrowed source arrays must remain alive through the complete render call.
LitRenderResult render_lit_draws_warp(std::span<const LitDrawView>,const LitRenderOptions&);
LitRenderResult render_lit_warp(const LitAsset&,const LitRenderOptions&);
Json lit_settings_to_json(const LitRenderOptions&);
} // namespace bgs::scene
