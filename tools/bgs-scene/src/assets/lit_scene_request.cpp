#include "bgs_scene/lit_scene.hpp"
#include "bgs_scene/instances.hpp"
#include <limits>
#include <map>

namespace bgs::scene {
namespace {
[[noreturn]] void request_error(const Error& error,Json context) {
    context["cause"]=error.context();throw Error(error.code(),error.what(),std::move(context));
}
void validate_id(std::string_view id,std::string_view kind,size_t ordinal) {
    // Bound the temporary typed adapter before copying the caller's ID. Reuse
    // the existing UTF-8/control-code policy, not a parallel ASCII-only rule.
    if(id.empty()||id.size()>instance_id_max_utf8_bytes)
        throw Error("invalid_arguments","Scene IDs require nonempty UTF-8 of at most 256 bytes",
            Json::Object{{"kind",kind},{"ordinal",ordinal}});
    const AssetPlacement one{std::string(id),Mat4{}};
    try {validate_asset_placements(std::span<const AssetPlacement>(&one,1));}
    catch(const Error& error) {request_error(error,Json::Object{{"kind",kind},{"ordinal",ordinal}});}
}
} // namespace

void validate_lit_scene_request(std::span<const LitModelSpec> models,
    std::span<const LitInstanceSpec> instances,const LitSceneLimits& limits) {
    // Pure validation: no providers, CDB processing, output stages or loaders.
    if(!limits.max_models||limits.max_models>controlled_instance_budget||
        !limits.max_instances||limits.max_instances>controlled_instance_budget||
        !limits.max_draws||limits.max_draws>draw_capacity_budget||
        !limits.max_unique_input_bytes||!limits.max_unique_geometry_bytes)
        throw Error("invalid_arguments","Scene limits require positive model/instance counts, positive draw capacity and positive byte caps",
            Json::Object{{"max_models",limits.max_models},{"max_instances",limits.max_instances},
                {"max_draws",limits.max_draws},{"max_unique_input_bytes",limits.max_unique_input_bytes},
                {"max_unique_geometry_bytes",limits.max_unique_geometry_bytes}});
    validate_lit_object_limits(limits.object_limits);
    if(models.empty()||instances.empty())
        throw Error("invalid_arguments","Explicit scene model and instance lists must both be nonempty");
    if(models.size()>limits.max_models||instances.size()>limits.max_instances)
        throw Error("resource_limit","Scene request exceeds its model or instance limit",
            Json::Object{{"model_count",models.size()},{"instance_count",instances.size()}});
    std::map<std::string_view,size_t,std::less<>> uses;
    for(size_t i=0;i<models.size();++i) {
        const auto& model=models[i];validate_id(model.id,"model",i);
        if(!uses.emplace(model.id,0).second)
            throw Error("invalid_arguments","Duplicate scene model ID",Json::Object{{"model_id",model.id},{"model_index",i}});
        try {
            const auto path=normalize_logical_path(model.logical_nif);
            if(!path.starts_with("meshes/")||!path.ends_with(".nif"))
                throw Error("unsupported_format","Scene model requires a meshes/... .nif logical path");
            // A real footer index cannot be the serialized no-reference sentinel.
            // Its remaining range is checked by the unchanged object reader.
            if(model.root_block==std::numeric_limits<uint32_t>::max())
                throw Error("invalid_arguments","Scene model requires an explicit non-sentinel footer root");
        }catch(const Error& error) {request_error(error,Json::Object{{"model_index",i},{"model_id",model.id},
            {"logical_nif",model.logical_nif},{"root_block",model.root_block}});}
    }
    std::vector<AssetPlacement> placements;placements.reserve(instances.size());
    for(size_t i=0;i<instances.size();++i) {
        const auto& instance=instances[i];validate_id(instance.id,"instance",i);
        auto found=uses.find(instance.model_id);
        if(found==uses.end())throw Error("invalid_arguments","Scene instance references an undeclared model",
            Json::Object{{"instance_index",i},{"instance_id",instance.id},{"model_id",instance.model_id}});
        ++found->second;placements.push_back({instance.id,instance.transform});
    }
    // Existing admission accepts finite positive-determinant affine matrices.
    // CLI construction separately uses make_preview_placement(T,R,S>0), so this
    // adapter neither adds a second Euler convention nor weakens scale checks.
    validate_asset_placements(placements);
    for(const auto& [id,count]:uses)if(!count)
        throw Error("invalid_arguments","Every scene model requires an explicit instance",Json::Object{{"model_id",id}});
}
} // namespace bgs::scene
