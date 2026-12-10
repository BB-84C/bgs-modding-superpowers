#include "bgs_scene/lit_render.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <numbers>

#ifdef _WIN32
#include <Windows.h>
using namespace bgs::scene;
namespace {
void require(bool test,const char* message) { if(!test) throw std::runtime_error(message); }
template<class F> void rejects(F action,const char* code) {
    try { action(); } catch(const Error& e) { require(e.code()==code,e.what()); return; }
    throw std::runtime_error(std::string("missing error: ")+code);
}
void numeric_close(float actual,double expected,double tolerance=3e-5) {
    require(std::isfinite(actual) && std::abs(actual-expected)<=tolerance*std::max(1.,std::abs(expected)),
        "numeric readback differs from analytic expectation");
}
std::filesystem::path checked_root(const std::filesystem::path& root) {
    const auto drive=root.root_name().wstring();
    require(root.is_absolute() && drive.size()==2 && drive[1]==L':' &&
        ((drive[0]>=L'A' && drive[0]<=L'Z') || (drive[0]>=L'a' && drive[0]<=L'z')),
        "requires one absolute local Windows workroot");
    size_t depth=0;
    for(const auto& part:root.relative_path()) {
        const auto s=part.wstring();
        require(!s.empty() && s!=L"." && s!=L".." && s.back()!=L'.' && s.back()!=L' ' &&
            s.find_first_of(L"<>:\"|?*")==std::wstring::npos &&
            std::none_of(s.begin(),s.end(),[](wchar_t c){return c<32;}),"unsafe workroot component");
        ++depth;
    }
    require(depth>=3,"refuse root or shallow workroot");
    for(auto ancestor=root.parent_path();;ancestor=ancestor.parent_path()) {
        const auto attr=GetFileAttributesW(ancestor.c_str());
        require(attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_DIRECTORY) &&
            !(attr&FILE_ATTRIBUTE_REPARSE_POINT),"parent must exist without reparse ancestors");
        if(ancestor==ancestor.root_path()) break;
    }
    require(std::filesystem::canonical(root.parent_path())==root.parent_path(),"noncanonical parent");
    const auto attr=GetFileAttributesW(root.c_str()); const auto reason=GetLastError();
    require(attr==INVALID_FILE_ATTRIBUTES && reason==ERROR_FILE_NOT_FOUND,"workroot must be new");
    return root;
}
// API representation only: callers already supply validated absolute owned paths.
// Do not resolve, shorten, or lexically normalize their component sequence.
std::wstring output_api_path(const std::filesystem::path& path) {
    auto text=path.native();
    require(text.find(L'\0')==std::wstring::npos,"NUL in output path");
    std::replace(text.begin(),text.end(),L'/',L'\\');
    const bool extended=text.starts_with(L"\\\\?\\");
    const auto tail=std::wstring_view(text).substr(extended?4:0);
    const bool dos=tail.size()>=3 && tail[1]==L':' && tail[2]==L'\\' &&
        ((tail[0]>=L'A' && tail[0]<=L'Z') || (tail[0]>=L'a' && tail[0]<=L'z'));
    const bool unc=extended ? tail.size()>=4 &&
        CompareStringOrdinal(tail.data(),4,L"UNC\\",4,TRUE)==CSTR_EQUAL : tail.starts_with(L"\\\\");
    const auto network=unc?tail.substr(extended?4:2):std::wstring_view{};
    const auto server_end=network.find(L'\\');
    require(dos || (unc && server_end!=std::wstring_view::npos && server_end>0 &&
        server_end+1<network.size() && network[server_end+1]!=L'\\' &&
        network.substr(0,server_end)!=L"." && network.substr(0,server_end)!=L"?"),
        "output path must be absolute DOS or UNC");
    if(!extended) text=unc?L"\\\\?\\UNC\\"+text.substr(2):L"\\\\?\\"+text;
    require(text.size()<32767,"output path exceeds Windows namespace length");
    return text;
}
void output_path_cases() {
    // Pure-memory regression cases; none of these synthetic paths is opened.
    const std::wstring dos=L"D:\\owned\\"+std::wstring(240,L'x')+L"\\fixture.dds";
    const std::wstring unc=L"\\\\server\\share\\owned\\"+std::wstring(240,L'x')+L"\\fixture.dds";
    require(dos.size()>=260 && unc.size()>=260,"long path test preconditions");
    require(output_api_path(dos)==L"\\\\?\\"+dos,"long DOS output API path");
    require(output_api_path(unc)==L"\\\\?\\UNC\\"+unc.substr(2),"long UNC output API path");
    for(const auto& path:std::array<std::wstring,3>{L"\\\\?\\"+dos,L"\\\\?\\UNC\\"+unc.substr(2),
        L"\\\\?\\unc\\server\\share\\fixture.dds"})
        require(output_api_path(path)==path,"extended output path must not be double-prefixed");
    require(output_api_path(L"D:/owned/fixture.dds")==L"\\\\?\\D:\\owned\\fixture.dds","DOS API separators");
    require(output_api_path(L"//server/share/fixture.dds")==L"\\\\?\\UNC\\server\\share\\fixture.dds","UNC API separators");
    require(output_api_path(L"d:\\owned\\MiXeD\\fixture.dds")==L"\\\\?\\d:\\owned\\MiXeD\\fixture.dds","output spelling preserved");
    for(const auto* path:{L"relative.dds",L"D:relative.dds",L"\\rooted.dds",L"\\\\.\\pipe\\name",
        L"\\\\?\\GLOBALROOT\\Device\\name",L"\\\\server",L"\\\\server\\"}) {
        bool rejected=false;
        try { (void)output_api_path(path); } catch(const std::runtime_error&) { rejected=true; }
        require(rejected,"unsupported output path must be rejected");
    }
    auto nul=dos; nul.insert(5,1,L'\0');
    bool rejected=false;
    try { (void)output_api_path(nul); } catch(const std::runtime_error&) { rejected=true; }
    require(rejected,"embedded NUL output path must be rejected");
}
void bytes(const std::filesystem::path& path,const void* data,size_t count) {
    const auto api=output_api_path(path);
    const auto handle=CreateFileW(api.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle==INVALID_HANDLE_VALUE) {
        const DWORD error=GetLastError();
        std::wcerr<<L"exclusive output create failed; path="<<path.native()
            <<L"; utf16_units="<<path.native().size()<<L"; api_path="<<api
            <<L"; api_utf16_units="<<api.size()<<L"; GetLastError="<<error<<L"\n";
        throw std::runtime_error("exclusive output create failed");
    }
    struct Close { HANDLE h; ~Close(){CloseHandle(h);} } close{handle};
    require(count<=MAXDWORD,"test output exceeds DWORD"); DWORD written{};
    require(WriteFile(handle,data,static_cast<DWORD>(count),&written,nullptr) && written==count,"output write failed");
}
void json(const std::filesystem::path& path,const Json& value) {
    const auto text=value.dump(); bytes(path,text.data(),text.size());
}
// Typed in-memory inputs. These bytes have a real synthetic DDS header but are
// never passed through a provider/parser; this test does not assert parser IO.
std::shared_ptr<DdsTexture> map(TextureFormat format,int r=128,int g=128,int b=128) {
    auto file=std::make_shared<FileData>(); file->bytes.resize(128);
    auto word=[&](size_t at,uint32_t value){for(size_t k=0;k<4;++k) file->bytes[at+k]=uint8_t(value>>(8*k));};
    word(0,0x20534444); word(4,124); word(8,0x81007); word(12,4); word(16,4);
    word(76,32); word(108,0x1000);
    if(format==TextureFormat::Rgba8) {
        word(8,0x100f); word(20,16); word(80,0x41); word(88,32);
        word(92,0xff); word(96,0xff00); word(100,0xff0000); word(104,0xff000000);
        for(size_t i=0;i<16;++i) file->bytes.insert(file->bytes.end(),{uint8_t(r),uint8_t(g),uint8_t(b),255});
    } else {
        const bool normal=format==TextureFormat::Bc5Snorm;
        word(20,normal?16:8); word(80,4); word(84,normal?0x53354342:0x55344342);
        auto block=[&](int endpoint){file->bytes.insert(file->bytes.end(),{uint8_t(endpoint),uint8_t(endpoint),0,0,0,0,0,0});};
        block(r); if(normal) block(g);
    }
    file->source.logical_path="generated/lit-test.dds"; file->source.size=file->bytes.size();
    file->source.sha256=sha256(file->bytes);
    auto t=std::make_shared<DdsTexture>(); t->file=file; t->format=format; t->width=t->height=4;
    const auto size=file->bytes.size()-128;
    t->mips.push_back({4,4,uint32_t(format==TextureFormat::Rgba8?16:size),128,size}); return t;
}
LitAsset plane(float handedness=1) {
    LitAsset a; a.base.game="synthetic"; // No invented NIF file/source identity.
    Surface s; s.name="generated source-front plane";
    s.vertices={{{-1,0,1},{0,0}},{{1,0,1},{1,0}},{{1,0,-1},{1,1}},{{-1,0,-1},{0,1}}};
    s.indices={0,2,1,0,3,2}; s.diffuse=map(TextureFormat::Rgba8);
    LitSurfaceInputs input; input.frames.assign(4,{{0,-1,0},{1,0,0},handedness});
    input.material.base=s.material;
    input.material.bindings[0]={LitBindingKind::texture,"generated/lit-test.dds",{0,0,0,1},Json::object()};
    input.material.bindings[1].constant={0,0,1,1};
    input.material.bindings[2].constant={0.5f,0,0,1};
    input.material.bindings[3].constant={0,0,0,1};
    input.material.bindings[4].constant={1,0,0,1}; input.textures[0]=s.diffuse;
    a.base.surfaces.push_back(std::move(s)); a.inputs.push_back(std::move(input));
    a.evidence=Json::Object{{"fixture","generated in memory; no NIF/CDB/game reads"}}; return a;
}
LitRenderOptions options() {
    LitRenderOptions o; o.frame.width=65; o.frame.height=49;
    o.frame.camera.yaw_degrees=0; o.frame.camera.pitch_degrees=0;
    o.frame.camera.target=Vec3{}; o.frame.camera.vertical_span=3;
    o.studio.direction_to_light={0,-1,0}; o.studio.direct_radiance={1,1,1};
    o.studio.environment_samples=16; return o;
}
size_t center(const LitRenderOptions& o) {return (size_t(o.frame.height/2)*o.frame.width+o.frame.width/2)*4;}
LitRenderResult capture(const std::filesystem::path& root,const std::string& label,const LitAsset& a,const LitRenderOptions& o) {
    auto r=render_lit_warp(a,o); const auto count=size_t(o.frame.width)*o.frame.height*4;
    require(r.display.rgba.size()==count && r.linear_hdr.size()==count && r.normal_roughness.size()==count &&
        r.diffuse.size()==count && r.specular.size()==count,"five output sizes");
    for(size_t i=0;i<count;++i) {
        require(std::isfinite(r.linear_hdr[i]) && std::isfinite(r.normal_roughness[i]) &&
            std::isfinite(r.diffuse[i]) && std::isfinite(r.specular[i]),"nonfinite GPU result");
        if(i%4==3) require(r.display.rgba[i]==255,"display alpha must be opaque including background");
    }
    const auto c=center(o); numeric_close(r.linear_hdr[c+3],1); // Coverage, even for black material/light.
    for(size_t k=0;k<4;++k) {
        numeric_close(r.linear_hdr[k],0); numeric_close(r.normal_roughness[k],0); numeric_close(r.diffuse[k],0); numeric_close(r.specular[k],0);
    }
    require(r.metadata["passes"]["lighting_draws"]==Json(1u),"lighting is not one draw");
    require(r.metadata["passes"]["lighting_vertices"]==Json(3u),"lighting is not fullscreen triangle");
    require(r.metadata["passes"]["sample_count"]==Json(1u),"multisample violates work bound");
    bytes(root/(label+".rgba8"),r.display.rgba.data(),count);
    for(const auto& [suffix,data]:std::array<std::pair<const char*,const std::vector<float>*>,4>{{
        {"linear-hdr",&r.linear_hdr},{"normal-roughness",&r.normal_roughness},{"diffuse",&r.diffuse},{"specular",&r.specular}}})
        bytes(root/(label+"."+suffix+".rgba32f"),data->data(),data->size()*sizeof(float));
    json(root/(label+".json"),r.metadata);
    return r;
}
void bind_texture(LitAsset& a,size_t role,std::shared_ptr<DdsTexture> t) {
    a.inputs[0].textures[role]=std::move(t); a.inputs[0].material.bindings[role].kind=LitBindingKind::texture;
    a.inputs[0].material.bindings[role].logical_path="generated/lit-test.dds";
}
void normal_cases(const std::filesystem::path& root) {
    auto o=options(); o.studio.environment_strength=0;
    for(float sign:{-1.f,1.f}) for(size_t axis:{size_t(0),size_t(1)}) for(int component:{-127,127}) {
        auto a=plane(sign); bind_texture(a,1,map(TextureFormat::Bc5Snorm,axis==0?component:0,axis==1?component:0));
        o.overrides.normal_strength=0.5f;
        const auto name="signed-"+std::to_string(int(sign))+"-"+std::to_string(axis)+"-"+std::to_string(component);
        auto r=capture(root,name,a,o); auto c=center(o);
        numeric_close(r.normal_roughness[c],axis==0?component/254.:0);
        numeric_close(r.normal_roughness[c+1],-std::sqrt(0.75));
        numeric_close(r.normal_roughness[c+2],axis==1?sign*component/254.:0);
    }
    auto a=plane(); bind_texture(a,1,map(TextureFormat::Bc5Snorm,0,0));
    bind_texture(a,2,map(TextureFormat::Bc4Unorm,0)); bind_texture(a,3,map(TextureFormat::Bc4Unorm,255));
    auto r=capture(root,"bc-endpoints",a,o); auto c=center(o);
    numeric_close(r.normal_roughness[c+3],0); numeric_close(r.diffuse[c+3],1); // rough raw; metal W
    for(size_t k=0;k<3;++k) numeric_close(r.diffuse[c+k],0);
    // Nonuniform affine transform: this normal requires inverse-transpose,
    // and the nonorthogonal tangent requires Gram-Schmidt after transformation.
    a=plane(); a.base.surfaces[0].world.m[0]=2; a.base.surfaces[0].world.m[5]=0.5f;
    for(auto& f:a.inputs[0].frames) f.normal={0.6f,-0.8f,0};
    r=capture(root,"inverse-transpose",a,o);
    const double length=std::sqrt(0.3*0.3+1.6*1.6); c=center(o);
    numeric_close(r.normal_roughness[c],0.3/length); numeric_close(r.normal_roughness[c+1],-1.6/length);
    a=plane(); a.base.surfaces[0].material.two_sided=true; a.inputs[0].material.base=a.base.surfaces[0].material;
    for(size_t i=0;i<a.base.surfaces[0].indices.size();i+=3) std::swap(a.base.surfaces[0].indices[i+1],a.base.surfaces[0].indices[i+2]);
    r=capture(root,"two-sided-back-z-only",a,o); numeric_close(r.normal_roughness[center(o)+1],1);
}
void negatives() {
    const auto base=plane(); const auto good=options();
    auto bad=good;
    for(uint32_t s:{0u,513u,UINT32_MAX}) {bad=good; bad.studio.environment_samples=s; rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");}
    bad=good; bad.studio.direction_to_light={}; rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.studio.direct_radiance.x=-1; rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.studio.direct_strength=-1; rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.studio.environment_strength=-1; rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.studio.exposure_ev=std::numeric_limits<float>::infinity(); rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.studio.environment_yaw_degrees=std::numeric_limits<float>::quiet_NaN(); rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.overrides.normal_strength=1.01f; rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.overrides.occlusion=-0.01f; rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.overrides.roughness=std::numeric_limits<float>::quiet_NaN(); rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.view=static_cast<LitView>(99); rejects([&]{render_lit_warp(base,bad);},"invalid_arguments");
    bad=good; bad.limits.max_environment_evaluations=2*66*50*16-1;
    rejects([&]{render_lit_warp(base,bad);},"resource_limit"); require(bad.studio.environment_samples==16,"silent S reduction");
    bad=good; bad.limits.max_target_readback_bytes=1; rejects([&]{render_lit_warp(base,bad);},"resource_limit");
    bad=good; bad.limits.max_upload_bytes=1; rejects([&]{render_lit_warp(base,bad);},"resource_limit");
    bad=good; bad.frame.width=UINT32_MAX; rejects([&]{render_lit_warp(base,bad);},"resource_limit");
    bad=good; bad.frame.device="hardware"; rejects([&]{render_lit_warp(base,bad);},"unsupported_feature");
    auto a=base; a.inputs.clear(); rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].frames.pop_back(); rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].frames[0].normal={}; rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].frames[0].tangent=a.inputs[0].frames[0].normal; rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].frames[0].handedness=0; rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].frames[0].normal.x=std::numeric_limits<float>::infinity(); rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.base.surfaces[0].world.m[0]=0; rejects([&]{render_lit_warp(a,good);},"negative_determinant");
    a=base; a.base.surfaces[0].world.m[0]=-1; rejects([&]{render_lit_warp(a,good);},"negative_determinant");
    a=base; a.base.surfaces[0].indices[0]=99; rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.base.surfaces[0].world.m[3]=std::numeric_limits<float>::quiet_NaN(); rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.base.surfaces[0].world.m[12]=1; rejects([&]{render_lit_warp(a,good);},"unsupported_feature");
    a=base; a.inputs[0].material.bindings[0].kind=LitBindingKind::authored_constant;
    rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; bind_texture(a,1,map(TextureFormat::Bc4Unorm,127));
    require(a.inputs[0].material.bindings[1].kind==LitBindingKind::texture,"negative normal fixture must bind a texture");
    require(a.inputs[0].textures[1] && a.inputs[0].textures[1]->format==TextureFormat::Bc4Unorm,
        "negative normal fixture must use BC4 UNORM");
    rejects([&]{render_lit_warp(a,good);},"unsupported_format");
    a=base; a.inputs[0].textures[2]=map(TextureFormat::Bc4Unorm,127); rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].material.bindings[2].constant[0]=-1; rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].material.bindings[2].kind=static_cast<LitBindingKind>(99); rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.inputs[0].material.normal_strength=2; rejects([&]{render_lit_warp(a,good);},"malformed_input");
    a=base; a.base.unsupported_features.push_back("controller"); rejects([&]{render_lit_warp(a,good);},"unsupported_feature");
    a=base; a.base.surfaces[0].material.alpha_blend=true; rejects([&]{render_lit_warp(a,good);},"unsupported_feature");
    a=base; auto t=map(TextureFormat::Rgba8); t->mips[0].row_pitch=1;
    a.inputs[0].textures[0]=a.base.surfaces[0].diffuse=t; rejects([&]{render_lit_warp(a,good);},"malformed_input");
}
}
int wmain(int argc,wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
    try {
        require(argc==2,"usage: bgs_scene_lit_render_tests NEW_OWNED_DIR");
        output_path_cases();
        const auto root=checked_root(argv[1]); OwnedOutput output(root); const auto& work=output.staging_path();
        try {
        auto defaults=lit_settings_to_json(LitRenderOptions{});
        require(defaults["environment_samples"]["effective"]==Json(64u) &&
            defaults["environment_samples"]["source"]==Json("default"),"public studio defaults");
        auto settings=options(); settings.overrides.metalness=1;
        const auto receipt=lit_settings_to_json(settings);
        auto readable_receipt=receipt;
        require(readable_receipt["environment_samples"]["effective"]==Json(16u) &&
            readable_receipt["environment_samples"]["source"]==Json("caller_override") &&
            readable_receipt["overrides"]["metalness"]["source"]==Json("diagnostic_override"),"effective settings receipt");
        json(work/"settings-defaults.json",defaults); json(work/"settings-overrides.json",receipt);
        negatives(); normal_cases(work);
        auto a=plane(); auto o=options(); const auto c=center(o);
        o.studio.environment_strength=0;
        auto r=capture(work,"direct-analytic",a,o);
        // Independent closed form for aligned N=V=L, rho=.5, F=.04:
        // D=16/pi, G=1, spec=F*D/4, diffuse=(1-F)*linear(128)/pi.
        const double color=std::pow((128./255.+.055)/1.055,2.4);
        for(size_t k=0;k<3;++k) {numeric_close(r.specular[c+k],.16/std::numbers::pi); numeric_close(r.diffuse[c+k],.96*color/std::numbers::pi);}
        o.limits.max_environment_evaluations=2*66*50*16;
        capture(work,"quad-budget-exact-boundary",a,o);
        o.limits=LitLimits{};
        auto doubled=a; doubled.base.surfaces.push_back(a.base.surfaces[0]); doubled.inputs.push_back(a.inputs[0]);
        o.studio.environment_strength=1;
        auto single=capture(work,"environment-single",a,o), twice=capture(work,"environment-coplanar-duplicate",doubled,o);
        require(single.linear_hdr==twice.linear_hdr && single.normal_roughness==twice.normal_roughness &&
            single.diffuse==twice.diffuse && single.specular==twice.specular,"overdraw changed final G-buffer lighting");
        require(single.metadata["budgets"]["environment_evaluations"]==twice.metadata["budgets"]["environment_evaluations"],"overdraw changed work bound");
        require(single.metadata["passes"]["lighting_ps_invocations"]==twice.metadata["passes"]["lighting_ps_invocations"],"overdraw changed lighting invocations");
        o.overrides.metalness=1; r=capture(work,"metal-one",a,o);
        for(size_t i=0;i<r.diffuse.size();i+=4) for(size_t k=0;k<3;++k) numeric_close(r.diffuse[i+k],0);
        o.studio.direct_strength=0; o.studio.environment_strength=0;
        r=capture(work,"all-light-off",a,o); for(size_t i=0;i<r.linear_hdr.size();i+=4) for(size_t k=0;k<3;++k) numeric_close(r.linear_hdr[i+k],0);
        o=options(); o.overrides.occlusion=0;
        const auto ao0=capture(work,"ao-zero",a,o); o.overrides.occlusion=1;
        const auto ao1=capture(work,"ao-one",a,o);
        require(ao0.specular[c]==ao1.specular[c] && ao0.diffuse[c]<ao1.diffuse[c],"AO must affect indirect diffuse only");
        o.studio.environment_strength=0; const auto direct_ao1=capture(work,"direct-ao-one",a,o);
        o.overrides.occlusion=0; const auto direct_ao0=capture(work,"direct-ao-zero",a,o);
        require(direct_ao0.diffuse==direct_ao1.diffuse,"AO must not shadow direct diffuse");
        bind_texture(a,1,map(TextureFormat::Bc5Snorm,127,0)); o=options(); o.overrides.normal_strength=0;
        r=capture(work,"normal-strength-zero",a,o); numeric_close(r.normal_roughness[c],0); numeric_close(r.normal_roughness[c+1],-1);
        o.overrides.normal_strength=.33f; r=capture(work,"normal-strength-033",a,o); numeric_close(r.normal_roughness[c],.33);
        a=plane();
        o=options(); o.view=LitView::base_color; o.studio.exposure_ev=9;
        r=capture(work,"base-color-no-tonemap",a,o); for(size_t k=0;k<3;++k) require(r.display.rgba[c+k]==128,"base sRGB roundtrip");
        o.view=LitView::world_normal; r=capture(work,"normal-debug",a,o);
        require(std::abs(int(r.display.rgba[c])-128)<=1 && r.display.rgba[c+1]==0 && std::abs(int(r.display.rgba[c+2])-128)<=1,"normal debug double sRGB");
        o.view=LitView::roughness; r=capture(work,"roughness-debug",a,o); require(std::abs(int(r.display.rgba[c])-128)<=1,"scalar debug double sRGB");
        o.view=LitView::metalness; r=capture(work,"metalness-debug",a,o); require(r.display.rgba[c]==0,"metalness debug");
        o=options(); o.studio.environment_strength=0; o.overrides.metalness=1; o.overrides.roughness=.1f;
        const auto low=capture(work,"rough-low-aligned",a,o); o.overrides.roughness=.8f;
        const auto high=capture(work,"rough-high-aligned",a,o); require(low.specular[c]>high.specular[c],"GGX aligned peak");
        o.studio.direction_to_light={0.8f,-0.6f,0}; o.overrides.roughness=.1f;
        const auto low_side=capture(work,"rough-low-off-axis",a,o); o.overrides.roughness=.8f;
        const auto high_side=capture(work,"rough-high-off-axis",a,o); require(high_side.specular[c]>low_side.specular[c],"GGX broader off-axis lobe");
        o.overrides.roughness=0; const auto zero_rough=capture(work,"rough-zero-clamp",a,o);
        o.overrides.roughness=.045f; const auto min_rough=capture(work,"rough-min-clamp",a,o);
        require(zero_rough.linear_hdr==min_rough.linear_hdr,"lower BRDF roughness clamp");
        o.overrides.roughness=1; const auto one_rough=capture(work,"rough-one-clamp",a,o);
        o.overrides.roughness=.95f; const auto max_rough=capture(work,"rough-max-clamp",a,o);
        require(one_rough.linear_hdr==max_rough.linear_hdr,"upper BRDF roughness clamp");
        o=options(); o.studio.direct_strength=0;
        const auto yaw0=capture(work,"environment-yaw-zero",a,o); o.studio.environment_yaw_degrees=90;
        const auto yaw90=capture(work,"environment-yaw-90",a,o);
        require(yaw0.linear_hdr!=yaw90.linear_hdr,"environment yaw did not change radiance lookup");
        o=options(); o.studio.exposure_ev=0; const auto ev0=capture(work,"exposure-zero",a,o);
        o.studio.exposure_ev=2; const auto ev2=capture(work,"exposure-two",a,o);
        require(ev0.linear_hdr==ev2.linear_hdr,"exposure contaminated HDR");
        bytes(work/"fixture.vertex20",a.base.surfaces[0].vertices.data(),a.base.surfaces[0].vertices.size()*sizeof(Vertex));
        bytes(work/"fixture.frame28",a.inputs[0].frames.data(),a.inputs[0].frames.size()*sizeof(ShadingFrame));
        bytes(work/"fixture.index32",a.base.surfaces[0].indices.data(),a.base.surfaces[0].indices.size()*sizeof(uint32_t));
        json(work/"summary.json",Json::Object{{"ok",true},{"scope","synthetic mechanism only; independent numerical qualification remains external"},
            {"provider_reads",0},{"nif_identity_fabricated",false},{"controller_layer_alpha_support",false}});
        output.publish(); std::cout<<"lit renderer synthetic checks completed\n"; return 0;
        } catch(const Error& e) {
            json(work/"failure.json",Json::Object{{"ok",false},{"code",e.code()},{"message",e.what()},{"context",e.context()}});
            output.publish(); throw;
        } catch(const std::exception& e) {
            json(work/"failure.json",Json::Object{{"ok",false},{"message",e.what()}}); output.publish(); throw;
        }
    } catch(const Error& e) { std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<"\n"; return 1; }
    catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
#else
int main() { std::cerr<<"Windows-only lit renderer tests; no filesystem effects\n"; return 1; }
#endif
