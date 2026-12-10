#pragma once
#include "bgs_scene/lit_render.hpp"
#include <cstddef>

// Test/private backend surface only. No public view, CLI option or extra product
// output array. The readback entry uses the exact product geometry/lighting pass.
namespace bgs::scene::lit_detail {
struct alignas(16) TwoLayerGeometryConstants {
    Mat4 clip,world,normal;
    std::array<std::array<float,4>,4> uv{};
    std::array<std::array<std::array<float,4>,5>,2> values{};
    std::array<std::array<std::array<uint32_t,4>,2>,2> modes{};
    std::array<std::array<float,4>,2> tint{},layer_parameters{};
    std::array<std::array<uint32_t,4>,4> uv_select_address{};
    std::array<float,4> position_contrast{};
    std::array<uint32_t,4> blend_channels0{},blend_controls{},mask_modes{};
    std::array<float,4> mask_constants{};
    std::array<uint32_t,4> vertex_controls{};
};
static_assert(sizeof(TwoLayerGeometryConstants)==704);
static_assert(offsetof(TwoLayerGeometryConstants,uv)==192);
static_assert(offsetof(TwoLayerGeometryConstants,values)==256);
static_assert(offsetof(TwoLayerGeometryConstants,modes)==416);
static_assert(offsetof(TwoLayerGeometryConstants,tint)==480);
static_assert(offsetof(TwoLayerGeometryConstants,layer_parameters)==512);
static_assert(offsetof(TwoLayerGeometryConstants,uv_select_address)==544);
static_assert(offsetof(TwoLayerGeometryConstants,position_contrast)==608);
static_assert(offsetof(TwoLayerGeometryConstants,blend_channels0)==624);
static_assert(offsetof(TwoLayerGeometryConstants,blend_controls)==640);
static_assert(offsetof(TwoLayerGeometryConstants,mask_modes)==656);
static_assert(offsetof(TwoLayerGeometryConstants,mask_constants)==672);
static_assert(offsetof(TwoLayerGeometryConstants,vertex_controls)==688);
struct TwoLayerAdmission {
    TwoLayerGeometryConstants constants;
    uint64_t stream_upload_bytes{};
};
// CPU-only admission. Full renderer additionally checks index/frame/upload and
// target budgets and fits/checks the shared camera before making D3D calls.
TwoLayerAdmission admit_two_layer_draw(const LitDrawView&,const LitRenderOptions&,size_t draw_index);
struct GeometryReadbackResult {
    LitRenderResult lit;
    std::vector<float> base_metal; // RGBA32F, width*height*4
    std::vector<float> normal_rough; // RGBA32F, width*height*4
    std::vector<float> ao_coverage; // RG32F, width*height*2
};
GeometryReadbackResult render_lit_draws_geometry_readback(std::span<const LitDrawView>,const LitRenderOptions&);
} // namespace bgs::scene::lit_detail
