#include "bgs_scene/lit_scene.hpp"
#include "bgs_scene/lit_export_view.hpp"
#include "lit_assembly_internal.hpp"
#include "../export/export_profile.hpp"
#include <limits>
#include <map>
#include <set>
#include <tuple>

namespace bgs::scene {
namespace {
void charge(uint64_t& used,uint64_t bytes,uint64_t limit,std::string_view what) {
    if(used>limit||bytes>limit-used)throw Error("resource_limit",std::string(what),
        Json::Object{{"used",used},{"requested",bytes},{"limit",limit}});
    used+=bytes;
}
uint64_t product(uint64_t a,uint64_t b) {
    if(b&&a>std::numeric_limits<uint64_t>::max()/b)
        throw Error("resource_limit","Scene payload multiplication overflow");
    return a*b;
}
using PhysicalInput=std::tuple<std::filesystem::path,std::string,uint64_t>;

// One instance per scene request and per actual provider reference. Neither
// provider.scope() nor model IDs form a cache identity. First returned immutable
// bytes are adopted for each normalized logical path until this request ends.
class SceneBudget final:public ResourceProvider {
public:
    // Null CDB is the non-starfield domain: nothing is charged or receipted for
    // a separate material source because that domain has none.
    SceneBudget(ResourceProvider& provider,const FileData* cdb,LitScene& scene,detail::LitExportBudgetState* budget)
        :provider_(provider),scene_(scene),budget_(budget) {if(cdb)account(*cdb);}
    std::shared_ptr<const FileData> read(std::string_view logical) override {
        const auto path=normalize_logical_path(logical);auto found=files_.find(path);
        if(found!=files_.end())return found->second;
        std::shared_ptr<const FileData> file;
        try {
            if(budget_)budget_->observe(); // known inputs/reserves before provider IO
            ++scene_.provider_reads;
            {
                export_profile::Scope phase(export_profile::Phase::input_io);
                file=provider_.read(path);
            }
            if(!file)throw Error("missing_asset","Scene resource provider returned no file");
            if(budget_&&file->bytes.empty())throw Error("malformed_input","Empty asset has no exportable source receipt");
            // Aggregate bytes are only known after the provider returns. Charge
            // before caching/decoding, not as a fictitious preallocation limit.
            account(*file);
        }catch(const Error& error) {
            // A missing or unreadable dependency has to name itself: a CELL export
            // reports a skipped model as one ledger line, and the caller refreezes
            // its asset root from that exact logical path.
            const bool names_path=error.code()=="missing_asset"||error.code()=="io_error";
            throw Error(error.code(),names_path?std::string(error.what())+": "+path:error.what(),
                Json::Object{{"required_dependency",path},{"cause",error.context()}});
        }
        files_.emplace(path,file);return file;
    }
    std::string scope() const override {return provider_.scope();}
    void account_geometry(const LitAsset& asset) {
        if(asset.base.surfaces.empty()||asset.inputs.size()!=asset.base.surfaces.size())
            throw Error("malformed_input","Scene source must have nonempty one-to-one lit surfaces and inputs");
        uint64_t bytes=0;const auto limit=std::numeric_limits<uint64_t>::max();
        for(size_t i=0;i<asset.base.surfaces.size();++i) {
            const auto& surface=asset.base.surfaces[i];const auto& inputs=asset.inputs[i];
            if((surface.material.root_template=="reference-opaque-two-layer-v1")!=bool(inputs.two_layer))
                throw Error("invalid_lit_binding","Scene source raster template and lit input arm disagree");
            charge(bytes,product(surface.vertices.size(),sizeof(Vertex)),limit,"Scene vertex payload overflow");
            charge(bytes,product(inputs.frames.size(),sizeof(ShadingFrame)),limit,"Scene frame payload overflow");
            charge(bytes,product(surface.indices.size(),sizeof(uint32_t)),limit,"Scene index payload overflow");
            if(inputs.two_layer||inputs.surface_streams) {
                lit_assembly::validate_surface_input_arm(inputs);
                charge(bytes,lit_assembly::surface_stream_bytes(*inputs.surface_streams),limit,"Scene surface stream payload overflow");
            }
            if(budget_&&!inputs.two_layer) {
                if(!asset.export_retention||asset.export_retention->surfaces.size()!=asset.base.surfaces.size()||
                    !asset.export_retention->surfaces[i].streams)
                    throw Error("invalid_lit_binding","Export scene requires every source surface retention");
                charge(bytes,lit_assembly::surface_stream_bytes(*asset.export_retention->surfaces[i].streams),limit,
                    "Scene export retained stream payload overflow");
            }
        }
        // Exactly once per newly loaded immutable asset, not per alias/instance.
        // GPU per-draw uploads belong to the render budget, not this counter.
        charge(scene_.unique_geometry_bytes,bytes,scene_.limits.max_unique_geometry_bytes,
            "Scene unique source geometry byte budget exceeded");
        if(budget_) {
            if(!asset.export_retention||asset.export_retention->geometry_bytes!=bytes)
                throw Error("invalid_lit_binding","Export object geometry accounting disagrees with source arrays");
            budget_->committed_geometry_bytes=scene_.unique_geometry_bytes;
            budget_->pending(0);
        }
    }
private:
    ResourceProvider& provider_;
    LitScene& scene_;
    detail::LitExportBudgetState* budget_;
    std::map<std::string,std::shared_ptr<const FileData>,std::less<>> files_;
    std::set<const FileData*> file_objects_;
    std::set<PhysicalInput> physical_inputs_;
    std::set<PhysicalInput> physical_sources_;
    std::set<std::tuple<std::string,std::filesystem::path,std::string,uint64_t>> incomplete_sources_;
    void account(const FileData& file) {
        // Stage the aggregate charge. A file rejected by either cap must
        // affect neither the source peak nor the retained byte total.
        auto next_input_bytes=scene_.unique_input_bytes;
        const auto& source=file.source;
        const bool identified=!source.physical_path.empty()&&!source.sha256.empty();
        const PhysicalInput actual{source.physical_path,source.sha256,file.bytes.size()};
        if(!file_objects_.contains(&file)&&(!identified||!physical_inputs_.contains(actual))) {
            charge(next_input_bytes,file.bytes.size(),scene_.limits.max_unique_input_bytes,
                "Scene distinct actual input byte budget exceeded");
        }
        if(budget_)budget_->source(file);
        scene_.unique_input_bytes=next_input_bytes;
        file_objects_.insert(&file);if(identified)physical_inputs_.insert(actual);
        // Union actual provider/caller receipts, not repeated per-object CDB
        // receipt totals or invented texture sources for authored constants.
        bool fresh;
        // Export preserves qualified logical aliases as receipts even when their
        // physical bytes are charged only once. Legacy JSON union stays intact.
        if(identified&&!budget_)fresh=physical_sources_.emplace(source.physical_path,source.sha256,source.size).second;
        else fresh=incomplete_sources_.emplace(source.logical_path,source.physical_path,source.sha256,source.size).second;
        if(fresh)scene_.required_files.push_back(source);
        if(budget_) {budget_->unique_input_bytes=scene_.unique_input_bytes;budget_->observe();}
    }
};
[[noreturn]] void model_error(const Error& error,const LitModelSpec& model,size_t index) {
    throw Error(error.code(),error.what(),Json::Object{{"stage","model-load"},{"model_index",index},
        {"model_id",model.id},{"logical_nif",model.logical_nif},{"root_block",model.root_block},
        {"cause",Json::Object{{"code",error.code()},{"message",error.what()},{"context",error.context()}}}});
}
} // namespace

LitScene detail::load_starfield_lit_scene_impl(ResourceProvider& provider,const FileData* cdb,
    std::span<const LitModelSpec> models,std::span<const LitInstanceSpec> instances,const LitSceneLimits& limits,
    LitExportBudgetState* budget,LitExportObjectLoader export_loader) {
    validate_lit_scene_request(models,instances,limits); // all declarations before any IO
    // Only the explicit-export loader arm can run without a CDB; the preview
    // loaders below still require one.
    if(!export_loader&&!cdb)throw Error("invalid_arguments","Starfield scene loading requires its explicit CDB receipt");
    LitScene result;result.limits=limits;
    SceneBudget resources(provider,cdb,result,budget); // caller CDB charge once, no copy
    using AssetKey=std::pair<std::string,uint32_t>;
    std::map<AssetKey,std::shared_ptr<const LitAsset>> assets;
    std::map<std::string_view,std::vector<const LitInstanceSpec*>,std::less<>> model_instances;
    for(const auto& instance:instances)model_instances[instance.model_id].push_back(&instance);
    auto validate_placements=[&](const LitAsset& asset,const LitModelSpec& spec) {
        if(!budget||!budget->admit_surface)return;
        export_profile::Scope phase(export_profile::Phase::placement_validation);
        validate_export_placed_asset(asset,model_instances.at(spec.id));
    };
    result.models.reserve(models.size());
    uint64_t draw_count=0;
    for(size_t i=0;i<models.size();++i) {
        LitModelSpec spec=models[i];spec.logical_nif=normalize_logical_path(spec.logical_nif);
        try {
            const AssetKey key{spec.logical_nif,spec.root_block};auto found=assets.find(key);
            if(found==assets.end()) {
                ++result.object_loads;
                auto asset=export_loader?export_loader(resources,spec.logical_nif,cdb,spec.root_block,limits.object_limits,*budget):
                    load_starfield_lit_object(resources,spec.logical_nif,*cdb,spec.root_block,limits.object_limits);
                validate_placements(asset,spec);
                resources.account_geometry(asset);
                if(budget&&asset.export_retention) {
                    budget->stats.max_object_input_bytes=std::max(budget->stats.max_object_input_bytes,asset.export_retention->input_bytes);
                    budget->stats.max_object_geometry_bytes=std::max(budget->stats.max_object_geometry_bytes,asset.export_retention->geometry_bytes);
                }
                found=assets.emplace(key,std::make_shared<const LitAsset>(std::move(asset))).first;
            } else validate_placements(*found->second,spec);
            result.models.push_back({spec,found->second});
        }catch(const Error& error) {
            if(budget) {
                budget->pending(0);
                result.skipped.push_back(spec.logical_nif+":"+error.code()+":"+error.what());continue;
            }
            model_error(error,spec,i);
        }
        // The roster-wide draw budget must fail, not silently truncate models.
        charge(draw_count,product(result.models.back().asset->base.surfaces.size(),model_instances.at(spec.id).size()),limits.max_draws,
            "Scene aggregate draw budget exceeded");
    }
    result.instances.assign(instances.begin(),instances.end());
    std::map<std::string_view,uint32_t,std::less<>> model_indices;
    for(size_t i=0;i<result.models.size();++i)model_indices.emplace(result.models[i].spec.id,static_cast<uint32_t>(i));
    result.draw_sources.reserve(static_cast<size_t>(draw_count));
    if(!result.skipped.empty()) {
        std::vector<LitInstanceSpec> kept;kept.reserve(result.instances.size());
        for(const auto& instance:result.instances)
            if(model_indices.contains(instance.model_id))kept.push_back(instance);
        result.instances.swap(kept);
    }
    for(size_t i=0;i<result.instances.size();++i) {
        const auto model_index=model_indices.at(result.instances[i].model_id);
        const auto& asset=*result.models[model_index].asset;
        for(size_t j=0;j<asset.base.surfaces.size();++j)
            result.draw_sources.push_back({model_index,static_cast<uint32_t>(i),static_cast<uint32_t>(j)});
    }
    // An export roster whose every model was skipped has no draw to describe, and
    // the view adapter would report that as an empty request instead of the recorded
    // skip reasons. The export layer turns the ledger into the error; preview loads
    // cannot reach here empty because every model error is rethrown above.
    if(result.models.empty()||result.instances.empty())return result;
    // B's typed adapter validates source/instance/draw relationships and composed
    // worlds and borrows arrays. Views are temporary, never stored across moves.
    // source_surface.world already contains the serialized root exactly once.
    export_profile::Scope phase(export_profile::Phase::scene_views);
    compute_lit_scene_preview_bounds(result);
    return result;
}
LitScene load_starfield_lit_scene(ResourceProvider& provider,const FileData& cdb,
    std::span<const LitModelSpec> models,std::span<const LitInstanceSpec> instances,const LitSceneLimits& limits) {
    return detail::load_starfield_lit_scene_impl(provider,&cdb,models,instances,limits,nullptr,nullptr);
}
} // namespace bgs::scene
