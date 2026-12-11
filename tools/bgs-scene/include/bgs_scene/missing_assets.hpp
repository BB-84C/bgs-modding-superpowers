#pragma once
#include "bgs_scene/lit_scene.hpp"
#include <functional>

namespace bgs::scene {
struct MissingAssetReport {
    bool complete{};
    Json data;
};
// Discovery only. Never qualify/export meshes or read texture payloads. The
// caller supplies a frozen-root presence probe, and reports unsupported inputs
// separately from missing files that an archive resolver can actually fetch.
MissingAssetReport collect_starfield_missing_assets(ResourceProvider&, const FileData* cdb,
    std::span<const LitModelSpec>, const LitObjectLimits&, std::optional<uint32_t> member,
    const std::function<bool(std::string_view)>& contains, std::string_view missing_cdb = {});
MissingAssetReport collect_classic_missing_assets(ResourceProvider&,std::string_view game,
    std::span<const LitModelSpec>,const LitObjectLimits&,
    const std::function<bool(std::string_view)>& contains);
} // namespace bgs::scene
