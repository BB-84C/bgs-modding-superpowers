#pragma once

namespace bgs::scene::lit_detail {
// Fixed opaque reference expression; outputs the existing three G-buffers.
// Shader constants are already in the typed linear/signed domain.
inline constexpr char two_layer_geometry_shader[] = R"hlsl(
cbuffer TwoLayerGeometry : register(b0) {
    row_major float4x4 local_to_clip;
    row_major float4x4 local_to_world;
    row_major float4x4 normal_to_world;
    float4 uv_transform[4];
    float4 layer_values[2][5];
    uint4 layer_modes[2][2];
    float4 layer_tint[2];
    float4 layer_parameters[2];
    uint4 uv_select_address[4];
    float4 position_contrast;
    uint4 blend_channels0;
    uint4 blend_controls;
    uint4 mask_modes;
    float4 mask_constants;
    uint4 vertex_controls;
};
struct VertexInput {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float3 normal : NORMAL;
    float3 tangent : TANGENT;
    float handedness : TEXCOORD1;
    float4 colour : COLOR0;
    float2 uv2 : TEXCOORD2;
};
struct FragmentInput {
    float4 position : SV_POSITION;
    float2 uv0 : TEXCOORD0;
    float2 uv1 : TEXCOORD1;
    float2 uvB : TEXCOORD2;
    float2 uvD : TEXCOORD3;
    float3 normal : TEXCOORD4;
    float3 tangent : TEXCOORD5;
    float handedness : TEXCOORD6;
    float4 colour : COLOR0;
};
float2 select_uv(VertexInput v,uint index) {
    // Admission rejects a selected absent stream. No implicit UV1 copy to UV2.
    float2 uv=v.uv;
    if(uv_select_address[index].x!=0) uv=vertex_controls.z!=0?v.uv2:float2(0,0);
    return uv*uv_transform[index].xy+uv_transform[index].zw;
}
FragmentInput two_layer_vs(VertexInput v) {
    FragmentInput p;
    p.position=mul(local_to_clip,float4(v.position,1));
    p.uv0=select_uv(v,0); p.uv1=select_uv(v,1); p.uvB=select_uv(v,2); p.uvD=select_uv(v,3);
    p.normal=normalize(mul(normal_to_world,float4(v.normal,0)).xyz);
    float3 t=mul(local_to_world,float4(v.tangent,0)).xyz;
    p.tangent=normalize(t-p.normal*dot(p.normal,t)); p.handedness=v.handedness;
    p.colour=1;
    if(mask_modes.w!=0 && vertex_controls.y!=0) p.colour=v.colour;
    return p;
}
Texture2D<float4> color0 : register(t0);
Texture2D<float2> normal0 : register(t1);
Texture2D<float> rough0 : register(t2);
Texture2D<float> metal0 : register(t3);
Texture2D<float> ao0 : register(t4);
Texture2D<float4> color1 : register(t5);
Texture2D<float2> normal1 : register(t6);
Texture2D<float> rough1 : register(t7);
Texture2D<float> metal1 : register(t8);
Texture2D<float> ao1 : register(t9);
Texture2D<float> blender_mask : register(t10);
Texture2D<float> detail_mask : register(t11);
SamplerState sampler0 : register(s0);
SamplerState sampler1 : register(s1);
SamplerState samplerB : register(s2);
SamplerState samplerD : register(s3);
float3 tint_colour(float3 rgb,uint layer) {
    if(layer_parameters[layer].y==1) return rgb*layer_tint[layer].rgb;
    if(layer_parameters[layer].y==2) return rgb*(1-layer_tint[layer].a)+layer_tint[layer].rgb*layer_tint[layer].a;
    return rgb;
}
float3 rebuild(float2 xy) { return float3(xy,sqrt(max(1-dot(xy,xy),0))); }
bool valid_vector(float3 v) {return all(isfinite(v)) && dot(v,v)>0;}
struct GeometryOutput {
    float4 base_metal : SV_TARGET0;
    float4 normal_rough : SV_TARGET1;
    float2 ao_coverage : SV_TARGET2;
};
GeometryOutput two_layer_ps(FragmentInput p,bool front : SV_IsFrontFace) {
    float2 dx0=ddx(p.uv0),dy0=ddy(p.uv0),dx1=ddx(p.uv1),dy1=ddy(p.uv1);
    float3 b0=layer_values[0][0].rgb,b1=layer_values[1][0].rgb;
    float2 xy0=layer_values[0][1].xy,xy1=layer_values[1][1].xy;
    float r0=layer_values[0][2].x,r1=layer_values[1][2].x;
    float m0=layer_values[0][3].x,m1=layer_values[1][3].x;
    float a0=layer_values[0][4].x,a1=layer_values[1][4].x;
    if(layer_modes[0][0].x!=0) b0=color0.SampleGrad(sampler0,p.uv0,dx0,dy0).rgb;
    if(layer_modes[1][0].x!=0) b1=color1.SampleGrad(sampler1,p.uv1,dx1,dy1).rgb;
    // Both BC5_SNORM and typed replacement XY are already signed.
    if(layer_modes[0][0].y!=0) xy0=normal0.SampleGrad(sampler0,p.uv0,dx0,dy0);
    if(layer_modes[1][0].y!=0) xy1=normal1.SampleGrad(sampler1,p.uv1,dx1,dy1);
    if(layer_modes[0][0].z!=0) r0=rough0.SampleGrad(sampler0,p.uv0,dx0,dy0);
    if(layer_modes[1][0].z!=0) r1=rough1.SampleGrad(sampler1,p.uv1,dx1,dy1);
    if(layer_modes[0][0].w!=0) m0=metal0.SampleGrad(sampler0,p.uv0,dx0,dy0);
    if(layer_modes[1][0].w!=0) m1=metal1.SampleGrad(sampler1,p.uv1,dx1,dy1);
    if(layer_modes[0][1].x!=0) a0=ao0.SampleGrad(sampler0,p.uv0,dx0,dy0);
    if(layer_modes[1][1].x!=0) a1=ao1.SampleGrad(sampler1,p.uv1,dx1,dy1);
    b0=tint_colour(b0,0); b1=tint_colour(b1,1);
    float B=mask_constants.x,D=mask_constants.y;
    if(mask_modes.x!=0) B=blender_mask.SampleGrad(samplerB,p.uvB,ddx(p.uvB),ddy(p.uvB));
    if(mask_modes.y!=0) D=detail_mask.SampleGrad(samplerD,p.uvD,ddx(p.uvD),ddy(p.uvD));
    float r=B*(blend_controls.z!=0?p.colour[vertex_controls.x]:1);
    if(blend_controls.w!=0 && mask_modes.z!=0) r*=D;
    r*=position_contrast.z;
    float c=max(position_contrast.y*min(position_contrast.x,1-position_contrast.x),.001);
    float q=(position_contrast.x-.5)*3.17;
    float position=(q*q+1)*q+.5;
    float w=clamp((r-(position-c))/(2*c),0,1);
    float3 n0=rebuild(xy0*layer_parameters[0].x),n1=rebuild(xy1*layer_parameters[1].x);
    // No per-layer normalization before the blend, including XY outside the unit circle.
    float3 ts=n0;
    if(blend_channels0.w!=0) {
        if(blend_controls.y==0) ts=rebuild(n0.xy+n1.xy*w);
        else {ts=lerp(n0,n1,w); if(valid_vector(ts)) ts=normalize(ts);}
    }
    bool valid=valid_vector(n0) && valid_vector(n1) && valid_vector(ts);
    if(layer_parameters[0].z!=0 && !front) ts.z=-ts.z;
    float3 n=normalize(p.normal),t=normalize(p.tangent-n*dot(n,p.tangent));
    float3 b=normalize(cross(n,t))*(p.handedness<0?-1:1);
    float3 world=t*ts.x+b*ts.y+n*ts.z;
    valid=valid && valid_vector(world);
    // A covered zero is an error marker, not flat-normal fallback. Product raw
    // readback rejects it after all four arrays are read, before publication.
    world=valid?normalize(world):float3(0,0,0);
    GeometryOutput o;
    o.base_metal=float4(blend_channels0.x!=0?min(lerp(b0,b1,w),1):b0,
        blend_channels0.y!=0?min(lerp(m0,m1,w),1):m0);
    o.normal_rough=float4(world,blend_channels0.z!=0?min(lerp(r0,r1,w),1):r0);
    o.ao_coverage=float2(blend_controls.x!=0?min(lerp(a0,a1,w),1):a0,1);
    return o;
}
)hlsl";
} // namespace bgs::scene::lit_detail
