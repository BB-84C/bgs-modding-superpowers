#pragma once

#include "bgs_scene/core.hpp"

namespace bgs::scene {
inline constexpr uint32_t starfield_btd_max_axis_cells = 32;
// File extent derived from maximum table sizes and a zlib frame per directory entry.
inline constexpr uint64_t starfield_btd_max_file_extent = 44 + 4 * 2048 + 296 * 1024 +
    (16 + 64 + 256 + 1024) * (8 + 65536 + 128);

// Native world frame of the supported centered BTDB v6 5x5 profile.
//
// Established 2026-12-09 against WRLD 0x0017910E (Eleos) by fitting the finished-product
// lattice to the 6,458 placed references of that worldspace.  One exterior cell is 100
// native units and carries 128 height quads, so a sample step is 100/128; the signed file
// cell label equals the native CELL grid; and the BTDB header interval is the native world
// Z interval (world Z = lo + (hi - lo) * code / 65535).  No further scale or offset exists:
// r2 = 0.9352 for that frame against <= 0.008 for mirrored / transposed / cell-shifted
// alternatives, and one object family of 13 instances spread over 175 units keeps the same
// residual to 0.0023.  See scene-renderer/tracks/starfield-world.md for the evidence chain.
inline constexpr double starfield_btd_cell_units = 100.0;
inline constexpr int32_t starfield_btd_quads_per_cell = 128;
inline constexpr int32_t starfield_btd_file_cell_origin = -2;
inline constexpr int32_t starfield_btd_local_last_sample = 128;
inline constexpr uint32_t starfield_btd_height_code_span = 65535;

double starfield_btd_sample_step();
// Signed file cell label (-2..2, the same value the cell payload calls cell_xy) and a
// local sample index (0..128) inside that cell.
double starfield_btd_sample_world_x(int32_t file_cell_x, int32_t local_u);
double starfield_btd_sample_world_y(int32_t file_cell_y, int32_t local_v);
double starfield_btd_height_world_z(double header_lo, double header_hi, uint16_t code);
// The frame as data, so a consumer never has to re-derive the constants.
Json starfield_btd_world_frame();

Json inspect_starfield_btd_layout(ResourceProvider&, std::string_view logical_btd);
// Return the raw 128x128 parent tile containing a centered cell (not tile) coordinate.
Json inspect_starfield_btd_height_lod(ResourceProvider&, std::string_view logical_btd, int32_t x, int32_t y, int32_t lod);

// A single raw LOD0 cell from the supported centered BTDB v6 5x5 profile.
// The result carries the raw codes plus the native world frame of that cell; it contains
// no placement, collision, material or blending.
Json inspect_starfield_btd_cell(ResourceProvider&, std::string_view logical_btd, int32_t x, int32_t y);
// Raw second plane and quadrant rows; no shader, slot selection or weight interpretation.
Json inspect_starfield_btd_surface_cell(ResourceProvider&, std::string_view logical_btd, int32_t x, int32_t y);
}
