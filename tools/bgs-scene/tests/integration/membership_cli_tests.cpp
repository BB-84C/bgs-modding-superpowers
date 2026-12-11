// Include the real token parser and wmain dispatch. Only input acquisition and
// the typed reader/adapter are memory doubles: this does NOT test real NIFs.
// The ordinary own-process audit still reads this image/system modules, read-only.
#include "bgs_scene/render.hpp"
#include "bgs_scene/starfield_material.hpp"
#include "bgs_scene/starfield_mesh.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_graph.hpp"
#include "bgs_scene/starfield_membership.hpp"
#include "bgs_scene/instances.hpp"
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <iostream>
#include <thread>

namespace bgs::scene {
namespace membership_cli_test {
unsigned provider_creations{}, reads{}, graph_reads{}, builds{};
unsigned render_calls{};
uint64_t file_limit{};
std::string logical_read;
StarfieldRawGraph graph;
StarfieldMembershipView view;
uint32_t selected_root{};
}
class MembershipMemoryProvider final : public ResourceProvider {
public:
    explicit MembershipMemoryProvider(const std::filesystem::path& root,
        uint64_t limit=512ULL*1024*1024) : root_(root) {
        ++membership_cli_test::provider_creations;
        membership_cli_test::file_limit=limit;
    }
    std::shared_ptr<const FileData> read(std::string_view logical) override {
        ++membership_cli_test::reads;
        membership_cli_test::logical_read=logical;
        auto file=std::make_shared<FileData>();
        file->source.logical_path=logical;
        file->bytes={0x42,0x53}; // A reader-call identity token, not a NIF fixture.
        return file;
    }
    std::string scope() const override {return "frozen-root";}
    const std::filesystem::path& root() const noexcept {return root_;}
private:
    std::filesystem::path root_; // Never passed to a filesystem writer/reader.
};
StarfieldRawGraph membership_memory_read(const FileData& file) {
    ++membership_cli_test::graph_reads;
    if(file.bytes!=std::vector<uint8_t>{0x42,0x53})throw std::runtime_error("wrong typed reader input");
    return membership_cli_test::graph;
}
StarfieldMembershipView membership_memory_build(const StarfieldRawGraph& graph,uint32_t root,bool preview=false) {
    if(preview)throw std::runtime_error("diagnostic CLI cannot enable export approximations");
    ++membership_cli_test::builds;
    if(graph.footer_roots!=membership_cli_test::graph.footer_roots)
        throw std::runtime_error("reader graph did not reach adapter");
    membership_cli_test::selected_root=root;
    return membership_cli_test::view;
}
RenderResult membership_memory_render(const LoadedAsset&,const RenderOptions&) {
    ++membership_cli_test::render_calls;
    throw std::runtime_error("membership dispatch reached renderer");
}
}

#define FrozenRootProvider MembershipMemoryProvider
#define read_starfield_raw_graph membership_memory_read
#define build_starfield_normal_membership membership_memory_build
#define render_warp membership_memory_render
#define wmain membership_cli_entry
#include "../../src/cli/main.cpp"
#undef wmain
#undef render_warp
#undef build_starfield_normal_membership
#undef read_starfield_raw_graph
#undef FrozenRootProvider

namespace {
unsigned checks{};
void check(bool value,const char* reason) {++checks;if(!value)throw std::runtime_error(reason);}
struct Reply {int status{};std::string text;};
Reply run(const std::vector<std::string>& args) {
    std::vector<std::wstring> storage{L"bgs-scene"};
    for(const auto& arg:args)storage.push_back(utf8_to_wide(arg));
    std::vector<wchar_t*> argv;
    for(auto& arg:storage)argv.push_back(arg.data());
    // Anonymous CRT pipe only: no work root, temporary file or spawned process.
    std::fflush(stdout);
    const int saved=_dup(_fileno(stdout));
    check(saved>=0,"cannot preserve stdout");
    int channel[2]{};
    if(_pipe(channel,4096,_O_BINARY)!=0) {_close(saved);throw std::runtime_error("cannot create capture pipe");}
    if(_dup2(channel[1],_fileno(stdout))!=0) {
        _close(channel[0]);_close(channel[1]);_close(saved);
        throw std::runtime_error("cannot redirect stdout");
    }
    _close(channel[1]);
    Reply reply;
    // Drain while wmain emits, so audit size cannot fill the pipe and deadlock.
    std::thread drain;
    try {
        drain=std::thread([&]{
            char bytes[4096];int count{};
            while((count=_read(channel[0],bytes,sizeof(bytes)))>0)reply.text.append(bytes,count);
            _close(channel[0]);
        });
    } catch(...) {
        _dup2(saved,_fileno(stdout));_close(saved);_close(channel[0]);throw;
    }
    reply.status=membership_cli_entry(static_cast<int>(argv.size()),argv.data());
    std::fflush(stdout);
    const auto restored=_dup2(saved,_fileno(stdout));_close(saved);
    if(restored!=0) _close(_fileno(stdout)); // Release the writer even on restore failure.
    drain.join();
    check(restored==0,"cannot restore stdout");
    return reply;
}
std::vector<std::string> valid(std::string root="0") {
    return {"inspect-membership","--game","starfield","--root","memory-root",
        "--input","meshes/control.nif","--root-block",std::move(root)};
}
void reject(const std::vector<std::string>& args,std::string_view code="invalid_arguments") {
    using namespace bgs::scene::membership_cli_test;
    provider_creations=reads=graph_reads=builds=render_calls=0;
    const auto reply=run(args);
    check(reply.status==2,"bad request did not fail through wmain");
    check(reply.text.find("\"code\":"+Json(code).dump())!=std::string::npos,"wrong typed admission error");
    check(reply.text.find("\"data\":null")!=std::string::npos,"error returned success data");
    check(provider_creations==0&&reads==0&&graph_reads==0&&builds==0&&render_calls==0,
        "admission failure reached provider/reader/adapter/renderer");
}
}
int main() {
    try {
        using namespace bgs::scene::membership_cli_test;
        for(size_t at=1;at<9;at+=2) {
            auto args=valid();args.erase(args.begin()+at,args.begin()+at+2);reject(args);
        }
        for(const auto* game:{"fallout4","skyrim-se-classic","skyrim-ng","Starfield"}) {
            auto args=valid();args[2]=game;reject(args,"unsupported_game");
        }
        for(const auto* value:{"-1","+1","1.0","0x0","4294967296","1tail"," 1","1 ",""})
            reject(valid(value));
        for(const auto* flag:{"--game","--root","--input","--root-block"}) {
            auto args=valid();args.insert(args.end(),{flag,"0"});reject(args);
        }
        for(const auto* flag:{"--instance","--instances","--cdb","--render","--out","--device",
            "--width","--height","--yaw-deg","--pitch-deg","--target-x","--target-y","--target-z",
            "--span","--mesh","--material","--mesh-slot","--geometry-block","--unknown"}) {
            auto args=valid();args.insert(args.end(),{flag,"forbidden"});reject(args);
        }
        auto duplicate=valid();duplicate.insert(duplicate.end(),{"--json","--json"});reject(duplicate);
        auto trailing=valid();trailing.push_back("extra");reject(trailing);
        auto missing=valid();missing.pop_back();reject(missing);
        for(const auto* old:{"inspect","render-asset","inspect-material","inspect-mesh",
            "inspect-geometry","render-geometry","help","capabilities"})reject({old,"--root-block","0"});

        // Legacy roster and supported asset adapters must not broaden.
        auto caps=capabilities();
        check(caps["commands"]==Json(Json::Array{"capabilities","help","inspect","render-asset",
            "inspect-material","inspect-mesh","inspect-geometry","render-geometry","inspect-membership","inspect-diagnostic-scene","render-diagnostic-scene",
            "inspect-lit-geometry","render-lit-geometry","inspect-lit-object","render-lit-object","inspect-lit-scene","render-lit-scene"}),"command roster drift");
        check(caps["games"]==Json(Json::Array{"fallout4","skyrim-se-classic","skyrim-ng"}),"legacy adapter admission changed");
        check(caps["command_game_support"]==Json(Json::Object{{"inspect",adapter_games()},
            {"render-asset",adapter_games()},{"inspect-material",Json::Array{"starfield"}},
            {"inspect-mesh",Json::Array{"starfield"}},{"inspect-geometry",Json::Array{"starfield"}},
            {"render-geometry",Json::Array{"starfield"}},{"inspect-membership",Json::Array{"starfield"}},
            {"inspect-diagnostic-scene",Json::Array{"starfield"}},{"render-diagnostic-scene",Json::Array{"starfield"}},
            {"inspect-lit-geometry",Json::Array{"starfield"}},{"render-lit-geometry",Json::Array{"starfield"}},
            {"inspect-lit-object",Json::Array{"starfield"}},{"render-lit-object",Json::Array{"starfield"}},
            {"inspect-lit-scene",Json::Array{"starfield"}},{"render-lit-scene",Json::Array{"starfield"}}}),"per-command support drift");
        const auto help=run({"help"});
        check(help.status==0&&help.text.find("inspect-membership --game starfield --root ROOT --input LOGICAL_NIF --root-block N [--json]")!=std::string::npos,
            "real help dispatch omitted membership usage");

        // Synthetic owned DTOs and typed doubles, not actual NIF decoding or
        // membership algorithm acceptance. Real serializers and audit are used.
        graph.bs_version=175;graph.footer_roots={0,UINT32_MAX};
        graph.source.logical_path="meshes/control.nif";
        view.source=graph.source;view.retained_blocks={0};view.visited_blocks={0};
        for(const auto* value:{"0","4294967295"}) {
            provider_creations=reads=graph_reads=builds=render_calls=0;
            view.root_block=selection_number(value,"--root-block");
            auto args=valid(value);args.push_back("--json");const auto reply=run(args);
            check(reply.status==0,"synthetic membership dispatch failed");
            check(provider_creations==1&&reads==1&&graph_reads==1&&builds==1,"dispatch did not consume exactly one NIF");
            check(render_calls==0,"membership dispatch reached graphics path");
            check(file_limit==32ULL*1024*1024&&logical_read=="meshes/control.nif","provider bound/input not wired");
            check(selected_root==view.root_block,"uint32 root selection not passed intact");
            check(reply.text.find("\"raw_graph\":"+starfield_raw_graph_to_json(graph).dump())!=std::string::npos,"raw graph projection not returned");
            check(reply.text.find("\"membership\":"+starfield_membership_to_json(view).dump())!=std::string::npos,"membership projection not returned");
            for(const auto* field:{"\"command\":\"inspect-membership\"","\"ok\":true","\"error\":null",
                "\"input_root\":\"memory-root\"","\"provider\":\"frozen-root\"","\"scope\":\"conditional-membership\"",
                "\"render_qualified\":false","\"world_transform_computed\":false","\"graphics_device_created\":false","\"native_process\":{"})
                check(reply.text.find(field)!=std::string::npos,"missing response scope/audit field");
            check(reply.text.find("\"graphics_device_created\":true")==std::string::npos,"CPU response claims device creation");
            check(reply.text.find("\"output_directory\":")==std::string::npos,"CPU response created output directory contract");
        }
        std::cout<<"{\"ok\":true,\"parser_wmain_checks\":"<<checks
            <<",\"synthetic_typed_doubles\":true,\"asset_io\":false,\"graphics_device_created\":false}\n";
        return 0;
    } catch(const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
}
