// Actual CLI parser/entrypoint with typed memory acquisition/output doubles.
// No CDB/NIF parsing, device, file output, or native-image acceptance claim.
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
#include <limits>
#include <thread>

namespace bgs::scene {
namespace lit_cli_test {
unsigned providers{},reads{},loads{},renders{},stages{},publications{},cleanups{};
std::string logical;
uint32_t block{};uint8_t slot{};
LitRenderOptions seen_options;
LitAsset fixture;
std::shared_ptr<const FileData> cdb_seen;
}
class LitMemoryProvider final : public ResourceProvider {
public:
    explicit LitMemoryProvider(const std::filesystem::path& root,uint64_t=512ULL*1024*1024):root_(root){++lit_cli_test::providers;}
    std::shared_ptr<const FileData> read(std::string_view logical) override {
        ++lit_cli_test::reads;
        auto file=std::make_shared<FileData>();
        file->bytes={0x43,0x44,0x42}; // Identity token only, never parsed.
        file->source={std::string(logical),root_/path_from_utf8(logical),3,sha256(file->bytes)};
        lit_cli_test::cdb_seen=file;return file;
    }
    const std::filesystem::path& root() const noexcept{return root_;}
    std::string scope() const override{return "frozen-root";}
private:
    std::filesystem::path root_; // Memory doubles only; never reaches real IO.
};
class LitMemoryOutput {
public:
    explicit LitMemoryOutput(const std::filesystem::path& path,std::span<const std::filesystem::path> = {}):path_(path){++lit_cli_test::stages;}
    const std::filesystem::path& staging_path() const{return path_;}
    const std::filesystem::path& destination_path() const{return path_;}
    std::filesystem::path file_path(std::string_view) const{throw Error("test_no_write","File writer must not run in memory CLI tests");}
    void publish(){++lit_cli_test::publications;}
    void cleanup(){++lit_cli_test::cleanups;}
private:
    std::filesystem::path path_;
};
LitAsset lit_memory_load(ResourceProvider&,std::string_view logical,const FileData& cdb,uint32_t block,uint8_t slot) {
    using namespace lit_cli_test;
    ++loads;lit_cli_test::logical=logical;lit_cli_test::block=block;lit_cli_test::slot=slot;
    if(cdb_seen.get()!=&cdb || cdb.bytes!=std::vector<uint8_t>{0x43,0x44,0x42})throw Error("test_cdb","CDB ownership not forwarded");
    return fixture;
}
Json lit_memory_json(const LitAsset& value) {
    return Json::Object{{"typed_lit_asset_sentinel",true},{"surfaces",value.base.surfaces.size()},{"bindings",value.inputs.size()}};
}
LitRenderResult lit_memory_render(const LitAsset&,const LitRenderOptions& options) {
    ++lit_cli_test::renders;lit_cli_test::seen_options=options;
    throw Error("test_lit_renderer","Lit renderer sentinel; no device created");
}
}

#define FrozenRootProvider LitMemoryProvider
#define OwnedOutput LitMemoryOutput
#define load_starfield_lit_geometry lit_memory_load
#define lit_asset_to_json lit_memory_json
#define render_lit_warp lit_memory_render
#define wmain lit_cli_entry
#include "../../src/cli/main.cpp"
#undef wmain
#undef render_lit_warp
#undef lit_asset_to_json
#undef load_starfield_lit_geometry
#undef OwnedOutput
#undef FrozenRootProvider

namespace {
unsigned checks{};
void check(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
struct Reply{int status;std::string text;};
Reply run(const std::vector<std::string>& args) {
    std::vector<std::wstring> storage{L"bgs-scene"};for(const auto& arg:args)storage.push_back(utf8_to_wide(arg));
    std::vector<wchar_t*> argv;for(auto& arg:storage)argv.push_back(arg.data());
    std::fflush(stdout);const int saved=_dup(_fileno(stdout));check(saved>=0,"cannot save stdout");
    int channel[2]{};
    if(_pipe(channel,4096,_O_BINARY)!=0){_close(saved);throw std::runtime_error("cannot create capture pipe");}
    if(_dup2(channel[1],_fileno(stdout))!=0){_close(saved);_close(channel[0]);_close(channel[1]);throw std::runtime_error("cannot redirect stdout");}
    _close(channel[1]);Reply reply{};std::thread drain;
    try{drain=std::thread([&]{char bytes[4096];int count{};while((count=_read(channel[0],bytes,sizeof(bytes)))>0)reply.text.append(bytes,count);_close(channel[0]);});}
    catch(...){_dup2(saved,_fileno(stdout));_close(saved);_close(channel[0]);throw;}
    reply.status=lit_cli_entry(static_cast<int>(argv.size()),argv.data());std::fflush(stdout);
    const auto restored=_dup2(saved,_fileno(stdout));_close(saved);if(restored!=0)_close(_fileno(stdout));
    drain.join();check(restored==0,"cannot restore stdout");return reply;
}
void reset(){using namespace lit_cli_test;providers=reads=loads=renders=stages=publications=cleanups=0;cdb_seen.reset();}
std::vector<std::string> valid(bool rendering=false) {
    std::vector<std::string> args{rendering?"render-lit-geometry":"inspect-lit-geometry","--game","starfield",
        "--root","memory-root","--input","meshes/test.nif","--cdb","memory-cdb/source.cdb",
        "--geometry-block","13","--mesh-slot","0"};
    if(rendering)args.insert(args.end(),{"--out","memory-output","--width","16","--height","12"});
    return args;
}
void reject(const std::vector<std::string>& args,const char* code="invalid_arguments") {
    reset();const auto reply=run(args);
    check(reply.status==2 && reply.text.find(std::string("\"code\":\"")+code+"\"")!=std::string::npos,"wrong request failure");
    using namespace lit_cli_test;
    check(providers==0 && reads==0 && loads==0 && renders==0 && stages==0,"invalid request reached IO/output/renderer");
}
template<class F> void error(F action,const char* code) {
    try{action();}catch(const Error& e){check(e.code()==code,"wrong typed helper rejection");return;}
    throw std::runtime_error("helper accepted invalid data");
}
}
int main() {
    try {
        using namespace lit_cli_test;
        for(bool rendering:{false,true}) {
            for(size_t at:{size_t(1),size_t(3),size_t(5),size_t(7),size_t(9),size_t(11)}) {
                auto args=valid(rendering);args.erase(args.begin()+at,args.begin()+at+2);reject(args);
            }
            auto args=valid(rendering);args.insert(args.end(),{"--json","--json"});reject(args);
            for(const char* flag:{"--game","--root","--input","--cdb","--geometry-block","--mesh-slot"}) {
                args=valid(rendering);args.insert(args.end(),{flag,"0"});reject(args);
            }
            for(const char* game:{"fallout4","skyrim-se-classic","skyrim-ng","Starfield"}){args=valid(rendering);args[2]=game;reject(args,"unsupported_game");}
            for(const char* slot:{"1","-1","3","256","0.5","NaN","4294967296"}){args=valid(rendering);args[12]=slot;reject(args);}
            for(const char* block:{"-1","1.5","4294967296","0x1","bad"}){args=valid(rendering);args[10]=block;reject(args);}
            for(const char* flag:{"--instance","--place","--model","--root-block","--unknown"}){args=valid(rendering);args.insert(args.end(),{flag,"0"});reject(args);}
        }
        for(const char* group:{"--light-direction","--light-radiance"}) {
            for(unsigned count=0;count<3;++count){auto args=valid(true);args.push_back(group);for(unsigned i=0;i<count;++i)args.push_back("1");reject(args);}
            auto args=valid(true);args.insert(args.end(),{group,"1","2","--view","final"});reject(args);
            args=valid(true);args.insert(args.end(),{group,"1","2","3",group,"1","2","3"});reject(args);
            for(unsigned axis=0;axis<3;++axis)for(const char* value:{"nan","inf","-inf","1e100","bad"}) {
                args=valid(true);args.insert(args.end(),{group,"1","2","3"});args[args.size()-3+axis]=value;reject(args);
            }
        }
        auto args=valid(true);args.insert(args.end(),{"--light-direction","0","0","0"});reject(args);
        args=valid(true);args.insert(args.end(),{"--light-radiance","1","-1","2"});reject(args);
        // Finite inputs outside C's supported bounds must cross the REAL shared
        // validator before any provider/read/load/render/stage counter changes.
        // lit_settings_to_json is intentionally not a double in this target.
        for(const auto& extra:std::vector<std::vector<std::string>>{
            {"--exposure-ev","33"},{"--exposure-ev","-33"},
            {"--direct-strength","10001"},{"--environment-strength","10001"},
            {"--light-radiance","10001","1","1"},{"--light-radiance","1","10001","1"},
            {"--light-radiance","1","1","10001"},{"--light-direction","1e-13","0","0"}}) {
            args=valid(true);args.insert(args.end(),extra.begin(),extra.end());reject(args);
        }
        for(const char* flag:{"--direct-strength","--environment-strength","--normal-strength","--roughness","--metalness","--occlusion"}) {
            for(const char* value:{"-1","nan","inf","1e100","bad"}){args=valid(true);args.insert(args.end(),{flag,value});reject(args);}
            args=valid(true);args.insert(args.end(),{flag,"0",flag,"1"});reject(args);
        }
        for(const char* flag:{"--normal-strength","--roughness","--metalness","--occlusion"}){args=valid(true);args.insert(args.end(),{flag,"1.01"});reject(args);}
        for(const char* flag:{"--exposure-ev","--environment-yaw-deg","--yaw-deg","--pitch-deg"})
            for(const char* value:{"nan","inf","bad"}){args=valid(true);args.insert(args.end(),{flag,value});reject(args);}
        for(const char* value:{"0","513","-1","1.5","4294967296"}){args=valid(true);args.insert(args.end(),{"--environment-samples",value});reject(args);}
        for(const char* flag:{"--max-upload-bytes","--max-target-readback-bytes","--max-environment-evaluations"})
            for(const char* value:{"0","-1","1.5","18446744073709551616","bad"}){args=valid(true);args.insert(args.end(),{flag,value});reject(args);}
        args=valid(true);args.insert(args.end(),{"--view","beauty"});reject(args);
        args=valid(true);args.insert(args.end(),{"--max-environment-evaluations","1"});reject(args,"resource_limit");
        for(const char* flag:{"--out","--light-direction","--light-radiance","--view","--normal-strength","--environment-samples","--max-upload-bytes"}) {
            args=valid();args.insert(args.end(),{flag,"1"});reject(args);
        }
        // Actual baseline contains 11 canonical commands, not a guessed count.
        for(const char* old:{"capabilities","help","inspect","render-asset","inspect-material","inspect-mesh","inspect-geometry","render-geometry","inspect-membership","inspect-diagnostic-scene","render-diagnostic-scene"})
            for(const char* flag:{"--light-direction","--light-radiance","--direct-strength","--environment-strength","--environment-yaw-deg","--exposure-ev","--environment-samples","--view","--normal-strength","--roughness","--metalness","--occlusion","--max-environment-evaluations","--max-upload-bytes","--max-target-readback-bytes"})
                reject({old,flag,"1","2","3"});
        fixture={};fixture.base.game="starfield";
        fixture.base.nif={"meshes/test.nif",path_from_utf8("memory-root/meshes/test.nif"),1,"nif"};
        Surface surface;surface.block_index=13;surface.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};surface.indices={0,1,2};
        fixture.base.surfaces.push_back(surface);fixture.inputs.resize(1);
        fixture.inputs[0].frames.resize(3,{{0,0,1},{1,0,0},1});
        reset();const auto inspect=run(valid());
        check(inspect.status==0 && inspect.text.find("\"asset\":"+lit_memory_json(fixture).dump())!=std::string::npos,"typed lit inspection not forwarded");
        check(providers==2 && reads==1 && loads==1 && renders==0 && stages==0,"inspect must acquire only root/CDB and typed loader, no device/output");
        check(logical=="meshes/test.nif" && block==13 && slot==0,"selected geometry wiring changed");
        check(inspect.text.find("\"graphics_device_created\":false")!=std::string::npos,"inspect claims device");
        reset();args=valid(true);args.insert(args.end(),{"--light-direction","-1","2","3","--light-radiance","4","5","6",
            "--direct-strength","2","--environment-strength","0.5","--environment-yaw-deg","-90","--exposure-ev","-2",
            "--environment-samples","32","--view","world-normal","--normal-strength","0.25","--roughness","0.8","--metalness","1","--occlusion","0"});
        const auto render=run(args);
        check(render.status==2 && render.text.find("test_lit_renderer")!=std::string::npos,"real render dispatch missed typed sentinel");
        check(renders==1 && stages==1 && cleanups==1 && publications==0,"render failure cleanup or dispatch incorrect");
        check(seen_options.studio.direction_to_light.x==-1 && seen_options.studio.direct_radiance.z==6 && seen_options.studio.environment_samples==32,"vector/sample settings lost");
        check(seen_options.studio.direct_strength==2 && seen_options.studio.environment_strength==0.5f && seen_options.studio.environment_yaw_degrees==-90 && seen_options.studio.exposure_ev==-2,"scalar settings lost");
        check(seen_options.view==LitView::world_normal && seen_options.overrides.normal_strength==0.25f && seen_options.overrides.roughness==0.8f && seen_options.overrides.metalness==1 && seen_options.overrides.occlusion==0,"diagnostic view/overrides lost");
        for(const auto* view:{"final","base-color","world-normal","roughness","metalness"}) {
            auto tokens=valid(true);tokens.insert(tokens.end(),{"--view",view});(void)lit_rendering_options(parse(tokens,"render-lit-geometry"));
        }
        check(lit_setting_origins(parse(args,"render-lit-geometry"))["--roughness"]==Json("diagnostic-override"),"override origin lost");
        LitMemoryProvider provider(path_from_utf8("memory-root"));FileData cdb;cdb.source.physical_path=path_from_utf8("memory-cdb/source.cdb");
        auto texture=std::make_shared<DdsTexture>();auto file=std::make_shared<FileData>();file->source.physical_path=path_from_utf8("memory-root/textures/normal.dds");texture->file=file;
        fixture.inputs[0].textures[1]=texture;fixture.inputs[0].material.bindings[1].kind=LitBindingKind::texture;
        const auto protected_paths=lit_protected_inputs(fixture,provider,cdb);
        check(std::find(protected_paths.begin(),protected_paths.end(),file->source.physical_path)!=protected_paths.end(),"actual bound DDS not protected");
        check(std::find(protected_paths.begin(),protected_paths.end(),cdb.source.physical_path)!=protected_paths.end(),"CDB not protected");
        fixture.inputs[0].material.bindings[1].kind=LitBindingKind::authored_constant;
        error([&]{(void)lit_protected_inputs(fixture,provider,cdb);},"invalid_arguments");
        const std::array<float,2> values{1,-2};const auto bytes=lit_float_bytes(values,8);
        check(bytes==std::vector<uint8_t>{0,0,128,63,0,0,0,192},"float32 LE encoding mismatch");
        error([&]{(void)lit_float_bytes(values,7);},"resource_limit");
        const std::array<float,1> nonfinite{std::numeric_limits<float>::infinity()};
        error([&]{(void)lit_float_bytes(nonfinite,4);},"renderer_error");
        auto caps=capabilities();
        check(caps["games"]==Json(Json::Array{"fallout4","skyrim-se-classic","skyrim-ng"}),"lit command broadened whole-asset adapters");
        check(caps["lit_geometry"]["game_lighting"]==Json(false),"controlled studio advertised game lighting");
        auto support=command_game_support();
        check(support["inspect-lit-geometry"]==Json(Json::Array{"starfield"}) && support["render-lit-geometry"]==Json(Json::Array{"starfield"}),"lit game roster wrong");
        std::cout<<"{\"ok\":true,\"parser_wiring_checks\":"<<checks<<",\"typed_memory_doubles\":true,\"input_io\":false,\"graphics_device_created\":false}\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
