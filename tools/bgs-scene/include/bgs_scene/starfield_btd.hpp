#pragma once

#include "bgs_scene/core.hpp"

namespace bgs::scene {
inline constexpr uint64_t starfield_btd_file_cap = 8 * 1024 * 1024;
// A single raw LOD0 cell from the supported centered BTDB v6 5x5 profile.
// The result contains no world placement or world-height conversion.
Json inspect_starfield_btd_cell(ResourceProvider&, std::string_view logical_btd, int32_t x, int32_t y);
// Raw second plane and quadrant rows; no shader, slot selection or weight interpretation.
Json inspect_starfield_btd_surface_cell(ResourceProvider&, std::string_view logical_btd, int32_t x, int32_t y);
}
