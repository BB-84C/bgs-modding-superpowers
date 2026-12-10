#include "bgs_scene/scene_package.hpp"
#include <windows.h>
#include <charconv>
#include <cmath>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <map>
#include <set>

using namespace bgs::scene;
namespace {
namespace fs=std::filesystem;
constexpr uint64_t max_exact=9007199254740991ULL;
uint64_t integer(const std::string& text,const std::string& flag,uint64_t max=max_exact,bool zero=false) {
    uint64_t n{};auto parsed=std::from_chars(text.data(),text.data()+text.size(),n);
    if(text.empty()||parsed.ec!=std::errc{}||parsed.ptr!=text.data()+text.size()||n>max||(!zero&&!n))
        throw Error("invalid_arguments","Expected a decimal integer in range",Json::Object{{"argument",flag},{"value",text}});
    return n;
}
float number(const std::string& text) {
    float n{};auto parsed=std::from_chars(text.data(),text.data()+text.size(),n,std::chars_format::general);
    if(parsed.ec!=std::errc{}||parsed.ptr!=text.data()+text.size()||text.empty()||!std::isfinite(n))
        throw Error("invalid_arguments","Expected finite binary32 matrix entry",Json::Object{{"value",text}});
    return n;
}
struct Request {
    ScenePackageLimits limits;ScenePackageContext context;
    std::vector<LitModelSpec> models;std::vector<LitInstanceSpec> instances;
    fs::path root,cdb,out,work,source_manifest;std::vector<fs::path> protected_roots;
    std::optional<uint32_t> member_block,member_slot;
};
Request parse(const std::vector<std::string>& args) {
    Request r;std::set<std::string> seen;
    std::map<std::string,std::pair<uint64_t*,std::string>> bytes{
        {"--max-source-file-bytes",{&r.limits.max_source_file_bytes,"source_file_bytes"}},
        {"--max-scene-input-bytes",{&r.limits.scene.max_unique_input_bytes,"unique_input_bytes"}},
        {"--max-scene-geometry-bytes",{&r.limits.scene.max_unique_geometry_bytes,"geometry_bytes"}},
        {"--max-object-input-bytes",{&r.limits.scene.object_limits.max_input_bytes,"object_input_bytes"}},
        {"--max-object-geometry-bytes",{&r.limits.scene.object_limits.max_geometry_bytes,"object_geometry_bytes"}},
        {"--max-textures",{&r.limits.max_textures,"textures"}},
        {"--max-decoded-texture-bytes",{&r.limits.max_decoded_texture_bytes,"decoded_texture_bytes"}},
        {"--max-decode-scratch-bytes",{&r.limits.max_decode_scratch_bytes,"decode_scratch_bytes"}},
        {"--max-manifest-bytes",{&r.limits.max_manifest_bytes,"manifest_bytes"}},
        {"--max-output-bytes",{&r.limits.max_output_bytes,"output_bytes"}},
        {"--max-working-set-estimate-bytes",{&r.limits.max_working_set_estimate_bytes,"working_set_estimate_bytes"}},
        {"--working-set-headroom-bytes",{&r.limits.working_set_headroom_bytes,"working_set_headroom_bytes"}}};
    std::map<std::string,std::pair<uint32_t*,std::string>> counts{
        {"--max-scene-models",{&r.limits.scene.max_models,"models"}},
        {"--max-scene-instances",{&r.limits.scene.max_instances,"instances"}},
        {"--max-scene-draws",{&r.limits.scene.max_draws,"draws"}},
        {"--max-object-surfaces",{&r.limits.scene.object_limits.max_surfaces,"object_surfaces"}}};
    for(size_t i=1;i<args.size();++i) {
        const auto flag=args[i];
        auto take=[&]()->const std::string&{if(++i>=args.size())throw Error("invalid_arguments","Missing option value",Json::Object{{"argument",flag}});return args[i];};
        if(flag=="--model") {
            if(r.models.size()>=64)throw Error("resource_limit","At most 64 model groups");
            LitModelSpec m;m.id=take();m.logical_nif=take();m.root_block=uint32_t(integer(take(),flag,UINT32_MAX-1,true));r.models.push_back(std::move(m));continue;
        }
        if(flag=="--place-matrix") {
            if(r.instances.size()>=64)throw Error("resource_limit","At most 64 instance groups");
            LitInstanceSpec p;p.id=take();p.model_id=take();for(auto& n:p.transform.m)n=number(take());r.instances.push_back(std::move(p));continue;
        }
        if(flag=="--protected-root"){r.protected_roots.push_back(fs::absolute(path_from_utf8(take())));continue;}
        if(!seen.insert(flag).second)throw Error("invalid_arguments","Duplicate option",Json::Object{{"argument",flag}});
        if(flag=="--json")continue;
        if(auto b=bytes.find(flag);b!=bytes.end()){*b->second.first=integer(take(),flag);r.context.caller_limit_names.push_back(b->second.second);continue;}
        if(auto c=counts.find(flag);c!=counts.end()){*c->second.first=uint32_t(integer(take(),flag,UINT32_MAX));r.context.caller_limit_names.push_back(c->second.second);continue;}
        if(flag=="--game"){const auto& g=take();if(g!="starfield"&&g!="fallout4"&&g!="skyrim-se-classic"&&g!="skyrim-ng")throw Error("unsupported_game","Unknown scene adapter id",Json::Object{{"game",g}});r.context.game=g;}
        else if(flag=="--root")r.root=fs::absolute(path_from_utf8(take()));
        else if(flag=="--cdb")r.cdb=fs::absolute(path_from_utf8(take()));
        else if(flag=="--out")r.out=fs::absolute(path_from_utf8(take()));
        else if(flag=="--work-root")r.work=fs::absolute(path_from_utf8(take()));
        else if(flag=="--source-manifest")r.source_manifest=fs::absolute(path_from_utf8(take()));
        else if(flag=="--dataset-id")r.context.dataset_id=take();
        else if(flag=="--revision")r.context.revision=integer(take(),flag);
        else if(flag=="--member-block")r.member_block=uint32_t(integer(take(),flag,UINT32_MAX-1,true));
        else if(flag=="--member-slot")r.member_slot=uint32_t(integer(take(),flag,0,true));
        else throw Error("invalid_arguments","Unknown option; only matrix placement is supported",Json::Object{{"argument",flag}});
    }
    for(const char* flag:{"--game","--root","--out","--work-root","--source-manifest","--dataset-id","--revision"})
        if(!seen.contains(flag))throw Error("invalid_arguments","Required option missing",Json::Object{{"argument",flag}});
    // The explicit material CDB is a starfield-only source; every other adapter
    // declares its material origin itself (NIF texture set / BGSM), so passing
    // --cdb there is a caller error rather than a silently ignored option.
    if(r.context.game=="starfield") {
        if(!seen.contains("--cdb"))throw Error("invalid_arguments","Required option missing",Json::Object{{"argument","--cdb"}});
    } else if(seen.contains("--cdb")) {
        throw Error("unsupported_arguments","--cdb is not accepted by non-starfield adapters",
            Json::Object{{"game",r.context.game}});
    }
    // A member selection picks one geometry block out of the CDB-driven external
    // mesh; the NIF-embedded adapters always load their whole NIF.
    if(r.context.game!="starfield"&&r.member_block.has_value())
        throw Error("unsupported_arguments","--member-block is a starfield geometry selection",
            Json::Object{{"game",r.context.game}});
    // All numeric, identity, relationship and matrix admission precedes source IO.
    validate_scene_package_limits(r.limits);validate_lit_scene_request(r.models,r.instances,r.limits.scene);
    const LitModelSpec d{r.context.dataset_id,"meshes/dataset.nif",0};const LitInstanceSpec p{"dataset",r.context.dataset_id,Mat4{}};
    validate_lit_scene_request(std::span(&d,1),std::span(&p,1));
    if(r.member_block.has_value()!=r.member_slot.has_value()||
        (r.member_block&&(r.models.size()!=1||r.instances.size()!=1||r.instances.front().transform.m!=identity_matrix().m)))
        throw Error("invalid_arguments","Use --member-block with --member-slot 0, one model and one identity preview placement");
    return r;
}
fs::path executable() {
    std::wstring buffer(32768,L'\0');const auto size=GetModuleFileNameW(nullptr,buffer.data(),DWORD(buffer.size()));
    if(!size||size>=buffer.size())throw Error("io_error","Cannot identify actual exporter executable");buffer.resize(size);return fs::path(buffer);
}
Json envelope(bool ok,Json data,Json error=nullptr) {return Json::Object{{"ok",ok},{"command","export-scene-package"},{"data",std::move(data)},{"error",std::move(error)}};}
}
int wmain(int argc,wchar_t** argv) {
    _setmode(_fileno(stdout),_O_BINARY);SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
    try {
        std::vector<std::string> args;for(int i=1;i<argc;++i)args.push_back(wide_to_utf8(argv[i]));
        if(args.size()==1&&(args[0]=="help"||args[0]=="--help")) {
            std::cout<<envelope(true,Json::Object{{"schema","bgs-scene-cpu-package/v1"},{"placement","matrix-only; row-major column vectors, affine positive determinant"},
                {"usage","export-scene-package --game starfield|fallout4|skyrim-se-classic|skyrim-ng --root ROOT [--cdb FILE required for starfield, rejected otherwise] --model ID LOGICAL_NIF ROOT_BLOCK --place-matrix INSTANCE MODEL M00 ... M33 [repeat groups] --out NEW_DIR --work-root OWNED_ROOT --dataset-id ID --revision N --source-manifest FILE [--protected-root ROOT] [--max-scene-models N] [--max-scene-instances N] [--max-scene-draws N] [--max-scene-input-bytes N] [--max-scene-geometry-bytes N] [--max-object-surfaces N] [--max-object-input-bytes N] [--max-object-geometry-bytes N] [--max-source-file-bytes N] [--max-textures N] [--max-decoded-texture-bytes N] [--max-decode-scratch-bytes N] [--max-manifest-bytes N] [--max-output-bytes N] [--max-working-set-estimate-bytes N] [--working-set-headroom-bytes N] [--json]"},
                {"non_starfield_domain","geometry plus the surface NIF embedded slot-0 diffuse; no separate material source, an empty shading-frame stream, and ROOT_BLOCK 0 selects the whole NIF"}}).dump()<<"\n";return 0;
        }
        if(args.empty()||args[0]!="export-scene-package")throw Error("invalid_arguments","Expected export-scene-package or help");
        auto r=parse(args);const auto exe=executable();
        const bool starfield=r.context.game=="starfield";
        std::vector<fs::path> protected_paths=r.protected_roots;
        protected_paths.insert(protected_paths.end(),{r.root,r.source_manifest,exe});
        if(starfield)protected_paths.push_back(r.cdb);
        validate_scene_package_destination(r.work,r.out,protected_paths);
        const auto source_pin=pin_scene_package_file(r.source_manifest,r.limits.max_manifest_bytes);
        const auto exe_pin=pin_scene_package_file(exe,max_exact);
        r.context.producer_source_manifest_sha256=source_pin.sha256;r.context.producer_executable_sha256=exe_pin.sha256;
        FrozenRootProvider provider(r.root,r.limits.max_source_file_bytes);r.context.frozen_root=provider.root();
        LitExportLoadPolicy policy{r.limits.max_working_set_estimate_bytes,r.limits.working_set_headroom_bytes,
            r.limits.max_manifest_bytes,r.limits.max_decode_scratch_bytes,r.limits.max_source_file_bytes};
        // Only the starfield adapter reads a separate material CDB; the other
        // adapters take geometry and material from each surface NIF.
        LitExportScene scene;
        if(starfield) {
            FrozenRootProvider cdb_provider(r.cdb.parent_path(),r.limits.max_source_file_bytes);
            const auto cdb=cdb_provider.read(path_to_utf8(r.cdb.filename()));
            scene=r.member_block?
                load_starfield_lit_member_scene_for_export(provider,*cdb,r.models,r.instances,r.limits.scene,policy,*r.member_block):
                load_starfield_lit_scene_for_export(provider,*cdb,r.models,r.instances,r.limits.scene,policy);
        } else {
            scene=load_non_starfield_lit_scene_for_export(provider,r.context.game,r.models,r.instances,r.limits.scene,policy);
        }
        const auto receipt=write_scene_package(scene,r.context,r.limits,r.out,protected_paths);
        auto data=Json::Object{{"scene",Json::Object{{"path",path_to_utf8(receipt.scene_path)},{"bytes",receipt.scene_bytes},{"sha256",receipt.scene_sha256}}},
            {"dataset_id",r.context.dataset_id},{"revision",r.context.revision},{"game",r.context.game},
            {"counts",receipt.counts},{"budgets",receipt.budgets},
            {"scope","CPU-only package publication; Godot adoption/capture not established"}};
        if(!starfield)data["material_origin"]=Json::Object{{"mode","surface-nif-embedded-lighting"},
            {"expression","single-layer-v1"},{"cdb_source_id","absent: this adapter has no separate material source"},
            {"shading_frames","empty stream: packed BS100 normal/tangent lanes are not decoded yet, so normal output is a flat geometric normal, not authored tangent space"},
            {"lighting","geometry plus the NIF texture set under default single-layer shading; not a full PBR authoring replacement"}};
        std::cout<<envelope(true,std::move(data)).dump()<<"\n";return 0;
    }catch(const Error& e){std::cout<<envelope(false,nullptr,Json::Object{{"code",e.code()},{"message",e.what()},{"context",e.context()}}).dump()<<"\n";return 2;
    }catch(const std::exception& e){std::cout<<envelope(false,nullptr,Json::Object{{"code","io_error"},{"message",e.what()}}).dump()<<"\n";return 2;}
}
