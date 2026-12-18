#pragma once
#include "bgs_scene/lit_scene.hpp"
#include <functional>
#include <map>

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
    const std::function<bool(std::string_view)>& contains, std::string_view missing_cdb = {},
    const std::map<std::string,std::string>& starfield_rigs = {});
MissingAssetReport collect_classic_missing_assets(ResourceProvider&,std::string_view game,
    std::span<const LitModelSpec>,const LitObjectLimits&,
    const std::function<bool(std::string_view)>& contains,
    const std::map<std::string,Fo4FaceGen>& actors = {});
} // namespace bgs::scene
