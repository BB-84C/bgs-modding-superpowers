#pragma once
#include "bgs_scene/asset.hpp"
#include <array>
#include <memory>
#include <variant>
#include <vector>

namespace bgs::scene {
enum class LitRole : uint32_t { color=0, normal=1, roughness=2, metalness=3, occlusion=4 };
enum class LitBindingKind : uint32_t { texture, authored_constant, reference_default };
struct LitBinding {
    LitBindingKind kind{LitBindingKind::reference_default};
    std::string logical_path;
    // Shader-domain values: linear RGB, signed tangent normal XYZ, or linear R.
    std::array<float,4> constant{0,0,0,1};
    Json evidence;
    // Source-qualified standalone RGB for an export-only failed texture role.
    std::optional<std::array<float,3>> preview_base_color;
};
enum class LitColorOperation : uint32_t { identity=0, multiply=1, lerp=2 };
struct LitColorTransform {
    LitColorOperation operation{LitColorOperation::identity};
    std::array<float,4> linear_tint{1,1,1,0};
    Json evidence;
};
// Single-layer mesh decals use the layer UVs and a separate linear-R page.
struct StarfieldDecal {
    uint32_t write_mask{};
    float overall_alpha{1};
    std::string opacity_path;
    // The auxiliary 0x100 write is not RGB. Keep the full authored mask
    // for the receipt, but only project the verified normal channel here.
    bool normal_only() const {return write_mask==0x30u||write_mask==0x130u;}
};
struct StarfieldLitMaterial {
    LocalMaterial base;
    std::array<LitBinding,5> bindings;
    float normal_strength{1};
    Json evidence;
    LitColorTransform color_transform;
    std::string degradation_reason; // export-only; strict preview leaves it empty
    std::optional<StarfieldDecal> decal;
};

// Owned reference-expression values, not game-runtime observations. Defaults
// alone never establish source, resource or rendering qualification.
enum class PbrUvSet : uint32_t { first=0, second=1 };
enum class PbrAddressMode : uint32_t { wrap=0, clamp=1 };
struct PbrUvProjection {
    uint32_t source_channel{1}; // Source Zero/One/Two/Three, not a GPU slot.
    PbrUvSet coordinates{PbrUvSet::first};
    Vec2 scale{1,1}, offset{};
    PbrAddressMode address{PbrAddressMode::wrap};
    Json evidence;
};
struct PbrLayerProjection {
    std::array<LitBinding,5> bindings;
    PbrUvProjection uv;
    float normal_strength{1};
    LitColorTransform color_transform;
    Json evidence;
};
struct PbrLayerInputs {
    PbrLayerProjection projection;
    std::array<std::shared_ptr<const DdsTexture>,5> textures;
};

// Masks are separate purposes, never additional LitRole slots or AO aliases.
enum class ScalarMaskPurpose : uint32_t { blender=0, global_detail=1, decal_opacity=2 };
enum class ScalarMaskKind : uint32_t { texture, authored_constant, reference_one };
struct ScalarMaskProjection {
    ScalarMaskPurpose purpose{ScalarMaskPurpose::blender};
    ScalarMaskKind kind{ScalarMaskKind::reference_one};
    std::string logical_path;
    float linear_r{1};
    PbrUvProjection uv;
    Json evidence;
};
struct ScalarMaskInputs {
    ScalarMaskProjection projection;
    std::shared_ptr<const DdsTexture> texture;
};
enum class MaskColorChannel : uint32_t { red=0, green=1, blue=2, alpha=3 };
enum class TwoLayerNormalMode : uint32_t { additive_xy=0, normalized_lerp=1 };
struct TwoLayerChannels {
    bool color{true}, metalness{true}, roughness{true}, normal{true}, occlusion{true};
};
struct PositionContrastProjection {
    float position{0.5f};
    float effective_contrast_uniform{1}; // Viewer floatParams[3]; no second 1-x conversion.
    float mask_intensity{1};
    MaskColorChannel vertex_channel{MaskColorChannel::red};
    bool use_vertex_mask{false}, use_detail_mask{false};
    TwoLayerChannels channels;
    TwoLayerNormalMode normal_mode{TwoLayerNormalMode::additive_xy};
    Json evidence;
};
// Export-only suffix; the fixed two-layer arm remains byte-compatible.
inline constexpr unsigned starfield_preview_layer_cap=3;
template<class Layer,class Mask> struct ThirdLayer {
    Layer layer;
    PositionContrastProjection blender;
    Mask mask;
};
struct OpaqueTwoLayerProjection {
    LocalMaterial raster; // Source/raster/depth only; never a composite diffuse.
    std::array<PbrLayerProjection,2> layers;
    PositionContrastProjection blender;
    ScalarMaskProjection blender_mask;
    ScalarMaskProjection detail_mask;
    bool detail_enabled{false}; // Requires root constructor/handler qualification.
    Json evidence;
    std::optional<ThirdLayer<PbrLayerProjection,ScalarMaskProjection>> third_layer;
};
struct OpaqueTwoLayerInputs {
    std::array<PbrLayerInputs,2> layers;
    PositionContrastProjection blender;
    ScalarMaskInputs blender_mask;
    ScalarMaskInputs detail_mask;
    bool detail_enabled{false};
    Json evidence;
    std::optional<ThirdLayer<PbrLayerInputs,ScalarMaskInputs>> third_layer;
};
using StarfieldSurfaceProjection =
    std::variant<StarfieldLitMaterial, OpaqueTwoLayerProjection>;
struct LitVertexStreams {
    // Decoded from the same wire parse: BGRA bytes [2,1,0,3] -> RGBA8.
    std::vector<std::array<uint8_t,4>> rgba8;
    std::vector<Vec2> uv2;
};
} // namespace bgs::scene
