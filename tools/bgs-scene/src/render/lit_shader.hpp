#pragma once

// Isolated reference-studio-ggx-v1 source. Never used as a fallback for the old
// sample-only shader. The procedural environment has no external asset identity.
namespace bgs::scene::lit_detail {
inline constexpr char geometry_shader[] = R"hlsl(
cbuffer Geometry : register(b0) {
    row_major float4x4 local_to_clip;
    row_major float4x4 local_to_world;
    row_major float4x4 normal_to_world;
    float4 uv_scale_offset;
    float4 geometry_parameters; // normal strength, two-sided, color operation (0/1/2), reserved
    float4 role_values[5];
    uint4 role_modes0; // 1 samples a real SRV, 0 consumes the typed constant
    uint4 role_modes1;
    float4 linear_tint;
};
struct VertexInput {
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float3 normal : NORMAL;
    float3 tangent : TANGENT;
    float handedness : TEXCOORD1;
};
struct FragmentInput {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float3 tangent : TEXCOORD2;
    float handedness : TEXCOORD3;
};
FragmentInput geometry_vs(VertexInput v) {
    FragmentInput p;
    p.position=mul(local_to_clip,float4(v.position,1));
    p.uv=v.uv*uv_scale_offset.xy+uv_scale_offset.zw;
    p.normal=normalize(mul(normal_to_world,float4(v.normal,0)).xyz);
    float3 t=mul(local_to_world,float4(v.tangent,0)).xyz;
    p.tangent=normalize(t-p.normal*dot(p.normal,t));
    p.handedness=v.handedness;
    return p;
}
Texture2D<float4> color_map : register(t0);
Texture2D<float2> normal_map : register(t1);
Texture2D<float> roughness_map : register(t2);
Texture2D<float> metalness_map : register(t3);
Texture2D<float> occlusion_map : register(t4);
SamplerState material_sampler : register(s0);
struct GeometryOutput {
    float4 base_metal : SV_TARGET0;
    float4 normal_rough : SV_TARGET1;
    float2 ao_coverage : SV_TARGET2;
};
GeometryOutput geometry_ps(FragmentInput p,bool front : SV_IsFrontFace) {
    float2 dx=ddx(p.uv),dy=ddy(p.uv);
    float3 base=role_values[0].rgb;
    float2 xy=role_values[1].xy;
    float rough=role_values[2].x,metal=role_values[3].x,ao=role_values[4].x;
    [branch] if(role_modes0.x!=0) base=color_map.SampleGrad(material_sampler,p.uv,dx,dy).rgb;
    // Identity intentionally performs no color arithmetic. Typed tint is
    // already linear; alpha is a Lerp weight, never surface opacity.
    [branch] if(geometry_parameters.z==1) base=base*linear_tint.rgb;
    else if(geometry_parameters.z==2) base=base*(1-linear_tint.a)+linear_tint.rgb*linear_tint.a;
    // BC5_SNORM already yields signed XY. No additional 2*x-1 conversion.
    [branch] if(role_modes0.y!=0) xy=normal_map.SampleGrad(material_sampler,p.uv,dx,dy).xy;
    [branch] if(role_modes0.z!=0) rough=roughness_map.SampleGrad(material_sampler,p.uv,dx,dy);
    [branch] if(role_modes0.w!=0) metal=metalness_map.SampleGrad(material_sampler,p.uv,dx,dy);
    [branch] if(role_modes1.x!=0) ao=occlusion_map.SampleGrad(material_sampler,p.uv,dx,dy);
    xy*=geometry_parameters.x;
    float3 ts=normalize(float3(xy,sqrt(max(1-dot(xy,xy),0))));
    if(geometry_parameters.y!=0 && !front) ts.z=-ts.z;
    float3 n=normalize(p.normal);
    float3 t=normalize(p.tangent-n*dot(n,p.tangent));
    float3 b=normalize(cross(n,t))*(p.handedness<0?-1:1);
    GeometryOutput o;
    o.base_metal=float4(base,metal);
    o.normal_rough=float4(normalize(t*ts.x+b*ts.y+n*ts.z),rough);
    o.ao_coverage=float2(ao,1);
    return o;
}
)hlsl";

inline constexpr char lighting_shader[] = R"hlsl(
cbuffer Lighting : register(b0) {
    float4 view_direction;
    float4 light_direction;
    float4 radiance_strength;
    float4 environment; // strength, cos(yaw), sin(yaw), 2^EV
    uint4 controls; // sample count, view enum, reserved, reserved
};
Texture2D<float4> g_base_metal : register(t0);
Texture2D<float4> g_normal_rough : register(t1);
Texture2D<float2> g_ao_coverage : register(t2);
float4 lighting_vs(uint id : SV_VertexID) : SV_POSITION {
    float2 uv=float2((id<<1)&2,id&2);
    return float4(uv*float2(2,-2)+float2(-1,1),0,1);
}
static const float PI=3.14159265358979323846;
float fifth(float x) { float x2=x*x; return x2*x2*x; }
float distribution(float nh,float a2) {
    float denominator=nh*nh*(a2-1)+1;
    return a2/(PI*denominator*denominator);
}
float smith_one(float x,float a2) {return 2*x/(x+sqrt(a2+(1-a2)*x*x));}
void brdf(float3 n,float3 v,float3 l,float3 base,float metal,float a2,out float3 diffuse,out float3 specular) {
    diffuse=0; specular=0;
    float nl=max(dot(n,l),0),nv=max(dot(n,v),0);
    float3 sum=v+l;
    if(nl<=1e-7 || nv<=1e-7 || dot(sum,sum)<=1e-14) return;
    float3 h=normalize(sum);
    float nh=max(dot(n,h),0),vh=max(dot(v,h),0);
    float3 f0=lerp(float3(.04,.04,.04),base,metal);
    float3 f=f0+(1-f0)*fifth(1-vh);
    specular=f*(distribution(nh,a2)*smith_one(nl,a2)*smith_one(nv,a2)/(4*nl*nv));
    diffuse=(1-f)*(1-metal)*base/PI;
}
float3 environment_radiance(float3 world_direction) {
    // Inverse yaw about +Z, not a scene-object or game probe lookup.
    float3 d=float3(environment.y*world_direction.x+environment.z*world_direction.y,
        -environment.z*world_direction.x+environment.y*world_direction.y,world_direction.z);
    float lobe0=pow(max(dot(d,normalize(float3(1,-1,2))),0),64);
    float lobe1=pow(max(dot(d,normalize(float3(-2,1,1))),0),32);
    return environment.x*(float3(.03,.04,.06)+float3(8,8,8)*lobe0+float3(3,3.5,5)*lobe1);
}
float3 encoded_to_linear(float3 encoded) {
    return float3(encoded.x<=.04045?encoded.x/12.92:pow((encoded.x+.055)/1.055,2.4),
        encoded.y<=.04045?encoded.y/12.92:pow((encoded.y+.055)/1.055,2.4),
        encoded.z<=.04045?encoded.z/12.92:pow((encoded.z+.055)/1.055,2.4));
}
struct LightingOutput {
    float4 display : SV_TARGET0;
    float4 hdr : SV_TARGET1;
    float4 normal_rough : SV_TARGET2;
    float4 diffuse : SV_TARGET3;
    float4 specular : SV_TARGET4;
};
LightingOutput lighting_ps(float4 position : SV_POSITION) {
    LightingOutput o;
    o.display=float4(0,0,0,1); o.hdr=0; o.normal_rough=0; o.diffuse=0; o.specular=0;
    int3 pixel=int3(int2(position.xy),0);
    float2 ao_coverage=g_ao_coverage.Load(pixel);
    if(ao_coverage.y==0) return o;
    float4 bm=g_base_metal.Load(pixel),nr=g_normal_rough.Load(pixel);
    float3 n=normalize(nr.xyz),v=view_direction.xyz,base=bm.rgb;
    float metal=bm.w,ao=ao_coverage.x;
    float rho=clamp(nr.w,.045,.95),a=rho*rho,a2=a*a;
    float3 direct_diffuse,direct_specular;
    brdf(n,v,light_direction.xyz,base,metal,a2,direct_diffuse,direct_specular);
    float3 direct=radiance_strength.rgb*radiance_strength.w*max(dot(n,light_direction.xyz),0);
    direct_diffuse*=direct; direct_specular*=direct;
    float3 env_diffuse=0,env_specular=0;
    if(environment.x>0 && dot(n,v)>1e-7) {
        float3 up=abs(n.z)<.999?float3(0,0,1):float3(1,0,0);
        float3 tangent=normalize(cross(up,n)),bitangent=cross(n,tangent);
        [loop] for(uint i=0;i<controls.x;++i) {
            float2 xi=float2(float(i)/float(controls.x),float(reversebits(i))*2.3283064365386963e-10);
            float phi=2*PI*xi.x;
            float cosine=sqrt((1-xi.y)/(1+(a2-1)*xi.y));
            float sine=sqrt(max(1-cosine*cosine,0));
            float3 h=normalize(tangent*(cos(phi)*sine)+bitangent*(sin(phi)*sine)+n*cosine);
            float3 l=reflect(-v,h);
            float nl=max(dot(n,l),0),nh=max(dot(n,h),0),vh=abs(dot(v,h));
            float pdf=vh>1e-7?distribution(nh,a2)*nh/(4*vh):0;
            float3 diff,spec;
            if(nl>1e-7 && pdf>0) {
                brdf(n,v,l,base,metal,a2,diff,spec);
                env_specular+=environment_radiance(l)*spec*(nl/pdf);
            }
            sine=sqrt(xi.y); cosine=sqrt(1-xi.y);
            l=normalize(tangent*(cos(phi)*sine)+bitangent*(sin(phi)*sine)+n*cosine);
            nl=max(dot(n,l),0); pdf=nl/PI;
            if(nl>1e-7 && pdf>0) {
                brdf(n,v,l,base,metal,a2,diff,spec);
                env_diffuse+=environment_radiance(l)*diff*(nl/pdf);
            }
        }
        env_diffuse*=ao/float(controls.x); env_specular/=float(controls.x);
    }
    float3 diffuse=direct_diffuse+env_diffuse,specular=direct_specular+env_specular;
    float3 hdr=diffuse+specular;
    o.hdr=float4(hdr,1); o.normal_rough=float4(n,nr.w);
    o.diffuse=float4(diffuse,metal); o.specular=float4(specular,ao);
    float3 display;
    if(controls.y==1) display=base;
    else if(controls.y==2) display=encoded_to_linear(saturate(n*.5+.5));
    else if(controls.y==3) display=encoded_to_linear(nr.www);
    else if(controls.y==4) display=encoded_to_linear(metal.xxx);
    else {float3 exposed=hdr*environment.w; display=saturate(exposed/(1+exposed));}
    o.display=float4(display,1); return o;
}
)hlsl";
} // namespace bgs::scene::lit_detail
