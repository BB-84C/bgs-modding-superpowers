// Real CLI entry/parser, memory acquisition/output/render doubles only.
// validate_lit_object_limits and lit_settings_to_json are REAL linked validators.
// No actual CDB parsing, filesystem output, graphics device or frame acceptance.
#include "bgs_scene/lit_render.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_graph.hpp"
#include "bgs_scene/starfield_membership.hpp"
#include "bgs_scene/instances.hpp"
#include "bgs_scene/diagnostic_scene.hpp"
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <thread>

namespace bgs::scene {
namespace object_cli_test {
unsigned providers{},reads{},loads{},renders{},stages{},publications{},cleanups{};
uint32_t root{};LitObjectLimits limits;LitAsset fixture;bool member_failure{};
std::string logical;std::shared_ptr<const FileData> acquired_cdb;
std::vector<std::filesystem::path> protected_paths;
}
class ObjectMemoryProvider final : public ResourceProvider {
public:
    explicit ObjectMemoryProvider(const std::filesystem::path& path,uint64_t=512ULL*1024*1024):root_(path){++object_cli_test::providers;}
    std::shared_ptr<const FileData> read(std::string_view logical) override {
        ++object_cli_test::reads;auto file=std::make_shared<FileData>();file->bytes={0x43,0x44,0x42};
        file->source={std::string(logical),root_/path_from_utf8(logical),3,sha256(file->bytes)};
        object_cli_test::acquired_cdb=file;return file;
    }
    std::string scope() const override{return "frozen-root";}
    const std::filesystem::path& root() const noexcept{return root_;}
private:
    std::filesystem::path root_; // Never used by real file IO/output code.
};
class ObjectMemoryOutput {
public:
    explicit ObjectMemoryOutput(const std::filesystem::path& path,std::span<const std::filesystem::path> inputs={}):path_(path){
        ++object_cli_test::stages;object_cli_test::protected_paths.assign(inputs.begin(),inputs.end());
    }
    const std::filesystem::path& staging_path() const{return path_;}
    const std::filesystem::path& destination_path() const{return path_;}
    std::filesystem::path file_path(std::string_view) const{throw Error("test_no_write","Memory object test must never write files");}
    void publish(){++object_cli_test::publications;}
    void cleanup(){++object_cli_test::cleanups;}
private:
    std::filesystem::path path_;
};
LitAsset object_memory_load(ResourceProvider&,std::string_view logical,const FileData& cdb,uint32_t root,const LitObjectLimits& limits) {
    using namespace object_cli_test;++loads;object_cli_test::logical=logical;object_cli_test::root=root;object_cli_test::limits=limits;
    if(acquired_cdb.get()!=&cdb || cdb.bytes!=std::vector<uint8_t>{0x43,0x44,0x42})throw Error("test_cdb","Actual CDB acquisition object not forwarded");
    if(member_failure)throw Error("test_member","Retained member failed",Json::Object{{"member_ordinal",1},{"block_index",7}});
    return fixture;
}
Json object_memory_json(const LitAsset& asset){return Json::Object{{"typed_object_sentinel",true},{"surfaces",asset.base.surfaces.size()},{"evidence",asset.evidence}};}
LitRenderResult object_memory_render(const LitAsset&,const LitRenderOptions&) {
    ++object_cli_test::renders;throw Error("test_object_renderer","Object render sentinel; no actual device");
}
}

#define FrozenRootProvider ObjectMemoryProvider
#define OwnedOutput ObjectMemoryOutput
#define load_starfield_lit_object object_memory_load
#define lit_asset_to_json object_memory_json
#define render_lit_warp object_memory_render
#define wmain lit_object_cli_entry
#include "../../src/cli/main.cpp"
#undef wmain
#undef render_lit_warp
#undef lit_asset_to_json
#undef load_starfield_lit_object
#undef OwnedOutput
#undef FrozenRootProvider

namespace {
unsigned checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
struct Reply{int status{};std::string text;};
Reply run(const std::vector<std::string>& args) {
    std::vector<std::wstring> storage{L"bgs-scene"};for(const auto& arg:args)storage.push_back(utf8_to_wide(arg));
    std::vector<wchar_t*> argv;for(auto& arg:storage)argv.push_back(arg.data());
    std::fflush(stdout);const int saved=_dup(_fileno(stdout));check(saved>=0,"cannot preserve stdout");
    int channel[2]{};if(_pipe(channel,4096,_O_BINARY)!=0){_close(saved);throw std::runtime_error("cannot create capture pipe");}
    if(_dup2(channel[1],_fileno(stdout))!=0){_close(saved);_close(channel[0]);_close(channel[1]);throw std::runtime_error("cannot redirect stdout");}
    _close(channel[1]);Reply reply;std::thread drain;
    try{drain=std::thread([&]{char data[4096];int count{};while((count=_read(channel[0],data,sizeof(data)))>0)reply.text.append(data,count);_close(channel[0]);});}
    catch(...){_dup2(saved,_fileno(stdout));_close(saved);_close(channel[0]);throw;}
    reply.status=lit_object_cli_entry(static_cast<int>(argv.size()),argv.data());std::fflush(stdout);
    const auto restored=_dup2(saved,_fileno(stdout));_close(saved);if(restored!=0)_close(_fileno(stdout));
    drain.join();check(restored==0,"cannot restore stdout");return reply;
}
void reset(){using namespace object_cli_test;providers=reads=loads=renders=stages=publications=cleanups=0;member_failure=false;acquired_cdb.reset();protected_paths.clear();}
std::vector<std::string> valid(bool render=false) {
    std::vector<std::string> args{render?"render-lit-object":"inspect-lit-object","--game","starfield","--root","memory-root",
        "--input","meshes/object.nif","--cdb","memory-cdb/source.cdb","--root-block","0"};
    if(render)args.insert(args.end(),{"--out","memory-output","--width","16","--height","12"});return args;
}
void reject(const std::vector<std::string>& args) {
    reset();const auto reply=run(args);
    check(reply.status==2 && reply.text.find("\"data\":null")!=std::string::npos && reply.text.find("unexpected_error")==std::string::npos,"invalid object request did not fail with typed error");
    using namespace object_cli_test;
    check(providers==0 && reads==0 && loads==0 && renders==0 && stages==0 && publications==0,"invalid object request crossed pre-IO gate");
}
LitAsset memory_object() {
    LitAsset asset;asset.base.game="starfield";asset.base.nif={"meshes/object.nif",path_from_utf8("memory-root/meshes/object.nif"),1,"nif"};
    asset.base.required_files.push_back(asset.base.nif);
    for(uint32_t i=0;i<5;++i) {
        Surface surface;surface.block_index=4+3*i;surface.name="member-"+std::to_string(i);
        surface.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};surface.indices={0,1,2};
        surface.metadata=Json::Object{{"typed_mesh_source_sentinel",i}};asset.base.surfaces.push_back(surface);
        LitSurfaceInputs input;input.frames.resize(3,{{0,0,1},{1,0,0},1});input.material.evidence=Json::Object{{"typed_material_source_sentinel",i}};
        asset.inputs.push_back(input);asset.base.required_files.push_back({"geometries/member-"+std::to_string(i)+".mesh",path_from_utf8("memory-root/geometries/member-"+std::to_string(i)+".mesh"),1,"mesh"});
    }
    asset.base.required_files.push_back({"source.cdb",path_from_utf8("memory-cdb/source.cdb"),3,"cdb"});
    for(unsigned i=0;i<12;++i)asset.base.required_files.push_back({"textures/map-"+std::to_string(i)+".dds",path_from_utf8("memory-root/textures/map-"+std::to_string(i)+".dds"),1,"dds"});
    asset.evidence=Json::Object{{"retained_object_sentinel",true}};return asset;
}
}

int main() {
    try {
        using namespace object_cli_test;
        for(bool rendering:{false,true}) {
            for(size_t at:{size_t(1),size_t(3),size_t(5),size_t(7),size_t(9)}){auto args=valid(rendering);args.erase(args.begin()+at,args.begin()+at+2);reject(args);}
            for(const char* root:{"-1","1.5","0x0","4294967296","nan",""}){auto args=valid(rendering);args[10]=root;reject(args);}
            for(const char* game:{"fallout4","skyrim-se-classic","skyrim-ng","Starfield"}){auto args=valid(rendering);args[2]=game;reject(args);}
            for(const char* flag:{"--game","--root","--input","--cdb","--root-block","--max-object-surfaces","--max-object-input-bytes","--max-object-geometry-bytes"}) {
                auto args=valid(rendering);args.insert(args.end(),{flag,"1",flag,"1"});reject(args);
            }
            for(const char* flag:{"--geometry-block","--mesh-slot","--instance","--model","--place","--unknown"}){auto args=valid(rendering);args.insert(args.end(),{flag,"0"});reject(args);}
            auto args=valid(rendering);args.insert(args.end(),{"--json","--json"});reject(args);
            for(const char* surfaces:{"0","4097","4294967295","4294967296","-1","1.5","nan"}){args=valid(rendering);args.insert(args.end(),{"--max-object-surfaces",surfaces});reject(args);}
            for(const char* flag:{"--max-object-input-bytes","--max-object-geometry-bytes"})
                for(const char* value:{"0","-1","1.5","18446744073709551616","bad"}){args=valid(rendering);args.insert(args.end(),{flag,value});reject(args);}
        }
        for(const char* flag:{"--out","--device","--light-direction","--light-radiance","--width","--view"}){auto args=valid();args.insert(args.end(),{flag,"1"});reject(args);}
        for(const char* command:{"inspect-lit-geometry","render-lit-geometry","inspect-geometry","render-geometry","inspect","render-asset","inspect-material","inspect-mesh","help","capabilities","inspect-membership","inspect-diagnostic-scene","render-diagnostic-scene"})
            for(const char* flag:{"--max-object-surfaces","--max-object-input-bytes","--max-object-geometry-bytes"})reject({command,flag,"1"});
        for(const char* command:{"inspect-lit-geometry","render-lit-geometry"})reject({command,"--root-block","0"});
        auto args=valid(true);args.insert(args.end(),{"--exposure-ev","33"});reject(args);
        args=valid(true);args.insert(args.end(),{"--light-direction","1e-13","0","0"});reject(args);
        fixture=memory_object();reset();args=valid();args[10]="4294967295";
        args.insert(args.end(),{"--max-object-surfaces","5","--max-object-input-bytes","123456","--max-object-geometry-bytes","654321"});
        const auto inspected=run(args);
        check(inspected.status==0 && inspected.text.find("\"asset\":"+object_memory_json(fixture).dump())!=std::string::npos,"typed object result not forwarded");
        check(root==UINT32_MAX && limits.max_surfaces==5 && limits.max_input_bytes==123456 && limits.max_geometry_bytes==654321,"root/limits miswired");
        check(providers==2 && reads==1 && loads==1 && stages==0 && renders==0,"CPU object inspect reached output/device or repeated acquisition");
        check(inspected.text.find("selected-geometry-only")==std::string::npos && inspected.text.find("normal-membership-retained-object")!=std::string::npos,"object mislabeled selected-only");
        reset();member_failure=true;const auto failed=run(valid(true));
        check(failed.status==2 && failed.text.find("test_member")!=std::string::npos && failed.text.find("\"member_ordinal\":1")!=std::string::npos,"member failure/context lost");
        check(loads==1 && stages==0 && renders==0 && publications==0,"partial member failure reached output or published");
        reset();const auto rendered=run(valid(true));
        check(rendered.status==2 && rendered.text.find("test_object_renderer")!=std::string::npos,"object render did not use shared renderer seam");
        check(stages==1 && renders==1 && cleanups==1 && publications==0,"render sentinel cleanup/publication incorrect");
        for(const auto& source:fixture.base.required_files)
            check(std::find(protected_paths.begin(),protected_paths.end(),source.physical_path)!=protected_paths.end(),"one of19 actual physical inputs missing from protection");
        check(std::find(protected_paths.begin(),protected_paths.end(),path_from_utf8("memory-root"))!=protected_paths.end(),"root not protected");
        check(std::find(protected_paths.begin(),protected_paths.end(),path_from_utf8("memory-cdb"))!=protected_paths.end(),"CDB parent not protected");
        auto caps=capabilities();check(caps["games"]==Json(Json::Array{"fallout4","skyrim-se-classic","skyrim-ng"}),"object broadened whole-asset adapters");
        check(command_game_support()["inspect-lit-object"]==Json(Json::Array{"starfield"}) && command_game_support()["render-lit-object"]==Json(Json::Array{"starfield"}),"object game roster wrong");
        std::cout<<"{\"ok\":true,\"object_cli_checks\":"<<checks<<",\"typed_memory_doubles\":true,\"CDB_IO\":false,\"graphics_device_created\":false}\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
