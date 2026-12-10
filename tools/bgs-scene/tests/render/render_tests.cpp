#include "bgs_scene/render.hpp"
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>

using namespace bgs::scene;
namespace {
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
template<class F> void error_is(F action, const char* code) {
    try { action(); } catch (const Error& e) { require(e.code() == code, e.what()); return; }
    throw std::runtime_error(std::string("missing error: ") + code);
}
std::shared_ptr<DdsTexture> texture(TextureFormat format = TextureFormat::Rgba8) {
    auto file = std::make_shared<FileData>();
    auto t = std::make_shared<DdsTexture>(); t->file = file; t->format = format;
    t->width = t->height = format == TextureFormat::Rgba8 ? 8 : 4;
    if (format == TextureFormat::Rgba8) {
        for (unsigned y=0; y<8; ++y) for (unsigned x=0; x<8; ++x) {
            // Distinct quadrants, including a midtone and nonopaque source alpha.
            const uint8_t c[4][4]{{255,0,0,17},{0,255,0,31},{0,0,255,0},{128,128,128,255}};
            const auto& p = c[(y>=4 ? 2:0)+(x>=4 ? 1:0)];
            file->bytes.insert(file->bytes.end(),p,p+4);
        }
        t->mips.push_back({8,8,32,0,256});
    } else {
        if (format == TextureFormat::Bc3) file->bytes.insert(file->bytes.end(), {0,0,0,0,0,0,0,0});
        file->bytes.insert(file->bytes.end(), {0,248,0,248,0,0,0,0}); // RGB565 red
        t->mips.push_back({4,4,static_cast<uint32_t>(file->bytes.size()),0,file->bytes.size()});
        if (format == TextureFormat::Bc3) {
            // Deliberately different smaller mips prove real compressed mip upload/LOD.
            for (unsigned size : {2u,1u}) {
                auto offset=file->bytes.size();
                file->bytes.insert(file->bytes.end(), {0,0,0,0,0,0,0,0,224,7,224,7,0,0,0,0});
                t->mips.push_back({size,size,16,offset,16});
            }
        }
    }
    return t;
}
LoadedAsset asset(TextureFormat format = TextureFormat::Rgba8) {
    LoadedAsset a; a.game="fallout4"; Surface s; s.name="synthetic-uv-plane";
    s.material.two_sided=true; s.diffuse=texture(format);
    // Plane in XZ, viewed from -Y. UV top row is Z positive: no renderer V flip.
    s.vertices={{{-1,0,1},{0,0}},{{1,0,1},{1,0}},{{1,0,-1},{1,1}},{{-1,0,-1},{0,1}}};
    s.indices={0,1,2,0,2,3}; a.surfaces.push_back(std::move(s)); return a;
}
void file(const std::filesystem::path& p, const void* data, size_t count) {
    require(!std::filesystem::exists(p),"test output already exists");
    std::ofstream out(p,std::ios::binary); out.write(static_cast<const char*>(data),count);
    require(out.good(),"test output write failed");
}
void frame(const std::filesystem::path& root, const char* name, const LoadedAsset& a, const RenderOptions& o) {
    auto r=render_warp(a,o);
    require(r.width==o.width && r.height==o.height,"frame dimensions mismatch (empty-frame counterfactual)");
    require(r.rgba.size()==size_t(o.width)*o.height*4,"RGBA size mismatch");
    for(size_t i=3;i<r.rgba.size();i+=4) require(r.rgba[i]==255,"opaque alpha required");
    write_png_rgba(root/(std::string(name)+".png"),r);
    error_is([&]{write_png_rgba(root/(std::string(name)+".png"),r);},"output_exists");
    file(root/(std::string(name)+".rgba"),r.rgba.data(),r.rgba.size());
    auto json=r.metadata.dump(); file(root/(std::string(name)+".json"),json.data(),json.size());
}
LoadedAsset depth_asset() {
    auto a=asset(TextureFormat::Bc1);
    auto back=a.surfaces[0];
    a.surfaces[0].name="near-red"; a.surfaces[0].world.m[7]=-0.2f;
    back.name="far-green"; back.world.m[7]=0.2f;
    auto green=texture(TextureFormat::Bc1);
    auto storage=std::make_shared<FileData>(*green->file);
    storage->bytes={224,7,224,7,0,0,0,0}; green->file=storage;
    back.diffuse=green; a.surfaces.push_back(std::move(back)); return a;
}
void source_front_regression(const std::filesystem::path& root, const RenderOptions& camera) {
    // Independent source convention: normals point -Y, toward yaw0's eye.
    // Existing two-sided UV/depth fixtures above remain byte-for-byte unchanged.
    LoadedAsset source; source.game="fallout4"; Surface face;
    face.name="source-front-minus-Y"; face.diffuse=texture(TextureFormat::Bc1);
    face.material.two_sided=false;
    face.vertices={{{-1,0,1},{0,0}},{{1,0,1},{1,0}},{{1,0,-1},{1,1}},{{-1,0,-1},{0,1}}};
    face.indices={0,2,1,0,3,2};
    constexpr Vec3 authored_normal{0,-1,0};
    for (size_t i=0;i<face.indices.size();i+=3) {
        auto a=face.vertices[face.indices[i]].position;
        auto b=face.vertices[face.indices[i+1]].position;
        auto c=face.vertices[face.indices[i+2]].position;
        Vec3 u{b.x-a.x,b.y-a.y,b.z-a.z},v{c.x-a.x,c.y-a.y,c.z-a.z};
        Vec3 cross{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
        require(cross.x==0 && cross.z==0 && cross.y<0,"source-front fixture cross must point -Y");
        require(cross.x*authored_normal.x+cross.y*authored_normal.y+cross.z*authored_normal.z>0,
            "source-front fixture must agree with authored normal");
    }
    source.surfaces.push_back(face);
    auto reversed=source;
    for(size_t i=0;i<reversed.surfaces[0].indices.size();i+=3)
        std::swap(reversed.surfaces[0].indices[i+1],reversed.surfaces[0].indices[i+2]);
    Json observations=Json::array();
    auto observe=[&](const char* label,const LoadedAsset& input,const RenderOptions& options,bool visible) {
        auto result=render_warp(input,options); size_t pixels=0;
        for(size_t i=0;i<result.rgba.size();i+=4)
            pixels+=result.rgba[i]!=0 || result.rgba[i+1]!=0 || result.rgba[i+2]!=0;
        auto observation=Json::Object{{"case",label},{"expected_visible",visible},{"nonblack_pixels",pixels},
            {"authored_normal",Json::Array{0,-1,0}},{"yaw_degrees",options.camera.yaw_degrees}};
        observations.push_back(observation); std::cout<<Json(std::move(observation)).dump()<<std::endl;
        if ((pixels>0)!=visible) {
            auto text=observations.dump(); file(root/"source-front-regression.json",text.data(),text.size());
            throw std::runtime_error(std::string("source-front regression: ")+label+" visibility disagrees with independent authored normal");
        }
    };
    observe("front-minus-Y-yaw0",source,camera,true);
    observe("reversed-yaw0",reversed,camera,false);
    auto both=source; both.surfaces[0].material.two_sided=true;
    observe("two-sided-front",both,camera,true);
    both=reversed; both.surfaces[0].material.two_sided=true;
    observe("two-sided-reversed",both,camera,true);
    auto opposite=camera; opposite.camera.yaw_degrees=180;
    observe("front-from-opposite-side",source,opposite,false);
    observe("reversed-from-opposite-side",reversed,opposite,true);
    auto text=observations.dump(); file(root/"source-front-regression.json",text.data(),text.size());
}
}
int wmain(int argc,wchar_t** argv) {
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
    try {
        require(argc==2,"usage: render_tests EXPLICIT_NEW_OWNED_WORKROOT");
        auto root=std::filesystem::path(argv[1]);
        require(root.is_absolute() && root.parent_path()!=root.root_path(),"unsafe workroot");
        require(std::filesystem::exists(root.parent_path()) && !std::filesystem::exists(root),"workroot must be new with existing parent");
        std::filesystem::create_directory(root);
        auto a=asset(); RenderOptions o; o.width=320; o.height=240;
        o.camera.yaw_degrees=0; o.camera.pitch_degrees=0; o.camera.target=Vec3{}; o.camera.vertical_span=3.0f;
        source_front_regression(root,o);
        frame(root,"checker",a,o);
        a.surfaces[0].material.uv_offset={0.75f,-0.75f}; frame(root,"wrap",a,o);
        a.surfaces[0].material.wrap_u=false; frame(root,"clamp-u",a,o);
        a.surfaces[0].material.wrap_u=true; a.surfaces[0].material.wrap_v=false; frame(root,"clamp-v",a,o);
        a=asset(); a.surfaces[0].material.uv_scale={2,0.5f}; a.surfaces[0].material.uv_offset={-0.25f,0.25f}; frame(root,"scale",a,o);
        a=asset(); a.surfaces[0].world.m[3]=0.4f; a.surfaces[0].world.m[0]=0.5f; frame(root,"transform",a,o);
        a=asset(); frame(root,"bc1",asset(TextureFormat::Bc1),o); frame(root,"bc3",asset(TextureFormat::Bc3),o);
        auto mip=asset(TextureFormat::Bc3); mip.surfaces[0].material.uv_scale={4096,4096}; frame(root,"bc3-mip",mip,o);
        RenderOptions def; frame(root,"default",a,def);
        auto away=o; away.camera.target=Vec3{100,100,100}; frame(root,"away",a,away);
        auto angled=o; angled.camera.yaw_degrees=35; angled.camera.pitch_degrees=25; frame(root,"angled",a,angled);
        auto layers=depth_asset(); frame(root,"depth",layers,o);
        layers.surfaces[1].material.z_test=false; frame(root,"no-ztest",layers,o);
        layers=depth_asset(); layers.surfaces[0].material.z_write=false; frame(root,"no-zwrite",layers,o);
        layers=depth_asset(); layers.surfaces[1].world=layers.surfaces[0].world; frame(root,"equal-depth",layers,o);
        auto bad=o; bad.device="hardware"; error_is([&]{render_warp(a,bad);},"unsupported_feature");
        bad=o; bad.width=0; error_is([&]{render_warp(a,bad);},"invalid_arguments");
        bad=o; bad.width=UINT32_MAX; error_is([&]{render_warp(a,bad);},"resource_limit");
        bad=o; bad.camera.pitch_degrees=std::numeric_limits<float>::quiet_NaN(); error_is([&]{render_warp(a,bad);},"invalid_arguments");
        bad=o; bad.camera.vertical_span=-1.0f; error_is([&]{render_warp(a,bad);},"invalid_arguments");
        auto broken=a; broken.surfaces[0].indices[0]=99; error_is([&]{render_warp(broken,o);},"malformed_input");
        broken=a; broken.surfaces[0].indices.clear(); error_is([&]{render_warp(broken,o);},"malformed_input");
        broken=a; broken.surfaces[0].material.alpha_blend=true; error_is([&]{render_warp(broken,o);},"unsupported_feature");
        broken=a; broken.surfaces[0].material.alpha=0.5f; error_is([&]{render_warp(broken,o);},"unsupported_feature");
        broken=a; broken.surfaces[0].material.alpha_test=true; error_is([&]{render_warp(broken,o);},"unsupported_feature");
        broken=a; broken.surfaces[0].diffuse.reset(); error_is([&]{render_warp(broken,o);},"missing_asset");
        error_is([&]{render_warp(LoadedAsset{},o);},"malformed_input");
        bad=o; bad.camera.target=Vec3{0,std::numeric_limits<float>::infinity(),0}; error_is([&]{render_warp(a,bad);},"invalid_arguments");
        broken=a; broken.surfaces[0].world.m[0]=std::numeric_limits<float>::infinity(); error_is([&]{render_warp(broken,o);},"malformed_input");
        broken=a; auto badtex=texture(); badtex->mips[0].row_pitch=1; broken.surfaces[0].diffuse=badtex;
        error_is([&]{render_warp(broken,o);},"malformed_input");
        RenderResult invalid; invalid.width=2; invalid.height=2; error_is([&]{write_png_rgba(root/"invalid.png",invalid);},"invalid_arguments");
        require(!std::filesystem::exists(root/"invalid.png"),"invalid PNG must not publish");
        std::cout<<"{\"ok\":true,\"frames\":16,\"source_front_cases\":6,\"negative_cases\":16,\"no_overwrite_checks\":16,\"scope\":\"synthetic mechanism only\"}\n"; return 0;
    } catch(const Error& e) { std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<"\n"; return 1; }
    catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
