#include "internal.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <d3d11shader.h>
#include <dxgi.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numbers>

namespace bgs::scene {
using namespace render_detail;
namespace {
constexpr uint64_t upload_budget=bgs::scene::preview_upload_budget;
constexpr char shader[] = R"hlsl(
cbuffer Draw : register(b0) {
    row_major float4x4 local_to_clip;
    float4 uv_scale_offset;
};
struct VSInput { float3 position : POSITION; float2 uv : TEXCOORD0; };
struct PSInput { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
PSInput vs_main(VSInput input) {
    PSInput output;
    output.position = mul(local_to_clip, float4(input.position, 1));
    output.uv = input.uv * uv_scale_offset.xy + uv_scale_offset.zw;
    return output;
}
Texture2D diffuse_map : register(t0);
SamplerState diffuse_sampler : register(s0);
float4 ps_main(PSInput input) : SV_TARGET {
    return float4(diffuse_map.Sample(diffuse_sampler, input.uv).rgb, 1);
}
)hlsl";
struct Constants { Mat4 clip; std::array<float,4> uv; };
static_assert(sizeof(Constants)==80);
bool finite(Vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
bool finite(Vec2 p) { return std::isfinite(p.x) && std::isfinite(p.y); }
double dot(Vec3 a,Vec3 b) {return double(a.x)*b.x+double(a.y)*b.y+double(a.z)*b.z;}
float checked_float(double value,const char* context) {
    if (!std::isfinite(value) || std::abs(value)>std::numeric_limits<float>::max())
        throw Error("invalid_arguments","Camera cannot be represented by finite float matrices",Json::Object{{"field",context}});
    return static_cast<float>(value);
}
DXGI_FORMAT texture_format(TextureFormat format) {
    switch(format) {
    case TextureFormat::Bc1: return DXGI_FORMAT_BC1_UNORM_SRGB;
    case TextureFormat::Bc3: return DXGI_FORMAT_BC3_UNORM_SRGB;
    case TextureFormat::Rgba8: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    default: throw Error("unsupported_format","Unsupported renderer texture format");
    }
}
const char* format_name(TextureFormat format) {
    switch(format) {
    case TextureFormat::Bc1: return "BC1_UNORM_SRGB";
    case TextureFormat::Bc3: return "BC3_UNORM_SRGB";
    case TextureFormat::Rgba8: return "R8G8B8A8_UNORM_SRGB";
    default: throw Error("unsupported_format","Unsupported renderer texture format");
    }
}
void charge(uint64_t& used,size_t bytes) {
    if (bytes>upload_budget-used) throw Error("resource_limit","Aggregate draw upload budget is 512 MiB");
    used+=bytes;
}
void validate_texture(const DdsTexture& texture,uint64_t& bytes) {
    texture_format(texture.format);
    if (!texture.file || !texture.width || !texture.height || texture.mips.empty())
        throw Error("malformed_input","Diffuse texture has no storage, size, or mip levels");
    if (texture.width>16384 || texture.height>16384 || texture.mips.size()>15)
        throw Error("resource_limit","Texture exceeds D3D11 dimensions or mip budget");
    if (texture.format!=TextureFormat::Rgba8 && (texture.width%4 || texture.height%4))
        throw Error("unsupported_format","BC texture base dimensions must be multiples of four");
    auto w=texture.width,h=texture.height;
    for (size_t i=0;i<texture.mips.size();++i) {
        const auto& mip=texture.mips[i];
        if (mip.width!=w || mip.height!=h) throw Error("malformed_input","Texture mip dimensions do not form a halving chain");
        const size_t row=texture.format==TextureFormat::Rgba8 ? size_t(w)*4 : size_t((w+3)/4)*(texture.format==TextureFormat::Bc1 ? 8 : 16);
        const size_t rows=texture.format==TextureFormat::Rgba8 ? h : (h+3)/4;
        const auto required=checked_multiply(mip.row_pitch,rows,"texture mip rows");
        if (mip.row_pitch<row || mip.size_bytes<required || mip.offset>texture.file->bytes.size() ||
            mip.size_bytes>texture.file->bytes.size()-mip.offset || required>UINT32_MAX)
            throw Error("malformed_input","Texture mip byte range or row pitch is invalid",Json::Object{{"mip",i}});
        charge(bytes,required);
        if (w==1 && h==1 && i+1!=texture.mips.size()) throw Error("malformed_input","Extra mips after 1x1 level");
        w=std::max(1u,w/2); h=std::max(1u,h/2);
    }
}
struct CameraData {Mat4 view,projection,clip; Vec3 target,right,up,forward; float span{},near_plane{},far_plane{}; Json metadata;};
template<class VisitPoints>
CameraData camera_points(const RenderOptions& options,const VisitPoints& visit) {
    const auto& input=options.camera;
    if (!std::isfinite(input.yaw_degrees) || !std::isfinite(input.pitch_degrees) ||
        (input.target && !finite(*input.target)) || (input.vertical_span && (!std::isfinite(*input.vertical_span)||*input.vertical_span<=0)))
        throw Error("invalid_arguments","Camera angles, target and positive span must be finite");
    Aabb bounds;
    visit([&](const Mat4& world,const Vertex& v) {expand_bounds(bounds,transform_point(world,v.position));});
    CameraData c;
    const double yaw=std::remainder(double(input.yaw_degrees),360.0)*std::numbers::pi/180.0;
    const double pitch=std::remainder(double(input.pitch_degrees),360.0)*std::numbers::pi/180.0;
    c.right={float(std::cos(yaw)),float(std::sin(yaw)),0};
    c.up={float(-std::sin(yaw)*std::sin(pitch)),float(std::cos(yaw)*std::sin(pitch)),float(std::cos(pitch))};
    c.forward={float(-std::sin(yaw)*std::cos(pitch)),float(std::cos(yaw)*std::cos(pitch)),float(-std::sin(pitch))};
    c.target=input.target.value_or(Vec3{
        checked_float((double(bounds.min.x)+bounds.max.x)/2,"target.x"),
        checked_float((double(bounds.min.y)+bounds.max.y)/2,"target.y"),
        checked_float((double(bounds.min.z)+bounds.max.z)/2,"target.z")});
    double x_extent=0,y_extent=0,depth_extent=0;
    visit([&](const Mat4& world,const Vertex& v) {
        auto p=transform_point(world,v.position);
        const auto dx=dot(c.right,p)-dot(c.right,c.target),dy=dot(c.up,p)-dot(c.up,c.target),dz=dot(c.forward,p)-dot(c.forward,c.target);
        x_extent=std::max(x_extent,std::abs(dx)); y_extent=std::max(y_extent,std::abs(dy)); depth_extent=std::max(depth_extent,std::abs(dz));
    });
    const double aspect=double(options.width)/options.height;
    // Both projected extents are fitted. Padding is 10% on each side.
    c.span=input.vertical_span ? *input.vertical_span : checked_float(std::max({2*y_extent,2*x_extent/aspect,1e-4})*1.2,"auto span");
    const double half_depth=std::max({depth_extent,double(c.span)*0.5,1.0});
    // Avoid Windows SDK's legacy `far` macro in C++ identifiers.
    const double distance=half_depth*2, far_distance=half_depth*4;
    c.near_plane=0; c.far_plane=checked_float(far_distance,"far");
    c.view.m={c.right.x,c.right.y,c.right.z,checked_float(-dot(c.right,c.target),"view.x"),
        c.up.x,c.up.y,c.up.z,checked_float(-dot(c.up,c.target),"view.y"),
        c.forward.x,c.forward.y,c.forward.z,checked_float(distance-dot(c.forward,c.target),"view.z"),0,0,0,1};
    c.projection.m={checked_float(2/(double(c.span)*aspect),"projection.x"),0,0,0,
        0,checked_float(2/double(c.span),"projection.y"),0,0, 0,0,checked_float(1/far_distance,"projection.z"),0, 0,0,0,1};
    c.clip=multiply(c.projection,c.view);
    c.metadata=Json::Object{{"projection","orthographic"},{"units","asset-local; not validated game-world units"},
        {"matrix_convention","row-major storage, column vectors; clip=projection*view*world*position; D3D depth [0,1]"},
        {"yaw_degrees",input.yaw_degrees},{"pitch_degrees",input.pitch_degrees},
        {"target",vec_json(c.target)},{"vertical_span",c.span},{"horizontal_span",double(c.span)*aspect},
        {"target_locked",input.target.has_value()},{"span_locked",input.vertical_span.has_value()},
        {"auto_fit_padding_factor",1.2},{"near",c.near_plane},{"far",c.far_plane},
        {"eye_distance",distance},{"right",vec_json(c.right)},{"up",vec_json(c.up)},{"forward",vec_json(c.forward)},
        {"view_matrix",matrix_json(c.view)},{"projection_matrix",matrix_json(c.projection)},{"view_clip_matrix",matrix_json(c.clip)}};
    return c;
}
CameraData camera(std::span<const Surface> surfaces,const RenderOptions& options) {
    return camera_points(options,[&](const auto& point) {
        for(const auto& s:surfaces) for(const auto& v:s.vertices) point(s.world,v);
    });
}
ComPtr<ID3DBlob> compile(const char* entry,const char* profile) {
    ComPtr<ID3DBlob> blob,diagnostic;
    auto hr=D3DCompile(shader,sizeof(shader)-1,"bgs-scene-embedded-shader",nullptr,nullptr,entry,profile,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&diagnostic);
    if (FAILED(hr)) {
        std::string text;
        if(diagnostic) text.assign(static_cast<const char*>(diagnostic->GetBufferPointer()),diagnostic->GetBufferSize());
        throw Error("renderer_error","Embedded HLSL compilation failed",Json::Object{{"operation","D3DCompile"},{"entry",entry},{"hresult",uint32_t(hr)},{"diagnostic",text}});
    }
    return blob;
}
ComPtr<ID3D11Buffer> buffer(ID3D11Device* device,const void* data,UINT bytes,UINT binding) {
    D3D11_BUFFER_DESC description{}; description.ByteWidth=bytes; description.Usage=D3D11_USAGE_IMMUTABLE; description.BindFlags=binding;
    D3D11_SUBRESOURCE_DATA initial{}; initial.pSysMem=data;
    ComPtr<ID3D11Buffer> result; check(device->CreateBuffer(&description,&initial,&result),"CreateBuffer(immutable geometry)"); return result;
}
RenderResult render_surfaces(std::span<const Surface> surfaces,const RenderOptions& options,
    std::span<const std::string> unsupported_features,std::span<const std::string> unconsumed_features) {
    ErrorMode error_mode;
    if (options.device!="warp") throw Error("unsupported_feature","Only device=warp is supported; no hardware fallback");
    const size_t bytes=rgba_size(options.width,options.height);
    if (!unsupported_features.empty()) {
        Json list=Json::array(); for(const auto& item:unsupported_features) list.push_back(item);
        throw Error("unsupported_feature","Asset declares unsupported draw dependencies",Json::Object{{"features",std::move(list)}});
    }
    if (surfaces.empty()) throw Error("malformed_input","No surfaces or triangles to draw");
    if (surfaces.size()>preview_surface_budget) throw Error("resource_limit","Surface budget is 4096");
    uint64_t upload_bytes=0,triangles=0;
    for (const auto& s:surfaces) {
        if (s.vertices.empty() || s.indices.empty() || s.indices.size()%3) throw Error("malformed_input","Each surface needs vertices and complete triangles");
        charge(upload_bytes,checked_multiply(s.vertices.size(),sizeof(Vertex),"vertices"));
        charge(upload_bytes,checked_multiply(s.indices.size(),sizeof(uint32_t),"indices"));
        for(auto index:s.indices) if(index>=s.vertices.size()) throw Error("malformed_input","Triangle index is outside vertex array",Json::Object{{"surface",s.name},{"index",index}});
        for(const auto& v:s.vertices) if(!finite(v.position)||!finite(v.uv)) throw Error("malformed_input","Nonfinite source position or UV");
        for(float value:s.world.m) if(!std::isfinite(value)) throw Error("malformed_input","Nonfinite world matrix");
        if (s.world.m[12]!=0 || s.world.m[13]!=0 || s.world.m[14]!=0 || s.world.m[15]!=1)
            throw Error("unsupported_feature","Surface world matrix must be affine");
        const auto& m=s.material;
        if(m.root_template=="reference-opaque-two-layer-v1")
            throw Error("unsupported_feature","Opaque two-layer surfaces require the typed lit renderer",Json::Object{{"surface",s.name}});
        if(!finite(m.uv_scale)||!finite(m.uv_offset)||!std::isfinite(m.alpha)) throw Error("malformed_input","Nonfinite material UV or alpha");
        if(m.alpha!=1 || m.alpha_blend || m.alpha_test)
            throw Error("unsupported_feature","base-color-local-v1 requires source alpha=1 with blend/test disabled",Json::Object{{"surface",s.name}});
        if(!s.diffuse) throw Error("missing_asset","Surface lacks its diffuse texture",Json::Object{{"surface",s.name}});
        validate_texture(*s.diffuse,upload_bytes); triangles+=s.indices.size()/3;
    }
    const auto framing=camera(surfaces,options);
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    constexpr D3D_FEATURE_LEVEL requested[]={D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level{};
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,requested,1,D3D11_SDK_VERSION,&device,&level,&context),"D3D11CreateDevice(WARP only)");
    ComPtr<IDXGIDevice> dxgi; check(device.As(&dxgi),"Query IDXGIDevice");
    ComPtr<IDXGIAdapter> adapter; check(dxgi->GetAdapter(&adapter),"Get WARP adapter");
    ComPtr<IDXGIAdapter1> adapter1; check(adapter.As(&adapter1),"Query IDXGIAdapter1");
    DXGI_ADAPTER_DESC1 desc{}; check(adapter1->GetDesc1(&desc),"GetDesc1(WARP)");
    const bool software=(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)!=0;
    if(!software) throw Error("renderer_error","WARP device did not identify as a software adapter");
    D3D11_TEXTURE2D_DESC target{}; target.Width=options.width; target.Height=options.height; target.MipLevels=1; target.ArraySize=1;
    target.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; target.SampleDesc.Count=1; target.Usage=D3D11_USAGE_DEFAULT; target.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> color; check(device->CreateTexture2D(&target,nullptr,&color),"Create sRGB offscreen target");
    ComPtr<ID3D11RenderTargetView> rtv; check(device->CreateRenderTargetView(color.Get(),nullptr,&rtv),"Create sRGB RTV");
    auto depth_desc=target; depth_desc.Format=DXGI_FORMAT_D32_FLOAT; depth_desc.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> depth; check(device->CreateTexture2D(&depth_desc,nullptr,&depth),"Create depth target");
    ComPtr<ID3D11DepthStencilView> dsv; check(device->CreateDepthStencilView(depth.Get(),nullptr,&dsv),"Create DSV");
    const float clear[4]={0,0,0,1}; context->ClearRenderTargetView(rtv.Get(),clear); context->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);
    auto* rt=rtv.Get(); context->OMSetRenderTargets(1,&rt,dsv.Get());
    D3D11_VIEWPORT viewport{0,0,float(options.width),float(options.height),0,1}; context->RSSetViewports(1,&viewport);
    auto vertex_code=compile("vs_main","vs_5_0"),pixel_code=compile("ps_main","ps_5_0");
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps;
    check(device->CreateVertexShader(vertex_code->GetBufferPointer(),vertex_code->GetBufferSize(),nullptr,&vs),"CreateVertexShader");
    check(device->CreatePixelShader(pixel_code->GetBufferPointer(),pixel_code->GetBufferSize(),nullptr,&ps),"CreatePixelShader");
    constexpr D3D11_INPUT_ELEMENT_DESC elements[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
    ComPtr<ID3D11InputLayout> layout;
    check(device->CreateInputLayout(elements,2,vertex_code->GetBufferPointer(),vertex_code->GetBufferSize(),&layout),"CreateInputLayout(Vertex20)");
    context->IASetInputLayout(layout.Get()); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs.Get(),nullptr,0); context->PSSetShader(ps.Get(),nullptr,0);
    D3D11_BUFFER_DESC cb{}; cb.ByteWidth=sizeof(Constants); cb.Usage=D3D11_USAGE_DEFAULT; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> constants; check(device->CreateBuffer(&cb,nullptr,&constants),"Create constant buffer");
    auto* constant=constants.Get(); context->VSSetConstantBuffers(0,1,&constant);
    D3D11_BLEND_DESC blend_desc{}; blend_desc.RenderTarget[0].BlendEnable=FALSE; blend_desc.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D11BlendState> blend; check(device->CreateBlendState(&blend_desc,&blend),"Create opaque blend state"); context->OMSetBlendState(blend.Get(),nullptr,0xffffffff);
    Json draws=Json::array();
    for (const auto& s:surfaces) {
        const auto& t=*s.diffuse; const auto& m=s.material;
        auto vb=buffer(device.Get(),s.vertices.data(),static_cast<UINT>(s.vertices.size()*sizeof(Vertex)),D3D11_BIND_VERTEX_BUFFER);
        auto ib=buffer(device.Get(),s.indices.data(),static_cast<UINT>(s.indices.size()*sizeof(uint32_t)),D3D11_BIND_INDEX_BUFFER);
        UINT stride=sizeof(Vertex),offset=0; auto* vertices=vb.Get(); context->IASetVertexBuffers(0,1,&vertices,&stride,&offset); context->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R32_UINT,0);
        std::vector<D3D11_SUBRESOURCE_DATA> initial;
        for(const auto& mip:t.mips) initial.push_back({t.file->bytes.data()+mip.offset,mip.row_pitch,0});
        D3D11_TEXTURE2D_DESC td{}; td.Width=t.width; td.Height=t.height; td.MipLevels=static_cast<UINT>(t.mips.size()); td.ArraySize=1;
        td.Format=texture_format(t.format); td.SampleDesc.Count=1; td.Usage=D3D11_USAGE_IMMUTABLE; td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture; check(device->CreateTexture2D(&td,initial.data(),&texture),"Upload actual diffuse mip bytes");
        ComPtr<ID3D11ShaderResourceView> srv; check(device->CreateShaderResourceView(texture.Get(),nullptr,&srv),"Create diffuse-role sRGB SRV");
        auto* view=srv.Get(); context->PSSetShaderResources(0,1,&view);
        D3D11_SAMPLER_DESC sampler_desc{}; sampler_desc.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler_desc.AddressU=m.wrap_u?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_desc.AddressV=m.wrap_v?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_desc.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP; sampler_desc.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sampler_desc.MinLOD=0; sampler_desc.MaxLOD=D3D11_FLOAT32_MAX;
        ComPtr<ID3D11SamplerState> sampler; check(device->CreateSamplerState(&sampler_desc,&sampler),"Create material wrap/clamp sampler"); auto* sampling=sampler.Get(); context->PSSetSamplers(0,1,&sampling);
        D3D11_RASTERIZER_DESC raster_desc{}; raster_desc.FillMode=D3D11_FILL_SOLID; raster_desc.CullMode=m.two_sided?D3D11_CULL_NONE:D3D11_CULL_BACK;
        // FO4 source indices point with authored normals. With this view basis
        // and viewport Y flip, the source side facing the eye is target-space CCW.
        raster_desc.FrontCounterClockwise=TRUE; raster_desc.DepthClipEnable=TRUE;
        ComPtr<ID3D11RasterizerState> raster; check(device->CreateRasterizerState(&raster_desc,&raster),"Create material raster state"); context->RSSetState(raster.Get());
        D3D11_DEPTH_STENCIL_DESC ds{}; ds.DepthEnable=m.z_test; ds.DepthWriteMask=m.z_write?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO; ds.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        ComPtr<ID3D11DepthStencilState> depth_state; check(device->CreateDepthStencilState(&ds,&depth_state),"Create material depth state"); context->OMSetDepthStencilState(depth_state.Get(),0);
        Constants values{multiply(framing.clip,s.world),{m.uv_scale.x,m.uv_scale.y,m.uv_offset.x,m.uv_offset.y}};
        context->UpdateSubresource(constants.Get(),0,nullptr,&values,0,0); context->DrawIndexed(static_cast<UINT>(s.indices.size()),0,0);
        Json mip_metadata=Json::array(); for(const auto& mip:t.mips) mip_metadata.push_back(Json::Object{{"width",mip.width},{"height",mip.height},{"row_pitch",mip.row_pitch},{"offset",mip.offset},{"size_bytes",mip.size_bytes}});
        draws.push_back(Json::Object{{"name",s.name},{"block_index",s.block_index},{"vertices",s.vertices.size()},{"indices",s.indices.size()},
            {"world_matrix",matrix_json(s.world)},{"local_to_clip_matrix",matrix_json(values.clip)},
            {"uv_scale",Json::Array{m.uv_scale.x,m.uv_scale.y}},{"uv_offset",Json::Array{m.uv_offset.x,m.uv_offset.y}},
            {"wrap_u",m.wrap_u},{"wrap_v",m.wrap_v},{"v_flip",false},{"source_alpha",m.alpha},{"alpha_blend",false},{"alpha_test",false},
            {"two_sided",m.two_sided},{"z_write",m.z_write},{"z_test",m.z_test},{"depth_compare","LESS_EQUAL"},
            {"front_face","counterclockwise in render target"},{"sampler_filter","MIN_MAG_MIP_LINEAR"},
            {"diffuse_format",format_name(t.format)},{"diffuse_mips",std::move(mip_metadata)},
            {"dds_header_srgb_tag_observed",t.srgb_tagged},{"sampling_policy","diffuse_role_srgb"},
            {"root_template",m.root_template},{"root_template_consumed",false},
            {"material_metadata",m.metadata},{"surface_metadata",s.metadata}});
    }
    context->OMSetRenderTargets(0,nullptr,nullptr);
    auto staging_desc=target; staging_desc.Usage=D3D11_USAGE_STAGING; staging_desc.BindFlags=0; staging_desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; check(device->CreateTexture2D(&staging_desc,nullptr,&staging),"Create CPU readback texture"); context->CopyResource(staging.Get(),color.Get());
    RenderResult result; result.width=options.width; result.height=options.height; result.rgba.resize(bytes);
    D3D11_MAPPED_SUBRESOURCE mapped{}; check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Map WARP readback");
    struct Unmap {ID3D11DeviceContext* c; ID3D11Texture2D* t; ~Unmap(){c->Unmap(t,0);}};
    {
        Unmap unmap{context.Get(),staging.Get()};
        if(mapped.RowPitch<options.width*4) throw Error("renderer_error","GPU readback row pitch is shorter than RGBA row");
        for(uint32_t y=0;y<options.height;++y) std::memcpy(result.rgba.data()+size_t(y)*options.width*4,static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch,size_t(options.width)*4);
    }
    check(device->GetDeviceRemovedReason(),"Device status after draw/readback");
    Json unconsumed=Json::array(); for(const auto& feature:unconsumed_features) unconsumed.push_back(feature);
    for(const char* feature:{"adapter-specific material dependencies (see asset metadata)","normal/specular maps","lighting/weather","full engine material shader"}) unconsumed.push_back(feature);
    result.metadata=Json::Object{{"mode","base-color-local-v1"},{"width",result.width},{"height",result.height},
        {"rgba_encoding","tightly packed top-to-bottom RGBA8; sRGB RGB; opaque alpha 255"},
        {"output_policy","sRGB SRV sampling and sRGB RTV encoding; source texture alpha ignored by explicit opaque mode"},
        {"clear",Json::Array{0,0,0,1}},{"triangles",triangles},{"upload_bytes",upload_bytes},
        {"budgets",Json::Object{{"max_frame_dimension",4096},{"max_pixels",4096u*4096u},{"max_upload_bytes",upload_budget},{"max_surfaces",preview_surface_budget},{"max_texture_dimension",16384}}},
        {"camera",framing.metadata},{"draws",std::move(draws)},{"unconsumed_features",std::move(unconsumed)},
        {"device",Json::Object{{"driver_type","D3D_DRIVER_TYPE_WARP"},{"software_adapter",software},
            {"adapter_description",wide_to_utf8(desc.Description)},{"adapter_flags",desc.Flags},{"vendor_id",desc.VendorId},{"device_id",desc.DeviceId},
            {"feature_level",static_cast<uint32_t>(level)},{"shader_source","embedded string; system D3DCompiler_47"}}},
        {"audit",audit_process()}};
    context->ClearState(); context->Flush();
    return result;
}
} // namespace

RenderResult render_warp(const LoadedAsset& asset,const RenderOptions& options) {
    return render_surfaces(asset.surfaces,options,asset.unsupported_features,asset.unconsumed_features);
}

RenderResult render_warp_surfaces(std::span<const Surface> surfaces,const RenderOptions& options) {
    return render_surfaces(surfaces,options,{},{});
}
} // namespace bgs::scene

// The legacy renderer above shares only the narrowly extracted camera traversal.
// Its draw/shader/validation paths remain separate from the lit backend below.
#include "bgs_scene/lit_render.hpp"
#include "lit_shader.hpp"
#include "two_layer_internal.hpp"
#include "two_layer_shader.hpp"
#include "../assets/lit_assembly_internal.hpp"
#include <chrono>
#include <map>
#include <thread>

namespace bgs::scene {
namespace lit_detail {
namespace {
constexpr float maximum_radiance_or_strength=10000;
constexpr float maximum_absolute_ev=32;
constexpr uint64_t staging_row_alignment=256;
constexpr const char* role_names[]={"color","normal","roughness","metalness","occlusion"};
struct GeometryConstants {
    Mat4 clip,world,normal;
    std::array<float,4> uv,parameters;
    std::array<std::array<float,4>,5> values;
    std::array<uint32_t,4> modes0{},modes1{};
    std::array<float,4> linear_tint;
};
struct LightingConstants {
    std::array<float,4> view,light,radiance,environment;
    std::array<uint32_t,4> controls;
};
static_assert(sizeof(GeometryConstants)==352 && sizeof(GeometryConstants)%16==0 && sizeof(LightingConstants)==80);
static_assert(offsetof(GeometryConstants,uv)==192 && offsetof(GeometryConstants,parameters)==208 &&
    offsetof(GeometryConstants,values)==224 && offsetof(GeometryConstants,modes0)==304 && offsetof(GeometryConstants,modes1)==320 &&
    offsetof(GeometryConstants,linear_tint)==336);
static_assert(offsetof(ShadingFrame,normal)==0 && offsetof(ShadingFrame,tangent)==12 && offsetof(ShadingFrame,handedness)==24);
uint64_t product(uint64_t a,uint64_t b) {
    if(b && a>UINT64_MAX/b) throw Error("resource_limit","Lit budget arithmetic overflow");
    return a*b;
}
uint64_t sum(uint64_t a,uint64_t b) {
    if(a>UINT64_MAX-b) throw Error("resource_limit","Lit budget arithmetic overflow");
    return a+b;
}
uint64_t align(uint64_t n,uint64_t alignment) {return product(sum(n,alignment-1)/alignment,alignment);}
void add_upload(uint64_t& bytes,uint64_t amount,const LitLimits& limits) {
    bytes=sum(bytes,amount);
    if(bytes>limits.max_upload_bytes) throw Error("resource_limit","Lit upload budget exceeded",
        Json::Object{{"upload_bytes",bytes},{"limit",limits.max_upload_bytes}});
}
void range(float value,float low,float high,const char* field,const char* code="invalid_arguments") {
    if(!std::isfinite(value) || value<low || value>high)
        throw Error(code,"Lit value is nonfinite or outside the supported range",
            Json::Object{{"field",field},{"minimum",low},{"maximum",high}});
}
Vec3 unit(Vec3 v,const char* field,const char* code) {
    const double length=std::sqrt(dot(v,v));
    if(!finite(v) || !std::isfinite(length) || length<1e-12)
        throw Error(code,"Lit vector must be finite and nonzero",Json::Object{{"field",field}});
    return {float(v.x/length),float(v.y/length),float(v.z/length)};
}
Vec3 linear(const Mat4& m,Vec3 v) {
    return {checked_float(double(m.m[0])*v.x+double(m.m[1])*v.y+double(m.m[2])*v.z,"lit vector x"),
        checked_float(double(m.m[4])*v.x+double(m.m[5])*v.y+double(m.m[6])*v.z,"lit vector y"),
        checked_float(double(m.m[8])*v.x+double(m.m[9])*v.y+double(m.m[10])*v.z,"lit vector z")};
}
void shader_product_bound(const Mat4& m,Vec3 v,bool position) {
    // Bound the absolute sum, not only its cancellation-prone final value.
    // Keeps float matrix products AND normalize(dot(x,x)) away from overflow.
    for(size_t row=0;row<4;++row) {
        const double bound=std::abs(double(m.m[row*4])*v.x)+std::abs(double(m.m[row*4+1])*v.y)+
            std::abs(double(m.m[row*4+2])*v.z)+(position?std::abs(double(m.m[row*4+3])):0.);
        if(!std::isfinite(bound) || bound>1e15)
            throw Error("malformed_input","Lit transform exceeds safe float shader arithmetic range");
    }
}
Mat4 normal_matrix(const Mat4& world) {
    for(float x:world.m) if(!std::isfinite(x)) throw Error("malformed_input","Nonfinite lit world matrix");
    const auto& m=world.m;
    if(m[12]!=0 || m[13]!=0 || m[14]!=0 || m[15]!=1)
        throw Error("unsupported_feature","Lit world matrix must be affine");
    const double a=m[0],b=m[1],c=m[2],d=m[4],e=m[5],f=m[6],g=m[8],h=m[9],i=m[10];
    const double determinant=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
    if(!std::isfinite(determinant) || determinant<=0)
        throw Error("negative_determinant","Lit normal transform requires a nonsingular positive determinant");
    const double cofactor[]={e*i-f*h,f*g-d*i,d*h-e*g,c*h-b*i,a*i-c*g,b*g-a*h,b*f-c*e,c*d-a*f,a*e-b*d};
    Mat4 result;
    for(size_t row=0;row<3;++row) for(size_t col=0;col<3;++col)
        result.m[row*4+col]=checked_float(cofactor[row*3+col]/determinant,"lit inverse transpose");
    return result;
}
void validate_settings(const LitRenderOptions& o) {
    if(o.frame.device!="warp") throw Error("unsupported_feature","Only device=warp is supported; no lit hardware fallback");
    rgba_size(o.frame.width,o.frame.height);
    const auto& c=o.frame.camera;
    if(!std::isfinite(c.yaw_degrees) || !std::isfinite(c.pitch_degrees) || (c.target && !finite(*c.target)) ||
        (c.vertical_span && (!std::isfinite(*c.vertical_span) || *c.vertical_span<=0)))
        throw Error("invalid_arguments","Lit camera inputs must be finite with positive span");
    unit(o.studio.direction_to_light,"direction_to_light","invalid_arguments");
    for(float x:{o.studio.direct_radiance.x,o.studio.direct_radiance.y,o.studio.direct_radiance.z})
        range(x,0,maximum_radiance_or_strength,"direct_radiance");
    range(o.studio.direct_strength,0,maximum_radiance_or_strength,"direct_strength");
    range(o.studio.environment_strength,0,maximum_radiance_or_strength,"environment_strength");
    range(o.studio.exposure_ev,-maximum_absolute_ev,maximum_absolute_ev,"exposure_ev");
    if(!std::isfinite(o.studio.environment_yaw_degrees)) throw Error("invalid_arguments","Nonfinite environment yaw");
    if(o.studio.environment_samples<1 || o.studio.environment_samples>512)
        throw Error("invalid_arguments","Environment sample count must be in [1,512]");
    const std::optional<float> values[]={o.overrides.normal_strength,o.overrides.roughness,o.overrides.metalness,o.overrides.occlusion};
    const char* names[]={"normal_strength","roughness","metalness","occlusion"};
    for(size_t k=0;k<4;++k) if(values[k]) range(*values[k],0,1,names[k]);
    if(static_cast<uint32_t>(o.view)>static_cast<uint32_t>(LitView::metalness)) throw Error("invalid_arguments","Unknown lit view");
    if(!o.limits.max_upload_bytes || !o.limits.max_target_readback_bytes || !o.limits.max_environment_evaluations)
        throw Error("invalid_arguments","Lit limits must be positive");
}
const char* kind_name(LitBindingKind kind) {
    switch(kind) {
    case LitBindingKind::texture: return "texture";
    case LitBindingKind::authored_constant: return "authored_constant";
    case LitBindingKind::reference_default: return "reference_default";
    default: throw Error("malformed_input","Unknown lit binding kind");
    }
}
DXGI_FORMAT role_format(TextureFormat format,size_t role) {
    if(role==0) return texture_format(format);
    if(role==1 && format==TextureFormat::Bc5Snorm) return DXGI_FORMAT_BC5_SNORM;
    if(role>=2 && role<5 && format==TextureFormat::Bc4Unorm) return DXGI_FORMAT_BC4_UNORM;
    throw Error("unsupported_format","Lit texture format does not match role",Json::Object{{"role",role_names[role]}});
}
uint64_t validate_sample_texture(const DdsTexture& t,bool linear_role) {
    if(!t.file || !t.width || !t.height || t.mips.empty()) throw Error("malformed_input","Lit texture lacks storage, dimensions or mips");
    if(t.width>16384 || t.height>16384 || t.mips.size()>15) throw Error("resource_limit","Lit texture exceeds D3D11 dimensions/mips");
    if(linear_role && t.srgb_tagged) throw Error("unsupported_format","Normal and scalar roles must not be tagged sRGB");
    if(t.format!=TextureFormat::Rgba8 && (t.width%4 || t.height%4))
        throw Error("unsupported_format","BC texture base dimensions must be multiples of four");
    auto w=t.width,h=t.height; uint64_t bytes=0; size_t previous_end=0;
    for(const auto& mip:t.mips) {
        if(mip.width!=w || mip.height!=h) throw Error("malformed_input","Lit mip dimensions do not form a halving chain");
        const uint64_t row=t.format==TextureFormat::Rgba8?product(w,4):product((w+3)/4,
            (t.format==TextureFormat::Bc1 || t.format==TextureFormat::Bc4Unorm)?8:16);
        const uint64_t rows=t.format==TextureFormat::Rgba8?h:(h+3)/4;
        const auto required=product(mip.row_pitch,rows);
        if(mip.row_pitch<row || required>UINT32_MAX || mip.size_bytes<required || mip.offset<previous_end ||
            mip.offset>t.file->bytes.size() || mip.size_bytes>t.file->bytes.size()-mip.offset)
            throw Error("malformed_input","Invalid lit mip byte range, order or row pitch");
        previous_end=mip.offset+mip.size_bytes; bytes=sum(bytes,required);
        if(w==1 && h==1 && &mip!=&t.mips.back()) throw Error("malformed_input","Lit mip after 1x1");
        w=std::max(1u,w/2); h=std::max(1u,h/2);
    }
    return bytes;
}
uint64_t validate_role_texture(const DdsTexture& t,size_t role) {
    role_format(t.format,role);
    return validate_sample_texture(t,role!=0);
}
// Keys 5 and 6 are PRIVATE resource purposes, not extra public LitRole slots.
// Mask identity never aliases an AO/scalar PBR receipt even for the same DDS.
DXGI_FORMAT resource_format(TextureFormat format,size_t purpose) {
    if(purpose<5) return role_format(format,purpose);
    if((purpose==5 || purpose==6) && format==TextureFormat::Bc4Unorm) return DXGI_FORMAT_BC4_UNORM;
    throw Error("unsupported_format","Scalar mask requires BC4_UNORM",Json::Object{{"resource_purpose",purpose}});
}
uint64_t validate_mask_texture(const DdsTexture& t,size_t purpose) {
    resource_format(t.format,purpose);
    return validate_sample_texture(t,true);
}
bool same_draw_state(const LocalMaterial& a,const LocalMaterial& b) {
    return a.uv_scale.x==b.uv_scale.x && a.uv_scale.y==b.uv_scale.y && a.uv_offset.x==b.uv_offset.x &&
        a.uv_offset.y==b.uv_offset.y && a.wrap_u==b.wrap_u && a.wrap_v==b.wrap_v && a.two_sided==b.two_sided &&
        a.alpha==b.alpha && a.alpha_blend==b.alpha_blend && a.alpha_test==b.alpha_test && a.z_write==b.z_write && a.z_test==b.z_test;
}
using TextureKey=std::pair<const DdsTexture*,size_t>;
struct Admission {
    CameraData framing;
    std::vector<GeometryConstants> geometry;
    std::vector<TwoLayerGeometryConstants> two_layer_geometry;
    size_t two_layer_draws{};
    std::map<TextureKey,uint64_t> textures;
    uint64_t upload{},triangles{},evaluations{},pixels{},target_bytes{},staging_bytes{},cpu_bytes{},gpu_payload_bytes{};
    std::array<uint64_t,5> staging_rows{};
    uint64_t geometry_payload{},texture_payload{};
};
[[noreturn]] void draw_error(const Error& error,size_t index) {
    throw Error(error.code(),error.what(),Json::Object{{"flat_draw_index",index},{"cause",error.context()}});
}
TwoLayerAdmission admit_two_layer(const LitDrawView& draw,const LitRenderOptions& o) {
    if(!draw.surface || !draw.inputs) throw Error("invalid_lit_binding","Null two-layer draw pointer");
    const auto& s=*draw.surface; const auto& in=*draw.inputs;
    lit_assembly::validate_surface_input_arm(in);
    if(!in.two_layer) throw Error("invalid_lit_binding","Expected the two-layer input arm");
    if(o.overrides.normal_strength || o.overrides.roughness || o.overrides.metalness || o.overrides.occlusion)
        throw Error("unsupported_feature","Diagnostic overrides are not defined for two-layer draws");
    const auto& m=s.material; const auto& t=*in.two_layer; const auto& streams=*in.surface_streams;
    if(m.root_template!="reference-opaque-two-layer-v1" || s.diffuse || !m.diffuse_logical.empty() ||
        m.uv_scale.x!=1 || m.uv_scale.y!=1 || m.uv_offset.x!=0 || m.uv_offset.y!=0 || !m.wrap_u || !m.wrap_v)
        throw Error("invalid_lit_binding","Two-layer raster must not contain a legacy diffuse or UV projection");
    if(!std::isfinite(m.alpha) || m.alpha!=1 || m.alpha_blend || m.alpha_test)
        throw Error("unsupported_feature","Two-layer source must be opaque");
    if(s.vertices.empty() || in.frames.size()!=s.vertices.size())
        throw Error("malformed_input","Two-layer frame count must match vertices");
    if((!streams.rgba8.empty() && streams.rgba8.size()!=s.vertices.size()) ||
        (!streams.uv2.empty() && streams.uv2.size()!=s.vertices.size()))
        throw Error("invalid_lit_binding","Partial two-layer vertex streams are not supported");
    const bool overlay=!o.two_layer_display || o.two_layer_display->shape_colour_overlay;
    if(overlay && t.blender.use_vertex_mask && streams.rgba8.size()!=s.vertices.size())
        throw Error("invalid_lit_binding","Authored vertex mask requires a complete RGBA8 stream");
    for(auto uv:streams.uv2) if(!finite(uv)) throw Error("malformed_input","Nonfinite UV2 stream");
    TwoLayerAdmission admitted{}; auto& c=admitted.constants;
    c.world=draw.world; c.normal=normal_matrix(draw.world);
    const PbrUvProjection* uv[]={&t.layers[0].projection.uv,&t.layers[1].projection.uv,
        &t.blender_mask.projection.uv,&t.detail_mask.projection.uv};
    for(size_t k=0;k<4;++k) {
        const auto& v=*uv[k]; const auto set=static_cast<uint32_t>(v.coordinates),address=static_cast<uint32_t>(v.address);
        if(v.source_channel>3 || set>1 || address>1 || set!=(v.source_channel>1?1u:0u))
            throw Error("invalid_lit_binding","Unknown or inconsistent source UV selection/address",Json::Object{{"uv_owner",k}});
        if(!finite(v.scale) || !finite(v.offset)) throw Error("malformed_input","Nonfinite two-layer UV transform");
        if(set && streams.uv2.size()!=s.vertices.size()) throw Error("invalid_lit_binding","Selected UV2 stream is missing");
        c.uv[k]={v.scale.x,v.scale.y,v.offset.x,v.offset.y}; c.uv_select_address[k]={set,address,0,0};
        for(size_t i=0;i<s.vertices.size();++i) {
            const auto input=set?streams.uv2[i]:s.vertices[i].uv;
            const double x=std::abs(double(input.x)*v.scale.x)+std::abs(double(v.offset.x));
            const double y=std::abs(double(input.y)*v.scale.y)+std::abs(double(v.offset.y));
            if(!finite(input) || !std::isfinite(x) || !std::isfinite(y) || x>1e15 || y>1e15)
                throw Error("malformed_input","Two-layer UV exceeds finite shader arithmetic bounds");
        }
    }
    for(size_t layer=0;layer<2;++layer) {
        const auto& l=t.layers[layer]; const auto& p=l.projection;
        range(p.normal_strength,0,1,"layer.normal_strength","malformed_input");
        if(static_cast<uint32_t>(p.color_transform.operation)>2) throw Error("invalid_lit_binding","Unknown layer color operation");
        for(float x:p.color_transform.linear_tint) range(x,0,1,"layer.linear_tint","malformed_input");
        c.tint[layer]=p.color_transform.linear_tint;
        c.layer_parameters[layer]={p.normal_strength,float(p.color_transform.operation),m.two_sided?1.f:0.f,0};
        for(size_t role=0;role<5;++role) {
            try {
                const auto& b=p.bindings[role]; kind_name(b.kind);
                for(float x:b.constant) if(!std::isfinite(x)) throw Error("malformed_input","Nonfinite two-layer constant");
                if(b.kind==LitBindingKind::texture) {
                    if(b.logical_path.empty() || !l.textures[role]) throw Error("invalid_lit_binding","Declared two-layer texture is missing");
                    validate_role_texture(*l.textures[role],role);
                } else {
                    if(!b.logical_path.empty() || l.textures[role]) throw Error("invalid_lit_binding","Constant has a texture/path");
                    if(role==0) {
                        if(b.kind==LitBindingKind::reference_default) throw Error("invalid_lit_binding","No reference-black color fallback");
                        for(float x:b.constant) range(x,0,1,"layer.color","malformed_input");
                    } else if(role==1) {
                        for(size_t k=0;k<3;++k) range(b.constant[k],-1,1,"layer.normal","malformed_input");
                    } else range(b.constant[0],0,1,"layer.scalar","malformed_input");
                    if(b.kind==LitBindingKind::reference_default) {
                        const std::array<float,4> expected=role==1?std::array<float,4>{0,0,1,1}:
                            std::array<float,4>{role==4?1.f:0.f,0,0,1};
                        if(b.constant!=expected) throw Error("invalid_lit_binding","Reference default differs from its role value");
                    }
                }
                c.values[layer][role]=b.constant;
                c.modes[layer][role<4?0:1][role<4?role:0]=b.kind==LitBindingKind::texture?1u:0u;
            } catch(const Error& e) {throw Error(e.code(),e.what(),Json::Object{{"layer",layer},{"role",role_names[role]},{"cause",e.context()}});}
        }
    }
    const ScalarMaskInputs* masks[]={&t.blender_mask,&t.detail_mask};
    for(size_t k=0;k<2;++k) {
        try {
            const auto& mask=*masks[k]; const auto& p=mask.projection;
            if(static_cast<uint32_t>(p.purpose)!=k || static_cast<uint32_t>(p.kind)>2)
                throw Error("invalid_lit_binding","Unknown or swapped mask purpose/kind");
            range(p.linear_r,0,1,"mask.linear_r","malformed_input");
            if(p.kind==ScalarMaskKind::texture) {
                if(p.logical_path.empty() || !mask.texture) throw Error("invalid_lit_binding","Declared mask texture is missing");
                validate_mask_texture(*mask.texture,5+k);
            } else if(!p.logical_path.empty() || mask.texture || (p.kind==ScalarMaskKind::reference_one && p.linear_r!=1))
                throw Error("invalid_lit_binding","Mask constant/reference-one is not canonical");
            c.mask_modes[k]=p.kind==ScalarMaskKind::texture?1u:0u; c.mask_constants[k]=p.linear_r;
        } catch(const Error& e) {throw Error(e.code(),e.what(),Json::Object{{"mask_purpose",k==0?"blender":"global_detail"},{"cause",e.context()}});}
    }
    const auto& b=t.blender;
    range(b.position,0,1,"blender.position","malformed_input");
    range(b.effective_contrast_uniform,0,1,"blender.effective_contrast_uniform","malformed_input");
    range(b.mask_intensity,0,1,"blender.mask_intensity","malformed_input");
    if(static_cast<uint32_t>(b.vertex_channel)>3 || static_cast<uint32_t>(b.normal_mode)>1)
        throw Error("invalid_lit_binding","Unknown mask channel or normal blend mode");
    c.position_contrast={b.position,b.effective_contrast_uniform,b.mask_intensity,0};
    c.blend_channels0={b.channels.color,b.channels.metalness,b.channels.roughness,b.channels.normal};
    c.blend_controls={b.channels.occlusion,static_cast<uint32_t>(b.normal_mode),b.use_vertex_mask,b.use_detail_mask};
    c.mask_modes[2]=t.detail_enabled; c.mask_modes[3]=overlay;
    c.vertex_controls={static_cast<uint32_t>(b.vertex_channel),!streams.rgba8.empty(),!streams.uv2.empty(),0};
    for(size_t k=0;k<s.vertices.size();++k) {
        const auto& v=s.vertices[k]; const auto& f=in.frames[k];
        if(!finite(v.position) || !finite(v.uv) || (f.handedness!=-1 && f.handedness!=1))
            throw Error("malformed_input","Invalid two-layer vertex/frame");
        unit(f.normal,"source normal","malformed_input"); unit(f.tangent,"source tangent","malformed_input");
        shader_product_bound(c.normal,f.normal,false); shader_product_bound(draw.world,f.tangent,false);
        shader_product_bound(draw.world,v.position,true);
        const auto n=unit(linear(c.normal,f.normal),"world normal","malformed_input");
        const auto t0=linear(draw.world,f.tangent); const double nt=dot(n,t0),tt=dot(t0,t0);
        const Vec3 residual{float(t0.x-n.x*nt),float(t0.y-n.y*nt),float(t0.z-n.z*nt)};
        if(!finite(t0) || !finite(residual) || !std::isfinite(tt) || tt<1e-24 || dot(residual,residual)<=tt*1e-12)
            throw Error("malformed_input","Degenerate two-layer transformed tangent frame");
        if(!finite(transform_point(draw.world,v.position))) throw Error("malformed_input","Nonfinite transformed position");
    }
    for(auto bytes:{product(streams.rgba8.size(),4),product(streams.uv2.size(),8)}) {
        if(bytes>UINT32_MAX) throw Error("resource_limit","Two-layer stream exceeds UINT bytes");
        admitted.stream_upload_bytes=sum(admitted.stream_upload_bytes,bytes);
    }
    return admitted;
}
Admission admit_draws(std::span<const LitDrawView> draws,const LitRenderOptions& o,const LitAsset* legacy_asset) {
    // Defined lit order: settings -> target/work budgets -> typed asset/role
    // inputs -> upload limit -> fitted camera/matrices. No D3D call precedes it.
    validate_settings(o); Admission p;
    p.pixels=product(o.frame.width,o.frame.height);
    p.evaluations=product(product(product(2,align(o.frame.width,2)),align(o.frame.height,2)),o.studio.environment_samples);
    if(p.evaluations>o.limits.max_environment_evaluations)
        throw Error("resource_limit","Lit environment evaluation budget exceeded",Json::Object{
            {"evaluations",p.evaluations},{"samples",o.studio.environment_samples},{"limit",o.limits.max_environment_evaluations}});
    // GPU texel payload: G-buffer 16+16+8, depth 4, outputs 4+4*16.
    // Also count every staging target (rows conservatively rounded to 256) and
    // all five CPU arrays. This is not a driver VRAM/allocation-overhead claim.
    p.gpu_payload_bytes=product(p.pixels,112); p.cpu_bytes=product(p.pixels,68);
    for(size_t k=0;k<5;++k) {
        p.staging_rows[k]=align(product(o.frame.width,k==0?4:16),staging_row_alignment);
        p.staging_bytes=sum(p.staging_bytes,product(p.staging_rows[k],o.frame.height));
    }
    p.target_bytes=sum(sum(p.gpu_payload_bytes,p.staging_bytes),p.cpu_bytes);
    if(p.target_bytes>o.limits.max_target_readback_bytes) throw Error("resource_limit","Lit target/staging/CPU budget exceeded",
        Json::Object{{"bytes",p.target_bytes},{"limit",o.limits.max_target_readback_bytes}});
    if(legacy_asset) {
        if(!legacy_asset->base.unsupported_features.empty()) throw Error("unsupported_feature","Lit asset declares unsupported dependencies");
        if(legacy_asset->base.surfaces.empty() || legacy_asset->inputs.size()!=legacy_asset->base.surfaces.size())
            throw Error("malformed_input","Lit inputs must match nonempty surfaces one-to-one");
        if(legacy_asset->base.surfaces.size()>preview_surface_budget) throw Error("resource_limit","Lit surface budget is 4096");
    }
    if(draws.empty()) throw Error("malformed_input","Lit draw views must be nonempty");
    if(draws.size()>preview_surface_budget) throw Error("resource_limit","Lit draw budget is 4096");
    add_upload(p.upload,sizeof(GeometryConstants)+sizeof(LightingConstants),o.limits);
    for(size_t i=0;i<draws.size();++i) {
        try {
        const auto& draw=draws[i];
        if(!draw.surface || !draw.inputs) throw Error("malformed_input","Lit draw view has a null borrowed pointer");
        const auto& s=*draw.surface; const auto& in=*draw.inputs; const auto& m=s.material;
        lit_assembly::validate_surface_input_arm(in);
        if(s.vertices.empty() || s.indices.empty() || s.indices.size()%3 || in.frames.size()!=s.vertices.size())
            throw Error("malformed_input","Lit vertices, triangles and shading-frame counts are inconsistent");
        for(const auto& [count,stride]:std::array<std::pair<size_t,size_t>,3>{{
            {s.vertices.size(),sizeof(Vertex)},{s.indices.size(),sizeof(uint32_t)},{in.frames.size(),sizeof(ShadingFrame)}}}) {
            const auto size=product(count,stride);
            if(size>UINT32_MAX) throw Error("resource_limit","Lit geometry buffer exceeds UINT bytes");
            add_upload(p.upload,size,o.limits);
            p.geometry_payload=sum(p.geometry_payload,size);
        }
        if(s.indices.size()>UINT32_MAX) throw Error("resource_limit","Lit index count exceeds UINT");
        for(auto index:s.indices) if(index>=s.vertices.size()) throw Error("malformed_input","Lit index out of bounds");
        if(in.two_layer) {
            auto admitted=admit_two_layer(draw,o);
            if(p.two_layer_draws++==0) add_upload(p.upload,sizeof(TwoLayerGeometryConstants),o.limits);
            add_upload(p.upload,admitted.stream_upload_bytes,o.limits);
            p.geometry_payload=sum(p.geometry_payload,admitted.stream_upload_bytes);
            const auto& t=*in.two_layer;
            auto add_texture=[&](const std::shared_ptr<const DdsTexture>& texture,size_t purpose) {
                if(!texture) return;
                const auto bytes=purpose<5?validate_role_texture(*texture,purpose):validate_mask_texture(*texture,purpose);
                if(p.textures.emplace(TextureKey{texture.get(),purpose},bytes).second) {
                    add_upload(p.upload,bytes,o.limits); p.texture_payload=sum(p.texture_payload,bytes);
                }
            };
            for(const auto& layer:t.layers) for(size_t role=0;role<5;++role) add_texture(layer.textures[role],role);
            add_texture(t.blender_mask.texture,5); add_texture(t.detail_mask.texture,6);
            p.triangles=sum(p.triangles,s.indices.size()/3);
            p.geometry.emplace_back(); p.two_layer_geometry.push_back(admitted.constants);
            continue;
        }
        if(m.root_template=="reference-opaque-two-layer-v1") throw Error("invalid_lit_binding","Two-layer raster requires its typed input arm");
        if(!finite(m.uv_scale) || !finite(m.uv_offset) || !std::isfinite(m.alpha)) throw Error("malformed_input","Nonfinite lit material state");
        if(m.alpha!=1 || m.alpha_blend || m.alpha_test) throw Error("unsupported_feature","Lit path requires opaque source state");
        if(!same_draw_state(m,in.material.base)) throw Error("malformed_input","Lit/base draw state disagrees");
        const auto& color=in.material.bindings[0]; kind_name(color.kind);
        if(color.kind==LitBindingKind::texture) {
            if(!s.diffuse || in.textures[0]!=s.diffuse)
                throw Error("malformed_input","Lit color texture must be the actual shared base diffuse");
        } else if(color.kind==LitBindingKind::authored_constant) {
            if(s.diffuse || in.textures[0] || !color.logical_path.empty() || !m.diffuse_logical.empty() ||
                !in.material.base.diffuse_logical.empty())
                throw Error("malformed_input","Authored color constant must have no DDS binding or diffuse path");
        } else throw Error("unsupported_feature","Lit color requires an actual DDS or an authored constant; no reference default");
        range(in.material.normal_strength,0,1,"material.normal_strength","malformed_input");
        const auto& color_transform=in.material.color_transform;
        if(static_cast<uint32_t>(color_transform.operation)>static_cast<uint32_t>(LitColorOperation::lerp))
            throw Error("malformed_input","Unknown typed lit color operation");
        for(float value:color_transform.linear_tint) range(value,0,1,"linear_tint","malformed_input");
        GeometryConstants c{}; c.world=draw.world; c.normal=normal_matrix(draw.world);
        c.uv={m.uv_scale.x,m.uv_scale.y,m.uv_offset.x,m.uv_offset.y};
        c.parameters={o.overrides.normal_strength.value_or(in.material.normal_strength),m.two_sided?1.f:0.f,
            static_cast<float>(color_transform.operation),0};
        c.linear_tint=color_transform.linear_tint; // Already linear; no packing, polynomial or IEC decode in the renderer.
        for(size_t k=0;k<s.vertices.size();++k) {
            const auto& v=s.vertices[k]; const auto& f=in.frames[k];
            if(!finite(v.position) || !finite(v.uv)) throw Error("malformed_input","Nonfinite lit position/UV");
            if(f.handedness!=-1 && f.handedness!=1) throw Error("malformed_input","Lit handedness must be -1 or +1");
            unit(f.normal,"source normal","malformed_input"); unit(f.tangent,"source tangent","malformed_input");
            shader_product_bound(c.normal,f.normal,false); shader_product_bound(draw.world,f.tangent,false);
            shader_product_bound(draw.world,v.position,true);
            const auto n=unit(linear(c.normal,f.normal),"world normal","malformed_input");
            const auto t=linear(draw.world,f.tangent); const double nt=dot(n,t),tt=dot(t,t);
            const Vec3 residual{float(t.x-n.x*nt),float(t.y-n.y*nt),float(t.z-n.z*nt)};
            if(!finite(t) || !finite(residual) || !std::isfinite(tt) || tt<1e-24 || dot(residual,residual)<=tt*1e-12)
                throw Error("malformed_input","Lit transformed tangent frame is degenerate");
            const auto world=transform_point(draw.world,v.position);
            const auto u=v.uv.x*m.uv_scale.x+m.uv_offset.x,w=v.uv.y*m.uv_scale.y+m.uv_offset.y;
            if(!finite(world) || !std::isfinite(u) || !std::isfinite(w)) throw Error("malformed_input","Lit transformed position/UV is not finite");
        }
        const std::optional<float> override_values[]={std::nullopt,std::nullopt,o.overrides.roughness,o.overrides.metalness,o.overrides.occlusion};
        for(size_t role=0;role<5;++role) {
            const auto& binding=in.material.bindings[role]; kind_name(binding.kind);
            for(float x:binding.constant) if(!std::isfinite(x)) throw Error("malformed_input","Nonfinite typed lit constant");
            if(binding.kind==LitBindingKind::texture) {
                if(binding.logical_path.empty() || !in.textures[role]) throw Error("malformed_input","Texture role lacks path or actual storage");
                const auto bytes=validate_role_texture(*in.textures[role],role);
                if(!override_values[role]) {
                    const TextureKey key{in.textures[role].get(),role};
                    if(p.textures.emplace(key,bytes).second) {
                        add_upload(p.upload,bytes,o.limits); p.texture_payload=sum(p.texture_payload,bytes);
                    }
                }
            } else {
                if(in.textures[role] || !binding.logical_path.empty()) throw Error("malformed_input","Constant role must not have a fake texture or file path");
                if(role==0) for(float value:binding.constant) range(value,0,1,"authored color RGBA","malformed_input");
                else if(role==1) for(size_t k=0;k<3;++k) range(binding.constant[k],-1,1,"constant normal","malformed_input");
                else range(binding.constant[0],0,1,"scalar constant","malformed_input");
            }
            c.values[role]=binding.constant;
            const uint32_t sample=binding.kind==LitBindingKind::texture && !override_values[role];
            if(role<4) c.modes0[role]=sample; else c.modes1[0]=sample;
            if(override_values[role]) c.values[role][0]=*override_values[role];
        }
        p.triangles=sum(p.triangles,s.indices.size()/3); p.geometry.push_back(c); p.two_layer_geometry.emplace_back();
        } catch(const Error& error) {if(legacy_asset) throw; draw_error(error,i);}
    }
    p.framing=camera_points(o.frame,[&](const auto& point) {
        for(const auto& draw:draws) for(const auto& v:draw.surface->vertices) point(draw.world,v);
    });
    for(size_t i=0;i<p.geometry.size();++i) {
        try {
            p.geometry[i].clip=multiply(p.framing.clip,draws[i].world);
            for(const auto& v:draws[i].surface->vertices) shader_product_bound(p.geometry[i].clip,v.position,true);
            if(draws[i].inputs->two_layer) p.two_layer_geometry[i].clip=p.geometry[i].clip;
        } catch(const Error& error) {if(legacy_asset) throw; draw_error(error,i);}
    }
    return p;
}
ComPtr<ID3DBlob> compile_lit(const char* source,size_t size,const char* entry,const char* profile) {
    ComPtr<ID3DBlob> code,diagnostic;
    const auto hr=D3DCompile(source,size,"bgs-scene-reference-studio-v1",nullptr,nullptr,entry,profile,
        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_IEEE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&diagnostic);
    if(FAILED(hr)) {
        const std::string text=diagnostic?std::string(static_cast<const char*>(diagnostic->GetBufferPointer()),diagnostic->GetBufferSize()):std::string{};
        throw Error("renderer_error","Lit shader compilation failed; no shader fallback",Json::Object{{"entry",entry},{"hresult",uint32_t(hr)},{"diagnostic",text}});
    }
    return code;
}
struct Target {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11ShaderResourceView> srv;
};
Target target(ID3D11Device* device,const LitRenderOptions& o,DXGI_FORMAT format,bool sampleable) {
    D3D11_TEXTURE2D_DESC d{}; d.Width=o.frame.width; d.Height=o.frame.height; d.MipLevels=1; d.ArraySize=1;
    d.SampleDesc.Count=1; d.Format=format; d.Usage=D3D11_USAGE_DEFAULT;
    d.BindFlags=D3D11_BIND_RENDER_TARGET|(sampleable?D3D11_BIND_SHADER_RESOURCE:0);
    Target t; check(device->CreateTexture2D(&d,nullptr,&t.texture),"Create lit offscreen target");
    check(device->CreateRenderTargetView(t.texture.Get(),nullptr,&t.rtv),"Create lit RTV");
    if(sampleable) check(device->CreateShaderResourceView(t.texture.Get(),nullptr,&t.srv),"Create G-buffer SRV");
    return t;
}
ComPtr<ID3D11ShaderResourceView> upload_texture(ID3D11Device* device,const DdsTexture& t,size_t role) {
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    for(const auto& m:t.mips) data.push_back({t.file->bytes.data()+m.offset,m.row_pitch,0});
    D3D11_TEXTURE2D_DESC d{}; d.Width=t.width; d.Height=t.height; d.MipLevels=static_cast<UINT>(t.mips.size()); d.ArraySize=1;
    d.SampleDesc.Count=1; d.Format=resource_format(t.format,role); d.Usage=D3D11_USAGE_IMMUTABLE; d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> texture; check(device->CreateTexture2D(&d,data.data(),&texture),"Upload real lit role DDS mip bytes");
    ComPtr<ID3D11ShaderResourceView> srv; check(device->CreateShaderResourceView(texture.Get(),nullptr,&srv),"Create actual role SRV"); return srv;
}
ComPtr<ID3D11Buffer> constant_buffer(ID3D11Device* device,UINT size) {
    D3D11_BUFFER_DESC d{}; d.ByteWidth=size; d.Usage=D3D11_USAGE_DEFAULT; d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> result; check(device->CreateBuffer(&d,nullptr,&result),"Create lit constant buffer"); return result;
}
struct ClearContext {
    ID3D11DeviceContext* context;
    ~ClearContext(){context->ClearState();context->Flush();}
};
void read_target(ID3D11Device* device,ID3D11DeviceContext* context,ID3D11Texture2D* source,
    void* output,size_t pixel_bytes,uint64_t charged_row,std::vector<uint64_t>& actual_rows) {
    D3D11_TEXTURE2D_DESC d{}; source->GetDesc(&d); d.Usage=D3D11_USAGE_STAGING; d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging; check(device->CreateTexture2D(&d,nullptr,&staging),"Create lit CPU staging target");
    context->CopyResource(staging.Get(),source);
    D3D11_MAPPED_SUBRESOURCE mapped{}; check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Map lit raw readback");
    struct Unmap {ID3D11DeviceContext* c; ID3D11Texture2D* t; ~Unmap(){c->Unmap(t,0);}} unmap{context,staging.Get()};
    const size_t row=size_t(d.Width)*pixel_bytes;
    if(mapped.RowPitch<row || mapped.RowPitch>charged_row)
        throw Error("resource_limit","Lit mapped staging row exceeds admitted conservative row size");
    actual_rows.push_back(mapped.RowPitch);
    for(uint32_t y=0;y<d.Height;++y)
        std::memcpy(static_cast<uint8_t*>(output)+size_t(y)*row,static_cast<const uint8_t*>(mapped.pData)+size_t(y)*mapped.RowPitch,row);
}
Json role_receipt(const LitSurfaceInputs& in,const GeometryConstants& c,const LitRenderOptions& options) {
    Json roles=Json::array();
    for(size_t role=0;role<5;++role) {
        const auto& b=in.material.bindings[role]; const auto* t=in.textures[role].get();
        const bool samples=role<4?c.modes0[role]!=0:c.modes1[0]!=0;
        const bool overridden=(role==2 && options.overrides.roughness.has_value()) ||
            (role==3 && options.overrides.metalness.has_value()) || (role==4 && options.overrides.occlusion.has_value());
        Json value=Json::array(); for(float x:c.values[role]) value.push_back(x);
        Json raw=Json::array(); for(float x:b.constant) raw.push_back(x);
        Json entry=Json::Object{{"role",role_names[role]},{"binding_kind",kind_name(b.kind)},
            {"logical_path",b.logical_path},{"sampled_real_srv",samples},{"raw_constant_shader_domain",raw},
            {"effective_constant_shader_domain",samples?Json():value},
            {"effective_source",overridden?"diagnostic_override":kind_name(b.kind)},
            {"binding_evidence",b.evidence},{"fake_file_or_white_srv",false}};
        if(t) {
            Json mips=Json::array(); for(const auto& mip:t->mips) mips.push_back(Json::Object{
                {"width",mip.width},{"height",mip.height},{"offset",mip.offset},{"row_pitch",mip.row_pitch},{"size_bytes",mip.size_bytes}});
            entry["dxgi_role_format"]=static_cast<uint32_t>(role_format(t->format,role));
            entry["header_srgb_tagged"]=t->srgb_tagged; entry["source_sha256"]=t->file->source.sha256;
            entry["source_bytes"]=t->file->bytes.size(); entry["mips"]=std::move(mips);
        }
        roles.push_back(std::move(entry));
    }
    return roles;
}
template<class T,size_t N> Json array_json(const std::array<T,N>& values) {
    Json result=Json::array(); for(const auto value:values) result.push_back(value); return result;
}
std::string shader_hash(const char* source,size_t bytes) {
    return sha256(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(source),bytes));
}
void verify_two_layer_layout(ID3DBlob* code) {
    ComPtr<ID3D11ShaderReflection> reflection;
    check(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),__uuidof(ID3D11ShaderReflection),
        reinterpret_cast<void**>(reflection.GetAddressOf())),"Reflect two-layer constants");
    auto* cb=reflection->GetConstantBufferByName("TwoLayerGeometry");
    D3D11_SHADER_BUFFER_DESC description{}; check(cb->GetDesc(&description),"Read two-layer reflected CB");
    if(description.Size!=sizeof(TwoLayerGeometryConstants)) throw Error("renderer_error","Two-layer reflected CB size mismatch");
    struct Field {const char* name; UINT offset,size;};
    const Field fields[]={
        {"local_to_clip",0,64},{"local_to_world",64,64},{"normal_to_world",128,64},
        {"uv_transform",192,64},{"layer_values",256,160},{"layer_modes",416,64},
        {"layer_tint",480,32},{"layer_parameters",512,32},{"uv_select_address",544,64},
        {"position_contrast",608,16},{"blend_channels0",624,16},{"blend_controls",640,16},
        {"mask_modes",656,16},{"mask_constants",672,16},{"vertex_controls",688,16}};
    for(const auto& f:fields) {
        D3D11_SHADER_VARIABLE_DESC v{}; check(cb->GetVariableByName(f.name)->GetDesc(&v),"Read two-layer reflected field");
        if(v.StartOffset!=f.offset || v.Size!=f.size) throw Error("renderer_error","Two-layer reflected field mismatch",
            Json::Object{{"field",f.name},{"offset",v.StartOffset},{"size",v.Size}});
    }
}
ComPtr<ID3D11SamplerState> two_layer_sampler(ID3D11Device* device,PbrAddressMode address) {
    D3D11_SAMPLER_DESC d{}; d.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    d.AddressU=d.AddressV=address==PbrAddressMode::wrap?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
    d.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP; d.ComparisonFunc=D3D11_COMPARISON_NEVER;
    d.MinLOD=0; d.MaxLOD=D3D11_FLOAT32_MAX;
    ComPtr<ID3D11SamplerState> result; check(device->CreateSamplerState(&d,&result),"Create independent two-layer sampler"); return result;
}
Json two_layer_receipt(const Surface& s,const LitSurfaceInputs& in,const TwoLayerGeometryConstants& c,const LitRenderOptions& o) {
    const auto& t=*in.two_layer;
    Json layers=Json::array(),masks=Json::array(),uvs=Json::array(),values=Json::array(),modes=Json::array(),tints=Json::array(),parameters=Json::array(),selects=Json::array();
    auto texture_receipt=[](const DdsTexture& texture,size_t purpose) {
        Json mips=Json::array(); for(const auto& mip:texture.mips) mips.push_back(Json::Object{
            {"width",mip.width},{"height",mip.height},{"offset",mip.offset},{"row_pitch",mip.row_pitch},{"size_bytes",mip.size_bytes}});
        return Json(Json::Object{{"dxgi_format",uint32_t(resource_format(texture.format,purpose))},
            {"source_sha256",texture.file->source.sha256},{"source_bytes",texture.file->bytes.size()},
            {"header_srgb_tagged",texture.srgb_tagged},{"mips",std::move(mips)}});
    };
    auto uv_receipt=[](const PbrUvProjection& v) {return Json(Json::Object{{"source_channel",v.source_channel},
        {"coordinates",uint32_t(v.coordinates)},{"address",uint32_t(v.address)},
        {"scale",Json::Array{v.scale.x,v.scale.y}},{"offset",Json::Array{v.offset.x,v.offset.y}},{"evidence",v.evidence}});};
    for(size_t l=0;l<2;++l) {
        const auto& layer=t.layers[l]; const auto& p=layer.projection;
        Json roles=Json::array(),layer_values=Json::array(),layer_modes=Json::array();
        for(size_t r=0;r<5;++r) {
            const auto& b=p.bindings[r];
            Json entry=Json::Object{{"role",role_names[r]},{"binding_kind",kind_name(b.kind)},
                {"logical_path",b.logical_path},{"constant_shader_domain",array_json(b.constant)},
                {"sampled_real_srv",b.kind==LitBindingKind::texture},{"binding_evidence",b.evidence}};
            if(layer.textures[r]) entry["texture"]=texture_receipt(*layer.textures[r],r);
            roles.push_back(std::move(entry)); layer_values.push_back(array_json(c.values[l][r]));
        }
        for(const auto& v:c.modes[l]) layer_modes.push_back(array_json(v));
        layers.push_back(Json::Object{{"layer",l},{"roles",std::move(roles)},{"uv",uv_receipt(p.uv)},
            {"normal_strength",p.normal_strength},{"color_operation",uint32_t(p.color_transform.operation)},
            {"linear_tint",array_json(p.color_transform.linear_tint)},
            {"color_transform_evidence",p.color_transform.evidence},{"evidence",p.evidence}});
        values.push_back(std::move(layer_values)); modes.push_back(std::move(layer_modes));
        tints.push_back(array_json(c.tint[l])); parameters.push_back(array_json(c.layer_parameters[l]));
    }
    const ScalarMaskInputs* mask_inputs[]={&t.blender_mask,&t.detail_mask};
    for(size_t i=0;i<2;++i) {
        const auto& mask=*mask_inputs[i]; const auto& p=mask.projection;
        Json entry=Json::Object{{"purpose",i==0?"blender":"global_detail"},{"kind",uint32_t(p.kind)},
            {"logical_path",p.logical_path},{"linear_r",p.linear_r},{"uv",uv_receipt(p.uv)},
            {"bound_real_srv",bool(mask.texture)},{"evidence",p.evidence}};
        if(mask.texture) entry["texture"]=texture_receipt(*mask.texture,5+i);
        masks.push_back(std::move(entry));
    }
    for(const auto& v:c.uv) uvs.push_back(array_json(v));
    for(const auto& v:c.uv_select_address) selects.push_back(array_json(v));
    const auto& streams=*in.surface_streams;
    const auto rgba_bytes=product(streams.rgba8.size(),4),uv2_bytes=product(streams.uv2.size(),8);
    const auto rgba_hash=sha256(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(streams.rgba8.data()),static_cast<size_t>(rgba_bytes)));
    const auto uv2_hash=sha256(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(streams.uv2.data()),static_cast<size_t>(uv2_bytes)));
    return Json::Object{{"name",s.name},{"block_index",s.block_index},{"vertices",s.vertices.size()},{"indices",s.indices.size()},
        {"geometry_variant","reference-opaque-two-layer-v1"},{"world_matrix",matrix_json(c.world)},
        {"normal_inverse_transpose",matrix_json(c.normal)},{"local_to_clip_matrix",matrix_json(c.clip)},
        {"two_sided",s.material.two_sided},{"z_test",s.material.z_test},{"z_write",s.material.z_write},{"depth_compare","LESS_EQUAL"},
        {"two_layer",Json::Object{{"layers",std::move(layers)},{"masks",std::move(masks)},
            {"blender_evidence",t.blender.evidence},{"detail_enabled",t.detail_enabled},{"evidence",t.evidence}}},
        {"shape_colour_overlay",Json::Object{{"effective",c.mask_modes[3]!=0},
            {"source",o.two_layer_display?"explicit_typed_setting":"reference_display_default"}}},
        {"streams",Json::Object{{"rgba8_count",streams.rgba8.size()},{"rgba8_stride",4u},{"rgba8_upload_bytes",rgba_bytes},
            {"uv2_count",streams.uv2.size()},{"uv2_stride",8u},{"uv2_upload_bytes",uv2_bytes},
            {"rgba8_format","R8G8B8A8_UNORM"},{"uv2_format","R32G32_FLOAT"},
            {"rgba8_sha256",rgba_hash},{"uv2_sha256",uv2_hash}}},
        {"uploaded_geometry_constants",Json::Object{{"bytes",sizeof(c)},
            {"sha256",sha256(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(&c),sizeof(c)))},
            {"uv",std::move(uvs)},{"values",std::move(values)},{"modes",std::move(modes)},
            {"tint",std::move(tints)},{"layer_parameters",std::move(parameters)},{"uv_select_address",std::move(selects)},
            {"position_contrast",array_json(c.position_contrast)},{"blend_channels0",array_json(c.blend_channels0)},
            {"blend_controls",array_json(c.blend_controls)},{"mask_modes",array_json(c.mask_modes)},
            {"mask_constants",array_json(c.mask_constants)},{"vertex_controls",array_json(c.vertex_controls)}}},
        {"material_evidence",s.material.metadata},{"surface_evidence",s.metadata}};
}
} // namespace
TwoLayerAdmission admit_two_layer_draw(const LitDrawView& draw,const LitRenderOptions& o,size_t index) {
    try {return admit_two_layer(draw,o);} catch(const Error& e) {draw_error(e,index);}
}
} // namespace lit_detail

Json lit_settings_to_json(const LitRenderOptions& o) {
    using namespace lit_detail; validate_settings(o); const LitRenderOptions defaults;
    auto setting=[](Json raw,Json def,Json effective){const bool same=raw==def; return Json(Json::Object{
        {"raw",raw},{"default",def},{"effective",effective},{"source",same?"default":"caller_override"}});};
    auto scalar=[&](float raw,float def){return setting(Json(raw),Json(def),Json(raw));};
    auto optional=[](const std::optional<float>& x){return Json::Object{{"raw",x?Json(*x):Json()},
        {"default",Json()},{"source",x?"diagnostic_override":"material_binding"}};};
    const auto l=unit(o.studio.direction_to_light,"direction_to_light","invalid_arguments");
    const double yaw=std::remainder(double(o.studio.environment_yaw_degrees),360.);
    return Json::Object{{"mode","reference-studio-ggx-v1"},{"environment_identifier","studio-lobes-v1"},
        {"direction_to_light",setting(vec_json(o.studio.direction_to_light),vec_json(defaults.studio.direction_to_light),vec_json(l))},
        {"direct_radiance",setting(vec_json(o.studio.direct_radiance),vec_json(defaults.studio.direct_radiance),vec_json(o.studio.direct_radiance))},
        {"direct_strength",scalar(o.studio.direct_strength,defaults.studio.direct_strength)},
        {"environment_strength",scalar(o.studio.environment_strength,defaults.studio.environment_strength)},
        {"environment_yaw_degrees",setting(Json(o.studio.environment_yaw_degrees),Json(defaults.studio.environment_yaw_degrees),Json(yaw))},
        {"exposure_ev",scalar(o.studio.exposure_ev,defaults.studio.exposure_ev)},
        {"environment_samples",setting(Json(o.studio.environment_samples),Json(defaults.studio.environment_samples),Json(o.studio.environment_samples))},
        {"view",setting(Json(static_cast<uint32_t>(o.view)),Json(0u),Json(static_cast<uint32_t>(o.view)))},
        {"overrides",Json::Object{{"normal_strength",optional(o.overrides.normal_strength)},{"roughness",optional(o.overrides.roughness)},
            {"metalness",optional(o.overrides.metalness)},{"occlusion",optional(o.overrides.occlusion)}}},
        {"limits",Json::Object{
            {"max_upload_bytes",setting(Json(o.limits.max_upload_bytes),Json(defaults.limits.max_upload_bytes),Json(o.limits.max_upload_bytes))},
            {"max_target_readback_bytes",setting(Json(o.limits.max_target_readback_bytes),Json(defaults.limits.max_target_readback_bytes),Json(o.limits.max_target_readback_bytes))},
            {"max_environment_evaluations",setting(Json(o.limits.max_environment_evaluations),Json(defaults.limits.max_environment_evaluations),Json(o.limits.max_environment_evaluations))}}},
        {"admission_bounds",Json::Object{{"samples_min",1},{"samples_max",512},{"radiance_and_strength_max",maximum_radiance_or_strength},
            {"exposure_abs_max",maximum_absolute_ev},{"override_min",0},{"override_max",1},{"roughness_brdf_min",.045},{"roughness_brdf_max",.95}}},
        {"source_note","source denotes comparison with public constructor defaults; explicit-equal-default intent cannot be recovered from this value-only API"}};
}

namespace {
LitRenderResult render_lit_backend(std::span<const LitDrawView> draw_views,const LitRenderOptions& options,const LitAsset* legacy_asset,
    lit_detail::GeometryReadbackResult* geometry_readback=nullptr) {
    using namespace lit_detail;
    const auto admission=admit_draws(draw_views,options,legacy_asset); // ALL source/config/budget checks before device creation.
    // Extra copies exist ONLY on the private test seam and have their own
    // conservative staging+CPU budget. The product still returns four arrays.
    uint64_t test_readback_bytes=0;
    if(geometry_readback) {
        for(uint64_t bpp:{16u,16u,8u}) test_readback_bytes=sum(test_readback_bytes,
            sum(product(admission.pixels,bpp),product(align(product(options.frame.width,bpp),staging_row_alignment),options.frame.height)));
        if(sum(admission.target_bytes,test_readback_bytes)>options.limits.max_target_readback_bytes)
            throw Error("resource_limit","Private geometry readback exceeds target budget");
    }
    ErrorMode error_mode;
    ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context;
    constexpr D3D_FEATURE_LEVEL requested[]={D3D_FEATURE_LEVEL_11_0}; D3D_FEATURE_LEVEL level{};
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,requested,1,D3D11_SDK_VERSION,&device,&level,&context),"Create lit WARP device");
    ClearContext cleanup{context.Get()};
    ComPtr<IDXGIDevice> dxgi; check(device.As(&dxgi),"Query lit IDXGIDevice");
    ComPtr<IDXGIAdapter> adapter; check(dxgi->GetAdapter(&adapter),"Get lit WARP adapter");
    ComPtr<IDXGIAdapter1> adapter1; check(adapter.As(&adapter1),"Query lit IDXGIAdapter1");
    DXGI_ADAPTER_DESC1 description{}; check(adapter1->GetDesc1(&description),"Get lit adapter description");
    if(!(description.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) throw Error("renderer_error","Lit WARP is not software");
    std::array<Target,3> gbuffer={target(device.Get(),options,DXGI_FORMAT_R32G32B32A32_FLOAT,true),
        target(device.Get(),options,DXGI_FORMAT_R32G32B32A32_FLOAT,true),target(device.Get(),options,DXGI_FORMAT_R32G32_FLOAT,true)};
    std::array<Target,5> outputs;
    for(size_t k=0;k<5;++k) outputs[k]=target(device.Get(),options,k==0?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R32G32B32A32_FLOAT,false);
    D3D11_TEXTURE2D_DESC depth_description{}; depth_description.Width=options.frame.width; depth_description.Height=options.frame.height;
    depth_description.MipLevels=1; depth_description.ArraySize=1; depth_description.Format=DXGI_FORMAT_D32_FLOAT;
    depth_description.SampleDesc.Count=1; depth_description.Usage=D3D11_USAGE_DEFAULT; depth_description.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> depth; check(device->CreateTexture2D(&depth_description,nullptr,&depth),"Create lit depth target");
    ComPtr<ID3D11DepthStencilView> dsv; check(device->CreateDepthStencilView(depth.Get(),nullptr,&dsv),"Create lit DSV");
    const float zero[]={0,0,0,0},black[]={0,0,0,1};
    for(auto& t:gbuffer) context->ClearRenderTargetView(t.rtv.Get(),zero);
    for(size_t k=0;k<5;++k) context->ClearRenderTargetView(outputs[k].rtv.Get(),k==0?black:zero);
    context->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);
    D3D11_VIEWPORT viewport{0,0,float(options.frame.width),float(options.frame.height),0,1}; context->RSSetViewports(1,&viewport);
    const auto gv=compile_lit(geometry_shader,sizeof(geometry_shader)-1,"geometry_vs","vs_5_0");
    const auto gp=compile_lit(geometry_shader,sizeof(geometry_shader)-1,"geometry_ps","ps_5_0");
    const auto lv=compile_lit(lighting_shader,sizeof(lighting_shader)-1,"lighting_vs","vs_5_0");
    const auto lp=compile_lit(lighting_shader,sizeof(lighting_shader)-1,"lighting_ps","ps_5_0");
    ComPtr<ID3D11VertexShader> geometry_vs,lighting_vs; ComPtr<ID3D11PixelShader> geometry_ps,lighting_ps;
    check(device->CreateVertexShader(gv->GetBufferPointer(),gv->GetBufferSize(),nullptr,&geometry_vs),"Create lit geometry VS");
    check(device->CreatePixelShader(gp->GetBufferPointer(),gp->GetBufferSize(),nullptr,&geometry_ps),"Create lit geometry PS");
    check(device->CreateVertexShader(lv->GetBufferPointer(),lv->GetBufferSize(),nullptr,&lighting_vs),"Create fullscreen VS");
    check(device->CreatePixelShader(lp->GetBufferPointer(),lp->GetBufferSize(),nullptr,&lighting_ps),"Create fullscreen lighting PS");
    constexpr D3D11_INPUT_ELEMENT_DESC elements[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,1,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TANGENT",0,DXGI_FORMAT_R32G32B32_FLOAT,1,12,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",1,DXGI_FORMAT_R32_FLOAT,1,24,D3D11_INPUT_PER_VERTEX_DATA,0}};
    ComPtr<ID3D11InputLayout> layout; check(device->CreateInputLayout(elements,5,gv->GetBufferPointer(),gv->GetBufferSize(),&layout),"Create Vertex20 plus Frame28 layout");
    auto geometry_constants=constant_buffer(device.Get(),sizeof(GeometryConstants));
    auto lighting_constants=constant_buffer(device.Get(),sizeof(LightingConstants));
    ComPtr<ID3DBlob> tv,tp;
    ComPtr<ID3D11VertexShader> two_layer_vs; ComPtr<ID3D11PixelShader> two_layer_ps;
    ComPtr<ID3D11InputLayout> two_layer_layout; ComPtr<ID3D11Buffer> two_layer_constants;
    if(admission.two_layer_draws) {
        tv=compile_lit(two_layer_geometry_shader,sizeof(two_layer_geometry_shader)-1,"two_layer_vs","vs_5_0");
        tp=compile_lit(two_layer_geometry_shader,sizeof(two_layer_geometry_shader)-1,"two_layer_ps","ps_5_0");
        verify_two_layer_layout(tv.Get()); verify_two_layer_layout(tp.Get());
        check(device->CreateVertexShader(tv->GetBufferPointer(),tv->GetBufferSize(),nullptr,&two_layer_vs),"Create two-layer VS");
        check(device->CreatePixelShader(tp->GetBufferPointer(),tp->GetBufferSize(),nullptr,&two_layer_ps),"Create two-layer PS");
        const D3D11_INPUT_ELEMENT_DESC two_elements[]={elements[0],elements[1],elements[2],elements[3],elements[4],
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,2,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,3,0,D3D11_INPUT_PER_VERTEX_DATA,0}};
        check(device->CreateInputLayout(two_elements,7,tv->GetBufferPointer(),tv->GetBufferSize(),&two_layer_layout),"Create RGBA8 plus UV2 layout");
        two_layer_constants=constant_buffer(device.Get(),sizeof(TwoLayerGeometryConstants));
    }
    D3D11_BLEND_DESC blend_description{}; blend_description.IndependentBlendEnable=TRUE;
    for(auto& t:blend_description.RenderTarget) t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D11BlendState> blend; check(device->CreateBlendState(&blend_description,&blend),"Create lit opaque MRT state");
    context->OMSetBlendState(blend.Get(),nullptr,0xffffffff);
    ID3D11RenderTargetView* geometry_targets[]={gbuffer[0].rtv.Get(),gbuffer[1].rtv.Get(),gbuffer[2].rtv.Get()};
    context->OMSetRenderTargets(3,geometry_targets,dsv.Get());
    context->IASetInputLayout(layout.Get()); context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(geometry_vs.Get(),nullptr,0); context->PSSetShader(geometry_ps.Get(),nullptr,0);
    auto* gc=geometry_constants.Get(); context->VSSetConstantBuffers(0,1,&gc); context->PSSetConstantBuffers(0,1,&gc);
    std::map<TextureKey,ComPtr<ID3D11ShaderResourceView>> textures;
    for(const auto& [key,bytes]:admission.textures) {
        (void)bytes;
        try {textures.emplace(key,upload_texture(device.Get(),*key.first,key.second));}
        catch(const Error& error) {
            if(legacy_asset) throw;
            for(size_t index=0;index<draw_views.size();++index) {
                const auto& in=*draw_views[index].inputs;
                if(in.two_layer) {
                    const auto& t=*in.two_layer;
                    if(key.second<5) {
                        for(const auto& layer:t.layers) if(layer.textures[key.second].get()==key.first) draw_error(error,index);
                    } else if((key.second==5?t.blender_mask.texture:t.detail_mask.texture).get()==key.first) draw_error(error,index);
                } else if(key.second<5 && in.textures[key.second].get()==key.first) draw_error(error,index);
            }
            throw; // An admitted texture must have a borrowing draw; no invented ordinal.
        }
    }
    Json draws=Json::array();
    for(size_t index=0;index<draw_views.size();++index) {
        try {
        const auto& s=*draw_views[index].surface; const auto& in=*draw_views[index].inputs; const auto& c=admission.geometry[index]; const auto& m=s.material;
        // Full mixed-path reset, including slots not consumed by the old shader.
        // Pure legacy calls do not execute it or compile the extra shader.
        if(admission.two_layer_draws) {
            ID3D11ShaderResourceView* clear_srvs[12]{}; context->PSSetShaderResources(0,12,clear_srvs);
            ID3D11SamplerState* clear_samplers[4]{}; context->PSSetSamplers(0,4,clear_samplers);
            ID3D11Buffer* clear_vbs[4]{}; UINT clear_values[4]{};
            context->IASetVertexBuffers(0,4,clear_vbs,clear_values,clear_values);
            context->IASetInputLayout(in.two_layer?two_layer_layout.Get():layout.Get());
            context->VSSetShader(in.two_layer?two_layer_vs.Get():geometry_vs.Get(),nullptr,0);
            context->PSSetShader(in.two_layer?two_layer_ps.Get():geometry_ps.Get(),nullptr,0);
            auto* cb=in.two_layer?two_layer_constants.Get():geometry_constants.Get();
            context->VSSetConstantBuffers(0,1,&cb); context->PSSetConstantBuffers(0,1,&cb);
        }
        auto vertices=buffer(device.Get(),s.vertices.data(),static_cast<UINT>(s.vertices.size()*sizeof(Vertex)),D3D11_BIND_VERTEX_BUFFER);
        auto frames=buffer(device.Get(),in.frames.data(),static_cast<UINT>(in.frames.size()*sizeof(ShadingFrame)),D3D11_BIND_VERTEX_BUFFER);
        auto indices=buffer(device.Get(),s.indices.data(),static_cast<UINT>(s.indices.size()*sizeof(uint32_t)),D3D11_BIND_INDEX_BUFFER);
        ID3D11Buffer* vbs[]={vertices.Get(),frames.Get()}; UINT strides[]={sizeof(Vertex),sizeof(ShadingFrame)},offsets[]={0,0};
        context->IASetVertexBuffers(0,2,vbs,strides,offsets); context->IASetIndexBuffer(indices.Get(),DXGI_FORMAT_R32_UINT,0);
        ComPtr<ID3D11Buffer> colours,uv2;
        std::array<ComPtr<ID3D11SamplerState>,4> layer_samplers;
        if(in.two_layer) {
            const auto& t=*in.two_layer; const auto& streams=*in.surface_streams;
            if(!streams.rgba8.empty()) colours=buffer(device.Get(),streams.rgba8.data(),static_cast<UINT>(streams.rgba8.size()*4),D3D11_BIND_VERTEX_BUFFER);
            if(!streams.uv2.empty()) uv2=buffer(device.Get(),streams.uv2.data(),static_cast<UINT>(streams.uv2.size()*8),D3D11_BIND_VERTEX_BUFFER);
            ID3D11Buffer* extra[]={colours.Get(),uv2.Get()}; UINT extra_strides[]={4,8},extra_offsets[]={0,0};
            context->IASetVertexBuffers(2,2,extra,extra_strides,extra_offsets);
            ID3D11ShaderResourceView* srvs[12]{};
            for(size_t l=0;l<2;++l) for(size_t r=0;r<5;++r)
                if(t.layers[l].textures[r]) srvs[l*5+r]=textures.at({t.layers[l].textures[r].get(),r}).Get();
            if(t.blender_mask.texture) srvs[10]=textures.at({t.blender_mask.texture.get(),5}).Get();
            if(t.detail_mask.texture) srvs[11]=textures.at({t.detail_mask.texture.get(),6}).Get();
            context->PSSetShaderResources(0,12,srvs);
            const PbrAddressMode addresses[]={t.layers[0].projection.uv.address,t.layers[1].projection.uv.address,
                t.blender_mask.projection.uv.address,t.detail_mask.projection.uv.address};
            ID3D11SamplerState* samplers[4]{};
            for(size_t k=0;k<4;++k) {layer_samplers[k]=two_layer_sampler(device.Get(),addresses[k]); samplers[k]=layer_samplers[k].Get();}
            context->PSSetSamplers(0,4,samplers);
        } else {
        ID3D11ShaderResourceView* srvs[5]{};
        for(size_t role=0;role<5;++role) if(role<4?c.modes0[role]!=0:c.modes1[0]!=0)
            srvs[role]=textures.at({in.textures[role].get(),role}).Get();
        context->PSSetShaderResources(0,5,srvs);
        D3D11_SAMPLER_DESC sampler_description{}; sampler_description.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sampler_description.AddressU=m.wrap_u?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.AddressV=m.wrap_v?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
        sampler_description.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP; sampler_description.ComparisonFunc=D3D11_COMPARISON_NEVER;
        sampler_description.MinLOD=0; sampler_description.MaxLOD=D3D11_FLOAT32_MAX;
        ComPtr<ID3D11SamplerState> sampler; check(device->CreateSamplerState(&sampler_description,&sampler),"Create lit material sampler");
        auto* ss=sampler.Get(); context->PSSetSamplers(0,1,&ss);
        }
        D3D11_RASTERIZER_DESC raster_description{}; raster_description.FillMode=D3D11_FILL_SOLID;
        raster_description.CullMode=m.two_sided?D3D11_CULL_NONE:D3D11_CULL_BACK;
        raster_description.FrontCounterClockwise=TRUE; raster_description.DepthClipEnable=TRUE;
        ComPtr<ID3D11RasterizerState> raster; check(device->CreateRasterizerState(&raster_description,&raster),"Create lit geometry raster state"); context->RSSetState(raster.Get());
        D3D11_DEPTH_STENCIL_DESC depth_state_description{}; depth_state_description.DepthEnable=m.z_test;
        depth_state_description.DepthWriteMask=m.z_write?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO;
        depth_state_description.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
        ComPtr<ID3D11DepthStencilState> depth_state; check(device->CreateDepthStencilState(&depth_state_description,&depth_state),"Create lit source depth state");
        context->OMSetDepthStencilState(depth_state.Get(),0);
        if(in.two_layer) context->UpdateSubresource(two_layer_constants.Get(),0,nullptr,&admission.two_layer_geometry[index],0,0);
        else context->UpdateSubresource(geometry_constants.Get(),0,nullptr,&c,0,0);
        context->DrawIndexed(static_cast<UINT>(s.indices.size()),0,0);
        if(in.two_layer) {
            draws.push_back(two_layer_receipt(s,in,admission.two_layer_geometry[index],options));
            continue;
        }
        draws.push_back(Json::Object{{"name",s.name},{"block_index",s.block_index},{"indices",s.indices.size()},{"vertices",s.vertices.size()},
            {"world_matrix",matrix_json(c.world)},{"normal_inverse_transpose",matrix_json(c.normal)},{"local_to_clip_matrix",matrix_json(c.clip)},
            {"two_sided",m.two_sided},{"z_test",m.z_test},{"z_write",m.z_write},{"depth_compare","LESS_EQUAL"},
            {"indices_flipped",false},{"normal_strength_effective",c.parameters[0]},
            {"normal_strength_material",in.material.normal_strength},{"normal_strength_source",options.overrides.normal_strength?"diagnostic_override":"material"},
            {"uploaded_geometry_constants",Json::Object{{"uv_scale_offset",array_json(c.uv)},{"parameters",array_json(c.parameters)},
                {"role_modes0",array_json(c.modes0)},{"role_modes1",array_json(c.modes1)},{"linear_tint",array_json(c.linear_tint)}}},
            {"color_transform",Json::Object{{"operation",static_cast<uint32_t>(in.material.color_transform.operation)},
                {"linear_tint",array_json(c.linear_tint)},{"alpha_use","lerp weight, not opacity"},
                {"color_domain","typed constants/tint already linear; real DDS retains hardware sRGB sampling"},
                {"evidence",in.material.color_transform.evidence}}},
            {"roles",role_receipt(in,c,options)},{"material_evidence",in.material.evidence},{"surface_evidence",s.metadata}});
        } catch(const Error& error) {if(legacy_asset) throw; draw_error(error,index);}
    }
    // Explicit RTV/SRV handoff. The integrals never run in the geometry pass.
    ID3D11ShaderResourceView* null_srvs[5]{}; context->PSSetShaderResources(0,5,null_srvs);
    if(admission.two_layer_draws) {
        ID3D11ShaderResourceView* clear_srvs[12]{}; context->PSSetShaderResources(0,12,clear_srvs);
        ID3D11SamplerState* clear_samplers[4]{}; context->PSSetSamplers(0,4,clear_samplers);
        ID3D11Buffer* clear_vbs[4]{}; UINT zeros4[4]{}; context->IASetVertexBuffers(0,4,clear_vbs,zeros4,zeros4);
    }
    context->OMSetRenderTargets(0,nullptr,nullptr);
    if(geometry_readback) {
        geometry_readback->base_metal.resize(static_cast<size_t>(product(admission.pixels,4)));
        geometry_readback->normal_rough.resize(static_cast<size_t>(product(admission.pixels,4)));
        geometry_readback->ao_coverage.resize(static_cast<size_t>(product(admission.pixels,2)));
        const std::array<std::vector<float>*,3> arrays={&geometry_readback->base_metal,&geometry_readback->normal_rough,&geometry_readback->ao_coverage};
        std::vector<uint64_t> rows;
        for(size_t k=0;k<3;++k) {
            const size_t bpp=k==2?8:16;
            read_target(device.Get(),context.Get(),gbuffer[k].texture.Get(),arrays[k]->data(),bpp,
                align(product(options.frame.width,bpp),staging_row_alignment),rows);
        }
    }
    ID3D11RenderTargetView* lighting_targets[5]{}; for(size_t k=0;k<5;++k) lighting_targets[k]=outputs[k].rtv.Get();
    context->OMSetRenderTargets(5,lighting_targets,nullptr);
    ID3D11ShaderResourceView* g_srvs[]={gbuffer[0].srv.Get(),gbuffer[1].srv.Get(),gbuffer[2].srv.Get()}; context->PSSetShaderResources(0,3,g_srvs);
    D3D11_DEPTH_STENCIL_DESC no_depth{}; no_depth.DepthEnable=FALSE; no_depth.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO; no_depth.DepthFunc=D3D11_COMPARISON_ALWAYS;
    ComPtr<ID3D11DepthStencilState> lighting_depth; check(device->CreateDepthStencilState(&no_depth,&lighting_depth),"Disable lighting depth"); context->OMSetDepthStencilState(lighting_depth.Get(),0);
    D3D11_RASTERIZER_DESC fullscreen_raster{}; fullscreen_raster.FillMode=D3D11_FILL_SOLID; fullscreen_raster.CullMode=D3D11_CULL_NONE; fullscreen_raster.DepthClipEnable=TRUE;
    ComPtr<ID3D11RasterizerState> lighting_raster; check(device->CreateRasterizerState(&fullscreen_raster,&lighting_raster),"Create fullscreen single-sample raster state"); context->RSSetState(lighting_raster.Get());
    context->IASetInputLayout(nullptr); ID3D11Buffer* null_vbs[2]{}; UINT zeros[2]{}; context->IASetVertexBuffers(0,2,null_vbs,zeros,zeros);
    context->IASetIndexBuffer(nullptr,DXGI_FORMAT_R32_UINT,0); context->VSSetShader(lighting_vs.Get(),nullptr,0); context->PSSetShader(lighting_ps.Get(),nullptr,0);
    const auto view=unit({-admission.framing.forward.x,-admission.framing.forward.y,-admission.framing.forward.z},"orthographic view","invalid_arguments");
    const auto light=unit(options.studio.direction_to_light,"light direction","invalid_arguments");
    const double yaw=std::remainder(double(options.studio.environment_yaw_degrees),360.)*std::numbers::pi/180.;
    LightingConstants lc{{view.x,view.y,view.z,0},{light.x,light.y,light.z,0},
        {options.studio.direct_radiance.x,options.studio.direct_radiance.y,options.studio.direct_radiance.z,options.studio.direct_strength},
        {options.studio.environment_strength,float(std::cos(yaw)),float(std::sin(yaw)),float(std::exp2(double(options.studio.exposure_ev)))},
        {options.studio.environment_samples,static_cast<uint32_t>(options.view),0,0}};
    context->UpdateSubresource(lighting_constants.Get(),0,nullptr,&lc,0,0); auto* light_cb=lighting_constants.Get();
    context->PSSetConstantBuffers(0,1,&light_cb);
    D3D11_QUERY_DESC query_description{D3D11_QUERY_PIPELINE_STATISTICS,0}; ComPtr<ID3D11Query> query;
    check(device->CreateQuery(&query_description,&query),"Create fullscreen pipeline statistics query");
    context->Begin(query.Get());
    context->Draw(3,0); // Exactly ONE lighting draw, outside every surface loop.
    context->End(query.Get()); context->PSSetShaderResources(0,5,null_srvs); context->OMSetRenderTargets(0,nullptr,nullptr);
    LitRenderResult result; result.display.width=options.frame.width; result.display.height=options.frame.height;
    result.display.rgba.resize(static_cast<size_t>(product(admission.pixels,4)));
    const auto floats=static_cast<size_t>(product(admission.pixels,4));
    result.linear_hdr.resize(floats); result.normal_roughness.resize(floats); result.diffuse.resize(floats); result.specular.resize(floats);
    std::vector<uint64_t> actual_rows;
    read_target(device.Get(),context.Get(),outputs[0].texture.Get(),result.display.rgba.data(),4,admission.staging_rows[0],actual_rows);
    const std::array<std::vector<float>*,4> data={&result.linear_hdr,&result.normal_roughness,&result.diffuse,&result.specular};
    for(size_t k=0;k<4;++k) {
        read_target(device.Get(),context.Get(),outputs[k+1].texture.Get(),data[k]->data(),16,admission.staging_rows[k+1],actual_rows);
        if(!admission.two_layer_draws) for(float x:*data[k]) if(!std::isfinite(x)) throw Error("renderer_error","Nonfinite lit GPU float readback; no normal/shader fallback");
    }
    if(admission.two_layer_draws) {
        // Read ALL four raw arrays first. A covered invalid normal is never
        // accepted as a flat/black success, even with lighting disabled.
        for(size_t pixel=0;pixel<result.linear_hdr.size();pixel+=4) if(result.linear_hdr[pixel+3]!=0) {
            const Vec3 n{result.normal_roughness[pixel],result.normal_roughness[pixel+1],result.normal_roughness[pixel+2]};
            if(!finite(n) || !std::isfinite(dot(n,n)) || dot(n,n)<1e-12) {
                std::array<uint32_t,3> bits{};
                std::memcpy(bits.data(),result.normal_roughness.data()+pixel,sizeof(bits));
                throw Error("invalid_two_layer_normal","Covered two-layer/mixed GPU normal is zero or nonfinite",
                    Json::Object{{"pixel",pixel/4},{"normal_xyz_float32_bits",array_json(bits)},
                        {"all_four_float_arrays_read",true},{"normal_finite",finite(n)},
                        {"scope","two-layer-capable frame; draw attribution unavailable"}});
            }
        }
        for(const auto* array:data) for(float x:*array) if(!std::isfinite(x))
            throw Error("renderer_error","Nonfinite lit GPU float readback; no shader fallback");
    }
    for(size_t pixel=0;pixel<result.linear_hdr.size();pixel+=4) {
        if(result.display.rgba[pixel+3]!=255) throw Error("renderer_error","Lit display alpha readback is not opaque");
        const float coverage=result.linear_hdr[pixel+3];
        if(coverage==0) {
            for(const auto* array:data) for(size_t k=0;k<4;++k) if((*array)[pixel+k]!=0)
                throw Error("renderer_error","Uncovered lit numeric output is not zero");
            for(size_t k=0;k<3;++k) if(result.display.rgba[pixel+k]!=0)
                throw Error("renderer_error","Uncovered lit display output is not black");
        } else {
            const Vec3 n{result.normal_roughness[pixel],result.normal_roughness[pixel+1],result.normal_roughness[pixel+2]};
            if(coverage!=1 || std::abs(dot(n,n)-1)>1e-3) throw Error("renderer_error","Degenerate lit shading-frame interpolation/readback");
            for(size_t k=0;k<3;++k) {
                const float hdr=result.linear_hdr[pixel+k],diff=result.diffuse[pixel+k],spec=result.specular[pixel+k];
                if(hdr<0 || diff<0 || spec<0 || std::abs(double(hdr)-diff-spec)>1e-5*std::max(1.,double(hdr)))
                    throw Error("renderer_error","Lit HDR decomposition readback is inconsistent");
            }
        }
    }
    D3D11_QUERY_DATA_PIPELINE_STATISTICS stats{};
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(30);
    for(;;) {
        const auto hr=context->GetData(query.Get(),&stats,sizeof(stats),0);
        if(hr==S_OK) break; check(hr,"Get lighting pipeline statistics");
        if(std::chrono::steady_clock::now()>=deadline) throw Error("renderer_error","Lighting statistics query deadline exceeded");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    check(device->GetDeviceRemovedReason(),"Device status after lit draw/readback");
    if(stats.IAPrimitives!=1 || stats.IAVertices!=3 || stats.PSInvocations<admission.pixels) {
        // Keep topology and minimum-invocation sanity checks. Raw pipeline
        // PSInvocations is neither unique output pixels nor an environment-work
        // counter, so it has no quad upper guard. Logical admission is unchanged.
        constexpr UINT max_states=D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        std::array<D3D11_VIEWPORT,max_states> observed_viewports{};
        std::array<D3D11_RECT,max_states> observed_scissors{};
        UINT viewport_count=max_states,scissor_count=max_states;
        context->RSGetViewports(&viewport_count,observed_viewports.data());
        context->RSGetScissorRects(&scissor_count,observed_scissors.data());
        ComPtr<ID3D11RasterizerState> observed_raster;
        context->RSGetState(&observed_raster);
        D3D11_RASTERIZER_DESC raster_readback{};
        if(observed_raster) observed_raster->GetDesc(&raster_readback);
        D3D11_TEXTURE2D_DESC output_readback{};
        outputs[0].texture->GetDesc(&output_readback);
        Json viewports=Json::array(),scissors=Json::array();
        for(UINT k=0;k<std::min(viewport_count,max_states);++k) {
            const auto& v=observed_viewports[k];
            viewports.push_back(Json::Object{{"top_left_x",v.TopLeftX},{"top_left_y",v.TopLeftY},
                {"width",v.Width},{"height",v.Height},{"min_depth",v.MinDepth},{"max_depth",v.MaxDepth}});
        }
        for(UINT k=0;k<std::min(scissor_count,max_states);++k) {
            const auto& r=observed_scissors[k];
            scissors.push_back(Json::Object{{"left",r.left},{"top",r.top},{"right",r.right},{"bottom",r.bottom}});
        }
        throw Error("renderer_error","Observed fullscreen topology/invocations violate lighting sanity checks",
            Json::Object{{"diagnostic_version","lit-pipeline-stats-v2"},{"guard_changed",true},
                {"guard_policy","IAVertices=3; IAPrimitives=1; PSInvocations>=width*height; no PS upper cap"},
                {"query_type",static_cast<uint32_t>(D3D11_QUERY_PIPELINE_STATISTICS)},
                {"observed",Json::Object{{"IAVertices",stats.IAVertices},{"IAPrimitives",stats.IAPrimitives},
                    {"VSInvocations",stats.VSInvocations},{"GSInvocations",stats.GSInvocations},{"GSPrimitives",stats.GSPrimitives},
                    {"CInvocations",stats.CInvocations},{"CPrimitives",stats.CPrimitives},{"PSInvocations",stats.PSInvocations},
                    {"HSInvocations",stats.HSInvocations},{"DSInvocations",stats.DSInvocations},{"CSInvocations",stats.CSInvocations}}},
                {"expected",Json::Object{{"IAVertices",3u},{"IAPrimitives",1u},{"PSInvocations_min",admission.pixels},
                    {"environment_evaluations_upper_bound",admission.evaluations},
                    {"samples_per_integral",options.studio.environment_samples},
                    {"environment_formula","2*align2(width)*align2(height)*S; unchanged"}}},
                {"violations",Json::Object{{"ia_vertices_not_three",stats.IAVertices!=3},{"ia_primitives_not_one",stats.IAPrimitives!=1},
                    {"ps_below_pixel_count",stats.PSInvocations<admission.pixels}}},
                {"frame",Json::Object{{"width",options.frame.width},{"height",options.frame.height},
                    {"target_sample_count",output_readback.SampleDesc.Count},{"target_sample_quality",output_readback.SampleDesc.Quality}}},
                {"source_draw_scope",Json::Object{{"geometry_draws_outside_query",draw_views.size()},
                    {"lighting_draws_inside_query",1u},{"lighting_draw_arguments",Json::Array{3u,0u}},
                    {"geometry_passes",1u},{"lighting_passes",1u},{"note","declared call topology; not an additional GPU draw-count query"}}},
                {"rasterizer_readback",Json::Object{{"state_present",observed_raster.Get()!=nullptr},
                    {"scissor_enabled",raster_readback.ScissorEnable!=FALSE},{"multisample_enabled",raster_readback.MultisampleEnable!=FALSE},
                    {"depth_clip_enabled",raster_readback.DepthClipEnable!=FALSE},{"cull_mode",static_cast<uint32_t>(raster_readback.CullMode)}}},
                {"viewport_count",viewport_count},{"viewports",std::move(viewports)},
                {"scissor_count",scissor_count},{"scissors",std::move(scissors)},
                {"state_readback_scope","post-GetData; no RS state changes between queried draw and this readback"},
                {"direct_strength",options.studio.direct_strength},{"environment_strength",options.studio.environment_strength},
                {"PSInvocations_is_environment_evaluation_counter",false}});
    }
    Json rows=Json::array(); for(auto row:actual_rows) rows.push_back(row);
    Json assumptions=Json::Array{"single-sample targets","one fullscreen triangle draw","no depth in lighting pass","integer G-buffer Load with explicit coverage"};
    result.metadata=Json::Object{{"mode","reference-studio-ggx-v1"},{"environment_identifier","studio-lobes-v1"},
        {"width",options.frame.width},{"height",options.frame.height},{"settings",lit_settings_to_json(options)},
        {"camera",admission.framing.metadata},{"orthographic_view_to_camera",vec_json(view)},
        {"uploaded_lighting_constants",Json::Object{{"view_direction",array_json(lc.view)},{"light_direction",array_json(lc.light)},
            {"radiance_strength",array_json(lc.radiance)},{"environment",array_json(lc.environment)},{"controls",array_json(lc.controls)}}},
        {"shader_sha256",Json::Object{{"geometry",shader_hash(geometry_shader,sizeof(geometry_shader)-1)},
            {"lighting",shader_hash(lighting_shader,sizeof(lighting_shader)-1)}}},
        {"engine_lighting",false},{"game_lighting",false},{"scene_object_reflections",false},{"complete_pbr",false},
        {"environment_source","versioned procedural radiance expression embedded in shader; no environment file"},
        {"environment_lobes",Json::Object{{"background",Json::Array{.03,.04,.06}},
            {"lobe0",Json::Object{{"axis_unnormalized",Json::Array{1,-1,2}},{"radiance",Json::Array{8,8,8}},{"exponent",64}}},
            {"lobe1",Json::Object{{"axis_unnormalized",Json::Array{-2,1,1}},{"radiance",Json::Array{3,3.5,5}},{"exponent",32}}}}},
        {"brdf",Json::Object{{"distribution","GGX NDF, a=rho^2, a2=a^2"},{"geometry","exact separable Smith"},
            {"fresnel","Schlick, dielectric F0=.04"},{"roughness_brdf_clamp",Json::Array{.045,.95}},
            {"roughness_readback","effective input before BRDF clamp"},{"ao_scope","indirect diffuse only"},
            {"sampling","Hammersley i/S, reversebits32(i)*2^-32; GGX NDF H and cosine diffuse, each S; zero-contribution samples retained in divisor"},
            {"sample_frame","T=normalize(cross(abs(N.z)<.999?Z:X,N)); B=cross(N,T)"},
            {"cosine_epsilon",1e-7},{"half_vector_squared_epsilon",1e-14}}},
        {"normal_policy","inverse-transpose N, linear T and Gram-Schmidt in VS and PS; B=cross(N,T)*sign(interpolated handedness), zero sign chooses +1; backface flips TS Z only; degenerate GPU values fail readback"},
        {"passes",Json::Object{{"geometry_draws",draw_views.size()},{"geometry_triangles",admission.triangles},
            {"lighting_draws",1u},{"lighting_vertices",3u},{"sample_count",1u},{"lighting_depth",false},
            {"lighting_ps_invocations",stats.PSInvocations},{"lighting_ia_primitives",stats.IAPrimitives},
            {"lighting_ps_invocations_scope","Raw pipeline-statistics shader invocation count; not unique output pixels and not an environment-evaluation budget proof"},
            {"lighting_ia_vertices",stats.IAVertices},
            {"gbuffer_formats",Json::Array{"RGBA32_FLOAT base+metal","RGBA32_FLOAT world-normal+rough","RG32_FLOAT AO+coverage"}}}},
        {"budgets",Json::Object{{"upload_bytes",admission.upload},{"gpu_texel_payload_bytes",admission.gpu_payload_bytes},
            {"geometry_constant_buffer_bytes",sizeof(GeometryConstants)},{"lighting_constant_buffer_bytes",sizeof(LightingConstants)},
            {"staging_admitted_bytes",admission.staging_bytes},{"cpu_readback_bytes",admission.cpu_bytes},{"target_readback_bytes",admission.target_bytes},
            {"environment_evaluations",admission.evaluations},{"formula","2*align2(width)*align2(height)*S"},{"assumptions",assumptions},
            {"staging_row_alignment_budget",staging_row_alignment},{"actual_staging_row_pitches",rows},
            {"not_a_hardware_operations_or_walltime_bound",true},{"not_driver_allocation_overhead",true}}},
        {"outputs",Json::Object{{"display","RGBA8 sRGB; alpha255, black background; exposure+Reinhard final only"},
            {"linear_hdr","RGBA32_FLOAT; RGB diffuse+specular before exposure/tonemap; W=1"},
            {"normal_roughness","RGBA32_FLOAT; XYZ world shading normal; W effective roughness before BRDF clamp"},
            {"diffuse","RGBA32_FLOAT; RGB direct+AO-weighted environment diffuse; W effective metalness"},
            {"specular","RGBA32_FLOAT; RGB direct+environment specular; W effective AO"},
            {"layout","all arrays tightly packed top-to-bottom GPU readback order"},{"uncovered_numeric_clear",0},
            {"data_debug","encoded data mapped through sRGBToLinear before sRGB RTV; no exposure/Reinhard"}}},
        {"draws",std::move(draws)},
        {"unconsumed_features",Json::Array{"game lighting/probes/weather/LUT","scene reflections/SSR/shadows/emissive","controller/layer/alpha dependencies not admitted by asset path"}},
        {"device",Json::Object{{"driver_type","D3D_DRIVER_TYPE_WARP"},{"software_adapter",true},
            {"adapter_description",wide_to_utf8(description.Description)},{"feature_level",static_cast<uint32_t>(level)},
            {"shader_source","isolated embedded HLSL; system D3DCompiler_47; no fallback"}}},{"audit",audit_process()}};
    if(legacy_asset) result.metadata["asset_evidence"]=legacy_asset->evidence;
    else {
        result.metadata["input_scope"]="borrowed-lit-draw-views";
        result.metadata["camera"]["units"]="caller-preview coordinates; not validated game-world units";
        result.metadata["draw_view_budget"]=Json::Object{{"draw_count",draw_views.size()},
            {"geometry_payload_bytes",admission.geometry_payload},{"texture_payload_bytes",admission.texture_payload},
            {"constant_buffer_bytes",sizeof(GeometryConstants)+sizeof(LightingConstants)},
            {"geometry_policy","GPU buffers uploaded per draw; borrowed CPU arrays; no GPU cache or hardware instancing claim"},
            {"texture_policy","actual DdsTexture pointer plus role; call-local only"}};
        Json worlds=Json::array(); for(const auto& draw:draw_views) worlds.push_back(matrix_json(draw.world));
        result.metadata["effective_world_matrices"]=std::move(worlds);
    }
    if(admission.two_layer_draws) {
        result.metadata["shader_sha256"]["two_layer_geometry"]=shader_hash(two_layer_geometry_shader,sizeof(two_layer_geometry_shader)-1);
        result.metadata["unconsumed_features"]=Json::Array{"game lighting/probes/weather/LUT","scene reflections/SSR/shadows/emissive",
            "controller/alpha and layer expressions outside the admitted fixed opaque two-layer profile"};
        result.metadata["two_layer_backend"]=Json::Object{{"geometry_draws",admission.two_layer_draws},
            {"legacy_geometry_draws",draw_views.size()-admission.two_layer_draws},{"constant_buffer_bytes",sizeof(TwoLayerGeometryConstants)},
            {"reflected_layout_verified",true},{"rgba8_stride",4u},{"uv2_stride",8u},
            {"compiled_vs_sha256",sha256(std::span<const uint8_t>(static_cast<const uint8_t*>(tv->GetBufferPointer()),tv->GetBufferSize()))},
            {"compiled_ps_sha256",sha256(std::span<const uint8_t>(static_cast<const uint8_t*>(tp->GetBufferPointer()),tp->GetBufferSize()))}};
        result.metadata["budgets"]["two_layer_geometry_constant_buffer_bytes"]=sizeof(TwoLayerGeometryConstants);
        if(!legacy_asset) result.metadata["draw_view_budget"]["constant_buffer_bytes"]=sizeof(GeometryConstants)+sizeof(LightingConstants)+sizeof(TwoLayerGeometryConstants);
    }
    if(geometry_readback) result.metadata["private_geometry_readback"]=Json::Object{{"extra_staging_cpu_bytes",test_readback_bytes},
        {"same_geometry_pass",true},{"base_metal_components",4u},{"normal_rough_components",4u},{"ao_coverage_components",2u}};
    result.display.metadata=Json::Object{{"mode","reference-studio-ggx-v1"},{"width",options.frame.width},{"height",options.frame.height},
        {"rgba_encoding","tightly packed top-to-bottom RGBA8 sRGB, opaque alpha255"},{"full_numeric_receipt","LitRenderResult.metadata"}};
    return result;
}
} // namespace

LitRenderResult render_lit_warp(const LitAsset& asset,const LitRenderOptions& options) {
    // Shape/unsupported validation remains in common admission, at its original
    // position after frame/work budgets. Avoid allocating an invalid roster.
    std::vector<LitDrawView> views;
    if(asset.base.surfaces.size()<=preview_surface_budget && asset.inputs.size()==asset.base.surfaces.size()) {
        views.reserve(asset.base.surfaces.size());
        for(size_t i=0;i<asset.base.surfaces.size();++i)
            views.push_back({&asset.base.surfaces[i],&asset.inputs[i],asset.base.surfaces[i].world});
    }
    return render_lit_backend(views,options,&asset);
}

LitRenderResult render_lit_draws_warp(std::span<const LitDrawView> views,const LitRenderOptions& options) {
    return render_lit_backend(views,options,nullptr);
}
lit_detail::GeometryReadbackResult lit_detail::render_lit_draws_geometry_readback(std::span<const LitDrawView> views,const LitRenderOptions& options) {
    GeometryReadbackResult result;
    result.lit=render_lit_backend(views,options,nullptr,&result);
    return result;
}
} // namespace bgs::scene
