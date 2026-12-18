#include "bgs_scene/scene_package.hpp"
#include <windows.h>
#include <algorithm>
#include <bit>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace bgs::scene;
#ifndef BGS_SCENE_PACKAGE_TEST_HOOKS
#error Serializer tests must compile the real exporter TU with its test-only observation hooks
#endif
namespace bgs::scene::package_test {
size_t staging_entries{},emission_entries{};
uint64_t written_bytes{};
bool deferred{};
void staging_enter(){++staging_entries;}
void emission_enter(){++emission_entries;}
void payload_written(uint64_t bytes){written_bytes+=bytes;}
bool defer_admission_for_counterfactual(){return deferred;}
void reset(bool late=false){staging_entries=emission_entries=0;written_bytes=0;deferred=late;}
}
namespace {
namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
size_t checks{};
void check(bool value, const char* message) { ++checks; if(!value) throw std::runtime_error(message); }
template<class F> void rejects(std::string_view code, F action) {
    try { action(); } catch(const Error& e) {
        if(e.code()!=code) throw std::runtime_error(std::string("Expected ")+std::string(code)+", got "+e.code()+": "+e.what());
        ++checks; return;
    }
    throw std::runtime_error("Missing rejection");
}
Bytes bytes(const fs::path& path) {
    std::ifstream f(path,std::ios::binary); if(!f) throw std::runtime_error("fixture read failed");
    return Bytes(std::istreambuf_iterator<char>(f),{});
}
void write(const fs::path& path, const Bytes& data) {
    fs::create_directories(path.parent_path()); std::ofstream f(path,std::ios::binary);
    f.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()));
    f.close(); if(!f) throw std::runtime_error("fixture write failed");
}
void u32(Bytes& b, size_t at, uint32_t value) { for(unsigned i=0;i<4;++i)b.at(at+i)=uint8_t(value>>(8*i)); }
Bytes dds(uint32_t fourcc, uint32_t width, uint32_t height, uint32_t mips) {
    Bytes b(128);u32(b,0,0x20534444);u32(b,4,124);u32(b,8,0xa1007);
    u32(b,12,height);u32(b,16,width);u32(b,28,mips);u32(b,76,32);u32(b,80,4);u32(b,84,fourcc);u32(b,108,0x401008);
    const uint32_t stride=fourcc==0x53354342?16:8;
    u32(b,20,((width+3)/4)*((height+3)/4)*stride);
    for(uint32_t level=0;level<mips;++level) {
        auto start=b.size();b.resize(start+((width+3)/4)*((height+3)/4)*stride);
        for(auto pos=start;pos<b.size();pos+=stride) {
            if(fourcc==0x31545844){b[pos]=0x00;b[pos+1]=0xf8;} // red RGB565
            else {b[pos]=uint8_t(64+level); if(stride==16)b[pos+8]=129;} // signed Y=-1
        }
        width=std::max(1u,width/2);height=std::max(1u,height/2);
    }
    return b;
}
struct Fixture {
    fs::path root;
    std::shared_ptr<LitAsset> asset;
    LitExportScene loaded;
    ScenePackageContext context;
    Fixture(const fs::path& dir, uint32_t mask_levels=3) : root(dir) {
        fs::create_directories(root);
        write(root/"meshes/a.nif",Bytes{1,2,3});write(root/"geometries/a.mesh",Bytes{4,5,6});
        write(root/"materials.cdb",Bytes{7,8,9});
        write(root/"textures/mask.dds",dds(0x55344342,4,4,mask_levels));
        write(root/"textures/normal.dds",dds(0x53354342,1,1,1));
        write(root/"textures/color.dds",dds(0x31545844,2,2,2));
        FrozenRootProvider provider(root);
        const auto nif=provider.read("meshes/a.nif"), mesh=provider.read("geometries/a.mesh"), cdb=provider.read("materials.cdb");
        const auto mask=provider.read("textures/mask.dds"),normal=provider.read("textures/normal.dds"),color=provider.read("textures/color.dds");
        asset=std::make_shared<LitAsset>();asset->base.game="starfield";asset->base.nif=nif->source;
        asset->base.required_files={nif->source,mesh->source,cdb->source,mask->source,normal->source,color->source};
        Surface s;s.block_index=4;s.name="fixture";s.world.m[3]=2;
        s.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};s.indices={0,1,2};
        s.material.source=cdb->source;
        LitSurfaceInputs single;single.frames.assign(3,{{0,0,1},{1,0,0},-1});single.material.base=s.material;
        single.material.bindings[0]={LitBindingKind::texture,"textures/color.dds",{0,0,0,1},{}};
        single.material.bindings[1]={LitBindingKind::texture,"textures/normal.dds",{0,0,1,1},{}};
        single.material.bindings[2]={LitBindingKind::authored_constant,"",{0.25f,0,0,1},{}};
        single.material.bindings[3].constant={0,0,0,1};single.material.bindings[4].constant={1,0,0,1};
        single.textures[0]=std::make_shared<DdsTexture>(read_lit_dds(*color,LitRole::color));
        single.textures[1]=std::make_shared<DdsTexture>(read_lit_dds(*normal,LitRole::normal));
        s.material.diffuse_logical="textures/color.dds";single.material.base=s.material;s.diffuse=single.textures[0];
        asset->base.surfaces.push_back(s);asset->inputs.push_back(single);
        auto streams=std::make_shared<LitVertexStreams>();streams->rgba8={{{0,17,128,255}},{{1,2,3,4}},{{255,128,64,0}}};
        auto retained=std::make_shared<LitExportRetention>();
        retained->surfaces.push_back({mesh->source,"materials/single.mat",0,3,0,3,streams});
        // Separate two-layer arm, two purposes backed by the SAME physical DDS.
        auto two=std::make_shared<OpaqueTwoLayerInputs>();
        for(auto& layer:two->layers) {
            layer.projection.bindings=single.material.bindings;
            layer.projection.bindings[0]={LitBindingKind::authored_constant,"",{0.5f,0.25f,0.75f,1},{}};
            layer.textures[1]=single.textures[1];
        }
        two->blender.use_vertex_mask=true;two->blender.use_detail_mask=true;two->detail_enabled=true;
        two->blender_mask.projection={ScalarMaskPurpose::blender,ScalarMaskKind::texture,"textures/mask.dds",1,{},{}};
        two->detail_mask.projection={ScalarMaskPurpose::global_detail,ScalarMaskKind::texture,"textures/mask.dds",1,{},{}};
        two->detail_mask.projection.uv.scale={4,4};
        two->blender_mask.texture=std::make_shared<DdsTexture>(read_scalar_mask_dds(mask,ScalarMaskPurpose::blender));
        two->detail_mask.texture=std::make_shared<DdsTexture>(read_scalar_mask_dds(mask,ScalarMaskPurpose::global_detail));
        auto second_streams=std::make_shared<LitVertexStreams>(*streams);second_streams->uv2={{.25f,.5f},{.5f,.75f},{1,0}};
        two->layers[1].projection.uv.source_channel=2;two->layers[1].projection.uv.coordinates=PbrUvSet::second;
        LitSurfaceInputs input;input.frames=single.frames;input.two_layer=two;input.surface_streams=second_streams;
        s.block_index=7;s.name="two";s.material=LocalMaterial{};s.material.source=cdb->source;s.material.root_template="reference-opaque-two-layer-v1";s.diffuse.reset();
        asset->base.surfaces.push_back(s);asset->inputs.push_back(input);
        retained->surfaces.push_back({mesh->source,"materials/two.mat",0,3,3,3,second_streams});
        retained->geometry_bytes=360;for(const auto& f:asset->base.required_files)retained->input_bytes+=f.size;
        asset->export_retention=retained;
        loaded.cdb_source=cdb->source;auto& scene=loaded.scene;
        scene.models={{{"m","meshes/a.nif",0},asset},{{"alias","meshes/a.nif",0},asset}};
        Mat4 placement;placement.m[3]=10;
        scene.instances={{"target","m",placement},{"anchor","alias",Mat4{}}};
        scene.draw_sources={{0,0,0},{0,0,1},{1,1,0},{1,1,1}};
        scene.required_files=asset->base.required_files;scene.unique_input_bytes=retained->input_bytes;scene.unique_geometry_bytes=360;
        loaded.stats.max_object_geometry_bytes=360;loaded.stats.max_object_input_bytes=retained->input_bytes;
        for(const auto& f:scene.required_files)loaded.stats.max_source_file_bytes=std::max(loaded.stats.max_source_file_bytes,f.size);
        // Keep the synthetic package identity explicit after introducing the game field.
        context={std::string("starfield"),"synthetic-test-only",1,std::string(64,'a'),std::string(64,'b'),fs::canonical(root),{}};
    }
};
}
int main(int argc,char** argv) {
    fs::path owned;
    try {
        if(argc!=3||std::string_view(argv[1])!="--work-root")throw std::runtime_error("--work-root EXISTING_OWNED_DIR required");
        const auto work=fs::absolute(path_from_utf8(argv[2]));
        owned=work/path_from_utf8("scene-package-test-"+unique_token());
        validate_scene_package_destination(work,owned,{});fs::create_directory(owned);
        Fixture f(owned/"inputs");ScenePackageLimits limits;
        const std::vector<fs::path> protected_inputs{f.root};
        auto export_to=[&](const char* name){return write_scene_package(f.loaded,f.context,limits,owned/name,protected_inputs);};
        const auto before=pin_scene_package_file(f.root/"materials.cdb",1024);
        package_test::reset();
        auto receipt=export_to("ok");
        constexpr uint64_t geometry_bytes=360;
        // The fixture's legacy headers are 128 B. Every mip here fits one block:
        // two BC1 mips, one BC5_SNORM mip, and three BC4 mips for EACH mask purpose.
        constexpr uint64_t color_bytes=2*8,normal_bytes=16,mask_bytes=3*8;
        constexpr uint64_t texture_bytes=color_bytes+normal_bytes+2*mask_bytes;
        constexpr uint64_t payload_bytes=geometry_bytes+texture_bytes;
        check(package_test::staging_entries==1&&package_test::emission_entries==1,"real output boundary observers were not exercised");
        check(package_test::written_bytes==payload_bytes,"payload observer must measure actual BC and geometry write/readback");
        check(receipt.counts["assets"]==Json(1u)&&receipt.counts["models"]==Json(2u)&&receipt.counts["draws"]==Json(4u),"alias/shared/draw populations conflated");
        check(receipt.counts["textures"]==Json(4u)&&receipt.counts["geometry_bytes"]==Json(geometry_bytes)&&receipt.counts["texture_bytes"]==Json(texture_bytes),"purpose/all-mip accounting mismatch");
        check(receipt.scene_bytes==fs::file_size(receipt.scene_path),"manifest byte count");
        check(pin_scene_package_file(receipt.scene_path,limits.max_manifest_bytes).sha256==receipt.scene_sha256,"manifest readback pin");
        auto& pane=f.asset->base.surfaces.front().material;
        const auto opaque=pane;
        pane.alpha=.25f;pane.alpha_blend=true;pane.preview_alpha_blend=true;pane.z_write=false;
        pane.emissive=LocalEmission{{.25f,.5f,1},2,"textures/color.dds"};
        f.asset->base.surfaces.front().emissive_texture=f.asset->inputs.front().textures[0];
        const auto glass_package=export_to("glass");auto glass_bytes=bytes(glass_package.scene_path);
        const std::string glass_text(glass_bytes.begin(),glass_bytes.end());
        check(glass_text.find("\"blend_mode\":\"alpha_blend\"")!=std::string::npos&&
              glass_text.find("\"opacity\":0.25")!=std::string::npos,"package keeps explicit source-over opacity");
        pane.z_write=true;rejects("invalid_lit_binding",[&]{export_to("glass-bad-depth");});
        check(glass_text.find("\"emissive\":{\"color\":[0.25,0.5,1],\"multiplier\":2,\"texture\":\"t0\"}")!=std::string::npos,
              "package emissive texture is bound to the authored color-role payload");
        pane=opaque;f.asset->base.surfaces.front().emissive_texture.reset();
        // The same BC4 file used as layer masks must get a distinct opacity
        // identity. A normal-only decal must not acquire an albedo write.
        auto& single=f.asset->inputs.front();
        for(bool trim:{false,true}) {
            pane.alpha=trim?1.f:.15f;pane.alpha_blend=pane.preview_alpha_blend=true;pane.z_write=false;
            single.material.decal=StarfieldDecal{trim?0x30u:0x207u,pane.alpha,"textures/mask.dds"};
            single.decal_opacity=f.asset->inputs.back().two_layer->detail_mask.texture;
            auto published=export_to(trim?"decal-normal":"decal-color");
            const auto raw=bytes(published.scene_path);const std::string text(raw.begin(),raw.end());
            check(text.find(trim?"\"decal\":\"normal\"":"\"decal\":\"color\"")!=std::string::npos&&
                  text.find(trim?"\"decal_write_mask\":48":"\"decal_write_mask\":519")!=std::string::npos,
                  "MAST decal channel class and authored WriteMask");
            check(text.find("\"decal_opacity\":\"t0\"")!=std::string::npos&&
                  text.find("\"kind\":\"scalar-mask\",\"value\":\"decal_opacity\"")!=std::string::npos&&
                  published.counts["textures"]==Json(5u),"BC4 opacity must retain its own qualifier");
            check(text.find(trim?"\"opacity\":1":"\"opacity\":0.15")!=std::string::npos,"overall opacity was lost");
            if(trim) {
                single.material.decal->write_mask=0x130u;
                auto extended=export_to("normal-and-auxiliary");
                const auto data=bytes(extended.scene_path);const std::string doc(data.begin(),data.end());
                check(doc.find("\"decal\":\"normal\"")!=std::string::npos&&doc.find("\"decal_write_mask\":304")!=std::string::npos,
                      "normal + auxiliary retains raw WriteMask without enabling RGB");
                single.material.decal->write_mask=0x100u;
                rejects("invalid_lit_binding",[&]{export_to("auxiliary-without-normal");});
                single.material.decal->write_mask=0x30u;
            }
            single.decal_opacity.reset();
            rejects("invalid_lit_binding",[&]{export_to(trim?"trim-no-mask":"floor-no-mask");});
        }
        pane=opaque;single.material.decal.reset();
        check(bytes(owned/"ok/geometry/s0.rgba8.bin")==Bytes({0,17,128,255,1,2,3,4,255,128,64,0}),"single source RGBA was lost or modulated");
        check(!fs::exists(owned/"ok/geometry/s0.uv2.bin"),"missing UV2 fabricated");
        check(bytes(owned/"ok/geometry/s1.uv2.bin").size()==24,"independent UV2 lost");
        check(fs::file_size(owned/"ok/geometry/s0.vertices.bin")==60,"shared geometry duplicated per draw");
        check(!f.asset->inputs[0].surface_streams,"legacy single arm mutated");
        const auto text=bytes(receipt.scene_path);const std::string json(text.begin(),text.end());
        check(json.find("\"effective_world_source\":[1,0,0,12,")!=std::string::npos,"placement/root applied incorrectly");
        check(json.find("\"global_detail\"")!=std::string::npos&&json.find("\"blender\"")!=std::string::npos,"mask purposes lost");
        auto authored_payload=[&](const char* path,uint64_t expected) {
            const auto dds_file=bytes(f.root/"textures"/path);
            check(dds_file.size()==128+expected,"synthetic DDS does not match its stipulated BC mip layout");
            return Bytes(dds_file.begin()+128,dds_file.end());
        };
        check(bytes(owned/"ok/textures/t0.bc")==authored_payload("color.dds",color_bytes),"full authored BC1 mip chain lost");
        check(bytes(owned/"ok/textures/t1.bc")==authored_payload("normal.dds",normal_bytes),"signed BC5 blocks were remapped or truncated");
        check(json.find("\"source_format\":\"BC5_SNORM\"")!=std::string::npos,"signed normal qualifier lost");
        const auto mask=authored_payload("mask.dds",mask_bytes);
        check(bytes(owned/"ok/textures/t2.bc")==mask&&bytes(owned/"ok/textures/t3.bc")==mask,
            "both purpose-qualified BC4 mip chains must retain the exact authored bytes");
        limits.max_decoded_texture_bytes=texture_bytes;limits.max_decode_scratch_bytes=32;limits.scene.max_unique_geometry_bytes=geometry_bytes;
        (void)export_to("exact-caps");
        limits.max_decoded_texture_bytes=texture_bytes-1;rejects("resource_limit",[&]{export_to("one-over");});limits=ScenePackageLimits{};
        check(SetFileAttributesW((f.root/"materials.cdb").c_str(),FILE_ATTRIBUTE_READONLY)!=0,"read-only fixture setup failed");
        (void)export_to("readonly-input");
        check(pin_scene_package_file(f.root/"materials.cdb",1024).sha256==before.sha256,"read-only source mutation");
        check(SetFileAttributesW((f.root/"materials.cdb").c_str(),FILE_ATTRIBUTE_NORMAL)!=0,"read-only fixture restoration failed");
        rejects("output_exists",[&]{export_to("ok");});
        auto saved=f.asset->export_retention;f.asset->export_retention.reset();
        try{export_to("missing-retention");throw std::runtime_error("retention fallback accepted");}catch(const Error&){++checks;}
        f.asset->export_retention=saved;
        auto last=f.loaded.scene.draw_sources.back();f.loaded.scene.draw_sources.back()=f.loaded.scene.draw_sources.front();
        rejects("malformed_input",[&]{export_to("missing-draw");});f.loaded.scene.draw_sources.back()=last;
        limits.max_decoded_texture_bytes=1;rejects("resource_limit",[&]{export_to("texture-cap");});limits=ScenePackageLimits{};
        limits.max_decode_scratch_bytes=1;rejects("resource_limit",[&]{export_to("scratch-cap");});limits=ScenePackageLimits{};
        auto admission_case=[&](const char* name,const char* budget,bool late) {
            package_test::reset(late);
            try{export_to(name);throw std::runtime_error("Missing manifest preflight rejection");}
            catch(const Error& e){check(e.code()=="resource_limit","wrong preflight error");auto c=e.context();
                check(c["name"]==Json(budget),"wrong preflight budget");
                const uint64_t used=std::string_view(budget)=="manifest_bytes"?1:payload_bytes;
                check(c["observed"]==Json(used)&&c["requested"]==Json(used+1),"bounded serializer must stop at first over-cap byte, not dump entire JSON first");
                if(late)check(c["owned_staging_cleanup"]==Json("complete"),"counterfactual did not traverse actual staging cleanup");}
            check(package_test::staging_entries==(late?1u:0u)&&package_test::emission_entries==(late?1u:0u),
                "manifest/output cap allowed staging or payload emission before admission");
            check(package_test::written_bytes==(late?payload_bytes:0),"preflight/late-order discriminator must observe actual payload bytes");
            check(!fs::exists(owned/name),"rejected package was published");package_test::reset();
        };
        limits.max_manifest_bytes=1;
        admission_case("manifest-cap","manifest_bytes",false);
        // Reconstruct the reviewed OLD ordering in this test-only build: same
        // real writer and DDS paths, then late admission. Observers MUST trip.
        admission_case("late-manifest-control","manifest_bytes",true);
        limits=ScenePackageLimits{};limits.max_output_bytes=payload_bytes; // exact payload, zero room for manifest
        admission_case("payload-only-cap","output_bytes",false);
        admission_case("late-output-control","output_bytes",true);
        limits=ScenePackageLimits{};
        const auto old_name=f.asset->base.surfaces[0].name;
        f.asset->base.surfaces[0].name=std::string(100000,'\x01'); // six-byte JSON escaping, not source bytes
        limits.max_manifest_bytes=receipt.scene_bytes+64;package_test::reset();
        rejects("resource_limit",[&]{export_to("escaped-name-cap");});
        check(package_test::staging_entries==0&&package_test::emission_entries==0,"escaped string must hit bounded preflight");
        f.asset->base.surfaces[0].name="quoted\" backslash\\ newline\n UTF8 \xe4\xb8\xad";
        limits=ScenePackageLimits{};
        auto escaped=export_to("escaped-name-ok");const auto encoded=bytes(escaped.scene_path);
        check(std::string(encoded.begin(),encoded.end()).find(Json(f.asset->base.surfaces[0].name).dump())!=std::string::npos,"bounded string encoder diverges from core JSON escaping");
        f.asset->base.surfaces[0].name=old_name;
        limits.max_manifest_bytes=receipt.scene_bytes+64;
        auto narrow=export_to("narrow-manifest");limits.max_manifest_bytes=narrow.scene_bytes;
        auto exact_manifest=export_to("exact-manifest");
        check(exact_manifest.scene_bytes<=limits.max_manifest_bytes,"real fixed-width hashes exceeded admitted manifest size");limits=ScenePackageLimits{};
        limits.max_output_bytes=1;rejects("resource_limit",[&]{export_to("output-cap");});limits=ScenePackageLimits{};
        limits.scene.max_unique_geometry_bytes=359;rejects("resource_limit",[&]{export_to("geometry-cap");});limits=ScenePackageLimits{};
        rejects("unsafe_path",[&]{write_scene_package(f.loaded,f.context,limits,f.root/"bad",protected_inputs);});
        rejects("unsafe_path",[&]{validate_scene_package_destination(work,work,{});});
        Fixture partial(owned/"partial-inputs",2);
        auto prefix=write_scene_package(partial.loaded,partial.context,limits,owned/"partial",std::vector<fs::path>{partial.root});
        check(prefix.counts["texture_bytes"]==Json(color_bytes+normal_bytes+2*16),"contiguous prefixes must not synthesize a tail mip");
        const auto short_mask=bytes(partial.root/"textures/mask.dds");
        check(short_mask.size()==128+16&&bytes(owned/"partial/textures/t2.bc")==Bytes(short_mask.begin()+128,short_mask.end()),
              "contiguous BC4 prefix must preserve the two authored blocks");
        const auto original_input=partial.asset->inputs[1].two_layer;
        auto malformed=std::make_shared<OpaqueTwoLayerInputs>(*original_input);
        auto noncontiguous=std::make_shared<DdsTexture>(*malformed->blender_mask.texture);
        ++noncontiguous->mips.at(1).offset;
        malformed->blender_mask.texture=noncontiguous;
        partial.asset->inputs[1].two_layer=malformed;
        rejects("malformed_input",[&]{write_scene_package(partial.loaded,partial.context,limits,owned/"noncontiguous",std::vector<fs::path>{partial.root});});
        partial.asset->inputs[1].two_layer=original_input;
        check(!fs::exists(owned/"noncontiguous")&&!fs::exists(owned/"manifest-cap"),"failed package published");
        auto bad=f.asset->inputs[1].two_layer;auto swapped=std::make_shared<OpaqueTwoLayerInputs>(*bad);
        swapped->detail_mask.projection.purpose=ScalarMaskPurpose::blender;f.asset->inputs[1].two_layer=swapped;
        rejects("invalid_lit_binding",[&]{export_to("swapped");});f.asset->inputs[1].two_layer=bad;
        write(f.root/"materials.cdb",Bytes{9,9,9});
        rejects("source_changed",[&]{export_to("changed-source");});
        write(f.root/"materials.cdb",Bytes{7,8,9});
        check(pin_scene_package_file(f.root/"materials.cdb",1024).sha256==before.sha256,"protected source changed by writer");
        for(const auto& entry:fs::directory_iterator(owned))check(!entry.path().filename().string().starts_with(".bgs-scene-stage-"),"owned staging leaked");
        fs::remove_all(owned);std::cout<<"scene package checks: "<<checks<<"\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\nowned residue: "<<owned<<"\n";return 1;}
}
