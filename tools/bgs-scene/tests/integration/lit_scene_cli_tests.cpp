// Real CLI parser, pure scene request/settings validators and typed draw views.
// Acquisition/output/render doubles only: no wire IO, device or frame acceptance.
#include "bgs_scene/lit_scene.hpp"
#include "bgs_scene/diagnostic_scene.hpp"
#include "bgs_scene/instances.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_graph.hpp"
#include "bgs_scene/starfield_membership.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <limits>
#include <thread>

namespace bgs::scene {
namespace scene_cli_test {
unsigned providers{},reads{},loads{},renders{},stages{},publications{},cleanups{};
bool reject_model{},bad_frame{},echo_request{};
LitScene fixture;
LitScene seen_scene;
LitSceneLimits seen_limits;
std::vector<LitModelSpec> seen_models;
std::vector<LitInstanceSpec> seen_instances;
std::vector<Mat4> seen_worlds;
std::shared_ptr<const FileData> acquired;
std::vector<std::filesystem::path> protected_paths;
}
class SceneMemoryProvider final : public ResourceProvider {
public:
    explicit SceneMemoryProvider(const std::filesystem::path& root,uint64_t=512ULL*1024*1024):root_(root){++scene_cli_test::providers;}
    std::shared_ptr<const FileData> read(std::string_view logical) override {
        ++scene_cli_test::reads;auto file=std::make_shared<FileData>();file->bytes={0x43,0x44,0x42};
        file->source={std::string(logical),root_/path_from_utf8(logical),3,sha256(file->bytes)};
        scene_cli_test::acquired=file;return file;
    }
    std::string scope() const override{return "frozen-root";}
    const std::filesystem::path& root() const noexcept{return root_;}
private:std::filesystem::path root_; // Memory token only, never opened.
};
class SceneMemoryOutput {
public:
    explicit SceneMemoryOutput(const std::filesystem::path& path,std::span<const std::filesystem::path> inputs={}):path_(path){
        ++scene_cli_test::stages;scene_cli_test::protected_paths.assign(inputs.begin(),inputs.end());
    }
    const std::filesystem::path& staging_path() const{return path_;}
    const std::filesystem::path& destination_path() const{return path_;}
    std::filesystem::path file_path(std::string_view) const{throw Error("test_no_write","Memory CLI must never write evidence files");}
    void publish(){++scene_cli_test::publications;}
    void cleanup(){++scene_cli_test::cleanups;}
private:std::filesystem::path path_;
};
LitScene scene_memory_load(ResourceProvider&,const FileData& cdb,std::span<const LitModelSpec> models,
    std::span<const LitInstanceSpec> instances,const LitSceneLimits& limits) {
    using namespace scene_cli_test;++loads;seen_models.assign(models.begin(),models.end());
    seen_instances.assign(instances.begin(),instances.end());seen_limits=limits;
    if(acquired.get()!=&cdb)throw Error("test_CDB","CDB ownership was copied or replaced");
    if(reject_model)throw Error("test_model_rejected","Second real model's retained member rejected",
        Json::Object{{"model_id","B"},{"logical_nif","meshes/b.nif"},{"root_block",7},
            {"cause",Json::Object{{"code","unsupported_selected_type"},{"message","retained member sentinel"}}}});
    if(!echo_request)return fixture;
    LitScene result;result.limits=limits;result.instances.assign(instances.begin(),instances.end());
    for(const auto& spec:models) {
        const auto source=std::find_if(fixture.models.begin(),fixture.models.end(),[&](const auto& m){return m.spec.id==spec.id;});
        if(source==fixture.models.end())throw Error("test_model","Missing explicit memory model");
        result.models.push_back({spec,source->asset});
    }
    result.required_files=fixture.required_files;
    for(size_t i=0;i<instances.size();++i) {
        const auto model=std::find_if(models.begin(),models.end(),[&](const auto& m){return m.id==instances[i].model_id;});
        const auto mi=static_cast<uint32_t>(model-models.begin());
        for(size_t si=0;si<result.models.at(mi).asset->base.surfaces.size();++si)
            result.draw_sources.push_back({mi,static_cast<uint32_t>(i),static_cast<uint32_t>(si)});
    }
    for(const auto& view:lit_scene_draw_views(result))for(const auto& vertex:view.surface->vertices)
        expand_bounds(result.preview_bounds,transform_point(view.world,vertex.position));
    seen_scene=result;return result;
}
LitRenderResult scene_memory_draws(std::span<const LitDrawView> views,const LitRenderOptions& options) {
    using namespace scene_cli_test;++renders;
    if(views.size()!=(echo_request?seen_instances.size():fixture.draw_sources.size()))throw Error("test_views","Flat draw views were dropped");
    seen_worlds.clear();for(const auto& view:views)seen_worlds.push_back(view.world);
    if(!bad_frame)throw Error("test_scene_renderer","Draw-span render sentinel; no device created");
    LitRenderResult result;result.display.width=options.frame.width;result.display.height=options.frame.height;
    result.display.rgba.resize(1); // Wrong length must fail before any PNG/file API.
    return result;
}
}

#define FrozenRootProvider SceneMemoryProvider
#define OwnedOutput SceneMemoryOutput
#define load_starfield_lit_scene scene_memory_load
#define render_lit_draws_warp scene_memory_draws
#define wmain lit_scene_cli_entry
#include "../../src/cli/main.cpp"
#undef wmain
#undef render_lit_draws_warp
#undef load_starfield_lit_scene
#undef OwnedOutput
#undef FrozenRootProvider

namespace {
unsigned checks{};
void check(bool value,const char* message){++checks;if(!value)throw std::runtime_error(message);}
struct Reply{int status{};std::string text;};
Reply run(const std::vector<std::string>& args) {
    std::vector<std::wstring> storage{L"bgs-scene"};for(const auto& arg:args)storage.push_back(utf8_to_wide(arg));
    std::vector<wchar_t*> argv;for(auto& arg:storage)argv.push_back(arg.data());
    std::fflush(stdout);const int saved=_dup(_fileno(stdout));check(saved>=0,"cannot save stdout");
    int channel[2]{};if(_pipe(channel,4096,_O_BINARY)!=0){_close(saved);throw std::runtime_error("cannot create capture pipe");}
    if(_dup2(channel[1],_fileno(stdout))!=0){_close(saved);_close(channel[0]);_close(channel[1]);throw std::runtime_error("cannot redirect stdout");}
    _close(channel[1]);Reply reply;std::thread drain;
    try{drain=std::thread([&]{char bytes[4096];int n{};while((n=_read(channel[0],bytes,sizeof(bytes)))>0)reply.text.append(bytes,n);_close(channel[0]);});}
    catch(...){_dup2(saved,_fileno(stdout));_close(saved);_close(channel[0]);throw;}
    reply.status=lit_scene_cli_entry(static_cast<int>(argv.size()),argv.data());std::fflush(stdout);
    const auto restored=_dup2(saved,_fileno(stdout));_close(saved);if(restored!=0)_close(_fileno(stdout));
    drain.join();check(restored==0,"cannot restore stdout");return reply;
}
void reset(){using namespace scene_cli_test;providers=reads=loads=renders=stages=publications=cleanups=0;reject_model=bad_frame=echo_request=false;acquired.reset();protected_paths.clear();seen_models.clear();seen_instances.clear();seen_worlds.clear();seen_scene=LitScene{};}
std::vector<std::string> valid(bool render=false) {
    std::vector<std::string> args{render?"render-lit-scene":"inspect-lit-scene","--game","starfield","--root","memory-root",
        "--cdb","memory-cdb/source.cdb","--model","A","meshes/a.nif","3","--place","first","A","0","0","0","0","0","0","1"};
    if(render)args.insert(args.end(),{"--out","memory-output","--width","16","--height","12"});
    return args;
}
void reject(const std::vector<std::string>& args,const char* reason=nullptr) {
    reset();const auto reply=run(args);
    if(reply.status!=2 || reply.text.find("\"data\":null")==std::string::npos || reply.text.find("unexpected_error")!=std::string::npos) {
        std::string message="untyped/accepted invalid scene request:";
        for(const auto& arg:args)message+=" ["+arg+"]";
        throw std::runtime_error(message+"\n"+reply.text.substr(0,512));
    }
    ++checks;
    if(reason)check(reply.text.find(reason)!=std::string::npos,"invalid request rejected for a different reason");
    using namespace scene_cli_test;
    check(providers==0 && reads==0 && loads==0 && renders==0 && stages==0 && publications==0 && cleanups==0,"invalid scene request crossed pre-IO validation");
}
template<class Action>void error(Action action,const char* code) {
    try{action();}catch(const Error& e){check(e.code()==code,"wrong typed writer rejection");return;}
    throw std::runtime_error("invalid writer data accepted");
}
LitScene memory_scene() {
    LitScene scene;
    for(unsigned i=0;i<2;++i) {
        auto asset=std::make_shared<LitAsset>();asset->base.game="starfield";
        asset->base.nif={i?"meshes/b.nif":"meshes/a.nif",path_from_utf8(i?"memory-root/meshes/b.nif":"memory-root/meshes/a.nif"),1,i?"nifB":"nifA"};
        Surface surface;surface.block_index=13;surface.vertices={{{0,0,0},{0,0}},{{1,0,0},{1,0}},{{0,1,0},{0,1}}};surface.indices={0,1,2};
        surface.metadata=Json::Object{{"source_model",i}};asset->base.surfaces.push_back(surface);asset->inputs.resize(1);
        asset->inputs[0].frames.resize(3,{{0,0,1},{1,0,0},1});
        asset->inputs[0].material.evidence=Json::Object{{"typed_material",i}};
        asset->base.required_files.push_back(asset->base.nif);
        asset->base.required_files.push_back({"source.cdb",path_from_utf8("memory-cdb/source.cdb"),3,"cdb"});
        scene.models.push_back({{i?"B":"A",asset->base.nif.logical_path,i?7u:3u},asset});
        scene.required_files.push_back(asset->base.nif);
    }
    scene.required_files.push_back({"source.cdb",path_from_utf8("memory-cdb/source.cdb"),3,"cdb"});
    scene.instances={{"first","A",make_preview_placement({0,0,0},{0,0,0},1)},
        {"other","B",make_preview_placement({2,0,0},{0,0,30},2)},
        {"repeat","A",make_preview_placement({0,2,0},{0,0,0},1)}};
    scene.draw_sources={{0,0,0},{1,1,0},{0,2,0}};
    for(const auto& view:lit_scene_draw_views(scene))for(const auto& vertex:view.surface->vertices)
        expand_bounds(scene.preview_bounds,transform_point(view.world,vertex.position));
    return scene;
}
const std::array<std::string,16> identity_text{
    "1","0","0","0", "0","1","0","0", "0","0","1","0", "0","0","0","1"};
void matrix_group(std::vector<std::string>& args,const std::string& id,const std::string& model,
    const std::array<std::string,16>& values=identity_text) {
    args.insert(args.end(),{"--place-matrix",id,model});args.insert(args.end(),values.begin(),values.end());
}
std::vector<std::string> matrix_request(bool render=false) {
    auto args=valid(render);args.erase(args.begin()+11,args.begin()+21);
    std::vector<std::string> group;matrix_group(group,"first","A");args.insert(args.begin()+11,group.begin(),group.end());return args;
}
void matrix_bits(const Mat4& matrix,const std::array<uint32_t,16>& expected) {
    // Read typed f32s at the acquisition double, not JSON's interpretation of -0.
    for(size_t i=0;i<expected.size();++i)
        check(std::bit_cast<uint32_t>(matrix.m[i])==expected[i],"CLI matrix f32 bits changed");
    std::vector<uint8_t> bytes;for(uint32_t bits:expected)
        for(unsigned shift=0;shift<32;shift+=8)bytes.push_back(static_cast<uint8_t>(bits>>shift));
    check(lit_float_bytes(matrix.m,64)==bytes,"matrix little-endian f32 bytes changed");
}
void matrix_cli_checks() {
    using namespace scene_cli_test;
    for(bool rendering:{false,true}) {
        for(unsigned n=0;n<18;++n) {
            auto args=valid(rendering);args.erase(args.begin()+11,args.begin()+21);args.push_back("--place-matrix");
            for(unsigned j=0;j<n;++j)args.push_back("1");reject(args,"Incomplete diagnostic group");
        }
        // Every scalar position must use full-token finite f32 parsing.
        for(size_t slot=0;slot<16;++slot)for(const char* bad:{"nan","NaN","inf","-inf","1e100","1e-100","1junk","0x1p0","+1"," 1","1 ","1e","","--json"}) {
            auto args=matrix_request(rendering);args[14+slot]=bad;reject(args);
        }
        for(size_t slot=12;slot<16;++slot) {
            auto args=matrix_request(rendering);args[14+slot]=slot==15?"0":"0.25";reject(args,"Instance transforms must be affine");
        }
        for(const char* determinant:{"0","-1"}){auto args=matrix_request(rendering);args[14]=determinant;reject(args,"finite positive determinant");}
        for(size_t slot:{size_t(12),size_t(13)})for(const std::string bad:{std::string(""),std::string(257,'x'),std::string("bad\nID")}) {
            auto args=matrix_request(rendering);args[slot]=bad;reject(args);
        }
        auto args=matrix_request(rendering);args[13]="undeclared";reject(args);
        args=matrix_request(rendering);args.push_back("19");reject(args,"Unknown argument");
        args=matrix_request(rendering);matrix_group(args,"first","A");reject(args,"Duplicate instance ID");
        args=matrix_request(rendering);args.insert(args.end(),{"--model","A","meshes/other.nif","0"});reject(args);
        args=matrix_request(rendering);args.insert(args.end(),{"--model","unused","meshes/unused.nif","0"});reject(args);
        args=matrix_request(rendering);args.insert(args.end(),{"--model","B","meshes/b.nif","7"});matrix_group(args,"first","B");reject(args);
        args=matrix_request(rendering);matrix_group(args,"second","A");args.insert(args.end(),{"--max-scene-instances","1"});reject(args);
        for(bool matrix_first:{false,true}) {
            args=valid(rendering);
            if(matrix_first) {
                std::vector<std::string> group;matrix_group(group,"matrix","A");args.insert(args.begin()+7,group.begin(),group.end());
            } else matrix_group(args,"matrix","A");
            reject(args,"Do not mix --place and --place-matrix");
        }
        args=matrix_request(rendering);for(size_t i=1;i<=controlled_instance_budget;++i)matrix_group(args,"instance-"+std::to_string(i),"A");reject(args);
    }
    for(const char* command:{"help","capabilities","inspect","render-asset","inspect-material","inspect-mesh","inspect-geometry","render-geometry","inspect-membership","inspect-diagnostic-scene","render-diagnostic-scene","inspect-lit-geometry","render-lit-geometry","inspect-lit-object","render-lit-object"}) {
        std::vector<std::string> args{command};matrix_group(args,"first","A");reject(args);
    }
    fixture=memory_scene();reset();echo_request=true;
    auto reply=run(matrix_request());check(reply.status==0 && providers==2 && reads==1 && loads==1 && renders==0 && stages==0,"identity matrix inspect not admitted");
    check(seen_instances.size()==1,"identity matrix instance lost");
    matrix_bits(seen_instances[0].transform,{0x3f800000,0,0,0,0,0x3f800000,0,0,0,0,0x3f800000,0,0,0,0,0x3f800000});
    check(reply.text.find("caller-preview-authored-lit-scene")!=std::string::npos && reply.text.find("\"game_world_placement\":false")!=std::string::npos,"matrix input upgraded coordinate authority");
    // Nine significant digits and signed zeros must survive without a double/Euler conversion.
    const std::array<std::string,16> precise{
        "1.00000012","-0","0.100000001","16777218", "0","1","-1.00000012","-0",
        "-0","0","1","1.17549435e-38", "-0","0","-0","1"};
    const std::array<uint32_t,16> precise_bits{
        0x3f800001,0x80000000,0x3dcccccd,0x4b800001, 0,0x3f800000,0xbf800001,0x80000000,
        0x80000000,0,0x3f800000,0x00800000, 0x80000000,0,0x80000000,0x3f800000};
    for(bool rendering:{false,true}) {
        auto args=valid(rendering);args.erase(args.begin()+11,args.begin()+21);matrix_group(args,"precise","A",precise);
        reset();echo_request=true;reply=run(args);
        check(reply.status==(rendering?2:0),"precise matrix request failed before expected boundary");
        check(loads==1 && seen_instances.size()==1,"precise matrix never reached typed loader");matrix_bits(seen_instances[0].transform,precise_bits);
        if(rendering)check(reply.text.find("test_scene_renderer")!=std::string::npos && renders==1 && stages==1 && cleanups==1 && publications==0,"precise matrix render did not reach draw sentinel");
    }
    const std::array<std::string,16> affine{
        "2","3","5","11", "0","7","13","17", "0","0","19","23", "0","0","0","1"};
    const Mat4 expected{{2,3,5,11,0,7,13,17,0,0,19,23,0,0,0,1}};
    // Noncommuting source translation models the existing serialized root once.
    auto asset=std::make_shared<LitAsset>(*fixture.models[0].asset);
    asset->base.surfaces[0].world=Mat4{{1,0,0,2,0,1,0,3,0,0,1,5,0,0,0,1}};
    fixture.models[0].asset=asset;
    for(bool rendering:{false,true}) {
        auto args=valid(rendering);args.erase(args.begin()+7,args.begin()+21);
        matrix_group(args,"second","B"); // Forward model references are legal.
        args.insert(args.end(),{"--model","B","meshes/b.nif","7"});matrix_group(args,"first","A",affine);
        args.insert(args.end(),{"--model","A","meshes/a.nif","3"});matrix_group(args,"repeat","A");
        reset();echo_request=true;reply=run(args);
        check(reply.status==(rendering?2:0) && loads==1 && seen_instances.size()==3 && seen_models.size()==2,"matrix multi-instance request not forwarded");
        check(seen_instances[0].id=="second" && seen_instances[1].id=="first" && seen_instances[2].id=="repeat" && seen_models[0].id=="B" && seen_models[1].id=="A","caller instance/model ordering changed");
        check(seen_instances[1].transform.m==expected.m,"matrix row-major values transposed/reconstructed");
        const auto point=transform_point(seen_instances[1].transform,{1,2,3});
        check(point.x==34 && point.y==70 && point.z==80,"row-major column-vector placement changed");
        if(rendering) {
            check(reply.text.find("test_scene_renderer")!=std::string::npos && seen_worlds.size()==3,"matrix request missed draw-span renderer");
            const Mat4 world{{2,3,5,49,0,7,13,103,0,0,19,118,0,0,0,1}};
            check(seen_worlds[1].m==world.m,"source/root composed zero/twice or in reversed order");
            const auto views=lit_scene_draw_views(seen_scene);
            auto fields=lit_scene_draw_fields(seen_scene,1,views[1]);
            check(fields["placement_matrix"]==diagnostic_matrix(expected) && fields["effective_world"]==diagnostic_matrix(world) &&
                fields["source_matrix"]==diagnostic_matrix(asset->base.surfaces[0].world),"per-draw writer fields changed source/placement/effective matrices");
            const auto p=transform_point(seen_worlds[1],{1,2,3});check(p.x==72 && p.y==156 && p.z==175,"effective affine point incorrect");
            check(stages==1 && renders==1 && cleanups==1 && publications==0,"matrix sentinel cleanup failed");
        } else {
            const auto placement="\"transform\":"+diagnostic_matrix(expected).dump();
            check(reply.text.find(placement)!=std::string::npos,"inspect lost caller matrix");
            check(stages==0 && renders==0 && publications==0,"matrix inspect used output/device");
        }
    }
    reset();echo_request=true;auto args=matrix_request();for(unsigned i=1;i<64;++i)matrix_group(args,"instance-"+std::to_string(i),"A");
    reply=run(args);check(reply.status==0 && seen_instances.size()==64 && loads==1 && stages==0,"64 matrix instances must remain admissible");
    fixture=memory_scene();reset();echo_request=true;reply=run(valid());
    check(reply.status==0 && seen_instances.size()==1 && seen_instances[0].transform.m==Mat4{}.m,"legacy --place identity/default behavior changed");
    reset();echo_request=true;args=valid();args[14]="2";args[15]="3";args[16]="5";args[19]="90";args[20]="2";reply=run(args);
    check(reply.status==0 && seen_instances.size()==1 && seen_instances[0].transform.m==make_preview_placement({2,3,5},{0,0,90},2).m,"legacy --place Euler/scale convention changed");
    reset();const auto caps=run({"capabilities"});
    check(caps.status==0 && caps.text.find("\"commands\":[\"capabilities\",\"help\",\"inspect\",\"render-asset\",\"inspect-material\",\"inspect-mesh\",\"inspect-geometry\",\"render-geometry\",\"inspect-membership\",\"inspect-diagnostic-scene\",\"render-diagnostic-scene\",\"inspect-lit-geometry\",\"render-lit-geometry\",\"inspect-lit-object\",\"render-lit-object\",\"inspect-lit-scene\",\"render-lit-scene\"]")!=std::string::npos,"17 command names changed");
}
}

int main() {
    try {
        using namespace scene_cli_test;
        for(bool rendering:{false,true}) {
            for(size_t at:{size_t(1),size_t(3),size_t(5)}){auto args=valid(rendering);args.erase(args.begin()+at,args.begin()+at+2);reject(args);}
            auto args=valid(rendering);args.erase(args.begin()+7,args.begin()+11);reject(args); // No model/root default.
            args=valid(rendering);args.erase(args.begin()+11,args.begin()+21);reject(args); // No identity instance default.
            for(const char* flag:{"--input","--root-block","--geometry-block","--mesh-slot","--instance","--unknown"}){args=valid(rendering);args.insert(args.end(),{flag,"0"});reject(args);}
            for(const char* game:{"fallout4","skyrim-se-classic","skyrim-ng","Starfield"}){args=valid(rendering);args[2]=game;reject(args);}
            for(const char* root:{"-1","1.5","0x0","4294967296","nan",""}){args=valid(rendering);args[10]=root;reject(args);}
            for(const char* scale:{"0","-1","nan","inf","1e100"}){args=valid(rendering);args[20]=scale;reject(args);}
            args=valid(rendering);args[13]="undeclared";reject(args);
            args=valid(rendering);args.insert(args.end(),{"--model","unused","meshes/unused.nif","0"});reject(args);
            args=valid(rendering);args.insert(args.end(),{"--model","A","meshes/other.nif","0"});reject(args);
            args=valid(rendering);args.insert(args.end(),{"--place","first","A","0","0","0","0","0","0","1"});reject(args);
            args=valid(rendering);args.insert(args.end(),{"--json","--json"});reject(args);
            for(const char* group:{"--model","--place"})for(unsigned n=0;n<(std::string(group)=="--model"?3u:9u);++n){
                args=valid(rendering);args.push_back(group);for(unsigned j=0;j<n;++j)args.push_back("1");reject(args);
            }
            for(const char* flag:{"--max-scene-models","--max-scene-instances","--max-scene-draws","--max-scene-input-bytes","--max-scene-geometry-bytes", "--max-object-surfaces","--max-object-input-bytes","--max-object-geometry-bytes"}) {
                for(const char* value:{"0","-1","1.5","18446744073709551616","bad"}){args=valid(rendering);args.insert(args.end(),{flag,value});reject(args);}
                args=valid(rendering);args.insert(args.end(),{flag,"1",flag,"1"});reject(args);
            }
            for(auto cap:{std::pair{"--max-scene-models",controlled_instance_budget+1},std::pair{"--max-scene-instances",controlled_instance_budget+1},
                    std::pair{"--max-scene-draws",draw_capacity_budget+1},std::pair{"--max-object-surfaces",size_t(4097)}}) {
                args=valid(rendering);args.insert(args.end(),{cap.first,std::to_string(cap.second)});reject(args);
            }
        }
        for(const char* flag:{"--out","--device","--width","--view","--light-direction","--environment-samples"}){auto args=valid();args.insert(args.end(),{flag,"1"});reject(args);}
        for(const auto& extra:std::vector<std::vector<std::string>>{{"--exposure-ev","33"},{"--light-direction","1e-13","0","0"},{"--environment-strength","10001"},{"--light-radiance","10001","1","1"},{"--max-environment-evaluations","1"}}){
            auto args=valid(true);args.insert(args.end(),extra.begin(),extra.end());reject(args);
        }
        for(const char* command:{"help","capabilities","inspect","render-asset","inspect-material","inspect-mesh","inspect-geometry","render-geometry","inspect-membership","inspect-diagnostic-scene","render-diagnostic-scene","inspect-lit-geometry","render-lit-geometry","inspect-lit-object","render-lit-object"})
            reject({command,"--max-scene-models","1"});
        fixture=memory_scene();reset();auto args=valid();
        args.insert(args.end(),{"--model","B","meshes/b.nif","7","--place","other","B","2","0","0","0","0","30","2",
            "--place","repeat","A","0","2","0","0","0","0","1","--max-scene-models","2","--max-scene-instances","3","--max-scene-draws","3",
            "--max-scene-input-bytes","123456","--max-scene-geometry-bytes","654321","--max-object-surfaces","5",
            "--max-object-input-bytes","111111","--max-object-geometry-bytes","222222"});
        const auto inspected=run(args);
        check(inspected.status==0 && inspected.text.find("\"scene\":"+lit_scene_to_json(fixture).dump())!=std::string::npos,"typed scene serialization not forwarded");
        check(inspected.text.find("\"data\":{\"asset\":")==std::string::npos,"scene masquerades as aggregate asset");
        check(providers==2 && reads==1 && loads==1 && renders==0 && stages==0,"CPU scene inspect acquisition/output/device wrong");
        check(seen_models.size()==2 && seen_instances.size()==3 && seen_models[1].root_block==7,"explicit model/instance request lost");
        check(seen_limits.max_models==2 && seen_limits.max_instances==3 && seen_limits.max_draws==3 && seen_limits.max_unique_input_bytes==123456 && seen_limits.max_unique_geometry_bytes==654321 && seen_limits.object_limits.max_surfaces==5 && seen_limits.object_limits.max_input_bytes==111111 && seen_limits.object_limits.max_geometry_bytes==222222,"scene/nested-object limits lost");
        reset();reject_model=true;auto failed=run(valid(true));
        check(failed.status==2 && failed.text.find("test_model_rejected")!=std::string::npos && failed.text.find("\"model_id\":\"B\"")!=std::string::npos,"model cause/identity lost");
        check(stages==0 && renders==0 && publications==0,"partial model load reached stage/render/publication");
        reset();failed=run(valid(true));check(failed.text.find("test_scene_renderer")!=std::string::npos,"scene did not use typed draw-span renderer");
        check(stages==1 && renders==1 && cleanups==1 && publications==0,"scene render sentinel atomic cleanup wrong");
        for(const auto& model:fixture.models)check(std::find(protected_paths.begin(),protected_paths.end(),model.asset->base.nif.physical_path)!=protected_paths.end(),"model NIF not protected");
        check(std::find(protected_paths.begin(),protected_paths.end(),path_from_utf8("memory-root"))!=protected_paths.end(),"input root not protected");
        check(std::find(protected_paths.begin(),protected_paths.end(),path_from_utf8("memory-cdb"))!=protected_paths.end(),"CDB parent not protected");
        reset();bad_frame=true;failed=run(valid(true));
        check(failed.status==2 && failed.text.find("Lit RGBA output length mismatch")!=std::string::npos && publications==0 && cleanups==1,"incomplete renderer output reached PNG/publication");
        const auto views=lit_scene_draw_views(fixture);LitRenderOptions options;options.frame.width=16;options.frame.height=12;
        check(lit_sidecar_admission(views,options)==3*(3*48+3*4),"per-draw duplicate source evidence not accurately charged");
        auto fields0=lit_scene_draw_fields(fixture,0,views[0]),fields1=lit_scene_draw_fields(fixture,1,views[1]);
        check(fields0["block_index"]==fields1["block_index"] && fields0["model_id"]!=fields1["model_id"],"same-block model source attribution collided");
        check(fields1["effective_world"]==diagnostic_matrix(views[1].world) && fields1["source_matrix"]==diagnostic_matrix(views[1].surface->world),"source/effective matrix identity lost");
        SceneMemoryProvider provider(path_from_utf8("memory-root"));FileData cdb;cdb.source.physical_path=path_from_utf8("memory-cdb/source.cdb");
        auto bound=std::make_shared<LitAsset>(*fixture.models[0].asset);
        auto texture=std::make_shared<DdsTexture>();auto source=std::make_shared<FileData>();
        source->source.physical_path=path_from_utf8("memory-root/textures/actual-not-in-roster.dds");texture->file=source;
        bound->inputs[0].textures[1]=texture;bound->inputs[0].material.bindings[1].kind=LitBindingKind::texture;
        auto protection_scene=fixture;protection_scene.models[0].asset=bound;
        const auto protected_actual=lit_scene_protected_inputs(protection_scene,provider,cdb);
        check(std::find(protected_actual.begin(),protected_actual.end(),source->source.physical_path)!=protected_actual.end(),"actual model texture omitted from union protection");
        bound->inputs[0].material.bindings[1].kind=LitBindingKind::authored_constant;
        error([&]{lit_scene_protected_inputs(protection_scene,provider,cdb);},"invalid_arguments");
        LitRenderResult frame;frame.display.width=16;frame.display.height=12;frame.display.rgba.resize(16*12*4);
        for(auto* values:{&frame.linear_hdr,&frame.normal_roughness,&frame.diffuse,&frame.specular})values->resize(16*12*4);
        check(lit_frame_admission(frame,options)==4*16*12*16,"complete raw MRT admission count wrong");
        frame.specular.pop_back();error([&]{lit_frame_admission(frame,options);},"renderer_error");
        frame.specular.resize(16*12*4);frame.diffuse[0]=std::numeric_limits<float>::infinity();error([&]{lit_frame_admission(frame,options);},"renderer_error");
        check(command_game_support()["render-lit-scene"]==Json(Json::Array{"starfield"}),"scene game support broadened adapters");
        matrix_cli_checks();
        std::cout<<"{\"ok\":true,\"scene_cli_checks\":"<<checks<<",\"typed_memory_doubles\":true,\"wire_IO\":false,\"graphics_device_created\":false}\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
