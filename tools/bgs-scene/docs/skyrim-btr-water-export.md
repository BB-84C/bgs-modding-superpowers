# Skyrim SE BS100 BTR water geometry

```text
bgs-scene-terrain inspect-water --game skyrim-se-classic|skyrim-ng --root ABS_FROZEN_DATA --input meshes/terrain/.../TILE.btr
```

The command returns the `bgs-scene-skyrim-terrain-water/v1` CPU-only JSON envelope. A validated BTR with no WATER branch returns `status: "no_water_branch", water: null`. A supported branch returns `status: "complete"` with object-space `positions`, flat original-order `indices`, counts, and ancestry blocks/matrices. The `source_world_matrix_row_major` is `chunk × WATER × shape` for column vectors. A rendering caller may add its separately verified archive-grid offset **once**, after applying this matrix. There is no plugin or runtime world-placement claim.

Admission is restricted to the checked BS100 terrain root and bound tree, position-only descriptor `0x0000100000000004`, finite XYZ, legal `u16` indices, no skin/shader/alpha, known AV dependencies and exact payload extent with an empty particle tail. The extra vertex word is skipped, not interpreted. A branch with one ordinary `BSTriShape` retains the original wire format shown above.

A branch of one to three distinct, unnamed `BSSubIndexTriShape` children instead returns `bgs-scene-skyrim-terrain-water-segmented/v1`, `status: "complete"`, and `water.shapes` in original child order. Every shape carries the same geometry and transform fields, plus exactly 16 ordered `segments` (`segment_index`, `flags`, `start_index`, `triangle_count`). BS100 stores these as packed nine-byte rows, not the FO4 layout. Each row must have zero flags and zero start; exactly one row per shape covers all of its triangles and the others are empty. No mixed ordinary/segmented children, additional segment data, CELL bindings or nonzero starts are inferred.

The shared reader also validates land and full block closure before a result can be published. Unsupported or malformed branches fail as a whole; they are never reported as absent and no earlier shape is published if a later child fails. This is not a general water-shader loader, object LOD reader, opacity/visibility result, or substitute for the original renderer.

Default `inspect-land` stays classify-only for Skyrim water. Fallout 4 retains its separate [BS130 schema](fo4-btr-water-export.md) and established behavior.

## Explicit Godot geometry import

Call [`skyrim_water_diagnostic_import.gd`](../godot/skyrim_water_diagnostic_import.gd) explicitly with the successful `inspect-water` stdout bytes, the expected edition, a verified native tile offset, the preview center in native coordinates, and a positive number of Godot units per native unit. Use the same placement inputs as `import_land`. The importer applies the producer's composed matrix, adds the caller's offset once, subtracts the preview center, and maps `(x,y,z)` to `(x,z,-y)`. It does not derive placement from the path, read files, or attach materials or scene nodes.

```gdscript
const Water = preload("res://skyrim_water_diagnostic_import.gd")
var water := Water.import_water(stdout_bytes, game, tile_offset, center, scale)
if not water.ok:
    # Reject the entire packet; no meshes are returned.
    return water.error
for shape in water.shapes:
    # Each mesh is one source shape in original triangle and child order.
    # Add a diagnostic material or scene node only if the caller requests it.
    consume_shape(shape.id, shape.mesh)
```

- `complete`: one ordinary shape, or the original 1–3 segmented shapes. The stable source identity is the tuple `(edition, logical BTR key, source SHA-256, shape block index)`, serialized as JSON under `id`. Block indices are local to the asset, and segment ordinals are not FormIDs or CELL identifiers. If the same source is instantiated twice, the caller supplies a separate scene-instance identity.
- `no_water_branch`: successful with `shapes: []`; no mesh is allocated. Ordinary shapes have `segments: []` and `active_segment: null`. Segmented shapes retain their 16 source rows, adding `draw: false` for each empty row. There are no per-row meshes or drawables; the one nonempty row already spans the full shape.
- `rejected`: malformed, unsupported, or mismatched packets surface an error code and field and an empty shape list. The importer validates all shapes and ancestry before creating meshes; a late bad shape cannot publish a valid prefix. The producer remains responsible for BTR-level parsing and source-file validation.

This entry point is not routed through the default scene worker or terrain preview. It does not implement the original water material, transparent rendering, effects, or game LOD behavior. The [headless contract test](../tests/godot/test_skyrim_water_diagnostic_import.gd) accepts four real `inspect-water` stdout files, in this order: Classic `Tamriel.4.0.0.btr`, Classic `Tamriel.4.0.4.btr`, NG ordinary `Tamriel.8.0.0.btr`, NG `Tamriel.4.4.0.btr` (no branch). Run it with Godot `--headless`, using an owned test project containing the importer, its two dependencies, and the test script. It also creates malformed packets in memory to check whole-packet rejection.

## Pairing land and water for one tile

A caller that requires both roles can explicitly use [`skyrim_terrain_tile_import.gd`](../godot/skyrim_terrain_tile_import.gd):

```gdscript
const Tile = preload("res://skyrim_terrain_tile_import.gd")
var tile := Tile.import_tile(land_stdout, water_stdout, edition, tile_offset, center, scale)
if not tile.ok:
    return tile.error
# tile.land is the checked land import; tile.water_shapes preserves the checked shape order.
```

Pass both successful native envelopes from the **same BTR**, including an explicit successful `no_water_branch` packet for a dry tile. The existing importers check both editions and apply the same placement arguments. The pair checks that logical BTR key, SHA-256 and byte length agree. It also compares the land import's validated `ignored_water` receipt with the water branch root and ordered shape block roster. This cross-check does not infer segment IDs from land or authenticate the original BTR itself; provenance and immutable asset selection remain the caller's responsibility. A physical filename is not a source identity: the same frozen bytes may be staged in different directories.

A successful result has `edition`, a shared `source` identity, `land`, a `water_shapes` array and `error: null`. The status is `complete` (ordinary or segmented) or `no_water_branch` (land-only). Empty water bytes are an error, not the dry status. On any error the result has `status: "rejected"`, `land: null` and `water_shapes: []`; meshes built privately by one underlying importer are never returned on a rejected pair. The product [paired headless test](../tests/godot/test_skyrim_terrain_tile_import.gd) takes five real `(land_stdout, water_stdout)` pairs: Classic and NG versions of the same segmented `Tamriel.4.0.0.btr`, NG dry `Tamriel.4.4.0.btr`, and two different NG ordinary tiles. It also tests corrupt and mismatched inputs in memory.

This module is intentionally single-tile only. It does not reserve budget, read assets, add scene nodes, choose LODs, or change the default worker's visibility behavior. Callers that need group-level atomicity must keep each pair private until their own full group is committed.
