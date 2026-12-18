#include "bgs_scene/render.hpp"
#include "bgs_scene/starfield_material.hpp"
#include "bgs_scene/starfield_mesh.hpp"
#include "bgs_scene/starfield_geometry.hpp"
#include "bgs_scene/starfield_graph.hpp"
#include "bgs_scene/starfield_membership.hpp"
#include "bgs_scene/instances.hpp"
#include "bgs_scene/diagnostic_scene.hpp"
#include "bgs_scene/lit_render.hpp"
#include "bgs_scene/lit_scene.hpp"
#include "starfield_overview.hpp"

#include <Windows.h>
#include <Psapi.h>
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fcntl.h>
#include <fstream>
#include <io.h>
#include <map>
#include <limits>
#include <memory>
#include <new>
#include <optional>

using namespace bgs::scene;
namespace {
using AssetLoader=LoadedAsset(*)(ResourceProvider&,std::string_view);
struct Adapter {const char* id;const char* nif;const char* material;AssetLoader load;};
constexpr Adapter adapters[]{
    {"fallout4","20.2.0.7 / User12 / BS130 static BSTriShape, tree hierarchy","local BGSM version 2 opaque base color",load_fo4_asset},
    {"skyrim-se-classic","20.2.0.7 / User12 / BS100 static BSTriShape, tree hierarchy","embedded default NIF lighting + nine-slot texture set",load_skyrim_se_classic_asset},
    {"skyrim-ng","20.2.0.7 / User12 / BS100 static BSTriShape, tree hierarchy","embedded default NIF lighting + nine-slot texture set",load_skyrim_ng_asset}
};
Json adapter_games() {auto games=Json::array();for(const auto& adapter:adapters)games.push_back(adapter.id);return games;}
const Adapter& select_adapter(std::string_view game) {
    for(const auto& adapter:adapters)if(game==adapter.id)return adapter;
    throw Error("unsupported_game","Game adapter is not implemented",Json::Object{{"game",game},{"implemented_games",adapter_games()}});
}
Json envelope(bool ok, const std::string& command, Json data, Json error) {
    return Json::Object{{"ok",ok},{"tool","bgs-scene"},{"command",command},{"data",std::move(data)},{"error",std::move(error)}};
}
int emit_bytes(const std::string& bytes, int status) {
    if (std::fwrite(bytes.data(),1,bytes.size(),stdout) != bytes.size() || std::fflush(stdout)) return 3;
    return status;
}
struct Options {
    std::map<std::string,std::string,std::less<>> values;
    std::vector<AssetPlacement> placements;
    std::vector<DiagnosticModelSpec> models;
    std::vector<DiagnosticPlacementSpec> scene_placements;
    std::optional<Vec3> light_direction,light_radiance;
    auto find(std::string_view key) const {return values.find(key);}
    auto end() const {return values.end();}
    auto count(std::string_view key) const {return values.count(key);}
};
float number(const std::string& text,const std::string& key);
uint32_t selection_number(const std::string& text,const char* key,uint32_t maximum);
Options parse(const std::vector<std::string>& args, std::string_view command) {
    Options result;
    bool json_seen=false;
    std::string_view placement_kind;
    for (size_t i=1; i<args.size(); ++i) {
        const auto& key=args[i];
        if (command=="inspect-diagnostic-scene" && key=="--overview-proxy") {
            if (!result.values.emplace(key,"1").second)
                throw Error("invalid_arguments","Duplicate --overview-proxy");
            continue;
        }
        if (key=="--json") {
            if (json_seen && (command=="inspect-material" || command=="inspect-mesh" ||
                command=="inspect-geometry" || command=="render-geometry" || command=="inspect-membership" ||
                command=="inspect-diagnostic-scene" || command=="render-diagnostic-scene" ||
                command=="inspect-lit-geometry" || command=="render-lit-geometry" ||
                command=="inspect-lit-object" || command=="render-lit-object" ||
                command=="inspect-lit-scene" || command=="render-lit-scene"))
                throw Error("invalid_arguments","Duplicate argument",Json::Object{{"argument",key}});
            json_seen=true; continue;
        }
        const bool asset=command=="inspect" || command=="render-asset";
        const bool geometry=command=="inspect-geometry" || command=="render-geometry";
        const bool lit=command=="inspect-lit-geometry" || command=="render-lit-geometry";
        const bool lit_object=command=="inspect-lit-object" || command=="render-lit-object";
        const bool lit_scene=command=="inspect-lit-scene" || command=="render-lit-scene";
        const bool lit_render=command=="render-lit-geometry" || command=="render-lit-object" || command=="render-lit-scene";
        const bool membership=command=="inspect-membership";
        const bool diagnostic=command=="inspect-diagnostic-scene" || command=="render-diagnostic-scene";
        if(lit_render && (key=="--light-direction" || key=="--light-radiance")) {
            auto& value=key=="--light-direction"?result.light_direction:result.light_radiance;
            if(value)throw Error("invalid_arguments","Duplicate argument",Json::Object{{"argument",key}});
            if(args.size()-i-1<3)throw Error("invalid_arguments","Light group requires three values",Json::Object{{"argument",key}});
            for(size_t n=1;n<=3;++n)if(args[i+n].empty() || args[i+n].starts_with("--"))
                throw Error("invalid_arguments","Light group requires three values",Json::Object{{"argument",key}});
            value=Vec3{number(args[i+1],key),number(args[i+2],key),number(args[i+3],key)};
            i+=3;continue;
        }
        if(((diagnostic || lit_scene) && (key=="--model" || key=="--place")) ||
            (lit_scene && key=="--place-matrix")) {
            if(key!="--model") {
                if(!placement_kind.empty() && placement_kind!=key)
                    throw Error("invalid_arguments","Do not mix --place and --place-matrix in one request");
                placement_kind=key;
            }
            const size_t arity=key=="--model"?3:key=="--place-matrix"?18:9;
            if(args.size()-i-1<arity)
                throw Error("invalid_arguments","Incomplete diagnostic group",Json::Object{{"argument",key},{"arity",arity}});
            for(size_t n=1;n<=arity;++n)
                if(args[i+n].empty() || args[i+n].starts_with("--"))
                    throw Error("invalid_arguments","Diagnostic group requires values",Json::Object{{"argument",key}});
            if(key=="--model") {
                if(result.models.size()>=controlled_instance_budget)
                    throw Error("resource_limit","Diagnostic scene supports at most 64 models");
                result.models.push_back({args[i+1],args[i+2],selection_number(args[i+3],"--model ROOT_BLOCK",UINT32_MAX)});
            } else {
                if(result.scene_placements.size()>=controlled_instance_budget)
                    throw Error("resource_limit","Diagnostic scene supports at most 64 placements");
                if(key=="--place-matrix") {
                    Mat4 matrix;
                    for(size_t n=0;n<matrix.m.size();++n)matrix.m[n]=number(args[i+3+n],key);
                    result.scene_placements.push_back({args[i+1],args[i+2],matrix});
                } else {
                    const Vec3 translation{number(args[i+3],"--place TX"),number(args[i+4],"--place TY"),number(args[i+5],"--place TZ")};
                    const Vec3 rotation{number(args[i+6],"--place RX"),number(args[i+7],"--place RY"),number(args[i+8],"--place RZ")};
                    result.scene_placements.push_back({args[i+1],args[i+2],
                        make_preview_placement(translation,rotation,number(args[i+9],"--place SCALE"))});
                }
            }
            i+=arity;continue;
        }
        if(key=="--instance") {
            if(!(asset || geometry))throw Error("invalid_arguments","Instance groups are not supported by this command",Json::Object{{"argument",key}});
            if(args.size()-i-1<8)throw Error("invalid_arguments","--instance requires exactly eight values: ID TX TY TZ RX RY RZ SCALE");
            if(result.placements.size()>=controlled_instance_budget)
                throw Error("resource_limit","Controlled preview supports at most 64 instances");
            const Vec3 translation{number(args[i+2],"--instance TX"),number(args[i+3],"--instance TY"),number(args[i+4],"--instance TZ")};
            const Vec3 rotation{number(args[i+5],"--instance RX"),number(args[i+6],"--instance RY"),number(args[i+7],"--instance RZ")};
            const auto scale=number(args[i+8],"--instance SCALE");
            result.placements.push_back({args[i+1],make_preview_placement(translation,rotation,scale)});
            i+=8;continue;
        }
        const bool common=((asset || geometry || membership || lit || lit_object) && (key=="--game" || key=="--root" || key=="--input")) ||
            ((diagnostic || lit_scene) && (key=="--game" || key=="--root"));
        const bool membership_root=(membership || lit_object) && key=="--root-block";
        const bool render=key=="--out" || key=="--device" || key=="--width" || key=="--height" ||
            key=="--yaw-deg" || key=="--pitch-deg" || key=="--target-x" || key=="--target-y" || key=="--target-z" || key=="--span";
        const bool material=command=="inspect-material" && (key=="--game" || key=="--cdb" || key=="--material");
        const bool mesh=command=="inspect-mesh" && (key=="--game" || key=="--mesh");
        const bool selected=(geometry || lit) && (key=="--cdb" || key=="--geometry-block" || key=="--mesh-slot");
        const bool object_input=(lit_object || lit_scene) && (key=="--cdb" || key=="--max-object-surfaces" ||
            key=="--max-object-input-bytes" || key=="--max-object-geometry-bytes");
        const bool scene_input=lit_scene && (key=="--max-scene-models" || key=="--max-scene-instances" ||
            key=="--max-scene-draws" || key=="--max-scene-input-bytes" || key=="--max-scene-geometry-bytes");
        const bool studio=lit_render && (key=="--direct-strength" || key=="--environment-strength" ||
            key=="--environment-yaw-deg" || key=="--exposure-ev" || key=="--environment-samples" || key=="--view" ||
            key=="--normal-strength" || key=="--roughness" || key=="--metalness" || key=="--occlusion" ||
            key=="--max-environment-evaluations" || key=="--max-upload-bytes" || key=="--max-target-readback-bytes");
        if (!(common || membership_root || ((command=="render-asset" || command=="render-geometry" || command=="render-diagnostic-scene" || lit_render) && render) || material || mesh || selected || studio || object_input || scene_input))
            throw Error("invalid_arguments","Unknown argument",Json::Object{{"argument",key}});
        if (i+1==args.size() || args[i+1].starts_with("--") || args[i+1].empty())
            throw Error("invalid_arguments","Argument requires a value",Json::Object{{"argument",key}});
        if (!result.values.emplace(key,args[++i]).second)
            throw Error("invalid_arguments","Duplicate argument",Json::Object{{"argument",key}});
    }
    // Admission finishes for the complete token stream before provider/CDB IO.
    // No group means the old path, not an implicit identity placement.
    if(!result.placements.empty())validate_asset_placements(result.placements);
    return result;
}
struct LoadedPreview {
    LoadedAsset source;
    std::optional<InstancedAssetPreview> instances;
    const LoadedAsset& asset() const {return instances?instances->asset:source;}
    const InstancedAssetPreview* instance_data() const {return instances?&*instances:nullptr;}
};
template<class Loader> LoadedPreview load_preview(const Options& options,Loader&& load) {
    LoadedPreview result;result.source=load(); // exactly one source loader call
    if(!options.placements.empty())result.instances=instantiate_asset(result.source,options.placements);
    return result;
}
void instance_fields(Json& data,const InstancedAssetPreview* instances,bool selected_source) {
    if(!instances)return;
    data["instance_preview"]=instance_preview_to_json(*instances);
    data["scene_scope"]="controlled-asset-instances";
    data["coordinate_authority"]="caller-defined-preview-space";
    data["coordinate_scope"]="caller preview placement * source transform; not REFR/game-world placement";
    if(selected_source) {
        data["source_scope"]="selected-geometry-only";
        data["source_coordinate_scope"]="unique source NIF-root transform; not REFR/world placement";
        data["whole_weapon_claim"]=false;
        data["preview_expression"]="checked-reference-base-map-v1";
    }
}
Json sidecar_instance_fields(Json record,size_t surface_index,const InstancedAssetPreview* instances) {
    if(!instances)return record;
    const auto& source=instances->surface_sources.at(surface_index);
    record["instance_index"]=source.instance_index;
    record["instance_id"]=instances->placements.at(source.instance_index).id;
    record["source_surface_index"]=source.source_surface_index;
    return record;
}
std::shared_ptr<const FileData> explicit_file(const std::string& filename) {
    const auto path=path_from_utf8(filename);
    const auto parent=path.has_parent_path()?path.parent_path():std::filesystem::path(L".");
    FrozenRootProvider provider(parent);
    // The returned shared object owns its bytes after this provider is gone.
    // Keep that ownership, rather than copying a potentially 105 MiB buffer.
    return provider.read(path_to_utf8(path.filename()));
}
const std::string& required(const Options& options, const char* name) {
    auto i=options.find(name);
    if (i==options.end()) throw Error("invalid_arguments","Missing required argument",Json::Object{{"argument",name}});
    return i->second;
}
float number(const std::string& text, const std::string& key) {
    float result{};
    const auto parsed=std::from_chars(text.data(),text.data()+text.size(),result,std::chars_format::general);
    if (parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size() || !std::isfinite(result))
        throw Error("invalid_arguments","Expected a finite float",Json::Object{{"argument",key},{"value",text}});
    return result;
}
uint32_t dimension(const std::string& text, const std::string& key) {
    uint32_t result{};
    const auto parsed=std::from_chars(text.data(),text.data()+text.size(),result);
    if (parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size() || !result || result>4096)
        throw Error("invalid_arguments","Frame dimension must be an integer in [1,4096]",Json::Object{{"argument",key}});
    return result;
}
uint32_t selection_number(const std::string& text,const char* key,uint32_t maximum=UINT32_MAX) {
    uint32_t value{};
    const auto parsed=std::from_chars(text.data(),text.data()+text.size(),value);
    if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size() || text.empty() || value>maximum)
        throw Error("invalid_arguments","Expected a decimal selection index in range",Json::Object{{"argument",key},{"value",text},{"maximum",maximum}});
    return value;
}
RenderOptions rendering_options(const Options& options) {
    RenderOptions result;
    if (auto i=options.find("--device"); i!=options.end()) result.device=i->second;
    if (result.device!="warp") throw Error("unsupported_feature","Only --device warp is supported; no fallback");
    if (auto i=options.find("--width"); i!=options.end()) result.width=dimension(i->second,i->first);
    if (auto i=options.find("--height"); i!=options.end()) result.height=dimension(i->second,i->first);
    if (auto i=options.find("--yaw-deg"); i!=options.end()) result.camera.yaw_degrees=number(i->second,i->first);
    if (auto i=options.find("--pitch-deg"); i!=options.end()) result.camera.pitch_degrees=number(i->second,i->first);
    const auto targets=options.count("--target-x")+options.count("--target-y")+options.count("--target-z");
    if (targets && targets!=3) throw Error("invalid_arguments","Provide all three target coordinates or none");
    if (targets) result.camera.target=Vec3{number(required(options,"--target-x"),"--target-x"),
        number(required(options,"--target-y"),"--target-y"),number(required(options,"--target-z"),"--target-z")};
    if (auto i=options.find("--span"); i!=options.end()) {
        const auto span=number(i->second,i->first);
        if (span<=0) throw Error("invalid_arguments","Span must be positive");
        result.camera.vertical_span=span;
    }
    return result;
}
uint64_t lit_positive_limit(const std::string& text,const char* key) {
    uint64_t value{};const auto parsed=std::from_chars(text.data(),text.data()+text.size(),value);
    if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size() || !value)
        throw Error("invalid_arguments","Expected a positive decimal uint64 limit",Json::Object{{"argument",key}});
    return value;
}
LitRenderOptions lit_rendering_options(const Options& options) {
    LitRenderOptions result;result.frame=rendering_options(options);
    if(options.light_direction)result.studio.direction_to_light=*options.light_direction;
    if(options.light_radiance)result.studio.direct_radiance=*options.light_radiance;
    const auto direction=result.studio.direction_to_light;
    if(double(direction.x)*direction.x+double(direction.y)*direction.y+double(direction.z)*direction.z==0)
        throw Error("invalid_arguments","Light direction must be nonzero");
    const auto radiance=result.studio.direct_radiance;
    if(radiance.x<0 || radiance.y<0 || radiance.z<0)throw Error("invalid_arguments","Light radiance must be nonnegative");
    auto scalar=[&](const char* flag,float& target,bool nonnegative) {
        if(auto i=options.find(flag);i!=options.end())target=number(i->second,flag);
        if(nonnegative && target<0)throw Error("invalid_arguments","Strength must be nonnegative",Json::Object{{"argument",flag}});
    };
    scalar("--direct-strength",result.studio.direct_strength,true);
    scalar("--environment-strength",result.studio.environment_strength,true);
    scalar("--environment-yaw-deg",result.studio.environment_yaw_degrees,false);
    scalar("--exposure-ev",result.studio.exposure_ev,false);
    if(auto i=options.find("--environment-samples");i!=options.end()) {
        result.studio.environment_samples=selection_number(i->second,"--environment-samples",512);
        if(!result.studio.environment_samples)throw Error("invalid_arguments","Environment samples must be in [1,512]");
    }
    auto override_value=[&](const char* flag,std::optional<float>& target) {
        if(auto i=options.find(flag);i!=options.end()) {
            const auto value=number(i->second,flag);
            if(value<0 || value>1)throw Error("invalid_arguments","Diagnostic override must be in [0,1]",Json::Object{{"argument",flag}});
            target=value;
        }
    };
    override_value("--normal-strength",result.overrides.normal_strength);
    override_value("--roughness",result.overrides.roughness);
    override_value("--metalness",result.overrides.metalness);
    override_value("--occlusion",result.overrides.occlusion);
    for(auto pair:{std::pair{"--max-upload-bytes",&result.limits.max_upload_bytes},
                   std::pair{"--max-target-readback-bytes",&result.limits.max_target_readback_bytes},
                   std::pair{"--max-environment-evaluations",&result.limits.max_environment_evaluations}})
        if(auto i=options.find(pair.first);i!=options.end())*pair.second=lit_positive_limit(i->second,pair.first);
    if(auto i=options.find("--view");i!=options.end()) {
        if(i->second=="final")result.view=LitView::final;
        else if(i->second=="base-color")result.view=LitView::base_color;
        else if(i->second=="world-normal")result.view=LitView::world_normal;
        else if(i->second=="roughness")result.view=LitView::roughness;
        else if(i->second=="metalness")result.view=LitView::metalness;
        else throw Error("invalid_arguments","Unknown lit view",Json::Object{{"argument","--view"}});
    }
    // Shared pure renderer admission must run before provider/CDB/output IO.
    // Do not duplicate its finite-but-out-of-range policy in the CLI.
    (void)lit_settings_to_json(result);
    // Dimensions <=4096 and S<=512 bound this uint64 product. The independent
    // renderer admission also checks its allocations before device creation.
    const uint64_t width=(uint64_t(result.frame.width)+1)&~uint64_t(1);
    const uint64_t height=(uint64_t(result.frame.height)+1)&~uint64_t(1);
    const uint64_t evaluations=2*width*height*result.studio.environment_samples;
    if(evaluations>result.limits.max_environment_evaluations)
        throw Error("resource_limit","Two-integral fullscreen environment budget exceeded",
            Json::Object{{"logical_evaluations",evaluations},{"max_environment_evaluations",result.limits.max_environment_evaluations}});
    return result;
}
Json lit_setting_origins(const Options& options) {
    auto origins=Json::object();
    for(const char* flag:{"--direct-strength","--environment-strength","--environment-yaw-deg","--exposure-ev",
            "--environment-samples","--view","--max-environment-evaluations","--max-upload-bytes","--max-target-readback-bytes"})
        origins[flag]=options.count(flag)?"caller":"default";
    origins["--light-direction"]=options.light_direction?"caller":"default";
    origins["--light-radiance"]=options.light_radiance?"caller":"default";
    for(const char* flag:{"--normal-strength","--roughness","--metalness","--occlusion"})
        origins[flag]=options.count(flag)?"diagnostic-override":"typed-material-binding";
    return origins;
}
LitObjectLimits object_limits(const Options& options) {
    LitObjectLimits result;
    if(auto i=options.find("--max-object-surfaces");i!=options.end())
        result.max_surfaces=selection_number(i->second,"--max-object-surfaces",UINT32_MAX);
    if(auto i=options.find("--max-object-input-bytes");i!=options.end())
        result.max_input_bytes=lit_positive_limit(i->second,"--max-object-input-bytes");
    if(auto i=options.find("--max-object-geometry-bytes");i!=options.end())
        result.max_geometry_bytes=lit_positive_limit(i->second,"--max-object-geometry-bytes");
    // Real pure validator in its own object-limits TU. In particular, the
    // renderer's surface cap must be rejected before provider/CDB/staging IO.
    validate_lit_object_limits(result);
    return result;
}
Json object_limits_json(const LitObjectLimits& limits,const Options& request) {
    return Json::Object{{"max_surfaces",limits.max_surfaces},{"max_input_bytes",limits.max_input_bytes},
        {"max_geometry_bytes",limits.max_geometry_bytes},{"origins",Json::Object{
            {"max_surfaces",request.count("--max-object-surfaces")?"caller":"default"},
            {"max_input_bytes",request.count("--max-object-input-bytes")?"caller":"default"},
            {"max_geometry_bytes",request.count("--max-object-geometry-bytes")?"caller":"default"}}}};
}
struct LitSceneRequest {
    std::vector<LitModelSpec> models;
    std::vector<LitInstanceSpec> instances;
    LitSceneLimits limits;
};
LitSceneRequest lit_scene_request(const Options& options) {
    LitSceneRequest result;
    result.limits.object_limits=object_limits(options);
    for(auto pair:{std::pair{"--max-scene-models",&result.limits.max_models},
                   std::pair{"--max-scene-instances",&result.limits.max_instances},
                   std::pair{"--max-scene-draws",&result.limits.max_draws}})
        if(auto i=options.find(pair.first);i!=options.end())*pair.second=selection_number(i->second,pair.first);
    for(auto pair:{std::pair{"--max-scene-input-bytes",&result.limits.max_unique_input_bytes},
                   std::pair{"--max-scene-geometry-bytes",&result.limits.max_unique_geometry_bytes}})
        if(auto i=options.find(pair.first);i!=options.end())*pair.second=lit_positive_limit(i->second,pair.first);
    for(const auto& model:options.models)result.models.push_back({model.id,model.logical_nif,model.root_block});
    for(const auto& place:options.scene_placements)result.instances.push_back({place.id,place.model_id,place.transform});
    // This is the actual pure scene validator, not a diagnostic loader or a
    // second approximation of its ID, matrix and nested-object-limit policy.
    validate_lit_scene_request(result.models,result.instances,result.limits);
    return result;
}
Json lit_scene_limit_origins(const Options& options) {
    auto result=Json::object();
    for(const char* flag:{"--max-scene-models","--max-scene-instances","--max-scene-draws",
            "--max-scene-input-bytes","--max-scene-geometry-bytes",
            "--max-object-surfaces","--max-object-input-bytes","--max-object-geometry-bytes"})
        result[flag]=options.count(flag)?"caller":"default";
    return result;
}
struct LitObjectFrameScope {uint32_t root_block;LitObjectLimits limits;};
Json retained_lit_blocks(const LitAsset& asset) {
    auto blocks=Json::array();for(const auto& surface:asset.base.surfaces)blocks.push_back(surface.block_index);return blocks;
}
std::vector<uint8_t> read_file(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary|std::ios::ate);
    if (!input) throw Error("io_error","Cannot open evidence file",Json::Object{{"path",path_to_utf8(path)}});
    const auto size=input.tellg();
    if (size<0 || uint64_t(size)>512ULL*1024*1024) throw Error("resource_limit","Evidence file exceeds 512 MiB");
    std::vector<uint8_t> result(static_cast<size_t>(size)); input.seekg(0);
    input.read(reinterpret_cast<char*>(result.data()),static_cast<std::streamsize>(result.size()));
    if (!input) throw Error("io_error","Cannot finish evidence file read");
    return result;
}
void write_new(const std::filesystem::path& path, std::span<const uint8_t> bytes) {
    HANDLE handle=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (handle==INVALID_HANDLE_VALUE) throw Error("io_error","Cannot create owned staging file",
        Json::Object{{"path",path_to_utf8(path)},{"win32",GetLastError()}});
    struct Close { HANDLE h; ~Close(){CloseHandle(h);} } close{handle};
    size_t at=0;
    while (at<bytes.size()) {
        const auto chunk=static_cast<DWORD>(std::min<size_t>(bytes.size()-at,1024*1024)); DWORD written{};
        if (!WriteFile(handle,bytes.data()+at,chunk,&written,nullptr) || written!=chunk)
            throw Error("io_error","Cannot finish owned staging file write",Json::Object{{"path",path_to_utf8(path)},{"win32",GetLastError()}});
        at+=written;
    }
    if (!FlushFileBuffers(handle)) throw Error("io_error","Cannot flush staging file",Json::Object{{"win32",GetLastError()}});
}
Json descriptor(std::string path, std::span<const uint8_t> bytes, const char* encoding, size_t count, size_t stride) {
    return Json::Object{{"path",std::move(path)},{"size_bytes",bytes.size()},{"sha256",sha256(bytes)},
        {"encoding",encoding},{"count",count},{"stride_bytes",stride}};
}
void append_u32(std::vector<uint8_t>& bytes, uint32_t value) {
    for (unsigned shift=0; shift<32; shift+=8) bytes.push_back(static_cast<uint8_t>(value>>shift));
}
BOOL CALLBACK count_window(HWND window, LPARAM data) {
    DWORD owner{}; GetWindowThreadProcessId(window,&owner);
    if (owner==GetCurrentProcessId()) ++*reinterpret_cast<uint32_t*>(data);
    return TRUE;
}
std::filesystem::path module_path(HMODULE module) {
    std::wstring result(32768,L'\0');
    const auto size=GetModuleFileNameW(module,result.data(),static_cast<DWORD>(result.size()));
    if (!size || size>=result.size()) throw Error("io_error","Cannot read own module path");
    result.resize(size); return result;
}
Json audit(bool device_created) {
    DWORD needed{}; std::vector<HMODULE> handles(256);
    for (;;) {
        if (!EnumProcessModulesEx(GetCurrentProcess(),handles.data(),static_cast<DWORD>(handles.size()*sizeof(HMODULE)),&needed,LIST_MODULES_ALL))
            throw Error("io_error","Cannot inventory own modules");
        if (needed<=handles.size()*sizeof(HMODULE)) break;
        if (needed>4096*sizeof(HMODULE)) throw Error("resource_limit","Own module inventory too large");
        handles.resize(needed/sizeof(HMODULE)+16);
    }
    handles.resize(needed/sizeof(HMODULE)); Json modules=Json::array();
    for (auto h:handles) {
        auto p=module_path(h); auto bytes=read_file(p);
        modules.push_back(Json::Object{{"path",path_to_utf8(p)},{"size_bytes",bytes.size()},{"sha256",sha256(bytes)}});
    }
    auto image=module_path(nullptr); auto bytes=read_file(image); uint32_t windows{};
    if (!EnumWindows(count_window,reinterpret_cast<LPARAM>(&windows))) throw Error("io_error","Own window audit failed");
    return Json::Object{{"pid",GetCurrentProcessId()},{"image",path_to_utf8(image)},
        {"image_sha256",sha256(bytes)},{"modules",std::move(modules)},{"own_top_level_windows",windows},
        {"graphics_device_created",device_created},{"scope","own PID post-operation; module imports alone do not imply a created graphics device"},
        {"subprocess_policy","native CLI has no process-spawn path; external test Job accounting is independent runtime evidence"}};
}
Json command_game_support() {
    return Json::Object{{"inspect",adapter_games()},{"render-asset",adapter_games()},
        {"inspect-material",Json::Array{"starfield"}},{"inspect-mesh",Json::Array{"starfield"}},
        {"inspect-geometry",Json::Array{"starfield"}},{"render-geometry",Json::Array{"starfield"}},
        {"inspect-membership",Json::Array{"starfield"}},
        {"inspect-diagnostic-scene",Json::Array{"starfield"}},{"render-diagnostic-scene",Json::Array{"starfield"}},
        {"inspect-lit-geometry",Json::Array{"starfield"}},{"render-lit-geometry",Json::Array{"starfield"}},
        {"inspect-lit-object",Json::Array{"starfield"}},{"render-lit-object",Json::Array{"starfield"}},
        {"inspect-lit-scene",Json::Array{"starfield"}},{"render-lit-scene",Json::Array{"starfield"}}};
}
Json capabilities() {
    auto by_adapter=Json::object();
    for(const auto& adapter:adapters)by_adapter[adapter.id]=Json::Object{{"nif",adapter.nif},{"material",adapter.material},
        {"dds",Json::Array{"legacy BC1","legacy BC3","explicit legacy RGBA8"}}};
    return Json::Object{{"version","0.1.0-dev"},{"status","local-development"},
        {"commands",Json::Array{"capabilities","help","inspect","render-asset","inspect-material","inspect-mesh","inspect-geometry","render-geometry","inspect-membership","inspect-diagnostic-scene","render-diagnostic-scene","inspect-lit-geometry","render-lit-geometry","inspect-lit-object","render-lit-object","inspect-lit-scene","render-lit-scene"}},
        {"command_game_support",command_game_support()},
        {"lit_scene",Json::Object{{"games",Json::Array{"starfield"}},
            {"commands",Json::Array{"inspect-lit-scene","render-lit-scene"}},
            {"selection","explicit model ID/NIF/footer root and instance ID/model/placement groups"},
            {"scene_scope","caller-preview-authored-lit-scene"},{"mode","reference-studio-ggx-v1"},
            {"coordinate_authority","caller-defined-preview-space"},{"gpu_instancing",false},
            {"game_lighting",false},{"game_world_placement",false},{"complete_pbr",false}}},
        {"lit_object",Json::Object{{"games",Json::Array{"starfield"}},
            {"commands",Json::Array{"inspect-lit-object","render-lit-object"}},
            {"selection","explicit --root-block; complete normal-membership retained static slot0 object"},
            {"mode","reference-studio-ggx-v1"},{"scene_scope","normal-membership-retained-object"},
            {"game_lighting",false},{"scene_object_reflection",false},{"complete_pbr",false}}},
        {"lit_geometry",Json::Object{{"games",Json::Array{"starfield"}},
            {"commands",Json::Array{"inspect-lit-geometry","render-lit-geometry"}},
            {"mode","reference-studio-ggx-v1"},{"environment","studio-lobes-v1"},
            {"selection","explicit --geometry-block and --mesh-slot 0; layer mask 1"},
            {"game_lighting",false},{"scene_object_reflection",false},{"complete_pbr",false}}},
        {"diagnostic_scene",Json::Object{{"games",Json::Array{"starfield"}},
            {"commands",Json::Array{"inspect-diagnostic-scene","render-diagnostic-scene"}},
            {"mode","geometry-diagnostic-v1"},{"backend_expression","base-color-local-v1"},
            {"synthetic_colors",true},{"coordinate_authority","caller-defined-preview-space"},
            {"source_transform","serialized root included once; no REFR/world conversion"},
            {"mesh_selection","retained static external geometry slot 0; not engine LOD selection"},
            {"max_models",64},{"max_placements",64},{"max_draws",4096},
            {"whole_asset_material_qualified",false},{"game_world_qualified",false}}},
        {"conditional_membership",Json::Object{{"games",Json::Array{"starfield"}},
            {"commands",Json::Array{"inspect-membership"}},{"scope","conditional-membership"},
            {"versions",Json::Array{173,175}},{"root_selection","explicit footer --root-block"},
            {"world_transform_computed",false},{"render_qualified",false}}},
        {"controlled_instances",Json::Object{{"games",Json::Array{"fallout4","skyrim-se-classic","skyrim-ng","starfield"}},
            {"commands",Json::Array{"inspect","render-asset","inspect-geometry","render-geometry"}},
            {"max_instances",controlled_instance_budget},{"same_asset_repeated",true},
            {"coordinate_authority","caller-defined-preview-space"},{"placement_order","T*Rz*Ry*Rx*S"},
            {"rotation_units","degrees"},{"gpu_instancing",false},{"scene_format",false}}},
        {"games",adapter_games()},{"planned_games",Json::Array{"starfield"}},
        {"selected_geometry_games",Json::Array{"starfield"}},
        {"selected_geometry",Json::Object{{"preview_expression","checked-reference-base-map-v1"},
            {"scene_scope","selected-geometry-only"},{"whole_weapon_claim",false},
            {"selection","explicit --geometry-block; --mesh-slot defaults to 0; never first draw"},
            {"dds","DX10 BC1_UNORM_SRGB (72) 2D single resource plus existing legacy DDS subset"},
            {"acceptance","implementation present; separate selected-preview acceptance required"}}},
        {"providers",Json::Array{"frozen-root"}},{"devices",Json::Array{"warp"}},
        {"formats",Json::Object{{"nif","20.2.0.7 / User12 / BS130 static BSTriShape, tree hierarchy"},
            {"material","local BGSM version 2 opaque base color"},{"dds",Json::Array{"legacy BC1","legacy BC3","explicit legacy RGBA8"}}}},
        {"formats_compatibility_scope","fallout4"},{"formats_by_adapter",std::move(by_adapter)},
        {"mode","base-color-local-v1"},{"graphics_device_created",false},
        {"asset_inspection_available",true},{"rendering_available",true},
        {"limitations",Json::Array{"Not engine-final shading","Adapter-specific material dependencies and normal/specular/lighting remain unconsumed; see asset metadata",
            "No skin, controller, alpha blend/test, palette, DAG instancing or cube/array DDS; selected Starfield adds only DX10 format 72",
            "Starfield selected geometry is not a whole-asset adapter","Not SceneIR, IPC, VFS winner resolution or plugin installation"}}};
}
Json diagnostic_matrix(const Mat4& matrix) {
    auto values=Json::array();for(float value:matrix.m)values.push_back(value);return values;
}
Json diagnostic_draw_fields(const DiagnosticScene& scene,size_t flat_index) {
    const auto& draw=scene.draw_sources.at(flat_index);
    const auto& model=scene.models.at(draw.model_index);
    const auto& placement=scene.placements.at(draw.placement_index);
    const auto& geometry=model.binding->geometries.at(draw.source_geometry_index);
    const auto& mesh=model.mesh_sources.at(draw.source_geometry_index);
    return Json::Object{{"surface_index",flat_index},{"model_index",draw.model_index},{"model_id",model.spec.id},
        {"logical_nif",model.binding->source.logical_path},{"nif_sha256",model.binding->source.sha256},
        {"root_block",model.spec.root_block},{"block_index",geometry.block},{"mesh_slot",geometry.mesh_slot},
        {"logical_mesh",mesh.logical_path},{"mesh_sha256",mesh.sha256},
        {"placement_index",draw.placement_index},{"instance_id",placement.id},
        {"source_geometry_index",draw.source_geometry_index},{"texture_index",draw.texture_index},
        {"source_matrix",diagnostic_matrix(draw.source_transform)},
        {"placement_matrix",diagnostic_matrix(placement.transform)},
        {"draw_matrix",diagnostic_matrix(scene.surfaces.at(flat_index).world)}};
}
std::vector<std::filesystem::path> diagnostic_protected_inputs(const DiagnosticScene& scene,
    const FrozenRootProvider& provider) {
    std::vector<std::filesystem::path> inputs{provider.root()};
    for(const auto& file:scene.required_files) {
        if(file.physical_path.empty())
            throw Error("invalid_arguments","Diagnostic required input must have actual physical provenance");
        inputs.push_back(file.physical_path);
    }
    // Generated DDS resources are memory-owned, never synthetic physical inputs.
    return inputs;
}
Json render_diagnostic_scene(const DiagnosticScene& scene,const FrozenRootProvider& provider,
    const RenderOptions& options,const std::string& destination,std::unique_ptr<OwnedOutput>& output) {
    // Empty models are inspectable, but an entirely empty scene must not create
    // an output stage or a graphics device.
    if(scene.surfaces.empty())throw Error("unsupported_feature","Diagnostic scene has no drawable surfaces");
    const auto inputs=diagnostic_protected_inputs(scene,provider);
    output=std::make_unique<OwnedOutput>(path_from_utf8(destination),inputs);
    const auto frame=render_warp_surfaces(scene.surfaces,options);
    const auto png_path=output->file_path("frame.png");
    write_png_rgba(png_path,frame);
    const auto png=read_file(png_path);
    write_new(output->file_path("frame.rgba8"),frame.rgba);
    auto files=Json::Object{{"png",descriptor("frame.png",png,"PNG; sRGB RGB, opaque alpha",1,0)},
        {"rgba",descriptor("frame.rgba8",frame.rgba,"top-down tightly packed RGBA8; sRGB RGB, alpha 255",size_t(frame.width)*frame.height,4)}};
    auto sidecars=Json::array();
    for(size_t i=0;i<scene.surfaces.size();++i) {
        const auto& surface=scene.surfaces[i];std::vector<uint8_t> vertices,indices;
        vertices.reserve(checked_multiply(surface.vertices.size(),20,"diagnostic vertex sidecar"));
        indices.reserve(checked_multiply(surface.indices.size(),4,"diagnostic index sidecar"));
        for(const auto& vertex:surface.vertices)
            for(float value:{vertex.position.x,vertex.position.y,vertex.position.z,vertex.uv.x,vertex.uv.y})
                append_u32(vertices,std::bit_cast<uint32_t>(value));
        for(auto index:surface.indices)append_u32(indices,index);
        // Flat ordinals, not source block IDs: blocks can collide across NIFs.
        const auto prefix="surface-"+std::to_string(i);
        const auto vp=prefix+".vertices.f32le",ip=prefix+".indices.u32le";
        write_new(output->file_path(vp),vertices);write_new(output->file_path(ip),indices);
        auto record=diagnostic_draw_fields(scene,i);
        record["vertices"]=descriptor(vp,vertices,"f32le interleaved position.xyz,uv.xy; source-local values",surface.vertices.size(),20);
        record["indices"]=descriptor(ip,indices,"u32le triangle list; original source order",surface.indices.size(),4);
        sidecars.push_back(std::move(record));
    }
    const auto metadata=Json(Json::Object{{"evidence_schema","development-frame-v1; not frozen SceneIR or IPC"},
        {"mode","geometry-diagnostic-v1"},{"backend_expression","base-color-local-v1"},{"synthetic_colors",true},
        {"scene_scope","conditional-diagnostic-scene"},{"coordinate_authority","caller-defined-preview-space"},
        {"input_root",path_to_utf8(provider.root())},{"provider",provider.scope()},
        {"scene",diagnostic_scene_to_json(scene)},{"render",frame.metadata},{"native_process",audit(true)},
        {"native_sidecars",std::move(sidecars)},{"outputs",std::move(files)},
        {"warnings",Json::Array{"Generated diagnostic colors are not original materials or a missing-texture fallback",
            "Serialized NIF roots and caller placements are not REFR/game-world coordinates",
            "Material, alpha, visibility and engine LOD semantics remain unqualified"}}});
    const auto text=metadata.dump()+"\n";
    const auto bytes=std::span(reinterpret_cast<const uint8_t*>(text.data()),text.size());
    write_new(output->file_path("frame.json"),bytes);
    return Json::Object{{"output_directory",path_to_utf8(output->destination_path())},
        {"frame",descriptor("frame.json",bytes,"UTF-8 JSON development evidence",1,0)},
        {"width",frame.width},{"height",frame.height},{"mode","geometry-diagnostic-v1"},
        {"backend_expression","base-color-local-v1"},{"synthetic_colors",true},
        {"scene_scope","conditional-diagnostic-scene"}};
}
Json render_asset(const LoadedAsset& asset, const FrozenRootProvider& provider, const RenderOptions& options,
    const std::string& destination, std::unique_ptr<OwnedOutput>& output,const FileData* selected_cdb=nullptr,
    const InstancedAssetPreview* instances=nullptr) {
    if (!asset.unsupported_features.empty()) {
        auto features=Json::array(); for (const auto& s:asset.unsupported_features) features.push_back(s);
        throw Error("unsupported_feature","Asset cannot be rendered in this mode",Json::Object{{"features",std::move(features)}});
    }
    // Protect the entire explicit root as well as every actually opened file.
    std::vector<std::filesystem::path> inputs{provider.root(),asset.nif.physical_path};
    for (const auto& f:asset.required_files) inputs.push_back(f.physical_path);
    if(selected_cdb) {
        inputs.push_back(selected_cdb->source.physical_path);
        inputs.push_back(selected_cdb->source.physical_path.parent_path());
    }
    output=std::make_unique<OwnedOutput>(path_from_utf8(destination),inputs);
    const auto frame=render_warp(asset,options);
    const auto png_path=output->file_path("frame.png");
    write_png_rgba(png_path,frame);
    auto png=read_file(png_path);
    write_new(output->file_path("frame.rgba8"),frame.rgba);
    auto files=Json::Object{{"png",descriptor("frame.png",png,"PNG; sRGB RGB, opaque alpha",1,0)},
        {"rgba",descriptor("frame.rgba8",frame.rgba,"top-down tightly packed RGBA8; sRGB RGB, alpha 255",size_t(frame.width)*frame.height,4)}};
    auto sidecars=Json::array();
    for (size_t i=0; i<asset.surfaces.size(); ++i) {
        const auto& s=asset.surfaces[i]; std::vector<uint8_t> vertices,indices;
        vertices.reserve(checked_multiply(s.vertices.size(),20,"vertex sidecar"));
        indices.reserve(checked_multiply(s.indices.size(),4,"index sidecar"));
        for (const auto& v:s.vertices) for (float f:{v.position.x,v.position.y,v.position.z,v.uv.x,v.uv.y}) append_u32(vertices,std::bit_cast<uint32_t>(f));
        for (auto index:s.indices) append_u32(indices,index);
        const auto prefix="surface-"+std::to_string(i);
        const auto vp=prefix+".vertices.f32le", ip=prefix+".indices.u32le";
        write_new(output->file_path(vp),vertices); write_new(output->file_path(ip),indices);
        sidecars.push_back(sidecar_instance_fields(Json::Object{{"surface_index",i},{"block_index",s.block_index},
            {"vertices",descriptor(vp,vertices,"f32le interleaved position.xyz,uv.xy; untransformed source values",s.vertices.size(),20)},
            {"indices",descriptor(ip,indices,"u32le triangle list; source u16 indices widened without reordering",s.indices.size(),4)}},i,instances));
    }
    auto metadata=Json::Object{{"evidence_schema","development-frame-v1; not frozen SceneIR or IPC"},
        {"mode","base-color-local-v1"},{"input_root",path_to_utf8(provider.root())},{"provider","frozen-root"},
        {"asset",asset_to_json(asset)},{"render",frame.metadata},{"native_process",audit(true)},
        {"native_sidecars",std::move(sidecars)},{"outputs",std::move(files)},
        {"warnings",Json::Array{"Local base-color preview is not engine-final output",
             "Adapter-specific material dependencies, normal/specular, lighting and weather remain unconsumed; see asset and render metadata"}}};
    if(selected_cdb) {
        metadata["preview_expression"]="checked-reference-base-map-v1";
        metadata["scene_scope"]="selected-geometry-only";
        metadata["whole_weapon_claim"]=false;
        metadata["coordinate_scope"]="unique source NIF-root transform; not REFR/world placement";
    }
    Json frame_metadata(std::move(metadata));
    instance_fields(frame_metadata,instances,selected_cdb!=nullptr);
    const auto text=frame_metadata.dump()+"\n";
    const auto bytes=std::span(reinterpret_cast<const uint8_t*>(text.data()),text.size());
    write_new(output->file_path("frame.json"),bytes);
    // No success marker: serialize the complete response before publishing.
    Json result=Json::Object{{"output_directory",path_to_utf8(output->destination_path())},
        {"frame",descriptor("frame.json",bytes,"UTF-8 JSON development evidence",1,0)},
        {"width",frame.width},{"height",frame.height},{"mode","base-color-local-v1"}};
    instance_fields(result,instances,selected_cdb!=nullptr);
    return result;
}
std::vector<uint8_t> lit_float_bytes(std::span<const float> values,uint64_t budget) {
    static_assert(sizeof(float)==4 && std::numeric_limits<float>::is_iec559);
    const auto size=checked_multiply(values.size(),4,"lit float32 sidecar");
    if(size>budget)throw Error("resource_limit","Lit float32 sidecar exceeds byte budget");
    for(float value:values)if(!std::isfinite(value))throw Error("renderer_error","Nonfinite lit float32 sidecar value");
    std::vector<uint8_t> bytes;bytes.reserve(size);
    for(float value:values)append_u32(bytes,std::bit_cast<uint32_t>(value));
    return bytes;
}
void lit_protect_source(std::vector<std::filesystem::path>& result,const SourceFile& source) {
    if(source.physical_path.empty())throw Error("invalid_arguments","Lit input lacks physical provenance");
    if(std::find(result.begin(),result.end(),source.physical_path)==result.end())result.push_back(source.physical_path);
}
void lit_protect_asset(std::vector<std::filesystem::path>& result,const LitAsset& asset) {
    lit_protect_source(result,asset.base.nif);
    for(const auto& source:asset.base.required_files)lit_protect_source(result,source);
    // Do not trust a loader's required-file roster alone: every texture actually
    // bound to a draw protects its own physical input too. Constants have none.
    const auto protect_sampler=[&](bool textured,const std::shared_ptr<const DdsTexture>& texture,const Json& context) {
        if(textured) {
            if(!texture || !texture->file)throw Error("invalid_arguments","Lit layered texture binding lacks its actual file",context);
            if(texture->file->source.physical_path.empty())throw Error("invalid_arguments","Lit input lacks physical provenance",context);
            lit_protect_source(result,texture->file->source);
        } else if(texture)throw Error("invalid_arguments","Constant layered binding must not have a fabricated texture",context);
    };
    for(const auto& input:asset.inputs) {
        for(size_t role=0;role<input.textures.size();++role) {
            const auto& texture=input.textures[role];
            if(input.material.bindings[role].kind==LitBindingKind::texture) {
                if(!texture || !texture->file)throw Error("invalid_arguments","Lit texture binding lacks its actual file");
                lit_protect_source(result,texture->file->source);
            } else if(texture)throw Error("invalid_arguments","Constant lit binding must not have a fabricated texture");
        }
        if(!input.two_layer)continue;
        // The canonical legacy prefix of this arm is empty. Visit the actual
        // nested samplers, independent of blend weight/channel/detail gates.
        for(size_t layer=0;layer<input.two_layer->layers.size();++layer) {
            const auto& sampler=input.two_layer->layers[layer];
            for(size_t role=0;role<sampler.textures.size();++role)
                protect_sampler(sampler.projection.bindings[role].kind==LitBindingKind::texture,
                    sampler.textures[role],Json::Object{{"layer_index",layer},{"role",role}});
        }
        protect_sampler(input.two_layer->blender_mask.projection.kind==ScalarMaskKind::texture,
            input.two_layer->blender_mask.texture,Json::Object{{"mask","blender"}});
        protect_sampler(input.two_layer->detail_mask.projection.kind==ScalarMaskKind::texture,
            input.two_layer->detail_mask.texture,Json::Object{{"mask","global_detail"}});
    }
}
std::vector<std::filesystem::path> lit_protected_inputs(const LitAsset& asset,
    const FrozenRootProvider& provider,const FileData& cdb) {
    std::vector<std::filesystem::path> result{provider.root()};
    lit_protect_source(result,cdb.source);result.push_back(cdb.source.physical_path.parent_path());
    lit_protect_asset(result,asset);
    return result;
}
std::vector<std::filesystem::path> lit_scene_protected_inputs(const LitScene& scene,
    const FrozenRootProvider& provider,const FileData& cdb) {
    std::vector<std::filesystem::path> result{provider.root()};
    lit_protect_source(result,cdb.source);result.push_back(cdb.source.physical_path.parent_path());
    for(const auto& source:scene.required_files)lit_protect_source(result,source);
    for(const auto& model:scene.models) {
        if(!model.asset)throw Error("invalid_arguments","Lit scene model has no owned asset");
        lit_protect_asset(result,*model.asset);
    }
    return result;
}
void lit_charge(uint64_t& used,size_t bytes,uint64_t maximum,const char* label) {
    if(used>maximum || bytes>maximum-used)throw Error("resource_limit",label);
    used+=bytes;
}
uint64_t lit_sidecar_admission(std::span<const LitDrawView> views,const LitRenderOptions& options) {
    if(views.empty())throw Error("invalid_arguments","Lit surfaces and typed inputs must be nonempty and aligned");
    // Bound every serialized geometry byte and check floats before staging or
    // allocating sidecar buffers. The renderer independently validates uploads.
    uint64_t geometry_bytes=0;
    for(const auto& view:views) {
        if(!view.surface || !view.inputs)throw Error("invalid_arguments","Lit draw evidence has a null borrowed input");
        const auto& surface=*view.surface;const auto& frames=view.inputs->frames;
        if(frames.size()!=surface.vertices.size())throw Error("invalid_arguments","Lit frame/vertex count mismatch");
        lit_charge(geometry_bytes,checked_multiply(surface.vertices.size(),20,"lit vertex20 sidecar"),options.limits.max_upload_bytes,"Lit geometry sidecar byte budget exceeded");
        lit_charge(geometry_bytes,checked_multiply(frames.size(),28,"lit frame28 sidecar"),options.limits.max_upload_bytes,"Lit geometry sidecar byte budget exceeded");
        lit_charge(geometry_bytes,checked_multiply(surface.indices.size(),4,"lit index32 sidecar"),options.limits.max_upload_bytes,"Lit geometry sidecar byte budget exceeded");
        for(const auto& vertex:surface.vertices)for(float value:{vertex.position.x,vertex.position.y,vertex.position.z,vertex.uv.x,vertex.uv.y})
            if(!std::isfinite(value))throw Error("invalid_arguments","Nonfinite lit source vertex");
        for(const auto& frame:frames)for(float value:{frame.normal.x,frame.normal.y,frame.normal.z,frame.tangent.x,frame.tangent.y,frame.tangent.z,frame.handedness})
            if(!std::isfinite(value))throw Error("invalid_arguments","Nonfinite lit source shading frame");
    }
    return geometry_bytes;
}
uint64_t lit_frame_admission(const LitRenderResult& frame,const LitRenderOptions& options) {
    if(frame.display.width!=options.frame.width || frame.display.height!=options.frame.height)
        throw Error("renderer_error","Lit returned dimensions differ from request");
    const auto pixels=checked_multiply(frame.display.width,frame.display.height,"lit output pixels");
    const auto channels=checked_multiply(pixels,4,"lit output channels");
    if(frame.display.rgba.size()!=channels)throw Error("renderer_error","Lit RGBA output length mismatch",
        Json::Object{{"expected_bytes",channels},{"actual_bytes",frame.display.rgba.size()}});
    uint64_t numeric_bytes=0;
    for(const auto* values:{&frame.linear_hdr,&frame.normal_roughness,&frame.diffuse,&frame.specular}) {
        if(values->size()!=channels)throw Error("renderer_error","Lit numeric output length mismatch",
            Json::Object{{"expected_float_count",channels},{"actual_float_count",values->size()}});
        lit_charge(numeric_bytes,checked_multiply(values->size(),4,"lit numeric outputs"),options.limits.max_target_readback_bytes,"Lit numeric output byte budget exceeded");
        for(float value:*values)if(!std::isfinite(value))throw Error("renderer_error","Nonfinite lit numeric output");
    }
    return numeric_bytes;
}
template<class DrawFields>
Json write_lit_frame(const LitRenderResult& frame,std::span<const LitDrawView> views,
    const LitRenderOptions& options,uint64_t geometry_bytes,Json metadata,Json result,
    std::unique_ptr<OwnedOutput>& output,DrawFields&& draw_fields) {
    const auto numeric_bytes=lit_frame_admission(frame,options);
    const auto pixels=checked_multiply(frame.display.width,frame.display.height,"lit output pixels");
    const auto png_path=output->file_path("frame.png");write_png_rgba(png_path,frame.display);
    const auto png=read_file(png_path);write_new(output->file_path("frame.rgba8"),frame.display.rgba);
    Json files=Json::Object{{"png",descriptor("frame.png",png,"PNG; display sRGB RGB, opaque alpha",1,0)},
        {"rgba",descriptor("frame.rgba8",frame.display.rgba,"top-down tightly packed RGBA8; display sRGB RGB, alpha 255",pixels,4)}};
    auto numeric=[&](const char* key,const char* name,const std::vector<float>& values,const char* encoding) {
        const auto bytes=lit_float_bytes(values,options.limits.max_target_readback_bytes);
        write_new(output->file_path(name),bytes);files[key]=descriptor(name,bytes,encoding,pixels,16);
    };
    numeric("linear_hdr","linear-hdr.rgba32f",frame.linear_hdr,"f32le RGBA; linear HDR RGB before exposure/tone map, A=1 on coverage, background zero");
    numeric("normal_roughness","normal-roughness.rgba32f",frame.normal_roughness,"f32le RGBA; world shading normal XYZ, effective roughness W, background zero");
    numeric("diffuse","diffuse.rgba32f",frame.diffuse,"f32le RGBA; total linear diffuse RGB, effective metalness W, background zero");
    numeric("specular","specular.rgba32f",frame.specular,"f32le RGBA; total linear specular RGB, effective AO W, background zero");
    auto sidecars=Json::array();
    for(size_t i=0;i<views.size();++i) {
        const auto& surface=*views[i].surface;const auto& frames=views[i].inputs->frames;
        std::vector<uint8_t> vertices,shading,indices;
        vertices.reserve(checked_multiply(surface.vertices.size(),20,"lit vertex20 sidecar"));
        shading.reserve(checked_multiply(frames.size(),28,"lit frame28 sidecar"));
        indices.reserve(checked_multiply(surface.indices.size(),4,"lit index32 sidecar"));
        for(const auto& vertex:surface.vertices)for(float value:{vertex.position.x,vertex.position.y,vertex.position.z,vertex.uv.x,vertex.uv.y})append_u32(vertices,std::bit_cast<uint32_t>(value));
        for(const auto& sample:frames)for(float value:{sample.normal.x,sample.normal.y,sample.normal.z,sample.tangent.x,sample.tangent.y,sample.tangent.z,sample.handedness})append_u32(shading,std::bit_cast<uint32_t>(value));
        for(uint32_t index:surface.indices)append_u32(indices,index);
        const auto prefix="surface-"+std::to_string(i);
        const auto vp=prefix+".vertices.f32le",fp=prefix+".frames.f32le",ip=prefix+".indices.u32le";
        write_new(output->file_path(vp),vertices);write_new(output->file_path(fp),shading);write_new(output->file_path(ip),indices);
        Json record=Json::Object{{"surface_index",i},{"block_index",surface.block_index}};
        draw_fields(record,i);
        record["vertices"]=descriptor(vp,vertices,"f32le position.xyz,uv.xy; source local",surface.vertices.size(),20);
        record["frames"]=descriptor(fp,shading,"f32le source normal.xyz,tangent.xyz,handedness",frames.size(),28);
        record["indices"]=descriptor(ip,indices,"u32le triangle list; original source order",surface.indices.size(),4);
        sidecars.push_back(std::move(record));
    }
    metadata["render"]=frame.metadata;metadata["display"]=frame.display.metadata;
    metadata["viewport"]=Json::Object{{"width",frame.display.width},{"height",frame.display.height}};
    metadata["sidecar_bytes"]=Json::Object{{"geometry",geometry_bytes},{"numeric",numeric_bytes}};
    metadata["native_process"]=audit(true);metadata["native_sidecars"]=std::move(sidecars);metadata["outputs"]=std::move(files);
    const auto text=metadata.dump()+"\n";const auto bytes=std::span(reinterpret_cast<const uint8_t*>(text.data()),text.size());
    write_new(output->file_path("frame.json"),bytes);
    result["output_directory"]=path_to_utf8(output->destination_path());
    result["frame"]=descriptor("frame.json",bytes,"UTF-8 JSON development evidence",1,0);
    result["width"]=frame.display.width;result["height"]=frame.display.height;
    result["mode"]="reference-studio-ggx-v1";result["environment"]="studio-lobes-v1";
    result["game_lighting"]=false;result["scene_object_reflection"]=false;result["complete_pbr"]=false;
    return result;
}
Json lit_frame_metadata(const FrozenRootProvider& provider,const LitRenderOptions& options,const Options& request) {
    return Json::Object{{"evidence_schema","development-lit-frame-v1"},
        {"mode","reference-studio-ggx-v1"},{"environment","studio-lobes-v1"},
        {"game_lighting",false},{"engine_lighting",false},{"screen_space_reflection",false},
        {"scene_object_reflection",false},{"full_shader",false},{"complete_pbr",false},
        {"input_root",path_to_utf8(provider.root())},{"provider",provider.scope()},
        {"settings",lit_settings_to_json(options)},{"setting_origins",lit_setting_origins(request)}};
}
Json render_lit_geometry(const LitAsset& asset,const FrozenRootProvider& provider,const FileData& cdb,
    const LitRenderOptions& options,const Options& request,const std::string& destination,
    std::unique_ptr<OwnedOutput>& output,const LitObjectFrameScope* object_scope=nullptr) {
    if(asset.base.surfaces.empty() || asset.inputs.size()!=asset.base.surfaces.size())
        throw Error("invalid_arguments","Lit surfaces and typed inputs must be nonempty and aligned");
    std::vector<LitDrawView> views;views.reserve(asset.inputs.size());
    for(size_t i=0;i<asset.inputs.size();++i)views.push_back({&asset.base.surfaces[i],&asset.inputs[i],asset.base.surfaces[i].world});
    const auto geometry_bytes=lit_sidecar_admission(views,options);
    const auto inputs=lit_protected_inputs(asset,provider,cdb);
    output=std::make_unique<OwnedOutput>(path_from_utf8(destination),inputs);
    // Preserve the old public wrapper/macro seam used by direct-inclusion tests.
    const auto frame=render_lit_warp(asset,options);
    auto metadata=lit_frame_metadata(provider,options,request);auto result=Json::object();
    metadata["asset"]=lit_asset_to_json(asset);
    metadata["scene_scope"]=object_scope?"normal-membership-retained-object":"selected-geometry-only";
    metadata["coordinate_scope"]="serialized source NIF model transform; no REFR/world placement";
    if(object_scope) {
        metadata["root_block"]=object_scope->root_block;metadata["retained_blocks"]=retained_lit_blocks(asset);
        metadata["object_limits"]=object_limits_json(object_scope->limits,request);
        result["scene_scope"]="normal-membership-retained-object";result["root_block"]=object_scope->root_block;
        result["retained_blocks"]=retained_lit_blocks(asset);
    }
    return write_lit_frame(frame,views,options,geometry_bytes,std::move(metadata),std::move(result),output,[&](Json& record,size_t i) {
        if(object_scope) {
            record["retained_ordinal"]=i;record["root_block"]=object_scope->root_block;
            record["source_mesh_and_binding"]=asset.base.surfaces[i].metadata;
            record["material_provenance"]=asset.inputs[i].material.evidence;
        }
    });
}
Json lit_scene_draw_fields(const LitScene& scene,size_t flat_index,const LitDrawView& view) {
    const auto& source=scene.draw_sources.at(flat_index);
    const auto& model=scene.models.at(source.model_index);const auto& instance=scene.instances.at(source.instance_index);
    return Json::Object{{"flat_draw_index",flat_index},{"model_index",source.model_index},{"model_id",model.spec.id},
        {"instance_index",source.instance_index},{"instance_id",instance.id},{"source_surface_index",source.source_surface_index},
        {"logical_nif",model.spec.logical_nif},{"nif_sha256",model.asset->base.nif.sha256},{"root_block",model.spec.root_block},
        {"block_index",view.surface->block_index},{"source_matrix",diagnostic_matrix(view.surface->world)},
        {"placement_matrix",diagnostic_matrix(instance.transform)},{"effective_world",diagnostic_matrix(view.world)},
        {"source_mesh_and_binding",view.surface->metadata},{"material_provenance",view.inputs->material.evidence}};
}
Json render_lit_scene(const LitScene& scene,const FrozenRootProvider& provider,const FileData& cdb,
    const LitRenderOptions& options,const Options& request,const std::string& destination,std::unique_ptr<OwnedOutput>& output) {
    // scene's shared immutable assets own all arrays through render and writing.
    const auto views=lit_scene_draw_views(scene);
    const auto geometry_bytes=lit_sidecar_admission(views,options);
    const auto inputs=lit_scene_protected_inputs(scene,provider,cdb);
    output=std::make_unique<OwnedOutput>(path_from_utf8(destination),inputs);
    const auto frame=render_lit_draws_warp(views,options);
    auto metadata=lit_frame_metadata(provider,options,request);
    metadata["scene"]=lit_scene_to_json(scene);metadata["scene_scope"]="caller-preview-authored-lit-scene";
    metadata["coordinate_scope"]="caller placement * source surface world; serialized root included once; not REFR/world placement";
    metadata["limit_origins"]=lit_scene_limit_origins(request);
    metadata["sidecar_geometry_policy"]="per flat draw source-local arrays; repeated instance evidence charged per written copy, no hardware instancing claim";
    auto result=Json(Json::Object{{"scene_scope","caller-preview-authored-lit-scene"},{"scene",lit_scene_to_json(scene)}});
    return write_lit_frame(frame,views,options,geometry_bytes,std::move(metadata),std::move(result),output,[&](Json& record,size_t i) {
        // Typed source indices, not block-based filenames or a JSON-driven draw.
        record=lit_scene_draw_fields(scene,i,views[i]);record["surface_index"]=i;
        // Descriptors are attached by the shared writer after this callback.
    });
}
}
int wmain(int argc, wchar_t** argv) {
    _setmode(_fileno(stdout),_O_BINARY);
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
    std::string command; std::unique_ptr<OwnedOutput> output;
    auto failure=[&](const std::string& code, const std::string& message, Json context) {
        if (output) {
            const auto staging=path_to_utf8(output->staging_path());
            try { output->cleanup(); context["owned_staging_cleanup"]="complete"; }
            catch (const Error& e) { context["owned_staging_residue"]=staging; context["cleanup_error"]=Json::Object{{"code",e.code()},{"message",e.what()},{"context",e.context()}}; }
            catch (...) { context["owned_staging_residue"]=staging; context["cleanup_error"]="unknown cleanup failure"; }
        }
        return emit_bytes(envelope(false,command,nullptr,Json::Object{{"code",code},{"message",message},{"context",std::move(context)}}).dump()+"\n",2);
    };
    try {
        std::vector<std::string> args;
        for (int i=1; i<argc; ++i) args.push_back(wide_to_utf8(argv[i]));
        if (args.empty()) throw Error("invalid_arguments","Command required; use help");
        command=args.front();
        if (command=="--help" || command=="-h") command="help";
        if (command=="caps") command="capabilities";
        const bool rendering=command=="render-asset" || command=="render-geometry";
        const bool geometry=command=="inspect-geometry" || command=="render-geometry";
        const bool material=command=="inspect-material", mesh=command=="inspect-mesh";
        const bool membership=command=="inspect-membership";
        const bool diagnostic_render=command=="render-diagnostic-scene";
        const bool diagnostic=command=="inspect-diagnostic-scene" || diagnostic_render;
        const bool lit_render=command=="render-lit-geometry";
        const bool lit=command=="inspect-lit-geometry" || lit_render;
        const bool object_render=command=="render-lit-object";
        const bool object=command=="inspect-lit-object" || object_render;
        const bool scene_render=command=="render-lit-scene";
        const bool lit_scene=command=="inspect-lit-scene" || scene_render;
        if (command!="capabilities" && command!="help" && command!="inspect" && !rendering && !material && !mesh && !geometry && !membership && !diagnostic && !lit && !object && !lit_scene)
            throw Error("invalid_arguments","Unknown command",Json::Object{{"command",command}});
        const auto options=parse(args,command); Json data;
        if (command=="capabilities") data=capabilities();
        else if (command=="help") data=Json::Object{{"usage",Json::Array{
            "capabilities|caps [--json]", "inspect --game GAME --root ROOT --input LOGICAL_NIF [--json]",
            "render-asset --game GAME --root ROOT --input LOGICAL_NIF --out NEW_DIR [--device warp] [--width 1280] [--height 720] [--yaw-deg 35] [--pitch-deg 25] [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN] [--json]",
            "inspect-material --game starfield --cdb FILE --material LOGICAL_MAT [--json]",
            "inspect-mesh --game starfield --mesh FILE [--json]",
            "inspect-membership --game starfield --root ROOT --input LOGICAL_NIF --root-block N [--json]",
            "inspect-diagnostic-scene --game starfield --root ROOT --model MODEL_ID LOGICAL_NIF ROOT_BLOCK --place INSTANCE_ID MODEL_ID TX TY TZ RX RY RZ SCALE [--model ...] [--place ...] [--overview-proxy] [--json]",
            "--overview-proxy: return per-model transformed shape bounds and available coarse geometry rather than flattened placed surfaces",
            "render-diagnostic-scene --game starfield --root ROOT --model MODEL_ID LOGICAL_NIF ROOT_BLOCK --place INSTANCE_ID MODEL_ID TX TY TZ RX RY RZ SCALE --out NEW_DIR [--model ...] [--place ...] [--device warp] [--width 1280] [--height 720] [--yaw-deg 35] [--pitch-deg 25] [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN] [--json]",
            "inspect-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N [--mesh-slot 0] [--json]",
            "render-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N --out NEW_DIR [--mesh-slot 0] [--device warp] [--width 1280] [--height 720] [--yaw-deg 35] [--pitch-deg 25] [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN] [--json]",
            "inspect-lit-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N --mesh-slot 0 [--json]",
            "render-lit-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N --mesh-slot 0 --out NEW_DIR [--device warp] [--width W --height H] [--yaw-deg Y --pitch-deg P] [--target-x X --target-y Y --target-z Z] [--span S] [--light-direction X Y Z] [--light-radiance R G B] [--direct-strength S] [--environment-strength S] [--environment-yaw-deg D] [--exposure-ev EV] [--environment-samples N] [--view final|base-color|world-normal|roughness|metalness] [--normal-strength N] [--roughness R] [--metalness M] [--occlusion A] [--max-upload-bytes N] [--max-target-readback-bytes N] [--max-environment-evaluations N] [--json]",
            "inspect-lit-object --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --root-block N [--max-object-surfaces N] [--max-object-input-bytes N] [--max-object-geometry-bytes N] [--json]",
            "render-lit-object --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --root-block N --out NEW_DIR [--max-object-surfaces N] [--max-object-input-bytes N] [--max-object-geometry-bytes N] [all render-lit-geometry lighting/camera/view/resource flags] [--json]",
            "inspect-lit-scene --game starfield --root ROOT --cdb FILE --model ID LOGICAL_NIF FOOTER_ROOT (--place INSTANCE MODEL TX TY TZ RX RY RZ SCALE | --place-matrix INSTANCE MODEL M00 ... M33) [--model ...] [repeat placement groups of one kind only; matrix is row-major finite f32, affine with positive determinant, caller preview coordinates] [--max-scene-models N] [--max-scene-instances N] [--max-scene-draws N] [--max-scene-input-bytes N] [--max-scene-geometry-bytes N] [max-object-* limits] [--json]",
            "render-lit-scene --game starfield --root ROOT --cdb FILE --model ID LOGICAL_NIF FOOTER_ROOT (--place INSTANCE MODEL TX TY TZ RX RY RZ SCALE | --place-matrix INSTANCE MODEL M00 ... M33) --out NEW_DIR [--model ...] [repeat placement groups of one kind only; matrix is row-major finite f32, affine with positive determinant, caller preview coordinates] [scene/object limits] [all render-lit-geometry lighting/camera/view/resource flags] [--json]"}},{"games",adapter_games()},
            {"selected_geometry_games",Json::Array{"starfield"}},
            {"instance_option","inspect/render-asset/inspect-geometry/render-geometry: repeat --instance ID TX TY TZ RX RY RZ SCALE (eight values); max 64; caller preview coordinates, degrees, T*Rz*Ry*Rx*S; no group preserves original behavior"},
            {"command_game_support",command_game_support()},{"graphics_device_created",false}};
        else if(lit_scene) {
            const auto& game=required(options,"--game");
            if(game!="starfield")throw Error("unsupported_game","Lit scene commands support only Starfield");
            const auto& root=required(options,"--root");const auto& cdb_path=required(options,"--cdb");
            const auto scene_request=lit_scene_request(options);
            LitRenderOptions settings;
            if(scene_render){required(options,"--out");settings=lit_rendering_options(options);}
            // All request and shared render-setting admission precedes any IO.
            FrozenRootProvider provider(path_from_utf8(root));const auto cdb=explicit_file(cdb_path);
            const auto scene=load_starfield_lit_scene(provider,*cdb,scene_request.models,scene_request.instances,scene_request.limits);
            if(scene_render)data=render_lit_scene(scene,provider,*cdb,settings,options,required(options,"--out"),output);
            else data=Json::Object{{"scene",lit_scene_to_json(scene)},{"scene_scope","caller-preview-authored-lit-scene"},
                {"coordinate_scope","caller placement * source surface world; not REFR/world placement"},
                {"input_root",path_to_utf8(provider.root())},{"provider",provider.scope()},
                {"limit_origins",lit_scene_limit_origins(options)},{"mode","reference-studio-ggx-v1"},
                {"game_lighting",false},{"game_world_placement",false},{"gpu_instancing",false},
                {"complete_pbr",false},{"graphics_device_created",false},{"native_process",audit(false)}};
        }
        else if(object) {
            const auto& game=required(options,"--game");
            if(game!="starfield")throw Error("unsupported_game","Lit object commands support only Starfield");
            const auto& root=required(options,"--root");const auto& input=required(options,"--input");
            const auto& cdb_path=required(options,"--cdb");
            const auto root_block=selection_number(required(options,"--root-block"),"--root-block");
            const auto limits=object_limits(options);
            LitRenderOptions render_options;
            if(object_render){required(options,"--out");render_options=lit_rendering_options(options);}
            FrozenRootProvider provider(path_from_utf8(root));const auto cdb=explicit_file(cdb_path);
            const auto asset=load_starfield_lit_object(provider,input,*cdb,root_block,limits);
            if(object_render) {
                const LitObjectFrameScope scope{root_block,limits};
                data=render_lit_geometry(asset,provider,*cdb,render_options,options,required(options,"--out"),output,&scope);
            } else data=Json::Object{{"asset",lit_asset_to_json(asset)},{"input_root",path_to_utf8(provider.root())},
                {"provider",provider.scope()},{"mode","reference-studio-ggx-v1"},{"environment","studio-lobes-v1"},
                {"scene_scope","normal-membership-retained-object"},{"root_block",root_block},{"retained_blocks",retained_lit_blocks(asset)},
                {"object_limits",object_limits_json(limits,options)},
                {"game_lighting",false},{"engine_lighting",false},{"screen_space_reflection",false},
                {"scene_object_reflection",false},{"full_shader",false},{"complete_pbr",false},
                {"graphics_device_created",false},{"native_process",audit(false)}};
        }
        else if(lit) {
            const auto& game=required(options,"--game");
            if(game!="starfield")throw Error("unsupported_game","Lit geometry commands support only Starfield");
            const auto& root=required(options,"--root");const auto& input=required(options,"--input");
            const auto& cdb_path=required(options,"--cdb");
            const auto block=selection_number(required(options,"--geometry-block"),"--geometry-block");
            const auto slot=selection_number(required(options,"--mesh-slot"),"--mesh-slot",0);
            // Full token, group, selection and scalar admission precedes IO.
            LitRenderOptions render_options;
            if(lit_render){required(options,"--out");render_options=lit_rendering_options(options);}
            FrozenRootProvider provider(path_from_utf8(root));const auto cdb=explicit_file(cdb_path);
            const auto asset=load_starfield_lit_geometry(provider,input,*cdb,block,static_cast<uint8_t>(slot));
            if(lit_render)data=render_lit_geometry(asset,provider,*cdb,render_options,options,required(options,"--out"),output);
            else data=Json::Object{{"asset",lit_asset_to_json(asset)},{"input_root",path_to_utf8(provider.root())},
                {"provider",provider.scope()},{"mode","reference-studio-ggx-v1"},{"environment","studio-lobes-v1"},
                {"scene_scope","selected-geometry-only"},{"game_lighting",false},{"engine_lighting",false},
                {"screen_space_reflection",false},{"scene_object_reflection",false},{"full_shader",false},{"complete_pbr",false},
                {"graphics_device_created",false},{"native_process",audit(false)}};
        }
        else if(diagnostic) {
            const auto& game=required(options,"--game");
            if(game!="starfield")throw Error("unsupported_game","Diagnostic scene commands support only Starfield",
                Json::Object{{"game",game},{"implemented_games",Json::Array{"starfield"}}});
            const auto& root=required(options,"--root");
            RenderOptions render_options;
            if(diagnostic_render){required(options,"--out");render_options=rendering_options(options);}
            validate_diagnostic_request(options.models,options.scene_placements);
            FrozenRootProvider provider(path_from_utf8(root));
            if (options.count("--overview-proxy")) {
                data=overview_proxy_models(provider,options.models);
            } else {
                const auto scene=load_starfield_diagnostic_scene(provider,options.models,options.scene_placements);
                if(diagnostic_render)data=render_diagnostic_scene(scene,provider,render_options,required(options,"--out"),output);
                else data=Json::Object{{"scene",diagnostic_scene_to_json(scene)},
                    {"input_root",path_to_utf8(provider.root())},{"provider",provider.scope()},
                    {"mode","geometry-diagnostic-v1"},{"synthetic_colors",true},
                    {"scene_scope","conditional-diagnostic-scene"},{"graphics_device_created",false},{"native_process",audit(false)}};
            }
        }
        else if(membership) {
            const auto& game=required(options,"--game");
            if(game!="starfield") throw Error("unsupported_game","Membership inspection supports only Starfield",
                Json::Object{{"game",game},{"implemented_games",Json::Array{"starfield"}}});
            const auto& root=required(options,"--root");
            const auto& input=required(options,"--input");
            const auto root_block=selection_number(required(options,"--root-block"),"--root-block");
            FrozenRootProvider provider(path_from_utf8(root),32ULL*1024*1024);
            const auto nif=provider.read(input); // Exactly one NIF read; no external dependencies.
            const auto graph=read_starfield_raw_graph(*nif);
            const auto view=build_starfield_normal_membership(graph,root_block);
            data=Json::Object{{"raw_graph",starfield_raw_graph_to_json(graph)},
                {"membership",starfield_membership_to_json(view)},
                {"input_root",path_to_utf8(provider.root())},{"provider",provider.scope()},
                {"scope","conditional-membership"},{"world_transform_computed",false},{"render_qualified",false},
                {"graphics_device_created",false},{"native_process",audit(false)}};
        }
        else if(geometry) {
            const auto& game=required(options,"--game");
            if(game!="starfield")throw Error("unsupported_game","Selected geometry commands support only Starfield",
                Json::Object{{"game",game},{"implemented_games",Json::Array{"starfield"}}});
            const auto& root=required(options,"--root");const auto& input=required(options,"--input");
            const auto& cdb_path=required(options,"--cdb");
            const auto block=selection_number(required(options,"--geometry-block"),"--geometry-block");
            const auto at=options.find("--mesh-slot");
            const auto slot=at==options.end()?0:selection_number(at->second,"--mesh-slot",3);
            RenderOptions render_options;
            if(rendering){required(options,"--out");render_options=rendering_options(options);}
            FrozenRootProvider provider(path_from_utf8(root));
            const auto cdb=explicit_file(cdb_path); // one shared allocation, one read
            const auto loaded=load_preview(options,[&]{return load_starfield_geometry(provider,input,*cdb,block,slot);});
            const auto& asset=loaded.asset();
            if(rendering)data=render_asset(asset,provider,render_options,required(options,"--out"),output,cdb.get(),loaded.instance_data());
            else data=Json::Object{{"asset",asset_to_json(asset)},{"input_root",path_to_utf8(provider.root())},
                {"provider","frozen-root"},{"graphics_device_created",false},{"native_process",audit(false)},
                {"preview_expression","checked-reference-base-map-v1"},{"scene_scope","selected-geometry-only"},{"whole_weapon_claim",false}};
            if(!rendering)instance_fields(data,loaded.instance_data(),true);
        }
        else if (material || mesh) {
            const auto& game=required(options,"--game");
            if (game!="starfield") throw Error("unsupported_game","Inspection command supports only Starfield",
                Json::Object{{"game",game},{"command",command},{"implemented_games",Json::Array{"starfield"}}});
            const auto& file=required(options,material?"--cdb":"--mesh");
            // Check all required flags before opening any physical file.
            if (material) required(options,"--material");
            const auto input=explicit_file(file);
            auto inspection=material?inspect_starfield_material(*input,required(options,"--material")):
                starfield_mesh_to_json(read_starfield_mesh(*input));
            data=Json::Object{{"inspection",std::move(inspection)},{"native_process",audit(false)},
                {"graphics_device_created",false}};
        }
        else {
            const auto& game=required(options,"--game");
            const auto& adapter=select_adapter(game);
            const auto& root=required(options,"--root"); const auto& input=required(options,"--input");
            RenderOptions render_options;
            if (rendering) { required(options,"--out"); render_options=rendering_options(options); }
            FrozenRootProvider provider(path_from_utf8(root));
            const auto loaded=load_preview(options,[&]{return adapter.load(provider,input);});
            const auto& asset=loaded.asset();
            if (rendering) data=render_asset(asset,provider,render_options,required(options,"--out"),output,nullptr,loaded.instance_data());
            else data=Json::Object{{"asset",asset_to_json(asset)},{"input_root",path_to_utf8(provider.root())},
                {"provider","frozen-root"},{"graphics_device_created",false},{"native_process",audit(false)}};
            if(!rendering)instance_fields(data,loaded.instance_data(),false);
        }
        const auto serialized=envelope(true,command,std::move(data),nullptr).dump()+"\n";
        if (output) output->publish();
        return emit_bytes(serialized,0);
    } catch (const Error& e) { return failure(e.code(),e.what(),e.context()); }
    catch (const std::bad_alloc&) { return failure("resource_limit","Memory allocation failed",Json::object()); }
    catch (const std::exception&) { return failure("unexpected_error","Unexpected native failure",Json::object()); }
}
