#include "bgs_scene/lit_render.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <numbers>
#ifdef _WIN32
#include <Windows.h>
using namespace bgs::scene;
namespace {
void require(bool pass,const char* why){if(!pass) throw std::runtime_error(why);}
void close_value(double value,double expected,double tolerance=3e-5){require(std::isfinite(value) && std::abs(value-expected)<=tolerance,"draw numeric mismatch");}
template<class F> void rejects(F action,const char* code,std::optional<size_t> ordinal={}) {
    try{action();}catch(const Error& e){require(e.code()==code,e.what()); if(ordinal){auto c=e.context(); require(c["flat_draw_index"]==Json(*ordinal),"wrong flat draw error index");} return;}
    throw std::runtime_error(std::string("missing error: ")+code);
}
std::filesystem::path checked_root(const std::filesystem::path& root){
    const auto drive=root.root_name().wstring();
    require(root.is_absolute() && drive.size()==2 && drive[1]==L':' &&
        ((drive[0]>=L'A' && drive[0]<=L'Z') || (drive[0]>=L'a' && drive[0]<=L'z')),"local absolute new owned output required");
    size_t depth=0;
    for(const auto& part:root.relative_path()){
        const auto n=part.wstring(); require(!n.empty() && n!=L"." && n!=L".." && n.back()!=L'.' && n.back()!=L' ' &&
            n.find_first_of(L"<>:\"|?*")==std::wstring::npos && std::none_of(n.begin(),n.end(),[](wchar_t c){return c<32;}),"unsafe component"); ++depth;
    }
    require(depth>=3,"root/shallow output refused");
    for(auto p=root.parent_path();;p=p.parent_path()){
        const auto a=GetFileAttributesW(p.c_str()); require(a!=INVALID_FILE_ATTRIBUTES && (a&FILE_ATTRIBUTE_DIRECTORY) && !(a&FILE_ATTRIBUTE_REPARSE_POINT),"existing non-reparse parent required");
        if(p==p.root_path())break;
    }
    require(std::filesystem::canonical(root.parent_path())==root.parent_path(),"canonical parent required");
    const auto a=GetFileAttributesW(root.c_str()); const auto error=GetLastError();
    require(a==INVALID_FILE_ATTRIBUTES && error==ERROR_FILE_NOT_FOUND,"destination must be new"); return root;
}
void bytes(const std::filesystem::path& p,const void* data,size_t size){
    HANDLE h=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr); require(h!=INVALID_HANDLE_VALUE,"exclusive create failed");
    struct Close{HANDLE h;~Close(){CloseHandle(h);}}close{h}; require(size<=MAXDWORD,"oversized test output"); DWORD written{};
    require(WriteFile(h,data,static_cast<DWORD>(size),&written,nullptr) && written==size,"write failed");
}
void json(const std::filesystem::path& p,const Json& value){const auto s=value.dump();bytes(p,s.data(),s.size());}
std::shared_ptr<DdsTexture> texture(){
    auto f=std::make_shared<FileData>();f->bytes.resize(128);
    auto word=[&](size_t at,uint32_t v){for(size_t k=0;k<4;++k)f->bytes[at+k]=uint8_t(v>>(8*k));};
    word(0,0x20534444);word(4,124);word(8,0x100f);word(12,4);word(16,4);word(20,16);word(76,32);word(80,0x41);word(88,32);
    word(92,0xff);word(96,0xff00);word(100,0xff0000);word(104,0xff000000);word(108,0x1000);
    for(size_t i=0;i<16;++i)f->bytes.insert(f->bytes.end(),{128,128,128,17});
    f->source.logical_path="generated/draw-view.dds";f->source.size=f->bytes.size();f->source.sha256=sha256(f->bytes);
    auto t=std::make_shared<DdsTexture>();t->file=f;t->format=TextureFormat::Rgba8;t->width=t->height=4;t->mips.push_back({4,4,16,128,64});return t;
}
LitAsset source(bool file_color=false){
    LitAsset a; a.base.game="synthetic";Surface s;s.block_index=7;s.name=file_color?"source-B":"source-A";
    s.vertices={{{-1,0,1},{0,0}},{{1,0,1},{1,0}},{{1,0,-1},{1,1}},{{-1,0,-1},{0,1}}};s.indices={0,2,1,0,3,2};
    LitSurfaceInputs in;in.frames.assign(4,{{0,-1,0},{1,0,0},1});
    in.material.bindings[0].kind=LitBindingKind::authored_constant;in.material.bindings[0].constant={.3f,.4f,.5f,1};
    in.material.bindings[1].constant={0,0,1,1};in.material.bindings[2].constant={.5f,0,0,1};in.material.bindings[3].constant={0,0,0,1};in.material.bindings[4].constant={1,0,0,1};
    if(file_color){s.diffuse=texture();in.textures[0]=s.diffuse;s.material.diffuse_logical="generated/draw-view.dds";
        in.material.bindings[0].kind=LitBindingKind::texture;in.material.bindings[0].logical_path=s.material.diffuse_logical;}
    in.material.base=s.material;a.base.surfaces.push_back(s);a.inputs.push_back(in);
    a.evidence=Json::Object{{"fixture",file_color?"B independent source; same block7":"A independent source; same block7"},{"real_NIF_claim",false}};return a;
}
LitRenderOptions options(){LitRenderOptions o;o.frame.width=129;o.frame.height=97;o.frame.camera.yaw_degrees=0;o.frame.camera.pitch_degrees=0;
    o.frame.camera.target=Vec3{};o.frame.camera.vertical_span=6;o.studio.direction_to_light={0,-1,0};o.studio.direct_radiance={1,1,1};o.studio.environment_strength=0;return o;}
size_t point(const LitRenderOptions& o,double x,double z){
    const double span=*o.frame.camera.vertical_span,wide=span*o.frame.width/o.frame.height;
    const auto col=static_cast<size_t>((x/wide+.5)*o.frame.width),row=static_cast<size_t>((.5-z/span)*o.frame.height);
    require(col<o.frame.width && row<o.frame.height,"probe outside frame");return (row*o.frame.width+col)*4;
}
Json matrix(const Mat4& m){Json a=Json::array();for(auto x:m.m)a.push_back(x);return a;}
template<class T> std::string payload_hash(const std::vector<T>& values){return sha256(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(values.data()),values.size()*sizeof(T)));}
void direct_probe(const LitRenderResult& result,size_t p,const std::array<double,3>& base,double nv){
    // This fixture has V=L=-Y, metal0 and rho=.5. Independent double closed
    // form includes the effective normal, not a GPU-derived expected normal.
    const double a2=.0625,denom=nv*nv*(a2-1)+1,d=a2/(std::numbers::pi*denom*denom);
    const double g1=2*nv/(nv+std::sqrt(a2+(1-a2)*nv*nv)),spec=.01*d*g1*g1/nv;
    close_value(result.linear_hdr[p+3],1);
    for(size_t k=0;k<3;++k){const double diffuse=.96*base[k]*nv/std::numbers::pi;
        close_value(result.diffuse[p+k],diffuse);close_value(result.specular[p+k],spec);close_value(result.linear_hdr[p+k],diffuse+spec);}
}
void same_pixels(const LitRenderResult& a,const LitRenderResult& b){
    require(a.display.width==b.display.width && a.display.height==b.display.height && a.display.rgba==b.display.rgba &&
        a.linear_hdr==b.linear_hdr && a.normal_roughness==b.normal_roughness && a.diffuse==b.diffuse && a.specular==b.specular,"wrapper/view or order pixels differ");
}
void save(const std::filesystem::path& root,const std::string& name,const LitRenderResult& r){
    const size_t count=size_t(r.display.width)*r.display.height*4;require(r.display.rgba.size()==count,"RGBA size");
    for(const auto* v:{&r.linear_hdr,&r.normal_roughness,&r.diffuse,&r.specular}){require(v->size()==count,"float size");for(float x:*v)require(std::isfinite(x),"nonfinite float output");}
    for(size_t k=3;k<count;k+=4)require(r.display.rgba[k]==255,"opaque alpha");
    bytes(root/(name+".rgba8"),r.display.rgba.data(),count);
    for(const auto& [suffix,v]:std::array<std::pair<const char*,const std::vector<float>*>,4>{{
        {"hdr",&r.linear_hdr},{"normal-roughness",&r.normal_roughness},{"diffuse",&r.diffuse},{"specular",&r.specular}}})bytes(root/(name+"."+suffix+".rgba32f"),v->data(),v->size()*sizeof(float));
    write_png_rgba(root/(name+".png"),r.display);json(root/(name+".json"),r.metadata);
}
std::vector<uint8_t> read_bytes(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary|std::ios::ate);require(bool(f),"read own PNG");
    const auto size=f.tellg();require(size>=0 && size<16*1024*1024,"PNG bound");std::vector<uint8_t> b(static_cast<size_t>(size));f.seekg(0);f.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(b.size()));require(bool(f),"PNG read failed");return b;}
void identity(const std::filesystem::path& root){
    auto a=source(true);a.base.surfaces[0].world.m[0]=1.25f;a.base.surfaces[0].world.m[4]=.2f;a.base.surfaces[0].world.m[3]=.6f;
    LitDrawView view{&a.base.surfaces[0],&a.inputs[0],a.base.surfaces[0].world};auto o=options();
    for(bool automatic:{false,true}){
        if(automatic){o.frame.camera.target.reset();o.frame.camera.vertical_span.reset();}
        const auto name=automatic?"identity-auto":"identity-locked";
        auto old=render_lit_warp(a,o),draw=render_lit_draws_warp(std::span<const LitDrawView>(&view,1),o);same_pixels(old,draw);
        require(old.metadata["asset_evidence"]==a.evidence,"old wrapper source evidence lost");
        require(draw.metadata["input_scope"]==Json("borrowed-lit-draw-views"),"new API must have its own scope");
        require(old.metadata["camera"]["view_clip_matrix"]==draw.metadata["camera"]["view_clip_matrix"],"camera extraction changed math");
        save(root,std::string(name)+"-wrapper",old);save(root,std::string(name)+"-views",draw);
        require(read_bytes(root/(std::string(name)+"-wrapper.png"))==read_bytes(root/(std::string(name)+"-views.png")),"PNG mismatch");
    }
    a.base.unsupported_features.push_back("controller");rejects([&]{render_lit_warp(a,options());},"unsupported_feature");
    a.base.unsupported_features.clear();a.inputs.clear();rejects([&]{render_lit_warp(a,options());},"malformed_input");
}
void controls(const std::filesystem::path& root){
    auto a=source(),b=source(true);auto& sa=a.base.surfaces[0];auto& sb=b.base.surfaces[0];
    sa.world.m={2,0,0,1, .4f,1,0,.2f, 0,0,.75f,-.1f, 0,0,0,1};
    a.inputs[0].material.bindings[1].constant={.5f,0,1,1};a.inputs[0].material.color_transform.operation=LitColorOperation::multiply;
    a.inputs[0].material.color_transform.linear_tint={.7f,.8f,.9f,.25f};
    sb.world.m={.8f,0,0,.25f, 0,1,0,.2f, 0,0,.9f,.1f, 0,0,0,1};
    b.inputs[0].material.color_transform.operation=LitColorOperation::lerp;b.inputs[0].material.color_transform.linear_tint={.8f,.1f,.3f,.25f};
    constexpr double c=.86602540378443864676,s=.5;
    Mat4 placement;placement.m={float(c),float(-s),0,-2.3f,float(s),float(c),0,-1.4f,0,0,1,.1f,0,0,0,1};
    const auto world=multiply(placement,sa.world);
    // Explicit expected P*root: independent scalar expressions, not an answer
    // copied from the backend/scene metadata. Root translation occurs once.
    Mat4 expected;expected.m={float(2*c-.4*s),float(-s),0,float(c-.2*s-2.3),float(2*s+.4*c),float(c),0,float(s+.2*c-1.4),0,0,.75f,0,0,0,0,1};
    for(size_t k=0;k<16;++k)close_value(world.m[k],expected.m[k],2e-7);
    require(multiply(sa.world,placement).m!=world.m,"noncommuting fixture did not discriminate reversed multiplication");
    Mat4 p2;p2.m[3]=1.8f;p2.m[7]=.6f;p2.m[11]=-.1f;const auto bworld=multiply(p2,sb.world);
    auto second=world;second.m[3]+=3.1f;second.m[7]-=1;
    std::array<LitDrawView,3> views{{{&sa,&a.inputs[0],world},{&sb,&b.inputs[0],bworld},{&sa,&a.inputs[0],second}}};
    const auto before_a=sa.world.m,before_b=sb.world.m;const auto* vertices=sa.vertices.data();const auto* frames=a.inputs[0].frames.data();
    const auto a_vertices=payload_hash(sa.vertices),a_indices=payload_hash(sa.indices),a_frames=payload_hash(a.inputs[0].frames);
    const auto b_vertices=payload_hash(sb.vertices),b_indices=payload_hash(sb.indices),b_frames=payload_hash(b.inputs[0].frames);
    auto o=options();auto result=render_lit_draws_warp(views,o);save(root,"three-views",result);
    require(result.metadata["passes"]["geometry_draws"]==Json(size_t(3)) && result.metadata["passes"]["lighting_draws"]==Json(1u),"draw topology");
    require(result.metadata["draw_view_budget"]["geometry_payload_bytes"]==Json(uint64_t(648)) &&
        result.metadata["draw_view_budget"]["texture_payload_bytes"]==Json(uint64_t(64)) &&
        result.metadata["budgets"]["upload_bytes"]==Json(uint64_t(1144)),"geometry per draw, texture per pointer/role budget");
    require(result.metadata["effective_world_matrices"]==Json(Json::Array{matrix(world),matrix(bworld),matrix(second)}),"uploaded world receipts differ from views");
    const auto probe=point(o,expected.m[3],0);
    const double length=std::sqrt(1.04),nx=(.2*c+s)/length,ny=(.2*s-c)/length;
    const double tx=-ny,ty=nx,z=std::sqrt(.75);
    close_value(result.normal_roughness[probe],.5*tx+z*nx);close_value(result.normal_roughness[probe+1],.5*ty+z*ny);close_value(result.normal_roughness[probe+2],0);
    direct_probe(result,probe,{.3*.7,.4*.8,.5*.9},-(.5*ty+z*ny));
    const double gray=std::pow((128./255.+.055)/1.055,2.4);
    direct_probe(result,point(o,bworld.m[3],.85),{gray*.75+.8*.25,gray*.75+.1*.25,gray*.75+.3*.25},1);
    // Strictly depth-separated where projections overlap; no coplanar-tie rule.
    auto reverse=views;std::reverse(reverse.begin(),reverse.end());auto reordered=render_lit_draws_warp(reverse,o);same_pixels(result,reordered);save(root,"three-reversed",reordered);
    const auto isolated=render_lit_draws_warp(std::span<const LitDrawView>(&views[2],1),o);
    const auto front=point(o,second.m[3],0);for(size_t k=0;k<4;++k)close_value(result.linear_hdr[front+k],isolated.linear_hdr[front+k]);
    save(root,"front-isolated",isolated);
    auto fitted=o;fitted.frame.camera.target.reset();fitted.frame.camera.vertical_span.reset();auto af=render_lit_draws_warp(views,fitted);save(root,"auto-fit-effective-worlds",af);
    // Independent scalar corner extrema for these XZ planes. Round each
    // transformed corner to float before taking its bound, as the DTO requires;
    // a double unrounded corner is not the actual stored float point.
    const float min_x=std::min({world.m[3]-std::abs(world.m[0]),bworld.m[3]-std::abs(bworld.m[0]),second.m[3]-std::abs(second.m[0])});
    const float max_x=std::max({world.m[3]+std::abs(world.m[0]),bworld.m[3]+std::abs(bworld.m[0]),second.m[3]+std::abs(second.m[0])});
    const float min_y=std::min({world.m[7]-std::abs(world.m[4]),bworld.m[7],second.m[7]-std::abs(second.m[4])});
    const float max_y=std::max({world.m[7]+std::abs(world.m[4]),bworld.m[7],second.m[7]+std::abs(second.m[4])});
    require(af.metadata["camera"]["target"]==Json(Json::Array{float((double(min_x)+max_x)/2),float((double(min_y)+max_y)/2),0.f}),
        "auto camera did not use effective bounds");
    require(sa.world.m==before_a && sb.world.m==before_b && sa.vertices.data()==vertices && a.inputs[0].frames.data()==frames,"borrowed source mutated");
    require(payload_hash(sa.vertices)==a_vertices && payload_hash(sa.indices)==a_indices && payload_hash(a.inputs[0].frames)==a_frames &&
        payload_hash(sb.vertices)==b_vertices && payload_hash(sb.indices)==b_indices && payload_hash(b.inputs[0].frames)==b_frames,"source geometry/frame payload changed");
    // Source.world is not a second transform/validation input for direct views.
    sa.world.m[0]=std::numeric_limits<float>::quiet_NaN();auto effective_only=render_lit_draws_warp(views,o);same_pixels(result,effective_only);sa.world.m=before_a;
    auto flat=source();LitDrawView rotated{&flat.base.surfaces[0],&flat.inputs[0],placement};rotated.world.m[3]=0;rotated.world.m[7]=0;
    flat.inputs[0].material.bindings[1].constant={0,.5f,1,1};for(auto& f:flat.inputs[0].frames)f.handedness=-1;
    auto signed_normal=render_lit_draws_warp(std::span<const LitDrawView>(&rotated,1),o);const auto origin=point(o,0,.1);
    close_value(signed_normal.normal_roughness[origin],z*s);close_value(signed_normal.normal_roughness[origin+1],-z*c);close_value(signed_normal.normal_roughness[origin+2],-.5);
    save(root,"rotated-negative-handedness",signed_normal);
    // Actual DDS identity, not logical name, determines dedup. Different
    // independently allocated bytes with the same name remain two resources.
    auto distinct=source(true);LitDrawView d0{&sb,&b.inputs[0],bworld},d1{&distinct.base.surfaces[0],&distinct.inputs[0],world};
    std::array<LitDrawView,2> pair{{d0,d1}};auto distinct_result=render_lit_draws_warp(pair,o);
    require(distinct_result.metadata["draw_view_budget"]["texture_payload_bytes"]==Json(uint64_t(128)),"logical-name dedup is forbidden");
    pair[1]={&sb,&b.inputs[0],world};auto shared=render_lit_draws_warp(pair,o);
    require(shared.metadata["draw_view_budget"]["texture_payload_bytes"]==Json(uint64_t(64)),"shared actual DDS role was uploaded twice");
}
void negatives(){
    auto a=source(),b=source(true);auto o=options();LitDrawView good{&a.base.surfaces[0],&a.inputs[0],a.base.surfaces[0].world};
    std::array<LitDrawView,2> views{{good,good}};
    rejects([&]{render_lit_draws_warp({},o);},"malformed_input");
    views[1].surface=nullptr;rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);views[1]=good;
    views[1].inputs=nullptr;rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);views[1]=good;
    views[1].world.m[0]=0;rejects([&]{render_lit_draws_warp(views,o);},"negative_determinant",1);views[1]=good;
    views[1].world.m[0]=-1;rejects([&]{render_lit_draws_warp(views,o);},"negative_determinant",1);views[1]=good;
    views[1].world.m[12]=1;rejects([&]{render_lit_draws_warp(views,o);},"unsupported_feature",1);views[1]=good;
    views[1].world.m[3]=std::numeric_limits<float>::infinity();rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);views[1]=good;
    views[1].world.m[0]=1e30f;rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);views[1]=good;
    auto bad=a.inputs[0];bad.frames.pop_back();views[1].inputs=&bad;rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);
    bad=a.inputs[0];bad.material.base.alpha_test=true;rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);
    bad=a.inputs[0];bad.material.bindings[0].kind=LitBindingKind::reference_default;rejects([&]{render_lit_draws_warp(views,o);},"unsupported_feature",1);
    bad=a.inputs[0];bad.frames[0].tangent=bad.frames[0].normal;rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);
    views[1]=good;views[1].inputs=&b.inputs[0];rejects([&]{render_lit_draws_warp(views,o);},"malformed_input",1);
    auto limited=o;limited.limits.max_upload_bytes=863;views[1]=good;rejects([&]{render_lit_draws_warp(views,limited);},"resource_limit",1);
    limited=o;limited.limits.max_environment_evaluations=1;rejects([&]{render_lit_draws_warp(views,limited);},"resource_limit");
    std::vector<LitDrawView> huge(4097);rejects([&]{render_lit_draws_warp(huge,o);},"resource_limit");
}
}
int wmain(int argc,wchar_t** argv){
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
    try{require(argc==2,"usage: bgs_scene_lit_draw_render_tests NEW_OWNED_OUTPUT");const auto root=checked_root(argv[1]);OwnedOutput output(root);const auto& work=output.staging_path();
        try{negatives();identity(work);controls(work);json(work/"summary.json",Json::Object{{"ok",true},{"scope","synthetic borrowed-view mechanism; real instance/old GPU acceptance remains parent-owned"}});output.publish();return 0;}
        catch(const Error& e){json(work/"failure.json",Json::Object{{"ok",false},{"code",e.code()},{"message",e.what()},{"context",e.context()}});output.publish();throw;}
        catch(const std::exception& e){json(work/"failure.json",Json::Object{{"ok",false},{"message",e.what()}});output.publish();throw;}
    }catch(const Error& e){std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<"\n";return 1;}
    catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
#else
int main(){std::cerr<<"Windows-only; no filesystem side effects\n";return 1;}
#endif
