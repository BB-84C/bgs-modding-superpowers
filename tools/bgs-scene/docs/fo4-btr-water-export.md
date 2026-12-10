# Fallout 4 BTR: explicit WATER export

```text
bgs-scene-terrain inspect-water --game fallout4 --root <absolute frozen Data> --input <meshes/terrain/...btr>
```

This is an opt-in CPU projection of qualified ordinary BS130 `BSTriShape` or flat segmented `BSSubIndexTriShape` under an authored `WATER` node, not a new default path. It retains the full strict land and WATER graph validation described in [ordinary WATER exclusion](fo4-btr-ordinary-water.md). The old `inspect-land` continues to return only land arrays and ignored-water metadata. No texture, plugin, or graphics device is opened.

The JSON envelope is `{command:"inspect-water",ok,data,error}`. A successful `data` has `schema:"bgs-scene-fo4-terrain-water/v1"`, `game:"fallout4"`, `bs_version:130`, `source`, `provider_scope`, `status`, and `water`:

- `status:"complete"`: `water` contains `root_block`, `water_root_block`, `shape_block`, `effect_block`, `ancestry` (three `{block_index,local_matrix_row_major}` entries), `source_world_matrix_row_major`, `positions`, `indices`, `opaque_fourth_halfword_u16`, `vertex_count`, `triangle_count`, and `effect:{source_offset,bytes,raw_hex}`. Source block IDs are checked references, not assumed constants. Positions widen half floats without changing values or order; indices preserve the original flat u16 sequence. The fourth word remains an unsigned bit pattern, including NaN-shaped bits; the effect contains the actual full block bytes for provenance, not a usable shader or material.
- `status:"no_water_branch"`: the strict file has no authored WATER branch; `water:null`. This is success, not a failure, and does not prove runtime absence.
- A qualified segmented `BSSubIndexTriShape` instead returns `schema:"bgs-scene-fo4-terrain-water-segmented/v1"`, `status:"complete"`, the same geometry fields, and `water.segment_table`. It reports `raw_first_counter` verbatim without interpreting it and gives `segment_count`, `total_segments`, and `entries` in source order. Each row has `segment_index`, `start_index` (flat u16 index element), `primitive_count` (triangles), `parent_array_index`, and `subsegment_count`. This version accepts exactly 16 flat slots in the 268-byte tail, each parent −1 and subsegment count zero. Nonempty slices must cover every original index exactly once in order; empty slots use start zero and create no geometry. No positions are synthesized from segment ordinal or file name. Ordinary and no-branch v1 outputs are unchanged.
- Unsupported types or segment layouts, malformed streams, or wrong games are `ok:false`, `data:null`, exit 2; they are not reported absent. Bad land also refuses the water projection; there is no partial export. In default `inspect-land`, segmented water retains the same ignored-water metadata and original validation path.

All matrices are row-major on column vectors. The composed matrix is the checked `chunk × WATER parent × shape` chain, not the land matrix. Apply a caller-validated external archive-grid offset once, separately from that matrix; no offset is embedded in these arrays and no `WRLD/CELL`, `WATR` record, water level, UV, hydrology or engine appearance is inferred.
