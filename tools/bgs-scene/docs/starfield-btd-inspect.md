# Starfield fixed-scene BTDB raw LOD0 cell inspection

This optional, CPU-only leaf reads one explicitly selected cell from a frozen extraction. It does not discover an installed game or open a BA2, plugin, renderer, or game process. The height and surface commands are explicit, separate projections of the same admitted source.

Build with `-DBGS_SCENE_BUILD_STARFIELD_BTD=ON` and provide an installed zlib ≥1.2.9 with a compatible host runtime. With this and `BGS_SCENE_BUILD_FO4_CSG` both off (the defaults), CMake does not look for zlib. The existing `bgs-scene-terrain` entry for TES5/FO4 is unchanged.

```powershell
bgs-scene-btd inspect-btd-cell --root ABSOLUTE_FROZEN_DATA --input terrain/FIXED_WORLD.btd --x 1 --y 0
```

The supported profile is `BTDB` v6, 640×640 samples (5×5 128×128 blocks) and four zero header coordinate words. `--x` and `--y` are signed decimal file-convention cell indices from −2 to +2 inclusive, **not** runtime world positions. The entire bounded 39-entry compressed directory (LOD3, LOD2, LOD1, LOD0) must tile the compressed region through EOF without gaps, overlaps, or zero-length ranges. The selected LOD0 stream must consume its full directory range and decode to exactly 65,536 bytes. Only its first 32,768 bytes are interpreted as height words; other streams and auxiliary payloads are not decompressed or certified. The frozen-file cap is 8 MiB.

Success is the `bgs-scene-starfield-btd-cell/v1` JSON envelope. `data.height_codes` contains exactly 16,384 unmodified unsigned values in file row order (+X within each row, +Y between rows). `cell_xy` gives the centered file convention, `file_cell_xy` gives the zero-based block indices; `location` locates the raw cell header range and selected compressed stream. The file and selected stream/height-plane SHA-256 values allow independent validation. `header_range` and `cell_header_range` are stored interval values, not a calibration. Unsupported version/layout, invalid index, or malformed directory/chunk yields exit 2 and `data:null`. No world Z or world placement, collision, overlay/terrain-shader blend, materials, runtime winner or adjacent-tile stitching is implied.

## Raw second-plane inspection

```powershell
bgs-scene-btd inspect-btd-surface-cell --root ABSOLUTE_FROZEN_DATA --input terrain/FIXED_WORLD.btd --x 1 --y 0
```

With identical version, coordinate, directory and zlib admission, `bgs-scene-starfield-btd-surface-cell/v1` returns 16,384 unmodified `surface_codes` from byte offset 32,768 in the inflated frame, in the same order as the height plane. All 16 bits are retained. `quadrants` gives four original eight-byte `raw_bytes` rows (local SW, SE, NW, NE), each with file and local quadrant coordinates and absolute `source_offset`. The original table is a global 10×10 Y-major grid; the four rows are not a contiguous cell record. `ltex_form_ids` gives all unsigned 32-bit source IDs in the file's original order, without mapping them to winning records. The source, compressed-range location, and separate SHA-256 values of the u16le plane, four selected rows concatenated in output order, and u32le LTEX table support independent verification. No bytes are mapped to material slots, masked, normalized, or interpreted as shader blend weights. The height command's envelope, schema, data and default help output are unchanged.
