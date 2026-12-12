shader_type spatial;
render_mode cull_back, depth_draw_opaque;
#include "res://position_contrast.gdshaderinc"

// Fixed typed opaque expression; Godot owns PBR lighting, not a native BRDF port.
uniform sampler2D l0_color : filter_nearest, repeat_disable;
uniform sampler2D l0_normal : filter_nearest, repeat_disable;
uniform sampler2D l0_roughness : filter_nearest, repeat_disable;
uniform sampler2D l0_metalness : filter_nearest, repeat_disable;
uniform sampler2D l0_occlusion : filter_nearest, repeat_disable;
uniform sampler2D l1_color : filter_nearest, repeat_disable;
uniform sampler2D l1_normal : filter_nearest, repeat_disable;
uniform sampler2D l1_roughness : filter_nearest, repeat_disable;
uniform sampler2D l1_metalness : filter_nearest, repeat_disable;
uniform sampler2D l1_occlusion : filter_nearest, repeat_disable;
uniform sampler2D blender_tex : filter_nearest, repeat_disable;
uniform sampler2D detail_tex : filter_nearest, repeat_disable;
// Independent sampler ranges. Fileless slots never sample their default texture.
uniform int l0_color_mips = 1;
uniform int l0_normal_mips = 1;
uniform int l0_roughness_mips = 1;
uniform int l0_metalness_mips = 1;
uniform int l0_occlusion_mips = 1;
uniform int l1_color_mips = 1;
uniform int l1_normal_mips = 1;
uniform int l1_roughness_mips = 1;
uniform int l1_metalness_mips = 1;
uniform int l1_occlusion_mips = 1;
uniform int blender_mips = 1;
uniform int detail_mips = 1;
#ifdef BGS_THREE_LAYER
uniform sampler2D l2_color : filter_nearest, repeat_disable;
uniform sampler2D l2_normal : filter_nearest, repeat_disable;
uniform sampler2D l2_roughness : filter_nearest, repeat_disable;
uniform sampler2D l2_metalness : filter_nearest, repeat_disable;
uniform sampler2D l2_occlusion : filter_nearest, repeat_disable;
uniform sampler2D blender2_tex : filter_nearest, repeat_disable;
uniform int l2_color_mips = 1;
uniform int l2_normal_mips = 1;
uniform int l2_roughness_mips = 1;
uniform int l2_metalness_mips = 1;
uniform int l2_occlusion_mips = 1;
uniform int blender2_mips = 1;
uniform vec4 constants[15];
uniform vec4 uv_transform[6];
uniform vec4 uv_modes[6];
uniform vec4 tints[3];
uniform vec4 layer_parameters[3];
uniform bool blender2_is_texture = false;
uniform float blender2_constant;
uniform vec3 blend2_position_contrast_intensity;
uniform int stage2_vertex_channel;
uniform int stage2_normal_mode;
uniform bool stage2_use_vertex_mask;
uniform bool stage2_use_detail_mask;
uniform int stage2_channel_bits;
#else
uniform vec4 constants[10];
uniform vec4 uv_transform[4];
uniform vec4 uv_modes[4];
uniform vec4 tints[2];
uniform vec4 layer_parameters[2];
#endif
uniform int texture_bits = 0;
uniform bool two_layer = false;
uniform vec3 blend_position_contrast_intensity;
uniform int vertex_channel = 0;
uniform int normal_mode = 0;
uniform bool use_vertex_mask = false;
uniform bool use_detail_mask = false;
uniform bool detail_enabled = false;
uniform int channel_bits = 0;
uniform bool blender_is_texture = false;
uniform bool detail_is_texture = false;
uniform vec2 mask_constants;
uniform bool diagnostic_normals = false;
uniform bool two_sided_normals = false;
#ifndef BGS_THREE_LAYER
uniform vec3 emissive_factor = vec3(0.0);
uniform sampler2D emissive_tex : filter_nearest, repeat_disable;
uniform int emissive_mips = 1;
uniform bool emissive_has_texture = false;
#endif

#include "res://position_contrast.gdshaderinc"
// Exterior uses the face orientation shared by its single-layer path.
uniform bool exterior_geometry = false;
uniform bool sampled_normal_debug = false;
uniform int biased_normal_layers = 0;

uniform int exterior_layer_limit = 3;
// Keep the six third-stage samplers out of the existing room variant.
#ifdef BGS_EXTERIOR_THREE_LAYER
uniform bool three_layer = false;
uniform sampler2D l2_color : filter_nearest, repeat_disable;
uniform sampler2D l2_normal : filter_nearest, repeat_disable;
uniform sampler2D l2_roughness : filter_nearest, repeat_disable;
uniform sampler2D l2_metalness : filter_nearest, repeat_disable;
uniform sampler2D l2_occlusion : filter_nearest, repeat_disable;
uniform sampler2D blender2_tex : filter_nearest, repeat_disable;
uniform vec4 layer2_constants[5];
uniform int layer2_texture_bits = 0;
uniform vec4 layer2_uv;
uniform vec4 layer2_uv_modes;
uniform vec4 layer2_tint;
uniform int layer2_color_op = 0;
uniform float layer2_normal_strength = 1.0;
uniform vec4 blender2_uv;
uniform vec4 blender2_uv_modes;
uniform vec3 blender2_parameters;
uniform int blender2_vertex_channel = 0;
uniform int blender2_normal_mode = 0;
uniform int blender2_channel_bits = 0;
uniform bool blender2_use_vertex_mask = false;
uniform bool blender2_use_detail_mask = false;
uniform bool blender2_is_texture = false;
uniform float blender2_constant = 1.0;
#endif

bool enabled(int bits, int i) { return (bits & (1 << i)) != 0; }
int address_index(int x, int size, bool wrap_axis) {
    if (wrap_axis) { return ((x % size) + size) % size; }
    return clamp(x, 0, size - 1);
}
vec4 bilinear(sampler2D tex, vec2 uv, int level, vec2 wrap_axes) {
    ivec2 size = textureSize(tex, level);
    // Reduce/clamp before float-to-int texel addressing, retaining original UV
    // derivatives in sample_float. This avoids overflow for legal large UVs.
    vec2 addressed = vec2(wrap_axes.x > 0.5 ? fract(uv.x) : clamp(uv.x,0.0,1.0),
                         wrap_axes.y > 0.5 ? fract(uv.y) : clamp(uv.y,0.0,1.0));
    vec2 pos = addressed * vec2(size) - vec2(0.5);
    ivec2 lo = ivec2(floor(pos));
    vec2 f = fract(pos);
    int x0 = address_index(lo.x, size.x, wrap_axes.x > 0.5);
    int x1 = address_index(lo.x + 1, size.x, wrap_axes.x > 0.5);
    int y0 = address_index(lo.y, size.y, wrap_axes.y > 0.5);
    int y1 = address_index(lo.y + 1, size.y, wrap_axes.y > 0.5);
    vec4 a = mix(texelFetch(tex, ivec2(x0,y0), level), texelFetch(tex, ivec2(x1,y0), level), f.x);
    vec4 b = mix(texelFetch(tex, ivec2(x0,y1), level), texelFetch(tex, ivec2(x1,y1), level), f.x);
    return mix(a, b, f.y);
}
vec4 sample_float(sampler2D tex, int levels, vec2 uv, vec2 wrap_axes) {
    vec2 size = vec2(textureSize(tex, 0));
    vec2 dx = dFdx(uv) * size;
    vec2 dy = dFdy(uv) * size;
    float lod = clamp(0.5 * log2(max(max(dot(dx,dx),dot(dy,dy)), 1e-16)), 0.0, float(levels - 1));
    int level = int(floor(lod));
    return mix(bilinear(tex, uv, level, wrap_axes),
        bilinear(tex, uv, min(level + 1, levels - 1), wrap_axes), fract(lod));
}
vec4 binding_value(sampler2D tex, int levels, int index, vec2 uv, vec2 wrap_axes) {
    if (enabled(texture_bits, index)) { return sample_float(tex, levels, uv, wrap_axes); }
    return constants[index];
}
vec3 color_op(vec3 rgb, int layer) {
    int op = int(layer_parameters[layer].y);
    if (op == 1) { return rgb * tints[layer].rgb; }
    if (op == 2) { return mix(rgb, tints[layer].rgb, tints[layer].a); }
    return rgb;
}
#ifdef BGS_EXTERIOR_THREE_LAYER
vec4 layer2_value(sampler2D tex, int index, vec2 uv) {
    if (enabled(layer2_texture_bits,index)) { return sample_float(tex,1,uv,layer2_uv_modes.yz); }
    return layer2_constants[index];
}
#endif
vec3 rebuild(vec2 xy) { return vec3(xy, sqrt(max(1.0 - dot(xy,xy), 0.0))); }
bool valid_vector(vec3 v) { return !any(isnan(v)) && !any(isinf(v)) && dot(v,v) > 0.0; }
bool finite_rgb(vec3 v) { return !any(isnan(v)) && !any(isinf(v)); }
bool finite_scalar(float v) { return !isnan(v) && !isinf(v); }

#ifdef BGS_ALPHA_BLEND
uniform float authored_opacity = 1.0;
#endif

void fragment() {
    vec2 u0 = (uv_modes[0].x < 0.5 ? UV : UV2) * uv_transform[0].xy + uv_transform[0].zw;
    vec2 u1 = (uv_modes[1].x < 0.5 ? UV : UV2) * uv_transform[1].xy + uv_transform[1].zw;
    vec2 ub = (uv_modes[2].x < 0.5 ? UV : UV2) * uv_transform[2].xy + uv_transform[2].zw;
    vec2 ud = (uv_modes[3].x < 0.5 ? UV : UV2) * uv_transform[3].xy + uv_transform[3].zw;
    vec4 base_sample = binding_value(l0_color,l0_color_mips,0,u0,uv_modes[0].yz);
#ifdef BGS_BC1_CUTOUT
    if (base_sample.a < 0.5) { discard; }
#endif
    vec3 c0 = color_op(base_sample.rgb,0);
    vec2 xy0 = binding_value(l0_normal,l0_normal_mips,1,u0,uv_modes[0].yz).xy;
    float r0 = binding_value(l0_roughness,l0_roughness_mips,2,u0,uv_modes[0].yz).r;
    float m0 = binding_value(l0_metalness,l0_metalness_mips,3,u0,uv_modes[0].yz).r;
    float a0 = binding_value(l0_occlusion,l0_occlusion_mips,4,u0,uv_modes[0].yz).r;
    if (enabled(biased_normal_layers,0)) { xy0 = xy0 * 2.0 - 1.0; }
    vec3 n0 = rebuild(xy0 * layer_parameters[0].x);
    vec3 ts = n0;
    bool valid = valid_vector(n0) && finite_rgb(c0) && finite_scalar(r0) && finite_scalar(m0) && finite_scalar(a0);
    vec3 albedo = c0;
    float roughness = r0;
    float metalness = m0;
    float occlusion = a0;
    if (two_layer && exterior_layer_limit >= 2) {
        vec3 c1 = color_op(binding_value(l1_color,l1_color_mips,5,u1,uv_modes[1].yz).rgb,1);
        vec2 xy1 = binding_value(l1_normal,l1_normal_mips,6,u1,uv_modes[1].yz).xy;
        float r1 = binding_value(l1_roughness,l1_roughness_mips,7,u1,uv_modes[1].yz).r;
        float m1 = binding_value(l1_metalness,l1_metalness_mips,8,u1,uv_modes[1].yz).r;
        float a1 = binding_value(l1_occlusion,l1_occlusion_mips,9,u1,uv_modes[1].yz).r;
        if (enabled(biased_normal_layers,1)) { xy1 = xy1 * 2.0 - 1.0; }
        vec3 n1 = rebuild(xy1 * layer_parameters[1].x);
        float b = mask_constants.x;
        float d = mask_constants.y;
        if (blender_is_texture) { b = sample_float(blender_tex,blender_mips,ub,uv_modes[2].yz).r; }
        if (detail_is_texture) { d = sample_float(detail_tex,detail_mips,ud,uv_modes[3].yz).r; }
        float w = bgs_position_contrast_weight(b, use_vertex_mask ? COLOR[vertex_channel] : 1.0,
            use_detail_mask && detail_enabled ? d : 1.0, blend_position_contrast_intensity);
        if (enabled(channel_bits,0)) { albedo = min(mix(c0,c1,w),vec3(1.0)); }
        if (enabled(channel_bits,1)) { roughness = min(mix(r0,r1,w),1.0); }
        if (enabled(channel_bits,2)) { metalness = min(mix(m0,m1,w),1.0); }
        if (enabled(channel_bits,3)) { occlusion = min(mix(a0,a1,w),1.0); }
        if (enabled(channel_bits,4)) {
            if (normal_mode == 0) { ts = rebuild(n0.xy + n1.xy * w); }
            else { ts = mix(n0,n1,w); if (valid_vector(ts)) { ts = normalize(ts); } }
        }
        valid = valid && valid_vector(n1) && valid_vector(ts) && finite_rgb(c1)
            && finite_scalar(r1) && finite_scalar(m1) && finite_scalar(a1)
            && finite_scalar(b) && finite_scalar(d) && finite_scalar(w);
#ifdef BGS_THREE_LAYER
        // Stage 2 blends into the *composite* produced by stage 1, not layer 0 or layer 1.
        vec2 u2 = (uv_modes[4].x < 0.5 ? UV : UV2) * uv_transform[4].xy + uv_transform[4].zw;
        vec2 ub2 = (uv_modes[5].x < 0.5 ? UV : UV2) * uv_transform[5].xy + uv_transform[5].zw;
        vec3 c2 = color_op(binding_value(l2_color,l2_color_mips,10,u2,uv_modes[4].yz).rgb,2);
        vec2 xy2 = binding_value(l2_normal,l2_normal_mips,11,u2,uv_modes[4].yz).xy;
        float r2 = binding_value(l2_roughness,l2_roughness_mips,12,u2,uv_modes[4].yz).r;
        float m2 = binding_value(l2_metalness,l2_metalness_mips,13,u2,uv_modes[4].yz).r;
        float a2 = binding_value(l2_occlusion,l2_occlusion_mips,14,u2,uv_modes[4].yz).r;
        vec3 n2 = rebuild(xy2 * layer_parameters[2].x);
        float b2 = blender2_is_texture ? sample_float(blender2_tex,blender2_mips,ub2,uv_modes[5].yz).r : blender2_constant;
        float w2 = bgs_position_contrast_weight(b2, stage2_use_vertex_mask ? COLOR[stage2_vertex_channel] : 1.0,
            stage2_use_detail_mask && detail_enabled ? d : 1.0, blend2_position_contrast_intensity);
        if (enabled(stage2_channel_bits,0)) { albedo = min(mix(albedo,c2,w2),vec3(1.0)); }
        if (enabled(stage2_channel_bits,1)) { roughness = min(mix(roughness,r2,w2),1.0); }
        if (enabled(stage2_channel_bits,2)) { metalness = min(mix(metalness,m2,w2),1.0); }
        if (enabled(stage2_channel_bits,3)) { occlusion = min(mix(occlusion,a2,w2),1.0); }
        if (enabled(stage2_channel_bits,4)) {
            if (stage2_normal_mode == 0) { ts = rebuild(ts.xy + n2.xy * w2); }
            else { ts = mix(ts,n2,w2); if (valid_vector(ts)) { ts = normalize(ts); } }
        }
        valid = valid && valid_vector(n2) && valid_vector(ts) && finite_rgb(c2)
            && finite_scalar(r2) && finite_scalar(m2) && finite_scalar(a2) && finite_scalar(b2) && finite_scalar(w2);
#endif
    } else {
        if (valid) { ts = normalize(n0); }
    }
#ifdef BGS_EXTERIOR_THREE_LAYER
    if (two_layer && three_layer && exterior_layer_limit >= 3) {
        vec2 u2 = (layer2_uv_modes.x < 0.5 ? UV : UV2) * layer2_uv.xy + layer2_uv.zw;
        vec2 ub2 = (blender2_uv_modes.x < 0.5 ? UV : UV2) * blender2_uv.xy + blender2_uv.zw;
        float b2 = blender2_is_texture ? sample_float(blender2_tex,1,ub2,blender2_uv_modes.yz).r : blender2_constant;
        float detail2 = mask_constants.y;
        if (detail_is_texture && blender2_use_detail_mask && detail_enabled) {
            detail2 = sample_float(detail_tex,detail_mips,ud,uv_modes[3].yz).r;
        }
        float w2 = bgs_position_contrast_weight(b2, blender2_use_vertex_mask ? COLOR[blender2_vertex_channel] : 1.0,
            blender2_use_detail_mask && detail_enabled ? detail2 : 1.0, blender2_parameters);
        vec3 c2 = layer2_value(l2_color,0,u2).rgb;
        if (layer2_color_op == 1) { c2 *= layer2_tint.rgb; }
        if (layer2_color_op == 2) { c2 = mix(c2,layer2_tint.rgb,layer2_tint.a); }
        if (enabled(blender2_channel_bits,0)) { albedo = min(mix(albedo,c2,w2),vec3(1.0)); }
        if (enabled(blender2_channel_bits,1)) { roughness = min(mix(roughness,layer2_value(l2_roughness,2,u2).r,w2),1.0); }
        if (enabled(blender2_channel_bits,2)) { metalness = min(mix(metalness,layer2_value(l2_metalness,3,u2).r,w2),1.0); }
        if (enabled(blender2_channel_bits,3)) { occlusion = min(mix(occlusion,layer2_value(l2_occlusion,4,u2).r,w2),1.0); }
        if (enabled(blender2_channel_bits,4)) {
            vec2 xy2 = layer2_value(l2_normal,1,u2).xy;
            if (enabled(biased_normal_layers,2)) { xy2 = xy2 * 2.0 - 1.0; }
            vec3 n2 = rebuild(xy2 * layer2_normal_strength);
            if (blender2_normal_mode == 0) { ts = rebuild(ts.xy + n2.xy * w2); }
            else { ts = mix(ts,n2,w2); if (valid_vector(ts)) { ts = normalize(ts); } }
        }
        valid = valid && finite_scalar(w2) && valid_vector(ts) && finite_rgb(albedo)
            && finite_scalar(roughness) && finite_scalar(metalness) && finite_scalar(occlusion);
    }
#endif
    vec3 n = NORMAL;
    if (exterior_geometry) {
        n = cross(dFdx(VERTEX), dFdy(VERTEX));
        if (dot(n, VIEW) < 0.0) { n = -n; }
    } else {
#ifdef BGS_ALPHA_BLEND
        if (two_sided_normals && dot(n, VIEW) < 0.0) { n = -n; }
#else
        if (two_sided_normals && dot(n, VIEW) > 0.0) { n = -n; }
#endif
    }
    valid = valid && valid_vector(n);
    if (valid_vector(n)) { n = normalize(n); }
    vec3 t = TANGENT - n * dot(n,TANGENT);
    valid = valid && valid_vector(t) && valid_vector(BINORMAL);
    if (valid_vector(t)) { t = normalize(t); }
    vec3 b = cross(n,t);
    if (dot(b,BINORMAL) < 0.0) { b = -b; }
    vec3 transformed = t*ts.x + b*ts.y + n*ts.z;
    valid = valid && valid_vector(transformed);
    NORMAL = valid ? normalize(transformed) : vec3(0.0);
    ALBEDO = albedo;
    ROUGHNESS = roughness;
    METALLIC = metalness;
    AO = occlusion;
#ifdef BGS_ALPHA_BLEND
    float texture_alpha = enabled(texture_bits, 0) ? sample_float(l0_color, l0_color_mips, u0, uv_modes[0].yz).a : 1.0;
    float opacity = clamp(authored_opacity * texture_alpha, 0.0, 1.0);
    if (opacity == 0.0) { discard; }
    ALPHA = diagnostic_normals ? 1.0 : opacity;
#endif
    if (diagnostic_normals) {
        ALBEDO = vec3(0.0);
        EMISSION = valid ? vec3(0.0,1.0,0.0) : vec3(1.0,0.0,0.0);
    }
    else if (sampled_normal_debug) {
        ALBEDO = vec3(0.0);
        EMISSION = clamp(ts * 0.5 + 0.5, 0.0, 1.0);
        METALLIC = 0.0;
        SPECULAR = 0.0;
    }
#ifndef BGS_THREE_LAYER
    else if (any(greaterThan(emissive_factor, vec3(0.0)))) {
        vec3 glow = vec3(1.0);
        if (emissive_has_texture) {
            vec3 rgb = sample_float(emissive_tex, emissive_mips, u0, uv_modes[0].yz).rgb;
            // Package color block upload is UNORM. Decode its RGB exactly once.
            glow = mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, vec3(2.4)), greaterThan(rgb, vec3(0.04045)));
        }
        EMISSION = emissive_factor * glow;
    }
#endif
}
