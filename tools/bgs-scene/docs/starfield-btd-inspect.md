# Starfield fixed-scene BTDB raw LOD0 cell inspection

This optional, CPU-only leaf reads one explicitly selected cell from a frozen extraction. It does not discover an installed game or open a BA2, plugin, renderer, or game process. The height and surface commands are explicit, separate projections of the same admitted source.

Build with `-DBGS_SCENE_BUILD_STARFIELD_BTD=ON` and provide an installed zlib ≥1.2.9 with a compatible host runtime. With this and `BGS_SCENE_BUILD_FO4_CSG` both off (the defaults), CMake does not look for zlib. The existing `bgs-scene-terrain` entry for TES5/FO4 is unchanged.

Headers and import library must come from the same zlib install. A header-only match is rejected: the default search can see a `zlib.h` from a toolchain that ships no import library and then fail with `missing: ZLIB_LIBRARY`. Point CMake at one prefix, in any of these forms (a conda install keeps it under `Library`):

```powershell
cmake -S tools/bgs-scene -B <owned-build-dir> -G "Visual Studio 17 2022" -A x64 `
  -DBGS_SCENE_BUILD_STARFIELD_BTD=ON -DZLIB_ROOT="<zlib-prefix>"
# equivalent: -DBGS_SCENE_ZLIB_ROOT="<zlib-prefix>" or -DCMAKE_PREFIX_PATH="<zlib-prefix>"
```

Activating an environment that provides zlib (`CONDA_PREFIX`, `CONDA_PREFIX_1`, `VIRTUAL_ENV`) is used as a hint automatically, so its `<prefix>` and `<prefix>\Library` are tried before the default search; configure prints the `zlib <version> from <prefix>` line it settled on. If no complete zlib is found the configure step stops with the exact flags to pass. For a dynamically linked zlib, supply the matched DLL at runtime.

```powershell
bgs-scene-btd inspect-btd-cell --root ABSOLUTE_FROZEN_DATA --input terrain/FIXED_WORLD.btd --x 1 --y 0
```

The supported profile is fixed-world `BTDB` v6: four zero coordinate words and between 1 and 32 blocks of 128 samples on each axis. `inspect-btd-layout --root ABSOLUTE_FROZEN_DATA --input terrain/FILE.btd` returns sample shape, cell shape, centered cell origin (`-floor(cells/2)` per axis), and directory counts for LOD3–0. `--x` and `--y` are signed decimal file-convention cell indices, **not** world positions. Each LOD count is `ceil(cells_x / stride) × ceil(cells_y / stride)` for strides 8, 4, 2, 1. The directory must tile the compressed region through EOF without gaps, overlaps or empty ranges. Only the requested LOD0 cell is inflated, exactly 65,536 bytes, and its first 32,768 bytes are the height plane. Frozen files are mapped read-only instead of copied wholesale into a heap buffer; the source SHA-256 still covers the full file. The old 8 MiB cap is replaced by a maximum file extent derived from the supported grid, directory and table sizes.

Success is the `bgs-scene-starfield-btd-cell/v1` JSON envelope. `data.height_codes` contains exactly 16,384 unmodified unsigned values in file row order (+X within each row, +Y between rows). `cell_xy` gives the centered file convention, `file_cell_xy` gives the zero-based block indices; `location` locates the raw cell header range and selected compressed stream. The file and selected stream/height-plane SHA-256 values allow independent validation. `header_range` and `cell_header_range` are stored interval values, not a calibration. Unsupported version/layout, invalid index, or malformed directory/chunk yields exit 2 and `data:null`. No world Z or world placement, collision, overlay/terrain-shader blend, materials, runtime winner or adjacent-tile stitching is implied.

## Native lower-resolution heights

`inspect-btd-cell --root ABSOLUTE_FROZEN_DATA --input terrain/FILE.btd --x CELL_X --y CELL_Y --lod 1` returns the 128×128 raw height tile containing that cell. Accepted levels are 0 (the unchanged cell response), 1, 2 and 3. Parent responses use `bgs-scene-starfield-btd-height-tile/v1`: `sample_origin_xy` is relative to the first LOD0 sample in the file, not the centered cell origin, and `sample_stride` is 2, 4 or 8. The directory stores coarsest first, with a row-major tile grid at each level. The final parent may include padding; clip samples against the layout's `sample_shape` before constructing geometry. The same range, frame-size and zlib-consumption checks apply to parents as to LOD0.

## Raw second-plane inspection

```powershell
bgs-scene-btd inspect-btd-surface-cell --root ABSOLUTE_FROZEN_DATA --input terrain/FIXED_WORLD.btd --x 1 --y 0
```

With identical version, coordinate, directory and zlib admission, `bgs-scene-starfield-btd-surface-cell/v1` returns 16,384 unmodified `surface_codes` from byte offset 32,768 in the inflated frame, in the same order as the height plane. All 16 bits are retained. `quadrants` gives four original eight-byte `raw_bytes` rows (local SW, SE, NW, NE), each with file and local quadrant coordinates and absolute `source_offset`. The original table is a global 10×10 Y-major grid; the four rows are not a contiguous cell record. `ltex_form_ids` gives all unsigned 32-bit source IDs in the file's original order, without mapping them to winning records. The source, compressed-range location, and separate SHA-256 values of the u16le plane, four selected rows concatenated in output order, and u32le LTEX table support independent verification. No bytes are mapped to material slots, masked, normalized, or interpreted as shader blend weights. The height command's envelope, schema, data and default help output are unchanged.
