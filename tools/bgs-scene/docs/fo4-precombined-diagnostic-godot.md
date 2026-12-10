# Opt-in archived Fallout 4 precombined diagnostics in Godot

This Godot-only consumer takes bytes of successful, explicit `bgs-scene-csg inspect-precombined --nif <frozen NIF> --input <CSG>` stdout envelopes. It has no file accessor, game discovery, VFS selection, texture or shader behavior. It does not change default land, water or object ingestion.

```gdscript
const Diagnostic = preload("res://fo4_precombined_diagnostic_import.gd")
var r := Diagnostic.import_precombined(stdout_packets, "fallout4", native_center, scale, exact_psg_offset)
# Check r.ok, choose one r.bands[n]; when mesh != null, share it among r.instances.
# Node transforms are already composed. Set them once, with no extra owner translation.
```

## Identity and lifetime

The legacy single-offset call accepts at most four 2 MiB strict JSON packets. It validates the explicit BS130 archival envelope, bounded NIF identity, distinct source rows and packet-local geometry IDs, geometry ranges/streams, three ordered band slots, and finite source placement. A call only pools one CSG identity: exact explicitly supplied CSG path, byte length, filename hash recomputed from the name, and native directory SHA-256 must match. This is not whole-file authentication or automatic provider identity. For the same PSG offset the range hash, original numeric XYZ/index streams, descriptor, byte length and all band slices must agree; conflicting or overlapping windows refuse. The caller must pin the actual packet bytes and choose a known frozen source. Different provider paths are not guessed equivalent.

`bands[0..2]` gives each original slot. At nonzero count it exposes one materialless `ArrayMesh` using the original local vertex stream and just that band's indices. A declared empty band has `mesh:null` and contributes no draw. Do not overlay bands, infer distance switch rules, or substitute a nonempty band for an empty one. `instances` lists independently typed source uses with `source_nif`, shape/extra/source-offset selectors and a composed `Transform3D`. Placement is the verified producer matrix `R*(s*p)+T`, then the caller's shared center, `(X,Z,-Y)` axis conversion and shared preview scale. No REFR binding, second archive displacement, or inferred terrain grounding is performed.

Failure returns `ok:false`, a code and empty `bands` / `instances`, not a partial old result. No process-wide cache or nodes are kept by this API; callers retain their own scene state and must not bind results on refusal. Success shares a band only within that batch. The single locator request does not place other admitted geometry; `stats` retains the reported/unique geometry and reported/selected use denominators.

## Whole-batch single-band selection

Use `import_precombined_band_batch(stdout_packets, "fallout4", native_center, scale, band, limits)` for an atomically checked group. The caller supplies exactly one band (0–2) for all windows. The legacy API and its four-packet limit are unchanged. The whole-batch route shares the same admission and conflict checks, and validates the entire group before returning resources; do not split batches to evade conflicts or limits.

`windows` is sorted by numeric PSG offset and contains one entry per unique window. Each entry has the offset, native range hash, band, original index start, triangle count, and at most one materialless mesh. `instances` stays in caller packet order and native row order, with every source transform, `psg_offset`, and `draw` flag. Empty windows return `mesh:null`, preserve the selected empty slot and its uses, and never draw another band instead. Failure returns `ok:false`, a code, and empty `windows` / `instances` without a partial result or cache.

The whole-group packet count defaults to 12. `limits.packet_count` may explicitly select an integer from 1 through 22 (a bound for the validated 22-key DB41 fixture, not a world or provider limit). The legacy single-offset route still accepts at most four packets and has no such override. The whole-group byte and geometry ceilings remain 2 MiB per packet, 8 MiB total packet bytes, 128 reported geometry rows, 65,536 unique vertices, 131,072 unique triangles across source bands, 512 source uses, and 500,000 selected triangles weighted by draw usage. Packet count and bytes are checked before decoding or allocating meshes. For all other limits the optional dictionary may only lower `packet_bytes`, `reported_geometries`, `vertices`, `triangles`, `instances`, or `draw_triangles`; missing keys retain their ceilings, and unknown/increased resource limits are rejected. These are input/materialization limits, not measured memory or frame-rate guarantees. `stats` reports the before/after dedup, empty, and drawable counts.

## Ordinary `BSTriShape` is not a selection band

The qualified external layouts are descriptor `0003b00005430206` (24 bytes, `vertex_stride_bytes` omitted) and `0001b00000430205` (explicit `vertex_stride_bytes:20`). The raw range extent must match vertices times stride plus original triangle indices. A producer use with the exact additive `shape_kind:"BSTriShape"` may reference only `[N,0,0]` with raw starts `[0,0,0]`. Other explicit shape-kind tags, inconsistent stride declarations or contradictory slot data refuse the whole batch. Absence of the tag retains the legacy LOD-shape meaning.

The optional final `include_ordinary=true` argument to `import_precombined_band_batch` enables each admitted ordinary use once, independently of the caller's selected LOD band. Legacy single-offset and default whole-band calls never draw ordinary uses, even with band 0. For a window with ordinary uses, `window.ordinary` describes the qualified source slot 0 and contains a mesh only when explicitly included. `window.mesh` remains the separate selected LOD resource; it is null for an ordinary-only window. If both uses select the same proved range at slot 0, the existing mesh is reused; distinct range, stride, layout, streams, or slot-boundary claims are refused, not silently conflated. The draw-triangle budget still includes every drawn use, without raising any ceiling. Slots are stored provenance, not game LOD policy; ordinary geometry is neither copied into three bands nor used to fill empty LOD bands.

`tests/godot/test_fo4_precombined_diagnostic_import.gd` exercises a staged device-free project with the module and the two existing preload dependencies. Production-shaped evidence additionally uses actual native stdout for two different NIFs from the same explicitly pinned CSG and reads back the underlying mesh arrays and node transforms. Diagnostics are not original materials, gameplay visibility, absolute positions or complete rendered cells.
