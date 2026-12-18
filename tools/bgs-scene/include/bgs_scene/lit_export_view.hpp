#pragma once
#include "bgs_scene/lit_scene.hpp"
#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <tuple>

namespace bgs::scene {
struct LitExportSurfaceRetention {
    SourceFile mesh_source;
    std::string logical_material;
    uint8_t mesh_slot{};
    uint32_t uv1_count{}, uv2_count{}, color_count{};
    std::shared_ptr<const LitVertexStreams> streams;
};
struct LitExportRetention {
    std::vector<LitExportSurfaceRetention> surfaces;
    uint64_t input_bytes{}, geometry_bytes{};
    // Nonempty only for explicit single-member export. Actual root roster order.
    std::vector<uint32_t> original_member_blocks;
    // Export-only degradations, not fatal Legacy LitAsset validation flags.
    std::vector<std::string> unsupported_features;
};
struct LitExportLoadPolicy {
    uint64_t max_working_set_estimate_bytes;
    uint64_t working_set_headroom_bytes;
    uint64_t manifest_reserve_bytes;
    uint64_t decode_scratch_reserve_bytes;
    uint64_t max_source_file_bytes;
    // Only package-only consumers may omit replay evidence. A caller that can
    // inspect LitAsset JSON must continue receiving the complete audit tree.
    bool package_only{};
    std::map<std::string,Fo4FaceGen> facegen; // by logical FaceGeom path, per export
    std::map<std::string,std::string> starfield_rigs; // logical part NIF -> RACE skeleton NIF
    std::map<std::string,std::map<std::string,Mat4>> starfield_idle; // race NIF -> local AF deltas
    bool oversize_model_lod{}; // isolated geometry-only retry, never enabled for ordinary batches
};
struct LitExportLoadStats {
    uint64_t max_object_input_bytes{}, max_object_geometry_bytes{};
    uint64_t max_source_file_bytes{}, working_set_estimate_peak_bytes{};
};
struct LitExportScene {
    LitScene scene;
    // Explicit material CDB receipt. Empty outside the starfield adapter domain,
    // where every surface's own NIF is its single material origin.
    SourceFile cdb_source;
    LitExportLoadStats stats;
    // True only for the starfield adapter, which is the one domain whose
    // materials live in a separate CDB instead of the surface NIF.
    bool explicit_cdb{true};
};
LitExportScene load_starfield_lit_scene_for_export(ResourceProvider&, const FileData& cdb,
    std::span<const LitModelSpec>, std::span<const LitInstanceSpec>,
    const LitSceneLimits&, const LitExportLoadPolicy&);
// Export-only selection, on one model and one explicit identity preview instance.
LitExportScene load_starfield_lit_member_scene_for_export(ResourceProvider&, const FileData& cdb,
    std::span<const LitModelSpec>, std::span<const LitInstanceSpec>,
    const LitSceneLimits&, const LitExportLoadPolicy&, uint32_t geometry_block);
// Non-starfield adapter domains (fallout4, skyrim-se-classic, skyrim-ng): the
// surface NIF carries both geometry and its embedded material, so there is no
// separate material source and no per-vertex shading frames yet. game must be
// one of the non-starfield adapter ids and becomes the LoadedAsset.game identity.
LitExportScene load_non_starfield_lit_scene_for_export(ResourceProvider&, std::string_view game,
    std::span<const LitModelSpec>, std::span<const LitInstanceSpec>,
    const LitSceneLimits&, const LitExportLoadPolicy&);
struct LitExportSurfaceView {
    const Surface* surface;
    const LitSurfaceInputs* inputs;
    const LitExportSurfaceRetention* retained;
};
struct LitExportAssetView {
    const LitAsset* asset;
    std::vector<LitExportSurfaceView> surfaces;
};
struct LitExportView {
    const LitExportScene* owner;
    std::vector<LitExportAssetView> assets;
    std::vector<uint32_t> model_asset_indices;
    std::vector<LitDrawView> draws;
};
// Borrowed pointers: keep owner AND its immutable assets alive and unmoved until
// consumption completes. Rebuild the view after moving/replacing the owner.
LitExportView make_lit_export_view(const LitExportScene&);

namespace detail {
// Request-local loader plumbing, not an alternate asset loader or public policy
// service. Inline arithmetic keeps legacy assembler-only targets self-contained.
inline uint64_t export_add(uint64_t a,uint64_t b) {
    if(b>std::numeric_limits<uint64_t>::max()-a)
        throw Error("resource_limit","Export byte addition overflow");
    return a+b;
}
inline uint64_t export_product(uint64_t a,uint64_t b) {
    if(b&&a>std::numeric_limits<uint64_t>::max()/b)
        throw Error("resource_limit","Export byte multiplication overflow");
    return a*b;
}
struct LitExportBudgetState {
    const LitExportLoadPolicy& policy;
    LitExportLoadStats& stats;
    uint64_t unique_input_bytes{}, committed_geometry_bytes{}, pending_geometry_bytes{};
    std::optional<uint32_t> member_block;
    // One parsed CDB and event index across all model loads of this request.
    std::shared_ptr<sfmat::Database> material_database;
    // Set only on the native Starfield export path. Admission before the
    // draw roster is fixed lets a bad surface be removed transactionally.
    uint64_t (*admit_surface)(const Surface&,const LitSurfaceInputs&,const LitExportSurfaceRetention&,bool){};
    // Same immutable CDB per export request. Only complete, qualified attributes
    // may share a projection; actual mesh counts are validated for each surface.
    using MaterialKey=std::tuple<std::string,bool,bool,bool>;
    std::map<MaterialKey,StarfieldLitMaterial> wire_materials;
    void observe() {
        auto n=export_add(unique_input_bytes,export_product(4,export_add(committed_geometry_bytes,pending_geometry_bytes)));
        n=export_add(n,export_product(2,stats.max_source_file_bytes));
        n=export_add(n,policy.decode_scratch_reserve_bytes);
        n=export_add(n,export_product(2,policy.manifest_reserve_bytes));
        n=export_add(n,policy.working_set_headroom_bytes);
        stats.working_set_estimate_peak_bytes=std::max(stats.working_set_estimate_peak_bytes,n);
        if(n>policy.max_working_set_estimate_bytes)
            throw Error("resource_limit","Export working set estimate exceeds budget",
                Json::Object{{"name","working_set_estimate_bytes"},{"limit",policy.max_working_set_estimate_bytes},
                    {"observed",n},{"requested",n}});
    }
    void source(const FileData& file) {
        if(file.source.size!=file.bytes.size())
            throw Error("malformed_input","Export source receipt size disagrees with actual bytes");
        if(file.bytes.size()>policy.max_source_file_bytes)
            throw Error("resource_limit","Export source file exceeds budget",
                Json::Object{{"name","source_file_bytes"},{"limit",policy.max_source_file_bytes},
                    {"observed",file.bytes.size()},{"requested",file.bytes.size()}});
        stats.max_source_file_bytes=std::max(stats.max_source_file_bytes,uint64_t(file.bytes.size()));
    }
    void pending(uint64_t bytes) {pending_geometry_bytes=bytes;observe();}
};
// Called by the parser's raw-section admission, not by a second wire reader.
// Keep this inline so the real-wire test can exercise exactly the assembler's
// count/budget policy without linking assembler/material/DDS doubles.
inline void admit_export_mesh_counts(const StarfieldSurfaceMeshCounts& actual,
    uint32_t expected_vertices,uint32_t expected_indices,const LitObjectLimits& limits,
    LitExportBudgetState& budget) {
    if(actual.vertex_count!=expected_vertices||actual.index_count!=expected_indices)
        throw Error("geometry_count_mismatch","NIF slot counts do not match raw external mesh counts",
            Json::Object{{"declared_vertices",expected_vertices},{"actual_vertices",actual.vertex_count},
                {"declared_indices",expected_indices},{"actual_indices",actual.index_count}});
    if(actual.uv1_count!=actual.vertex_count||
        (actual.uv2_count&&actual.uv2_count!=actual.vertex_count)||
        (actual.color_count&&actual.color_count!=actual.vertex_count))
        throw Error("invalid_lit_binding","Export requires complete raw source attribute counts before decode");
    if(actual.normal_count!=actual.vertex_count||actual.tangent_count!=actual.vertex_count)
        throw Error("unsupported_shading_frame","Export requires complete raw source frame counts before decode");
    auto bytes=export_add(export_product(actual.vertex_count,48),export_product(actual.index_count,4));
    bytes=export_add(bytes,export_product(actual.color_count,4));
    bytes=export_add(bytes,export_product(actual.uv2_count,8));
    if(bytes>limits.max_geometry_bytes)
        throw Error("resource_limit","Actual raw mesh payload exceeds object geometry budget before decode",
            Json::Object{{"limit",limits.max_geometry_bytes},{"observed",bytes},{"requested",bytes}});
    // pending already includes ALL current-object declarations and other shared
    // source surfaces. Never replace it with this one mesh and lose that charge.
    budget.pending(std::max(budget.pending_geometry_bytes,bytes));
}
using LitExportObjectLoader=LitAsset (*)(ResourceProvider&,std::string_view,const FileData*,
    uint32_t,const LitObjectLimits&,LitExportBudgetState&);
// The object loaders receive the caller's explicit CDB pointer: null outside the
// starfield domain, never a second material source for the other adapters.
LitAsset load_starfield_lit_object_for_export(ResourceProvider&,std::string_view,const FileData*,
    uint32_t,const LitObjectLimits&,LitExportBudgetState&);
LitAsset load_skyrim_se_classic_lit_object_for_export(ResourceProvider&,std::string_view,const FileData*,
    uint32_t,const LitObjectLimits&,LitExportBudgetState&);
LitAsset load_skyrim_ng_lit_object_for_export(ResourceProvider&,std::string_view,const FileData*,
    uint32_t,const LitObjectLimits&,LitExportBudgetState&);
// Fallout 4: the surface NIF is geometry plus a local BGSM material, with the
// per-surface frame/UV degradation recorded by the loader.
LitAsset load_fo4_lit_object_for_export(ResourceProvider&,std::string_view,const FileData*,
    uint32_t,const LitObjectLimits&,LitExportBudgetState&);
void validate_export_placed_asset(const LitAsset&,std::span<const LitInstanceSpec* const>);
void compute_lit_scene_preview_bounds(LitScene&);
LitScene load_starfield_lit_scene_impl(ResourceProvider&,const FileData*,
    std::span<const LitModelSpec>,std::span<const LitInstanceSpec>,const LitSceneLimits&,
    LitExportBudgetState*,LitExportObjectLoader);
// Shared export-load admission. Every reserves/limits member must be positive;
// the working-set formula itself lives in LitExportBudgetState::observe.
inline void validate_export_load_policy(const LitExportLoadPolicy& policy) {
    if(!policy.max_working_set_estimate_bytes||!policy.working_set_headroom_bytes||!policy.manifest_reserve_bytes||
        !policy.decode_scratch_reserve_bytes||!policy.max_source_file_bytes)
        throw Error("invalid_arguments","Export load policy reserves and limits must be positive");
}
// Distinct provider bytes of a receipt roster under the export identity rule:
// physical path, digest and size, never the logical alias.
inline uint64_t export_source_union_bytes(const std::vector<SourceFile>& files) {
    std::set<std::tuple<std::filesystem::path,std::string,uint64_t>> seen;
    uint64_t total{};
    for(const auto& f:files)
        if(seen.emplace(f.physical_path,f.sha256,f.size).second)total=export_add(total,f.size);
    return total;
}
} // namespace detail
} // namespace bgs::scene
