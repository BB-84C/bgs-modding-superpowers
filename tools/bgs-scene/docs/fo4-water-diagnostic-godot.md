# Opt-in Fallout 4 WATER geometry in Godot

`fo4_water_diagnostic_import.gd` consumes **bytes of one successful** `bgs-scene-terrain inspect-water --game fallout4 --root <frozen-root> --input <logical BTR>` response. This is distinct from the native decoder documentation and from the default `fo4_terrain_import.gd` `inspect-land` consumer. `import_land` never makes water geometry and its `ignored_water` contract is unchanged.

```gdscript
const WATER = preload("res://fo4_water_diagnostic_import.gd")
var result := WATER.import_water(stdout_bytes, "fallout4", external_offset, common_center, preview_scale)
```

- `ok:true, status:"complete"`: one new `ArrayMesh`, original triangle index order, no material or synthesized UV. `source` and `metadata` name the reported source and binding. `metadata.effect` and `metadata.opaque_fourth_halfword_u16` are raw facts; `material_semantics` is `unknown_not_interpreted`.
- `ok:true, status:"no_water_branch"`: `mesh:null`, `metadata:null`; source identity is still present. This describes absence of the branch in that asset, **not** absence of water in the game.
- `ok:false, status:"rejected"`: `mesh:null` and `{code,field,message}`. This includes native refusals, wrong command/schema, malformed `no_water_branch`, subindexed shape inputs without qualified native export, and budget/binding/array violations. No fallback mesh or old mesh is retained between calls.

## Flat segmented WATER

`bgs-scene-fo4-terrain-water-segmented/v1` is a separate successful `complete` schema. It returns the full `mesh` and `segments`, in the producer's 16-slot order. Each entry has `segment_index`, `start_index` (an element offset into the flat original index stream), `primitive_count` (triangles), and `mesh`. An empty slot has zero start/count and `mesh:null`; it has no draw. A nonempty slot uses its exact original index slice and source vertex basis, with no mesh material. Use **either** the full mesh **or** a selection of segment meshes, not both. The original table is kept as `metadata.segment_table`; its `raw_first_counter` is exposed without interpretation.

Admission checks the flat slot count, ordinal, parent `-1`, no subsegments, and strictly contiguous, nonoverlapping complete coverage by the nonempty slices. Malformed tables fail atomically and return no mesh or segments. Ordinary `bgs-scene-fo4-terrain-water/v1` success still returns its original result shape; `no_water_branch` remains a whole-source status, not a synonym for an empty slot. Nonempty geometry that loses the depth test is a third case: it can have no visible pixels despite an existing mesh.

The caller owns file and SHA binding, positive explicit placement, mesh registration, choice of diagnostic shader, and lifetime. The module checks the BS130 frozen-root wire with strict UTF-8/JSON admission, bounded size, source logical path and digest syntax, distinct block selectors, an ordered three-link chain and its composition, actual bounded counts/raw u16 and int indices, and the 104-byte opaque effect extent/hex encoding. It does not infer a water height, resample source geometry, derive WORLD coordinates from names, interpret the effect bytes or implement a Bethesda water shader. Coordinates are `source matrix × point`, then external tile offset once, shared native center, and `(X,Z,-Y) × positive scale`.

`tests/godot/test_fo4_water_diagnostic_import.gd` is a bounded device-free positive/negative suite intended for a staged temporary project containing the module and its two preload dependencies. An actual-source test should additionally use independent pinned `inspect-water` stdout for both complete and no-branch samples and inspect real surface-array hashes. A diagnostic caller may show the water mesh with a caller-defined opaque material and normal depth; that does not establish real reflections, refraction, transparency, water visibility or physics.
