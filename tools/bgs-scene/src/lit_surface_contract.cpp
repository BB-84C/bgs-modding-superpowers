#include "bgs_scene/lit_asset.hpp"
#include <array>
#include <cstddef>

namespace bgs::scene::lit_assembly {
void validate_surface_input_arm(const LitSurfaceInputs& input) {
    if(!input.two_layer) {
        if(input.surface_streams)throw Error("invalid_lit_binding","Legacy surface must not carry new streams");
        return;
    }
    const auto& m=input.material;const auto& b=m.base;const auto& s=b.source;
    bool canonical=input.surface_streams&&!input.decal_opacity&&!m.decal&&s.logical_path.empty()&&s.physical_path.empty()&&s.size==0&&s.sha256.empty()&&
        b.diffuse_logical.empty()&&b.root_template.empty()&&b.uv_scale.x==1&&b.uv_scale.y==1&&b.uv_offset.x==0&&b.uv_offset.y==0&&
        b.wrap_u&&b.wrap_v&&b.alpha==1&&!b.alpha_blend&&!b.alpha_test&&!b.two_sided&&b.z_write&&b.z_test&&b.metadata==Json{}&&
        m.normal_strength==1&&m.evidence==Json{}&&m.color_transform.operation==LitColorOperation::identity&&
        m.color_transform.linear_tint==std::array<float,4>{1,1,1,0}&&m.color_transform.evidence==Json{};
    for(size_t i=0;i<m.bindings.size();++i) {
        const auto& channel=m.bindings[i];
        canonical=canonical&&!input.textures[i]&&channel.kind==LitBindingKind::reference_default&&channel.logical_path.empty()&&
            channel.constant==std::array<float,4>{0,0,0,1}&&channel.evidence==Json{};
    }
    if(!canonical)throw Error("invalid_lit_binding","Two-layer arm requires complete canonical unused legacy prefix and owned streams");
}
} // namespace bgs::scene::lit_assembly
