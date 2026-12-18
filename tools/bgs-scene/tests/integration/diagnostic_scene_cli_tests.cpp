// Actual CLI parser/wmain with typed memory acquisition/output/renderer doubles.
// This tests wiring and pre-IO admission, not NIFs, frames or filesystem guards.
#include "bgs_scene/render.hpp"
#include "bgs_scene/starfield_material.hpp"
#include "bgs_scene/starfield_mesh.hpp"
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
namespace diagnostic_cli_test {
unsigned providers{},loads{},reads{},validations{},stages{},span_calls{},asset_calls{},publications{},cleanups{};
bool empty_scene{},block_stage{true};
std::vector<DiagnosticModelSpec> seen_models;
std::vector<DiagnosticPlacementSpec> seen_placements;
DiagnosticScene fixture;
}
class DiagnosticMemoryProvider final : public ResourceProvider {
public:
    explicit DiagnosticMemoryProvider(const std::filesystem::path& root,uint64_t=512ULL*1024*1024):root_(root) {
        ++diagnostic_cli_test::providers;
    }
    std::shared_ptr<const FileData> read(std::string_view) override {
        ++diagnostic_cli_test::reads;
        throw Error("test_io","Unexpected file read in synthetic CLI test");
    }
    std::string scope() const override {return "frozen-root";}
    const std::filesystem::path& root() const noexcept {return root_;}
private:
    std::filesystem::path root_;
};
class DiagnosticMemoryOutput {
public:
    explicit DiagnosticMemoryOutput(const std::filesystem::path& destination,
        std::span<const std::filesystem::path> = {}):destination_(destination) {
        ++diagnostic_cli_test::stages;
        if(diagnostic_cli_test::block_stage)throw Error("test_stage","Output stage sentinel reached");
    }
    const std::filesystem::path& staging_path() const {return destination_;}
    const std::filesystem::path& destination_path() const {return destination_;}
    std::filesystem::path file_path(std::string_view name) const {return destination_/path_from_utf8(name);}
    void publish(){++diagnostic_cli_test::publications;}
    void cleanup(){++diagnostic_cli_test::cleanups;}
private:
    std::filesystem::path destination_; // No filesystem side effects, ever.
};
void diagnostic_test_validate(std::span<const DiagnosticModelSpec> models,std::span<const DiagnosticPlacementSpec> placements) {
    ++diagnostic_cli_test::validations;
    validate_diagnostic_request(models,placements); // Exercise the actual typed request validator.
}
DiagnosticScene diagnostic_test_load(ResourceProvider& provider,std::span<const DiagnosticModelSpec> models,
    std::span<const DiagnosticPlacementSpec> placements) {
    ++diagnostic_cli_test::loads;
    if(dynamic_cast<DiagnosticMemoryProvider*>(&provider)==nullptr)
        throw Error("test_provider","Wrong provider reached scene loader");
    diagnostic_cli_test::seen_models.assign(models.begin(),models.end());
    diagnostic_cli_test::seen_placements.assign(placements.begin(),placements.end());
    auto scene=diagnostic_cli_test::fixture;
    if(diagnostic_cli_test::empty_scene){scene.surfaces.clear();scene.draw_sources.clear();}
    return scene;
}
Json diagnostic_test_json(const DiagnosticScene& scene) {
    return Json::Object{{"typed_scene_sentinel",true},{"models",scene.models.size()},
        {"placements",scene.placements.size()},{"surface_count",scene.surfaces.size()}};
}
RenderResult diagnostic_test_span(std::span<const Surface>,const RenderOptions&) {
    ++diagnostic_cli_test::span_calls;
    throw Error("test_renderer","Span renderer sentinel reached before device creation");
}
RenderResult diagnostic_test_asset(const LoadedAsset&,const RenderOptions&) {
    ++diagnostic_cli_test::asset_calls;
    throw Error("test_old_renderer","Old renderer must not service diagnostic commands");
}
}

#define FrozenRootProvider DiagnosticMemoryProvider
#define OwnedOutput DiagnosticMemoryOutput
#define validate_diagnostic_request diagnostic_test_validate
#define load_starfield_diagnostic_scene diagnostic_test_load
#define diagnostic_scene_to_json diagnostic_test_json
#define render_warp_surfaces diagnostic_test_span
#define render_warp diagnostic_test_asset
#define wmain diagnostic_cli_entry
#include "../../src/cli/main.cpp"
#undef wmain
#undef render_warp
#undef render_warp_surfaces
#undef diagnostic_scene_to_json
#undef load_starfield_diagnostic_scene
#undef validate_diagnostic_request
#undef OwnedOutput
#undef FrozenRootProvider

namespace {
unsigned checks{};
void check(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}
struct Reply {int status{};std::string text;};
Reply run(const std::vector<std::string>& args) {
    std::vector<std::wstring> storage{L"bgs-scene"};for(const auto& arg:args)storage.push_back(utf8_to_wide(arg));
    std::vector<wchar_t*> argv;for(auto& arg:storage)argv.push_back(arg.data());
    std::fflush(stdout);const int saved=_dup(_fileno(stdout));check(saved>=0,"cannot preserve stdout");
    int channel[2]{};
    if(_pipe(channel,4096,_O_BINARY)!=0){_close(saved);throw std::runtime_error("cannot create capture pipe");}
    if(_dup2(channel[1],_fileno(stdout))!=0){_close(saved);_close(channel[0]);_close(channel[1]);throw std::runtime_error("cannot redirect stdout");}
    _close(channel[1]);Reply reply;std::thread drain;
    try {drain=std::thread([&]{char bytes[4096];int count{};
        while((count=_read(channel[0],bytes,sizeof(bytes)))>0)reply.text.append(bytes,count);
        _close(channel[0]);});}
    catch(...){_dup2(saved,_fileno(stdout));_close(saved);_close(channel[0]);throw;}
    reply.status=diagnostic_cli_entry(static_cast<int>(argv.size()),argv.data());
    std::fflush(stdout);const auto restored=_dup2(saved,_fileno(stdout));_close(saved);
    if(restored!=0)_close(_fileno(stdout));drain.join();check(restored==0,"cannot restore stdout");return reply;
}
void reset() {
    using namespace diagnostic_cli_test;
    providers=loads=reads=validations=stages=span_calls=asset_calls=publications=cleanups=0;
    empty_scene=false;block_stage=true;seen_models.clear();seen_placements.clear();
}
std::vector<std::string> valid(const char* command="inspect-diagnostic-scene") {
    return {command,"--game","starfield","--root","memory-root","--model","A","meshes/a.nif","0",
        "--place","left","A","0","0","0","0","0","0","1"};
}
void reject(const std::vector<std::string>& args) {
    reset();const auto reply=run(args);
    check(reply.status==2&&reply.text.find("\"data\":null")!=std::string::npos,"bad diagnostic request was accepted");
    check(reply.text.find("\"code\":\"unexpected_error\"")==std::string::npos,"bad request produced untyped failure");
    using namespace diagnostic_cli_test;
    check(providers==0&&loads==0&&reads==0&&stages==0&&span_calls==0&&asset_calls==0,
        "bad request reached provider/staging/graphics");
}
DiagnosticScene memory_scene(unsigned count) {
    DiagnosticScene scene;
    for(unsigned i=0;i<count;++i) {
        const auto id=i==0?"A":"B";
        auto binding=std::make_shared<StarfieldDiagnosticBinding>();binding->root_block=i;
        binding->source={i==0?"meshes/a.nif":"meshes/b.nif",{},64,std::string(64,i==0?'a':'b')};
        StarfieldDiagnosticGeometry geometry;geometry.block=7;geometry.mesh_slot=0;
        binding->geometries.push_back(geometry);
        DiagnosticSourceModel model;model.spec={id,binding->source.logical_path,i};model.binding=binding;
        model.mesh_sources.push_back({"meshes/shared.mesh",{},16,std::string(64,'c')});scene.models.push_back(model);
        scene.placements.push_back({i==0?"left":"right",id,Mat4{}});
        Surface surface;surface.block_index=7;scene.surfaces.push_back(surface);
        scene.draw_sources.push_back({i,i,0,0,Mat4{}});
    }
    return scene;
}
}
int main() {
    try {
        using namespace diagnostic_cli_test;
        for(size_t at:{size_t(1),size_t(3)}) {auto args=valid();args.erase(args.begin()+at,args.begin()+at+2);reject(args);}
        auto no_models=valid();no_models.erase(no_models.begin()+5,no_models.begin()+9);reject(no_models);
        auto no_places=valid();no_places.resize(9);reject(no_places);
        for(size_t keep=6;keep<9;++keep){auto args=valid();args.resize(keep);reject(args);}
        for(size_t keep=10;keep<19;++keep){auto args=valid();args.resize(keep);reject(args);}
        for(const auto* game:{"fallout4","skyrim-se-classic","skyrim-ng","Starfield"}){auto args=valid();args[2]=game;reject(args);}
        for(const auto* root:{"-1","+0","1.5","0x0","4294967296","NaN"," 1","1 ",""}){auto args=valid();args[8]=root;reject(args);}
        for(size_t at=12;at<=18;++at)for(const auto* value:{"nan","inf","-inf","1e100","bad"}){auto args=valid();args[at]=value;reject(args);}
        for(const auto* value:{"0","-1"}){auto args=valid();args[18]=value;reject(args);}
        for(const auto& id:{std::string(),std::string(257,'a'),std::string("bad\n"),std::string("bad\x7f"),std::string("non-ascii-\xc3\xa9")}) {
            auto args=valid();args[6]=id;args[11]=id;reject(args);
            args=valid();args[10]=id;reject(args);
        }
        for(const auto* path:{"../a.nif","textures/a.dds","meshes/a.mesh","meshes/../a.nif"}){auto args=valid();args[7]=path;reject(args);}
        auto ref=valid();ref[11]="absent";reject(ref);
        auto duplicate=valid();duplicate.insert(duplicate.end(),{"--model","A","meshes/b.nif","0"});reject(duplicate);
        duplicate=valid();duplicate.insert(duplicate.end(),{"--place","left","A","0","0","0","0","0","0","1"});reject(duplicate);
        auto unused=valid();unused.insert(unused.end(),{"--model","B","meshes/b.nif","0"});reject(unused);
        for(const auto* flag:{"--instance","--input","--cdb","--material","--mesh","--mesh-slot","--geometry-block","--root-block","--unknown"}) {
            auto args=valid();args.insert(args.end(),{flag,"forbidden"});reject(args);
        }
        for(const auto* flag:{"--game","--root"}){auto args=valid();args.insert(args.end(),{flag,"duplicate"});reject(args);}
        auto json=valid();json.insert(json.end(),{"--json","--json"});reject(json);
        auto extra=valid();extra.push_back("extra");reject(extra);
        for(const auto* flag:{"--out","--device","--width","--height","--span","--yaw-deg","--pitch-deg","--target-x"}) {
            auto args=valid();args.insert(args.end(),{flag,"1"});reject(args);
        }
        for(const auto* old:{"inspect","render-asset","inspect-material","inspect-mesh","inspect-geometry","render-geometry","inspect-membership","help","capabilities"})
            reject({old,"--model","A","meshes/a.nif","0"});
        auto proxy=valid();proxy.push_back("--overview-proxy");
        reset();const auto preview=run(proxy);
        check(preview.status==0 && preview.text.find("bgs-scene-map-models/v1")!=std::string::npos &&
              preview.text.find("test_io")!=std::string::npos && reads==1 && loads==0 && stages==0,
              "overview scan must expose a per-model read failure without drawing");
        proxy.push_back("--overview-proxy");reject(proxy);
        auto render_proxy=valid("render-diagnostic-scene");
        render_proxy.insert(render_proxy.end(),{"--out","memory-output","--overview-proxy"});reject(render_proxy);
        auto missing_out=valid("render-diagnostic-scene");reject(missing_out);
        for(const auto& pair:std::vector<std::pair<std::string,std::string>>{{"--device","hardware"},{"--width","0"},{"--height","4097"},
            {"--width","1.5"},{"--yaw-deg","nan"},{"--pitch-deg","inf"},{"--span","0"},{"--target-x","0"}}) {
            auto args=valid("render-diagnostic-scene");args.insert(args.end(),{"--out","memory-output",pair.first,pair.second});reject(args);
        }
        auto models=valid();for(size_t i=1;i<=controlled_instance_budget;++i) {
            const auto id="m"+std::to_string(i);
            models.insert(models.end(),{"--model",id,"meshes/a.nif","0","--place","p"+std::to_string(i),id,"0","0","0","0","0","0","1"});
        }
        reject(models);
        auto placements=valid();for(size_t i=1;i<=controlled_instance_budget;++i)placements.insert(placements.end(),{"--place","p"+std::to_string(i),"A","0","0","0","0","0","0","1"});reject(placements);

        // Single/multi-source success crosses real wmain, but the loaded scene
        // and serializer are explicit typed doubles, not algorithm acceptance.
        for(unsigned count:{1u,2u}) {
            reset();fixture=memory_scene(count);auto args=valid();
            if(count==2)args.insert(args.end(),{"--model","B","meshes/b.nif","1","--place","right","B","1","2","3","10","20","30","2"});
            args.push_back("--json");const auto reply=run(args);
            check(reply.status==0,"synthetic inspect failed");
            check(providers==1&&loads==1&&validations==1&&reads==0&&stages==0&&span_calls==0&&asset_calls==0,"inspect wiring counts changed");
            check(seen_models.size()==count&&seen_placements.size()==count,"model/place groups lost");
            check(seen_models[0].id=="A"&&seen_models[0].root_block==0&&seen_models[0].logical_nif=="meshes/a.nif","model fields miswired");
            if(count==2)check(seen_placements[1].transform.m==make_preview_placement({1,2,3},{10,20,30},2).m,"placement matrix miswired");
            check(reply.text.find("\"scene\":"+diagnostic_test_json(fixture).dump())!=std::string::npos,"typed scene not forwarded");
            for(const auto* field:{"\"mode\":\"geometry-diagnostic-v1\"","\"synthetic_colors\":true","\"graphics_device_created\":false","\"native_process\":{"})
                check(reply.text.find(field)!=std::string::npos,"missing inspect diagnostic scope/audit");
            check(reply.text.find("selected-geometry-only")==std::string::npos,"diagnostic scene mislabeled selected-only");
        }
        const auto multi=memory_scene(2);
        const auto left=diagnostic_draw_fields(multi,0),right=diagnostic_draw_fields(multi,1);
        check(left!=right,"same block number collapsed cross-NIF attribution");
        auto expected=Json::Object{{"surface_index",1u},{"model_index",1u},{"model_id","B"},
            {"logical_nif","meshes/b.nif"},{"nif_sha256",std::string(64,'b')},{"root_block",1u},
            {"block_index",7u},{"mesh_slot",0u},{"logical_mesh","meshes/shared.mesh"},{"mesh_sha256",std::string(64,'c')},
            {"placement_index",1u},{"instance_id","right"},{"source_geometry_index",0u},{"texture_index",0u},
            {"source_matrix",diagnostic_matrix(Mat4{})},{"placement_matrix",diagnostic_matrix(Mat4{})},{"draw_matrix",diagnostic_matrix(Mat4{})}};
        check(right==Json(expected),"flat draw typed identity/matrices incomplete");

        // Pure mapping only. Mock paths never reach real IO or OwnedOutput.
        DiagnosticMemoryProvider memory_provider(path_from_utf8("memory-root"));auto input_scene=multi;
        input_scene.required_files={{"meshes/a.nif",path_from_utf8("memory-root/meshes/a.nif"),1,"a"},
            {"meshes/a.mesh",path_from_utf8("memory-root/meshes/a.mesh"),1,"b"}};
        check(diagnostic_protected_inputs(input_scene,memory_provider)==std::vector<std::filesystem::path>{
            path_from_utf8("memory-root"),path_from_utf8("memory-root/meshes/a.nif"),path_from_utf8("memory-root/meshes/a.mesh")},
            "output protection omitted root or actual inputs");
        input_scene.required_files.push_back({});
        try{(void)diagnostic_protected_inputs(input_scene,memory_provider);throw std::runtime_error("empty physical input accepted");}
        catch(const Error& e){check(e.code()=="invalid_arguments","wrong physical provenance error");}

        reset();fixture=memory_scene(1);empty_scene=true;
        auto args=valid("render-diagnostic-scene");args.insert(args.end(),{"--out","memory-output"});
        const auto empty=run(args);
        check(empty.status==2&&empty.text.find("Diagnostic scene has no drawable surfaces")!=std::string::npos,"zero draw render not rejected");
        check(providers==1&&loads==1&&stages==0&&span_calls==0&&asset_calls==0,"zero draw render reached staging/device");
        reset();fixture=memory_scene(1);block_stage=false;const auto render=run(args);
        check(render.status==2&&render.text.find("test_renderer")!=std::string::npos,"render branch did not reach span sentinel");
        check(stages==1&&span_calls==1&&asset_calls==0&&publications==0&&cleanups==1,"render branch used old renderer or failed cleanup wiring");

        auto caps=capabilities();check(caps["games"]==Json(Json::Array{"fallout4","skyrim-se-classic","skyrim-ng"}),"legacy whole-asset games broadened");
        check(caps["conditional_membership"]["commands"]==Json(Json::Array{"inspect-membership"}),"membership scope broadened");
        check(caps["command_game_support"]["inspect-diagnostic-scene"]==Json(Json::Array{"starfield"}),"diagnostic inspect game mapping wrong");
        check(caps["command_game_support"]["render-diagnostic-scene"]==Json(Json::Array{"starfield"}),"diagnostic render game mapping wrong");
        const auto help=run({"help"});check(help.status==0&&help.text.find("inspect-diagnostic-scene --game starfield")!=std::string::npos&&
            help.text.find("render-diagnostic-scene --game starfield")!=std::string::npos,"help missing diagnostic commands");
        std::cout<<"{\"ok\":true,\"parser_wmain_checks\":"<<checks<<",\"synthetic_typed_doubles\":true,\"asset_io\":false,\"graphics_device_created\":false}\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
