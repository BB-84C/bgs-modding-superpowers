#include "bgs_scene/lit_scene.hpp"
#include "detail.hpp"
#include <map>
#include <set>
#include <tuple>

namespace bgs::scene {
Json lit_scene_to_json(const LitScene& scene) {
    // Typed validation/composition is shared with rendering; JSON never decides
    // source identity, eligibility, matrices, bounds or resource acquisition.
    const auto views=lit_scene_draw_views(scene);
    const auto& b=scene.preview_bounds;
    if(!b.valid||!std::isfinite(b.min.x)||!std::isfinite(b.min.y)||!std::isfinite(b.min.z)||
        !std::isfinite(b.max.x)||!std::isfinite(b.max.y)||!std::isfinite(b.max.z)||
        b.min.x>b.max.x||b.min.y>b.max.y||b.min.z>b.max.z)
        throw Error("malformed_input","Lit scene preview bounds must be valid, finite and ordered");

    auto source_assets=Json::array(),models=Json::array(),instances=Json::array();
    auto draws=Json::array(),required=Json::array();
    std::map<const LitAsset*,size_t> asset_indices;
    // Count NIF source identities separately from immutable object allocations.
    // Two retained roots or two copies of one asset do not become two NIF files.
    // Physical paths are already canonical provider provenance. Do not include
    // a logical alias in that key or infer physical identity from a digest alone.
    // Tag the explicit logical fallback so it cannot collide with a physical key.
    std::set<std::tuple<bool,std::string,uint64_t,std::string>> nif_sources;
    for(size_t i=0;i<scene.models.size();++i) {
        const auto& model=scene.models[i];
        const auto [found,inserted]=asset_indices.emplace(model.asset.get(),asset_indices.size());
        const auto asset_index=found->second;
        if(inserted) {
            const auto& nif=model.asset->base.nif;
            const bool physical=!nif.physical_path.empty();
            nif_sources.emplace(physical,physical?path_to_utf8(nif.physical_path):nif.logical_path,nif.size,nif.sha256);
            source_assets.push_back(Json::Object{{"source_asset_index",asset_index},
                {"source_nif",assets::source_json(nif)},{"asset",lit_asset_to_json(*model.asset)}});
        }
        models.push_back(Json::Object{{"model_index",i},{"id",model.spec.id},
            {"logical_nif",model.spec.logical_nif},{"root_block",model.spec.root_block},
            {"source_asset_index",asset_index}});
    }
    for(size_t i=0;i<scene.instances.size();++i) {
        const auto& p=scene.instances[i];
        instances.push_back(Json::Object{{"instance_index",i},{"id",p.id},{"model_id",p.model_id},
            {"transform",assets::matrix_json(p.transform)}});
    }
    for(size_t i=0;i<scene.draw_sources.size();++i) {
        const auto& d=scene.draw_sources[i];const auto& m=scene.models[d.model_index];
        const auto& p=scene.instances[d.instance_index];const auto& view=views[i];
        draws.push_back(Json::Object{{"flat_ordinal",i},{"model_index",d.model_index},{"model_id",m.spec.id},
            {"instance_index",d.instance_index},{"instance_id",p.id},
            {"source_asset_index",asset_indices.at(m.asset.get())},{"source_surface_index",d.source_surface_index},
            {"geometry_block",view.surface->block_index},{"logical_nif",m.spec.logical_nif},
            {"root_block",m.spec.root_block},{"source_nif",assets::source_json(m.asset->base.nif)},
            {"source_world",assets::matrix_json(view.surface->world)},{"effective_world",assets::matrix_json(view.world)}});
    }
    for(const auto& file:scene.required_files)required.push_back(assets::source_json(file));
    const auto& l=scene.limits;const auto& o=l.object_limits;
    return Json::Object{{"mode","reference-studio-ggx-v1"},{"authority","reference-not-game"},
        {"scene_scope","caller-preview-authored-lit-scene"},{"coordinate_authority","caller-defined-preview-space"},
        {"matrix_convention","row-major storage, column vectors; effective_world=instance.transform*source_surface.world; serialized root already included once"},
        {"model_count",scene.models.size()},{"instance_count",scene.instances.size()},{"draw_count",views.size()},
        {"source_asset_count",asset_indices.size()},{"unique_nif_count",nif_sources.size()},
        {"models",std::move(models)},{"instances",std::move(instances)},
        {"source_assets",std::move(source_assets)},{"draw_sources",std::move(draws)},
        {"required_file_count",scene.required_files.size()},{"required_files",std::move(required)},
        {"preview_bounds",Json::Object{{"min",assets::vector_json(b.min)},{"max",assets::vector_json(b.max)}}},
        {"provider_reads",scene.provider_reads},{"object_loads",scene.object_loads},
        {"unique_input_bytes",scene.unique_input_bytes},{"unique_geometry_bytes",scene.unique_geometry_bytes},
        {"limits",Json::Object{{"max_models",l.max_models},{"max_instances",l.max_instances},{"max_draws",l.max_draws},
            {"max_unique_input_bytes",l.max_unique_input_bytes},{"max_unique_geometry_bytes",l.max_unique_geometry_bytes},
            {"object_limits",Json::Object{{"max_surfaces",o.max_surfaces},{"max_input_bytes",o.max_input_bytes},
                {"max_geometry_bytes",o.max_geometry_bytes}}}}},
        {"cache_scope","one scene request and the same ResourceProvider object; no cross-request/provider cache"},
        {"geometry_storage","borrowed immutable source arrays; not GPU instancing or GPU geometry caching"},
        {"sampling_scope","finite reference environment integration; render settings carry the effective sample count (default S64)"},
        {"audit",Json::Object{{"engine_lighting_claim",false},{"game_shader_claim",false},{"complete_pbr_claim",false},
            {"game_world_placement",false},{"runtime_visibility",false},{"engine_lod_selection",false},
            {"xlms_lmsw_consumed",false},{"game_quality_claim",false},{"generic_scene_ir_complete",false}}}};
}
} // namespace bgs::scene
