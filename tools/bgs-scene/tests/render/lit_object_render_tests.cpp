#include "bgs_scene/lit_render.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>

#ifdef _WIN32
#include <Windows.h>
using namespace bgs::scene;
namespace {
using Color=std::array<double,3>;
void require(bool pass,const char* message) {if(!pass) throw std::runtime_error(message);}
void numeric_close(double actual,double expected,double tolerance=4e-6) {
    require(std::isfinite(actual) && std::abs(actual-expected)<=tolerance*std::max(1.,std::abs(expected)),"object numeric mismatch");
}
template<class F> void rejects(F action,const char* code) {
    try {action();} catch(const Error& e) {require(e.code()==code,e.what()); return;}
    throw std::runtime_error(std::string("missing error: ")+code);
}
std::filesystem::path checked_root(const std::filesystem::path& root) {
    const auto drive=root.root_name().wstring();
    require(root.is_absolute() && drive.size()==2 && drive[1]==L':' &&
        ((drive[0]>=L'A' && drive[0]<=L'Z') || (drive[0]>=L'a' && drive[0]<=L'z')),"explicit absolute local Windows directory required");
    size_t depth=0;
    for(const auto& part:root.relative_path()) {
        const auto name=part.wstring();
        require(!name.empty() && name!=L"." && name!=L".." && name.back()!=L'.' && name.back()!=L' ' &&
            name.find_first_of(L"<>:\"|?*")==std::wstring::npos &&
            std::none_of(name.begin(),name.end(),[](wchar_t c){return c<32;}),"unsafe workroot component");
        ++depth;
    }
    require(depth>=3,"refuse shallow/root output");
    for(auto parent=root.parent_path();;parent=parent.parent_path()) {
        const auto attributes=GetFileAttributesW(parent.c_str());
        require(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY) &&
            !(attributes&FILE_ATTRIBUTE_REPARSE_POINT),"existing non-reparse parents required");
        if(parent==parent.root_path()) break;
    }
    require(std::filesystem::canonical(root.parent_path())==root.parent_path(),"canonical parent required");
    const auto attributes=GetFileAttributesW(root.c_str()); const auto reason=GetLastError();
    require(attributes==INVALID_FILE_ATTRIBUTES && reason==ERROR_FILE_NOT_FOUND,"new owned output required");
    return root;
}
void bytes(const std::filesystem::path& p,const void* data,size_t size) {
    const auto handle=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    require(handle!=INVALID_HANDLE_VALUE,"exclusive file create failed");
    struct Close {HANDLE h; ~Close(){CloseHandle(h);}} close{handle};
    require(size<=MAXDWORD,"output too large"); DWORD written{};
    require(WriteFile(handle,data,static_cast<DWORD>(size),&written,nullptr) && written==size,"output write failed");
}
void json(const std::filesystem::path& p,const Json& value) {const auto text=value.dump(); bytes(p,text.data(),text.size());}
// A complete synthetic legacy RGBA8 DDS, not a fabricated physical SourceFile.
std::shared_ptr<DdsTexture> texture() {
    auto f=std::make_shared<FileData>(); f->bytes.resize(128);
    auto word=[&](size_t at,uint32_t value){for(size_t k=0;k<4;++k) f->bytes[at+k]=uint8_t(value>>(8*k));};
    word(0,0x20534444); word(4,124); word(8,0x100f); word(12,4); word(16,4); word(20,16);
    word(76,32); word(80,0x41); word(88,32); word(92,0xff); word(96,0xff00); word(100,0xff0000); word(104,0xff000000); word(108,0x1000);
    for(size_t k=0;k<16;++k) f->bytes.insert(f->bytes.end(),{128,64,192,17});
    f->source.logical_path="generated/object-test.dds"; f->source.size=f->bytes.size(); f->source.sha256=sha256(f->bytes);
    auto t=std::make_shared<DdsTexture>(); t->file=f; t->format=TextureFormat::Rgba8; t->width=t->height=4;
    t->mips.push_back({4,4,16,128,64}); return t;
}
LitAsset plane() {
    LitAsset a; a.base.game="synthetic";
    Surface s; s.name="generated authored-color plane";
    s.vertices={{{-1,0,1},{0,0}},{{1,0,1},{1,0}},{{1,0,-1},{1,1}},{{-1,0,-1},{0,1}}};
    s.indices={0,2,1,0,3,2};
    LitSurfaceInputs in; in.material.base=s.material; in.frames.assign(4,{{0,-1,0},{1,0,0},1});
    in.material.bindings[0].kind=LitBindingKind::authored_constant;
    in.material.bindings[0].constant={.3f,.4f,.5f,.2f};
    in.material.bindings[0].evidence=Json::Object{{"fixture","typed linear constant, already converted upstream; no DDS or physical file"}};
    in.material.bindings[1].constant={0,0,1,1}; in.material.bindings[2].constant={.5f,0,0,1};
    in.material.bindings[3].constant={0,0,0,1}; in.material.bindings[4].constant={1,0,0,1};
    a.base.surfaces.push_back(s); a.inputs.push_back(in);
    a.evidence=Json::Object{{"fixture","memory only; no NIF/CDB/provider; not an authored game object claim"}}; return a;
}
void set_texture(LitAsset& a,size_t ordinal,const std::shared_ptr<DdsTexture>& t) {
    a.base.surfaces[ordinal].diffuse=t;
    a.base.surfaces[ordinal].material.diffuse_logical="generated/object-test.dds";
    auto& in=a.inputs[ordinal]; in.material.base=a.base.surfaces[ordinal].material;
    in.textures[0]=t; in.material.bindings[0].kind=LitBindingKind::texture;
    in.material.bindings[0].logical_path="generated/object-test.dds";
}
LitRenderOptions options() {
    LitRenderOptions o; o.frame.width=97; o.frame.height=73;
    o.frame.camera.yaw_degrees=0; o.frame.camera.pitch_degrees=0; o.frame.camera.target=Vec3{}; o.frame.camera.vertical_span=3;
    o.studio.direction_to_light={0,-1,0}; o.studio.direct_radiance={1,1,1}; o.studio.environment_strength=0;
    // Leave the public sample default at S64 even for these small controls.
    return o;
}
size_t point(const LitRenderOptions& o,double x=0,double z=0) {
    const double horizontal=3.*o.frame.width/o.frame.height;
    const auto col=static_cast<size_t>((x/horizontal+.5)*o.frame.width);
    const auto row=static_cast<size_t>((.5-z/3.)*o.frame.height);
    require(col<o.frame.width && row<o.frame.height,"probe outside viewport"); return (row*o.frame.width+col)*4;
}
double encode(double linear) {return linear<=.0031308?12.92*linear:1.055*std::pow(linear,1/2.4)-.055;}
double decode(unsigned encoded) {const double s=encoded/255.; return s<=.04045?s/12.92:std::pow((s+.055)/1.055,2.4);}
Color sampled_color() {return {decode(128),decode(64),decode(192)};}
// Independent fixture-side math: no producer polynomial, shader helper or JSON
// input is reused here. Values handed to the GPU are already shader-domain.
Color expected_color(Color base,const LitColorTransform& transform) {
    for(size_t k=0;k<3;++k) {
        if(transform.operation==LitColorOperation::multiply) base[k]*=transform.linear_tint[k];
        if(transform.operation==LitColorOperation::lerp)
            base[k]=base[k]*(1.-transform.linear_tint[3])+transform.linear_tint[k]*transform.linear_tint[3];
    }
    return base;
}
void check_direct(const LitRenderResult& r,size_t p,Color base,double rough=.5,double nv=1) {
    const double a2=std::pow(rough,4),denom=nv*nv*(a2-1)+1;
    const double d=a2/(std::numbers::pi*denom*denom);
    const double g1=2*nv/(nv+std::sqrt(a2+(1-a2)*nv*nv));
    const double spec=.04*d*g1*g1/(4*nv);
    numeric_close(r.linear_hdr[p+3],1);
    for(size_t k=0;k<3;++k) {
        const double diffuse=.96*base[k]*nv/std::numbers::pi;
        numeric_close(r.diffuse[p+k],diffuse); numeric_close(r.specular[p+k],spec);
        numeric_close(r.linear_hdr[p+k],diffuse+spec);
    }
}
void check_base(const LitRenderResult& r,size_t p,Color base) {
    for(size_t k=0;k<3;++k)
        require(std::abs(int(r.display.rgba[p+k])-int(std::lround(255*encode(base[k]))))<=1,"linear base/color display mismatch");
    require(r.display.rgba[p+3]==255,"tint/replacement alpha became opacity");
}
LitRenderResult capture(const std::filesystem::path& root,const std::string& name,const LitAsset& a,const LitRenderOptions& o) {
    auto r=render_lit_warp(a,o); const size_t size=size_t(o.frame.width)*o.frame.height*4;
    require(r.display.rgba.size()==size && r.linear_hdr.size()==size && r.normal_roughness.size()==size &&
        r.diffuse.size()==size && r.specular.size()==size,"object five-output sizes");
    for(const auto* v:{&r.linear_hdr,&r.normal_roughness,&r.diffuse,&r.specular})
        for(float x:*v) require(std::isfinite(x),"nonfinite object output");
    for(size_t k=3;k<size;k+=4) require(r.display.rgba[k]==255,"object alpha255");
    require(r.metadata["passes"]["geometry_draws"]==Json(a.base.surfaces.size()) &&
        r.metadata["passes"]["lighting_draws"]==Json(1u),"geometry-per-surface, lighting-once");
    require(r.metadata["budgets"]["geometry_constant_buffer_bytes"]==Json(352u),"new aligned geometry cbuffer budget");
    bytes(root/(name+".rgba8"),r.display.rgba.data(),size);
    for(const auto& [suffix,v]:std::array<std::pair<const char*,const std::vector<float>*>,4>{{
        {"hdr",&r.linear_hdr},{"normal-roughness",&r.normal_roughness},{"diffuse",&r.diffuse},{"specular",&r.specular}}})
        bytes(root/(name+"."+suffix+".rgba32f"),v->data(),v->size()*sizeof(float));
    json(root/(name+".json"),r.metadata); return r;
}
void rejects_bad_inputs() {
    const auto good=plane(); const auto o=options();
    auto a=good; a.inputs[0].material.bindings[0].kind=LitBindingKind::reference_default;
    rejects([&]{render_lit_warp(a,o);},"unsupported_feature");
    a=good; a.inputs[0].material.bindings[0].logical_path="textures/not-loaded.dds";
    rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=good; a.base.surfaces[0].material.diffuse_logical="textures/not-loaded.dds"; a.inputs[0].material.base=a.base.surfaces[0].material;
    rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=good; a.inputs[0].textures[0]=texture(); rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=good; a.base.surfaces[0].diffuse=texture(); rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=good; a.inputs[0].material.bindings[0].kind=LitBindingKind::texture;
    a.inputs[0].material.bindings[0].logical_path="textures/not-loaded.dds"; rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=good; set_texture(a,0,texture()); a.inputs[0].textures[0]=texture(); rejects([&]{render_lit_warp(a,o);},"malformed_input");
    for(size_t k=0;k<4;++k) for(float bad:{-.01f,1.01f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()}) {
        a=good; a.inputs[0].material.bindings[0].constant[k]=bad; rejects([&]{render_lit_warp(a,o);},"malformed_input");
        a=good; a.inputs[0].material.color_transform.linear_tint[k]=bad; rejects([&]{render_lit_warp(a,o);},"malformed_input");
    }
    a=good; a.inputs[0].material.color_transform.operation=static_cast<LitColorOperation>(99);
    rejects([&]{render_lit_warp(a,o);},"malformed_input");
    a=good; a.base.surfaces[0].material.alpha=.2f; a.inputs[0].material.base=a.base.surfaces[0].material;
    rejects([&]{render_lit_warp(a,o);},"unsupported_feature");
    auto budget=o; budget.limits.max_upload_bytes=647; rejects([&]{render_lit_warp(good,budget);},"resource_limit");
}
void constant_controls(const std::filesystem::path& root) {
    auto a=plane(); auto o=options(); o.view=LitView::base_color; const auto c=point(o);
    auto r=capture(root,"constant-identity",a,o); check_base(r,c,{.3,.4,.5}); check_direct(r,c,{.3,.4,.5});
    require(r.metadata["budgets"]["upload_bytes"]==Json(uint64_t(648)),"constant must upload no DDS payload");
    a.inputs[0].material.bindings[0].constant={.033606f,.3f,.744326f,0};
    r=capture(root,"already-linear-constant",a,o); check_base(r,c,{.033606,.3,.744326}); check_direct(r,c,{.033606,.3,.744326});
    a=plane(); auto& transform=a.inputs[0].material.color_transform;
    transform.linear_tint={.744326f,.31234567f,.51234567f,.25f};
    transform.evidence=Json::Object{{"fixture","typed shader-domain float4; no RGBA8 quantization/IEC conversion here"}};
    transform.operation=LitColorOperation::multiply;
    r=capture(root,"constant-multiply-float",a,o);
    const auto multiplied=expected_color({.3,.4,.5},transform); check_base(r,c,multiplied); check_direct(r,c,multiplied);
    transform.operation=LitColorOperation::lerp;
    for(float weight:{0.f,.25f,1.f}) {
        transform.linear_tint[3]=weight;
        r=capture(root,"constant-lerp-"+std::to_string(weight),a,o);
        const auto mixed=expected_color({.3,.4,.5},transform); check_base(r,c,mixed); check_direct(r,c,mixed);
    }
    a=plane(); set_texture(a,0,texture());
    const auto identity=capture(root,"dds-identity",a,o); check_base(identity,c,sampled_color()); check_direct(identity,c,sampled_color());
    a.inputs[0].material.color_transform.linear_tint={.744326f,.31234567f,.51234567f,.25f};
    const auto identity_other=capture(root,"dds-identity-ignores-tint",a,o);
    require(identity.linear_hdr==identity_other.linear_hdr && identity.normal_roughness==identity_other.normal_roughness &&
        identity.diffuse==identity_other.diffuse && identity.specular==identity_other.specular &&
        identity.display.rgba==identity_other.display.rgba,"identity must skip all tint arithmetic");
    a.inputs[0].material.color_transform.operation=LitColorOperation::multiply;
    r=capture(root,"dds-multiply-after-srgb",a,o);
    auto transformed=expected_color(sampled_color(),a.inputs[0].material.color_transform);
    check_base(r,c,transformed); check_direct(r,c,transformed);
    a.inputs[0].material.color_transform.operation=LitColorOperation::lerp;
    r=capture(root,"dds-lerp-after-srgb",a,o); transformed=expected_color(sampled_color(),a.inputs[0].material.color_transform);
    check_base(r,c,transformed); check_direct(r,c,transformed);
}
void multi_surface_controls(const std::filesystem::path& root) {
    auto a=plane(); const auto shared=texture(); auto o=options(); o.view=LitView::base_color;
    a.base.surfaces.push_back(a.base.surfaces[0]); a.inputs.push_back(a.inputs[0]);
    auto& near_surface=a.base.surfaces[0]; auto& far_surface=a.base.surfaces[1];
    near_surface.world.m[0]=.65f; near_surface.world.m[3]=-.3f; near_surface.world.m[4]=.15f; near_surface.world.m[7]=-.25f; near_surface.world.m[10]=.8f;
    far_surface.world.m[3]=.2f; far_surface.world.m[4]=-.1f; far_surface.world.m[7]=.25f;
    a.inputs[0].material.bindings[2].constant[0]=.35f;
    a.inputs[0].material.color_transform.operation=LitColorOperation::multiply;
    a.inputs[0].material.color_transform.linear_tint={.744326f,.31234567f,.51234567f,.25f};
    set_texture(a,1,shared); a.inputs[1].material.bindings[2].constant[0]=.8f;
    a.inputs[1].material.color_transform.operation=LitColorOperation::lerp;
    a.inputs[1].material.color_transform.linear_tint={.4f,.2f,.9f,.25f};
    const auto left=point(o,-.5),right=point(o,.8);
    auto near_color=expected_color({.3,.4,.5},a.inputs[0].material.color_transform);
    const auto far_color=expected_color(sampled_color(),a.inputs[1].material.color_transform);
    auto r=capture(root,"two-surface-constant-file",a,o);
    check_base(r,left,near_color); check_base(r,right,far_color);
    check_direct(r,left,near_color,.35,1/std::sqrt(1+std::pow(.15/.65,2)));
    check_direct(r,right,far_color,.8,1/std::sqrt(1+.1*.1));
    require(r.metadata["budgets"]["upload_bytes"]==Json(uint64_t(928)),"two surface real texture budget");
    auto reversed=a; std::reverse(reversed.base.surfaces.begin(),reversed.base.surfaces.end()); std::reverse(reversed.inputs.begin(),reversed.inputs.end());
    const auto rev=capture(root,"two-surface-reversed",reversed,o);
    require(r.linear_hdr==rev.linear_hdr && r.normal_roughness==rev.normal_roughness && r.display.rgba==rev.display.rgba,
        "noncoplanar opaque depth must not depend on order");
    auto isolated=plane(); isolated.base.surfaces[0]=a.base.surfaces[0]; isolated.inputs[0]=a.inputs[0];
    auto single=capture(root,"near-isolated",isolated,o); numeric_close(r.linear_hdr[left],single.linear_hdr[left]);
    isolated.base.surfaces[0]=a.base.surfaces[1]; isolated.inputs[0]=a.inputs[1];
    single=capture(root,"far-isolated",isolated,o); numeric_close(r.linear_hdr[right],single.linear_hdr[right]);
    set_texture(a,0,shared); near_color=expected_color(sampled_color(),a.inputs[0].material.color_transform);
    r=capture(root,"two-surface-shared-dds",a,o); check_base(r,left,near_color); check_base(r,right,far_color);
    require(r.metadata["budgets"]["upload_bytes"]==Json(uint64_t(928)),"shared DDS uploaded twice or uniforms misbudgeted");
    a=plane(); a.base.surfaces.clear(); a.inputs.clear();
    for(unsigned i=0;i<5;++i) {
        auto piece=plane(); auto& s=piece.base.surfaces[0];
        s.world.m[0]=.15f; s.world.m[3]=float(i)*.6f-1.2f; s.world.m[7]=float(i)*.1f; s.world.m[10]=.6f;
        piece.inputs[0].material.bindings[0].constant={.1f+float(i)*.15f,.3f,.5f,1};
        a.base.surfaces.push_back(s); a.inputs.push_back(piece.inputs[0]);
    }
    r=capture(root,"five-surfaces-one-lighting-pass",a,o);
    for(unsigned i=0;i<5;++i) check_base(r,point(o,double(i)*.6-1.2),{.1+double(i)*.15,.3,.5});
}
}
int wmain(int argc,wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
    try {
        require(argc==2,"usage: bgs_scene_lit_object_render_tests NEW_OWNED_OUTPUT");
        const auto destination=checked_root(argv[1]); OwnedOutput output(destination); const auto& work=output.staging_path();
        try {
            rejects_bad_inputs(); constant_controls(work); multi_surface_controls(work);
            json(work/"summary.json",Json::Object{{"ok",true},{"scope","synthetic mechanism only; independent real-object and legacy11 GPU acceptance remains parent-owned"},
                {"provider_reads",0},{"normal_geometry_parser_used",false},{"fake_constant_files_created",false},{"samples",64u}});
            output.publish(); return 0;
        } catch(const Error& e) {
            json(work/"failure.json",Json::Object{{"ok",false},{"code",e.code()},{"message",e.what()},{"context",e.context()}}); output.publish(); throw;
        } catch(const std::exception& e) {
            json(work/"failure.json",Json::Object{{"ok",false},{"message",e.what()}}); output.publish(); throw;
        }
    } catch(const Error& e) {std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<"\n"; return 1;}
    catch(const std::exception& e) {std::cerr<<e.what()<<"\n"; return 1;}
}
#else
int main(){std::cerr<<"Windows-only test; no filesystem side effects\n"; return 1;}
#endif
