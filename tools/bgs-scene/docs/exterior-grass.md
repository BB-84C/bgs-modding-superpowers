# Authored grass in finite exterior views

For a native Fallout 4 or Skyrim SE exterior, add `grass: true` to `scene_view` or finite `scene_start` with `session`, `worldspace`, and `grid`. The option is off by default. It is not supported for Starfield, streaming, the whole-map overview, or custom rings.

The builder discovers `terrainGrassMetadata` and requests `terrain.land_layers {includeGrass:true}`. This is available with xEdit daemon contract 0.41 or newer. Each LAND layer's canonical LTEX key selects the authored GRAS list. A null/missing source is not treated as a grass species. Receipts distinguish unavailable daemon metadata, empty authored selections, and drawn or missing model IDs.

The preview samples only the central near 3×3 cells at most. Each cell uses a stable worldspace + grid seed, LAND's actual triangle elevations and VTXT layer weights, and the GRAS model, density, slope limits, water rule, jitter, scale, color and slope-fit metadata. `Height Range` is scale variation, not altitude. This is a deterministic preview, not the game's placement algorithm: the exact density curve, wave motion, vertex-lighting rule and engine collision/road exclusions are not simulated.

The native builder exports each needed NIF once. The Godot renderer reuses its surface materials and submits batched `MultiMesh` draws rather than one node per clump. Budgets are 12,000 planned clumps, 48 GRAS IDs and 500,000 submitted grass triangles. An empty selection mounts no nodes and does not affect camera selection. Source records and asset archives remain read-only.
