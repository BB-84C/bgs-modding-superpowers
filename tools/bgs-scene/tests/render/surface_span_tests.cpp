#include "bgs_scene/render.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <limits>

#ifdef _WIN32
#include <Windows.h>

using namespace bgs::scene;
namespace {
void require(bool value,const char* message) { if(!value) throw std::runtime_error(message); }
template<class F> void error_is(F action,const char* code,const char* message=nullptr) {
    try { action(); }
    catch(const Error& e) {
        require(e.code()==code,"unexpected error code");
        if(message) require(std::string_view(e.what())==message,"unexpected admission order");
        return;
    }
    throw std::runtime_error(std::string("missing error: ")+code);
}

// All filesystem checks precede the one mkdir. No default, drive-relative,
// UNC/device namespace, shallow, dot-component, existing or reparse destination.
std::filesystem::path checked_root(const std::filesystem::path& root) {
    const auto drive=root.root_name().wstring();
    require(root.is_absolute() && drive.size()==2 && drive[1]==L':' &&
        ((drive[0]>=L'A' && drive[0]<=L'Z') || (drive[0]>=L'a' && drive[0]<=L'z')),
        "workroot must be an absolute local drive path");
    size_t depth=0;
    for(const auto& part:root.relative_path()) {
        const auto name=part.wstring();
        require(!name.empty() && name!=L"." && name!=L".." &&
            name.back()!=L'.' && name.back()!=L' ' && name.find_first_of(L"<>:\"|?*")==std::wstring::npos &&
            std::none_of(name.begin(),name.end(),[](wchar_t c){return c<32;}),"unsafe workroot component");
        ++depth;
    }
    require(depth>=3,"workroot is at drive root or too shallow");
    auto parent=root.parent_path();
    for(auto ancestor=parent;;ancestor=ancestor.parent_path()) {
        auto attributes=GetFileAttributesW(ancestor.c_str());
        require(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY),
            "workroot parent and ancestors must already exist as directories");
        require(!(attributes&FILE_ATTRIBUTE_REPARSE_POINT),"workroot ancestor is a reparse point");
        if(ancestor==ancestor.root_path()) break;
    }
    require(std::filesystem::canonical(parent)==parent,"workroot parent must be canonical");
    const auto attributes=GetFileAttributesW(root.c_str());
    const auto reason=GetLastError();
    require(attributes==INVALID_FILE_ATTRIBUTES && reason==ERROR_FILE_NOT_FOUND,
        "workroot must be absent, including reparse entries");
    return root;
}
void write_file(const std::filesystem::path& path,std::span<const uint8_t> bytes) {
    require(!std::filesystem::exists(path),"test output already exists");
    std::ofstream out(path,std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    require(out.good(),"test output write failed");
}
void write_json(const std::filesystem::path& path,const Json& value) {
    const auto text=value.dump();
    write_file(path,{reinterpret_cast<const uint8_t*>(text.data()),text.size()});
}

// Real synthetic legacy RGBA8 DDS, not a texture payload posing as a header.
// The solid form is exactly 132 bytes. No provider or physical source is used.
std::shared_ptr<DdsTexture> texture(bool checker=false,std::array<uint8_t,4> solid={255,0,0,17},uint32_t solid_size=1) {
    const uint32_t size=checker?8:solid_size;
    auto file=std::make_shared<FileData>(); file->bytes.resize(128);
    auto word=[&](size_t offset,uint32_t value) {
        for(size_t i=0;i<4;++i) file->bytes[offset+i]=static_cast<uint8_t>(value>>(8*i));
    };
    word(0,0x20534444); word(4,124); word(8,0x100f);
    word(12,size); word(16,size); word(20,size*4);
    word(76,32); word(80,0x41); word(88,32);
    word(92,0xff); word(96,0xff00); word(100,0xff0000); word(104,0xff000000); word(108,0x1000);
    constexpr std::array<std::array<uint8_t,4>,4> quadrants{{{255,0,0,17},{0,255,0,31},{0,0,255,0},{128,128,128,255}}};
    for(uint32_t y=0;y<size;++y) for(uint32_t x=0;x<size;++x) {
        const auto& color=checker?quadrants[(y>=4?2:0)+(x>=4?1:0)]:solid;
        file->bytes.insert(file->bytes.end(),color.begin(),color.end());
    }
    file->source.logical_path="generated/surface-span-test.dds";
    file->source.size=file->bytes.size(); file->source.sha256=sha256(file->bytes);
    auto result=std::make_shared<DdsTexture>(); result->file=file;
    result->format=TextureFormat::Rgba8; result->width=result->height=size;
    result->mips.push_back({size,size,size*4,128,size_t(size)*size*4});
    return result;
}
Surface plane() {
    Surface s; s.block_index=7; s.name="synthetic-source-front-minus-Y";
    s.diffuse=texture(true);
    s.vertices={{{-1,0,1},{0,0}},{{1,0,1},{1,0}},{{1,0,-1},{1,1}},{{-1,0,-1},{0,1}}};
    s.indices={0,2,1,0,3,2};
    s.metadata=Json::Object{{"fixture","synthetic; no NIF or physical provider"}};
    return s;
}
void geometry_json_test(const Surface& s) {
    auto expected=Json::Object{{"block_index",7u},{"name",s.name},
        {"world_matrix",Json::Array{1.,0.,0.,0.,0.,1.,0.,0.,0.,0.,1.,0.,0.,0.,0.,1.}},
        {"vertex_count",size_t(4)},{"triangle_count",size_t(2)},
        {"positions",Json::Array{Json::Array{-1.,0.,1.},Json::Array{1.,0.,1.},Json::Array{1.,0.,-1.},Json::Array{-1.,0.,-1.}}},
        {"uvs",Json::Array{Json::Array{0.,0.},Json::Array{1.,0.},Json::Array{1.,1.},Json::Array{0.,1.}}},
        {"indices",Json::Array{0u,2u,1u,0u,3u,2u}},{"metadata",s.metadata}};
    require(surface_geometry_to_json(s).dump()==Json(expected).dump(),"geometry JSON changed fields or emitted resource provenance");
    // Geometry serialization must neither require nor dereference draw resources.
    auto geometry_only=s; geometry_only.diffuse.reset();
    geometry_only.material.metadata=Json::Object{{"not_geometry",true}};
    require(surface_geometry_to_json(geometry_only).dump()==Json(expected).dump(),"geometry helper depends on material or texture");
    // Pin the legacy surface/asset serializer independently of the new helper.
    LoadedAsset legacy; legacy.game="synthetic"; legacy.surfaces.push_back(geometry_only);
    Json source=Json::Object{{"logical_path",""},{"physical_path",""},{"size",uint64_t(0)},{"sha256",""}};
    Json surface=expected;
    surface["material"]=Json::Object{{"source",source},{"diffuse_logical",""},{"root_template",""},
        {"uv_scale",Json::Array{1.,1.}},{"uv_offset",Json::Array{0.,0.}},{"wrap_u",true},{"wrap_v",true},
        {"alpha",1.},{"alpha_blend",false},{"alpha_test",false},{"two_sided",false},
        {"z_write",true},{"z_test",true},{"metadata",geometry_only.material.metadata}};
    surface["diffuse"]=Json();
    Json expected_asset=Json::Object{{"game","synthetic"},{"nif",source},{"surface_count",size_t(1)},
        {"vertex_count",size_t(4)},{"triangle_count",size_t(2)},{"surfaces",Json::Array{surface}},
        {"required_files",Json::array()},{"world_bounds",Json::Object{{"valid",false},
            {"min",Json::Array{0.,0.,0.}},{"max",Json::Array{0.,0.,0.}}}},
        {"unsupported_features",Json::array()},{"unconsumed_features",Json::array()},{"metadata",Json()}};
    require(asset_to_json(legacy).dump()==expected_asset.dump(),"legacy geometry/material JSON serialization changed");
    auto diffuse=texture(); legacy.surfaces[0].diffuse=diffuse;
    constexpr char digits[]="0123456789abcdef"; std::string header;
    for(size_t i=0;i<128;++i) {
        auto byte=diffuse->file->bytes[i]; header+=digits[byte>>4]; header+=digits[byte&15];
    }
    surface["diffuse"]=Json::Object{{"source",Json::Object{{"logical_path","generated/surface-span-test.dds"},
            {"physical_path",""},{"size",uint64_t(132)},{"sha256",diffuse->file->source.sha256}}},
        {"format","RGBA8"},{"width",1u},{"height",1u},
        {"mips",Json::Array{Json::Object{{"width",1u},{"height",1u},{"row_pitch",4u},{"source_offset",size_t(128)},{"size_bytes",size_t(4)}}}},
        {"header_bytes",128u},{"dxgi_format",0u},{"srgb_tagged",false},
        {"srgb_authority","diffuse-role preview policy, not a legacy header tag"},{"raw_header_hex",header},{"file_eof",size_t(132)}};
    expected_asset["surfaces"]=Json::Array{surface};
    require(asset_to_json(legacy).dump()==expected_asset.dump(),"legacy texture JSON serialization changed");
}

Json compare_frame(const std::filesystem::path& root,const char* label,std::span<const Surface> surfaces,
    const RenderOptions& options,bool visible=true,RenderResult* readback=nullptr) {
    // The LoadedAsset is only the legacy API input. The new API borrows exactly
    // the same Surface sequence; no aggregate NIF is synthesized for the new API.
    LoadedAsset legacy; legacy.surfaces.assign(surfaces.begin(),surfaces.end());
    auto old=render_warp(legacy,options);
    auto borrowed=render_warp_surfaces(surfaces,options);
    require(old.width==borrowed.width && old.height==borrowed.height && old.width==options.width && old.height==options.height,
        "legacy/span dimensions disagree");
    require(old.rgba.size()==size_t(options.width)*options.height*4,"invalid RGBA readback size");
    const auto prefix=root/label;
    write_file(prefix.wstring()+L"-legacy.rgba",old.rgba);
    write_file(prefix.wstring()+L"-span.rgba",borrowed.rgba);
    write_json(prefix.wstring()+L"-legacy.json",old.metadata);
    write_json(prefix.wstring()+L"-span.json",borrowed.metadata);
    require(old.rgba==borrowed.rgba,"actual legacy/span WARP pixels differ");
    size_t nonblack=0;
    for(size_t i=0;i<old.rgba.size();i+=4) {
        require(old.rgba[i+3]==255,"opaque output alpha changed");
        nonblack+=old.rgba[i]!=0 || old.rgba[i+1]!=0 || old.rgba[i+2]!=0;
    }
    require((nonblack>0)==visible,"empty-frame/culling counterfactual failed");
    // Module/window inventories are per-call observations, not draw semantics.
    auto old_draw=old.metadata,span_draw=borrowed.metadata;
    old_draw["audit"]=Json(); span_draw["audit"]=Json();
    require(old_draw.dump()==span_draw.dump(),"legacy/span draw metadata differs");
    Json observation=Json::Object{{"case",label},{"equal_rgba",true},{"nonblack_pixels",nonblack},
        {"legacy_rgba_sha256",sha256(old.rgba)},{"span_rgba_sha256",sha256(borrowed.rgba)}};
    if(readback) *readback=std::move(borrowed);
    return observation;
}

void rejection_tests(const Surface& surface,const RenderOptions& options) {
    auto span_error=[&](const Surface& input,const char* code) {
        error_is([&]{render_warp_surfaces({&input,1},options);},code);
    };
    auto broken=surface; broken.indices[0]=99; span_error(broken,"malformed_input");
    broken=surface; broken.indices.pop_back(); span_error(broken,"malformed_input");
    broken=surface; broken.diffuse.reset(); span_error(broken,"missing_asset");
    broken=surface; broken.material.alpha_blend=true; span_error(broken,"unsupported_feature");
    broken=surface; broken.material.alpha_test=true; span_error(broken,"unsupported_feature");
    broken=surface; broken.material.alpha=0.5f; span_error(broken,"unsupported_feature");
    broken=surface; broken.world.m[15]=2; span_error(broken,"unsupported_feature");
    broken=surface; broken.world.m[0]=std::numeric_limits<float>::infinity(); span_error(broken,"malformed_input");
    broken=surface; broken.vertices[0].uv.x=std::numeric_limits<float>::infinity(); span_error(broken,"malformed_input");
    broken=surface; auto bad_texture=texture(); bad_texture->mips[0].row_pitch=1;
    broken.diffuse=bad_texture; span_error(broken,"malformed_input");
    error_is([&]{render_warp_surfaces({},options);},"malformed_input");
    auto bad_options=options; bad_options.width=0;
    error_is([&]{render_warp_surfaces({&surface,1},bad_options);},"invalid_arguments");
    bad_options=options; bad_options.width=4097;
    error_is([&]{render_warp_surfaces({&surface,1},bad_options);},"resource_limit");
    bad_options=options; bad_options.camera.vertical_span=-1;
    error_is([&]{render_warp_surfaces({&surface,1},bad_options);},"invalid_arguments");
    bad_options=options; bad_options.camera.yaw_degrees=std::numeric_limits<float>::quiet_NaN();
    error_is([&]{render_warp_surfaces({&surface,1},bad_options);},"invalid_arguments");
    bad_options=options; bad_options.device="hardware";
    error_is([&]{render_warp_surfaces({&surface,1},bad_options);},"unsupported_feature");
    std::vector<Surface> excess(preview_surface_budget+1);
    error_is([&]{render_warp_surfaces(excess,options);},"resource_limit");
    // Charge shared backing bytes per draw, exactly as the old renderer does.
    // This exceeds aggregate upload allowance with only 1 MiB of actual DDS data.
    auto budget_surface=surface; budget_surface.diffuse=texture(false,{255,0,0,17},512);
    std::vector<Surface> upload_excess(513,budget_surface);
    error_is([&]{render_warp_surfaces(upload_excess,options);},"resource_limit","Aggregate draw upload budget is 512 MiB");

    LoadedAsset legacy; legacy.unsupported_features={"synthetic unsupported dependency"};
    const auto unsupported_context=Json(Json::Object{{"features",Json::Array{"synthetic unsupported dependency"}}}).dump();
    try { render_warp(legacy,options); throw std::runtime_error("legacy unsupported feature was ignored"); }
    catch(const Error& e) {
        require(e.code()=="unsupported_feature" && e.context().dump()==unsupported_context,"legacy unsupported context changed");
    }
    // Device, then dimensions, then asset-specific unsupported, then surfaces,
    // then camera: distinguish simultaneous failures by exact legacy messages.
    bad_options=options; bad_options.device="hardware"; bad_options.width=0;
    error_is([&]{render_warp(legacy,bad_options);},"unsupported_feature","Only device=warp is supported; no hardware fallback");
    bad_options=options; bad_options.width=0;
    error_is([&]{render_warp(legacy,bad_options);},"invalid_arguments","Frame dimensions must be positive");
    bad_options=options; bad_options.camera.vertical_span=-1;
    error_is([&]{render_warp(legacy,bad_options);},"unsupported_feature","Asset declares unsupported draw dependencies");
    legacy.unsupported_features.clear();
    error_is([&]{render_warp(legacy,bad_options);},"malformed_input","No surfaces or triangles to draw");
}
}

int wmain(int argc,wchar_t** argv) {
    try {
        require(argc==2,"usage: surface_span_tests NEW_OWNED_DIR");
        const auto root=checked_root(std::filesystem::path(argv[1]));
        require(std::filesystem::create_directory(root),"owned workroot creation failed");
        auto s=plane(); geometry_json_test(s);
        RenderOptions options; options.width=160; options.height=120;
        options.camera.yaw_degrees=0; options.camera.pitch_degrees=0;
        options.camera.target=Vec3{}; options.camera.vertical_span=3;
        rejection_tests(s,options);
        Json cases=Json::array();
        auto compare=[&](const char* label,std::span<const Surface> inputs,const RenderOptions& camera,bool visible=true,RenderResult* readback=nullptr) {
            cases.push_back(compare_frame(root,label,inputs,camera,visible,readback));
        };
        compare("checker",{&s,1},options);
        s.material.uv_offset={0.75f,-0.75f}; compare("wrap",{&s,1},options);
        s.material.wrap_u=false; s.material.wrap_v=false; compare("clamp",{&s,1},options);
        s=plane(); s.world.m[3]=0.4f; s.world.m[0]=0.5f; compare("transform",{&s,1},options);
        s=plane(); auto angled=options; angled.camera={}; compare("auto-camera",{&s,1},angled);
        auto reverse=s;
        for(size_t i=0;i<reverse.indices.size();i+=3) std::swap(reverse.indices[i+1],reverse.indices[i+2]);
        compare("back-culled",{&reverse,1},options,false);
        reverse.material.two_sided=true; compare("back-two-sided",{&reverse,1},options);
        std::array<Surface,2> layers{plane(),plane()};
        layers[0].name="near-red"; layers[0].world.m[7]=-0.2f; layers[0].diffuse=texture();
        layers[1].name="far-green"; layers[1].world.m[7]=0.2f; layers[1].diffuse=texture(false,{0,255,0,0});
        // Publish fixture bytes too, so the parent can inspect the exact DDS.
        require(layers[0].diffuse->file->bytes.size()==132,"solid fixture must be a 132-byte DDS");
        write_file(root/"solid-red.dds",layers[0].diffuse->file->bytes);
        require(layers[0].world.m[7]<layers[1].world.m[7],"depth pair must have distinct near/far depths");
        RenderResult depth,depth_reversed;
        compare("depth",layers,options,true,&depth);
        const auto center=(size_t(options.height/2)*options.width+options.width/2)*4;
        require(depth.rgba[center]==255 && depth.rgba[center+1]==0 && depth.rgba[center+2]==0 && depth.rgba[center+3]==255,
            "near-first: near red must occlude far green");
        std::swap(layers[0],layers[1]);
        require(layers[0].name=="far-green" && layers[1].name=="near-red" && layers[0].world.m[7]>layers[1].world.m[7],
            "reversed depth fixture must submit the same far surface before the same near surface");
        compare("depth-reversed",layers,options,true,&depth_reversed);
        require(depth_reversed.rgba[center]==255 && depth_reversed.rgba[center+1]==0 && depth_reversed.rgba[center+2]==0 && depth_reversed.rgba[center+3]==255,
            "far-first: near red must occlude far green");
        require(depth.rgba==depth_reversed.rgba,"unequal-depth RGBA must not depend on submission order");
        require(depth.metadata["draws"]!=depth_reversed.metadata["draws"],"draw-order metadata must reflect the intentional reversal");
        require(depth.metadata["camera"]==depth_reversed.metadata["camera"],"submission reversal must not change camera metadata");
        std::swap(layers[0],layers[1]);
        require(layers[0].name=="near-red" && layers[1].name=="far-green" && layers[0].world.m[7]<layers[1].world.m[7],
            "restore original near/far order before depth-switch cases");
        layers[1].material.z_test=false; compare("no-ztest",layers,options);
        layers[1].material.z_test=true; layers[0].material.z_write=false; compare("no-zwrite",layers,options);
        layers[0].material.z_write=true; layers[1].world=layers[0].world; compare("equal-depth",layers,options);

        LoadedAsset legacy; legacy.surfaces.push_back(plane());
        legacy.unconsumed_features={"fixture-unconsumed-first","fixture-unconsumed-second","fixture-unconsumed-first"};
        auto result=render_warp(legacy,options);
        auto expected=Json::Array{"fixture-unconsumed-first","fixture-unconsumed-second","fixture-unconsumed-first",
            "adapter-specific material dependencies (see asset metadata)","normal/specular maps","lighting/weather","full engine material shader"};
        require(result.metadata["unconsumed_features"]==Json(expected),"legacy unconsumed ordering or duplicates changed");
        require(result.metadata["mode"]==Json("base-color-local-v1"),"legacy default mode changed");
        write_json(root/"legacy-unconsumed.json",result.metadata);
        write_json(root/"surface-span-results.json",Json::Object{{"ok",true},{"scope","synthetic WARP mechanism; not game/CK parity"},
            {"cases",std::move(cases)},{"geometry_json",true},{"legacy_unconsumed_order",true}});
        std::cout<<"surface span: actual WARP RGBA equality and legacy metadata checks passed\n";
        return 0;
    } catch(const Error& e) { std::cerr<<e.code()<<": "<<e.what()<<" "<<e.context().dump()<<"\n"; return 1; }
    catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
#else
int main() {
    std::cerr<<"surface_span_tests requires Windows WARP; no directories created\n";
    return 1;
}
#endif
