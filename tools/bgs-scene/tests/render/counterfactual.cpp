// Deliberate test-only mutant: proves the frame assertions reject no rendering.
#include "bgs_scene/render.hpp"
namespace bgs::scene {
RenderResult render_warp(const LoadedAsset&, const RenderOptions&) { return {}; }
void write_png_rgba(const std::filesystem::path&, const RenderResult&) {}
}
