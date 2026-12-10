# Fallout 4 exterior LOD rings (`lod_ring_layer.gd`)

Parameterised layer assembly for the Godot scene worker: near LAND cells → LOD4 ring →
LOD16 far field, with every layer cut by the finer layer's footprint so two levels never
draw the same ground.

```text
LodRingLayer.add_ring(parent, tiles, footprint, textures, use_normals)   # LOD4 ring meshes
LodRingLayer.add_near(parent, cells, textures, tiling_bu)               # near LAND block
LodRingLayer.hide_overlapping_tiles(mesh_parent, footprint)             # LOD16 inside the ring
LodRingLayer.cut_ring_mesh(tile, footprint) / mesh_from(vertices, indices, uvs)
```

Inputs are plain dictionaries from the frozen fixtures (`bgs-scene-lod4-tiles/v1`,
`bgs-scene-near-3x3/v1`, or the layer data the xEdit `terrain.land_layers` command returns);
the caller owns file reads, DDS decoding and the camera. The module never opens assets and
never guesses world placement.

## Layer policy

1. **LOD16 vs LOD4**: any LOD16 tile whose world AABB intersects the LOD4 footprint is hidden
   (`hide_overlapping_tiles`). The two levels are the same ground at different resolutions, so
   hiding is cleaner than a shader discard: a discard leaves the other level visible through
   the cut border.
2. **LOD4 vs near**: a ring triangle is dropped when **any** of its three vertices lies inside
   the near footprint (`cut_ring_mesh`). A centroid test keeps straddling triangles, which then
   poke through the finer surface. The ring grid step is 384 BU, so the near block has to cover
   the resulting border itself.
3. **Near block**: near LAND surfaces are drawn with `depth_test_disabled` and
   `render_priority = NEAR_ON_TOP_PRIORITY`, so inside its footprint the near geometry always
   wins; the ring underneath provides continuous ground right up to the border (no gap, no
   interpenetration). This is painter's order over a cut, not a substitute for it.
4. **Shading**: ring tiles are `unshaded` and apply their own lambert term with the authored
   `_msn` normal page (`ambient 0.55`, sun direction as a uniform). Tile meshes carry no vertex
   normals, so letting the engine light them turns the ground dark red/green.
5. **Near layers**: each LAND quadrant gets its own base page, tiled by world XZ
   (`tiling_bu`, default 1024). VTXT alpha weights are not applied yet — wire the layer
   sampler in the same material when the weight fixtures land.

## Evidence

`add_ring` returns `{name, triangles_in, triangles_drawn, normal}` per tile; the caller writes
it next to the frame receipt. A ring tile that loses triangles is the proof the footprint cut
ran — e.g. `4.4.4` goes 2056 → (dropped near the 3×3 block) while tiles outside the footprint
keep every triangle.

## Limits

World-axis tangent frame for the normal map, no VTXT blending, no shadow/AO, and LOD selection
is footprint-based rather than distance-based. All are recorded as follow-ups in the track
file.
