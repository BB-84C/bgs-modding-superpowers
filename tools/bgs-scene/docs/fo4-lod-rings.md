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
5. **Near layers**: each LAND quadrant keeps its own BTXT base and up to eight ATXT pages in
   `terrain.land_layers` order, tiled by world XZ (`tiling_bu`, default 1024). Two linear 17×17
   RGBAF images carry VTXT slots 0–3 and 4–7. UV2 addresses texel centers at the vertices, then
   the triangles interpolate the weights, including position 288. The base receives the
   remaining weight after accounting for all eight slots. The legacy cross-quadrant BTXT
   ramp is off by default; set `terrain.blend_quadrant_bases: true` in an exterior job to
   opt in. The exterior receipt reports the selected value. Material draws remain separate,
   but coincident vertices within a LAND cell share one area-weighted geometric normal from
   the faces in all incident quadrants. If a Fallout 4 quadrant has no authored BTXT, use
   the resolved `LandscapeCommonWealthDefault01` material rather than borrowing another
   quadrant's authored BTXT. All four draws use the same resolved normal map only when they
   agree on its identity; otherwise the cell uses its shared geometric normals. The receipt
   reports `normal_mapped_cells` separately from normal pages loaded.

## Evidence

`add_ring` returns `{name, triangles_in, triangles_drawn, normal}` per tile; the caller writes
it next to the frame receipt. A ring tile that loses triangles is the proof the footprint cut
ran — e.g. `4.4.4` goes 2056 → (dropped near the 3×3 block) while tiles outside the footprint
keep every triangle.

## Limits

Near geometry uses directional shadows; the ring applies its own light term. Near material
normals still use a world-axis tangent frame, and LOD selection is footprint-based rather
than distance-based.


## Inputs: 	errain.land_layers JSON and the height convention


ear_cells_from_land_layers(doc, ltex_pages) accepts the document produced by
	errain.land_layers (WRLD + grid range, one entry per cell) and returns the near-cell
dictionary dd_near() consumes. Caller-supplied ltex_pages maps LTEX formId to the diffuse
page name it already resolved.

**VHGT height convention (verified 2026-12-10, mean |d| 14 BU on 81 interior samples against
the LOD4 tiles):**

`	ext
base = offset * 8
row_start = 0
for r in 0..32:
    row_start += g[r][0]          # cross-row base
    acc = row_start
    for c in 0..32:
        if c > 0: acc += g[r][c]
        h[r][c] = base + acc * 8
`

Rows are Y (south to north), columns are X (west to east). Do not swap or reverse them; other
variants measured 50-85 BU off. VTXT alpha is sparse per quadrant in a 17x17 grid
(position = 17*row + col within the quadrant); a quadrant vertex maps 1:1 to one sample.

## Assembly

`	ext
cells   = LodRingLayer.near_cells_from_land_layers(land_layers_doc, ltex_pages)
heights = {key: cell.heights for key, cell in cells}     # border stitch input
LodRingLayer.add_near(parent, cells, textures)                       # near block
LodRingLayer.add_ring(parent, tiles, footprint, textures, heights)   # LOD4 ring
LodRingLayer.cut_mesh_outside(lod16_tile_mesh, ring_rect)            # LOD16 tile
LodRingLayer.sample_near_height(x, z, heights)                       # bilinear helper
`

cut_mesh_outside must be used instead of hiding the overlapping LOD16 tile: hiding deletes
ground that is still visible outside the ring and leaves background showing in the frame.

## Smoke test

smoke_lod_ring_layer.gd (artifacts) exercises VHGT decode, land-layer surface construction
(including a quadrant without an authored base), exact ring cut (no kept vertex inside the
footprint), LOD16 tile cut and border stitching. Run it with a project containing this module:

`	ext
godot --headless --path <project> --check-only --script res://lod_ring_layer.gd
godot --headless --path <project> --script res://smoke_lod_ring_layer.gd   -> SMOKE OK
`

## FO4 exterior frame through the product job (2026-12-10)

`godot/exterior_view.gd` + `bgs_scene_worker.py exterior-view` render a near-LAND block plus a
scene package of placed objects. Fallout 4 needs no script change: the job is game-agnostic,
and the FO4 inputs are

| pin | content |
|---|---|
| `land` | `terrain.land_layers` document for `Fallout4.esm:0000003C` (Commonwealth) with `gridMin`/`gridMax` and `includeHeight:true`; contract 0.31 returns `height.rows` (33x33 signed bytes) + `offset`, which `LodRingLayer.near_cells_from_land_layers` consumes directly |
| `package` | the `export-scene-package --game fallout4` result: `scene.json` plus its geometry/texture streams |
| `terrain_page` | one ground DDS pinned for every LAND layer (see the degradation list) |

`poses[].camera` is y-up Godot space `(x, height, -y)`, the same frame the terrain module draws
in, while the object tree gets one `-PI/2` X rotation from the package's z-up contract.

Degradations this frame records (both are visible in the receipt):

1. **Ground pages come from the `terrain-pages` step.** `bgs_scene_worker.py terrain-pages`
   walks every LAND layer's LTEX -> TNAM -> TXST, reads the diffuse slot (TES5 `TX00 - Diffuse`,
   FO4 `Textures (RGB/A)` struct or the `MNAM - Material` BGSM whose slot-0 DDS is the real page),
   materialises the DDS from the stock archives and pins it as `terrain_pages`. Without that pin
   the job still falls back to the single pinned page; with it the receipt reports
   `page_source: resolved` and the number of loaded pages.
2. **No LOD4 ring / LOD16 far field.** `LodRingLayer.add_ring` + `cut_mesh_outside` are ready to
   consume `bgs-scene-lod4-tiles/v1`, but the product has no FO4 LOD-tile input yet: the tiles
   have to come from `Commonwealth.4.{4,8}.{4,8}.BTR` (the `lod4_to_json.py` conversion used
   during the artifacts-only phase). Until then the near block ends at a hard edge.

Run (exact shape used for the (7,7) acceptance frame):

```text
python tools/bgs-scene/scripts/bgs_scene_worker.py exterior-view \
  --config <job>.json --device-name "NVIDIA GeForce RTX 4090" --adapter-index 1 \
  --work-root <owned dir> --session-id <id>
```

The job exits with a receipt (`capture.json`) that pins every input, the device, the terrain and
object counts, and per-frame PNG bytes/sha256.

## Layered ground pages (TES5 and FO4 share one step, 2026-12-10)

`terrain.land_layers` names an LTEX per layer; the page that actually gets sampled is two or three
records away. `bgs_scene_worker.py terrain-pages` resolves that chain once per document and pins
the result for the job:

```text
python tools/bgs-scene/scripts/bgs_scene_worker.py terrain-pages \
  --xedit-pid <daemon> --land <land_layers>.json --out <pages>.json --assets-out <dir> \
  --file Fallout4.esm --bgs-archive <bgs-archive.exe> --asset-archive <archive> ...
```

Resolution rules (game-agnostic, one reader):

| game | diffuse slot | note |
|---|---|---|
| TES5 | `TX00 - Diffuse` subrecord value | path is relative to `textures/` |
| FO4 | `Textures (RGB/A)` **struct summary** | the path lives in the element summary, not its value |
| FO4 | `MNAM - Material` naming a `.bgsm` | the BGSM's slot-0 DDS path is the page (`landscape\ground\NF_Dirt01.BGSM`) |

The output is `{"schema": "bgs-scene-terrain-pages/v1", "pages": {ltexFormId: {status, page,
path, bytes, sha256, logical[, bgsm]}}}`; the job pins it by bytes and sha256 under
`terrain_pages` and maps each LTEX id to one loaded page (`_resolved_pages` in
`exterior_view.gd`, falling back to `_placeholder_pages` when the pin is absent).

One page-level rule and one degradation:

1. **The header declares the full chain.** Bethesda writes the authored level count (usually one
   level short of the full chain: the 1x1 mip is omitted), while Godot validates the payload for
   the *full* chain and reports `get_mipmap_count() == count - 1`. Measured on Godot 4.7.2 for a
   1024x1024 DXT5 page: header 10 fails the size check, header 11 loads with a complete chain.
   `terrain-pages` therefore sets `dwMipMapCount` to the full chain length and pads a short
   payload by repeating the smallest stored level, so the authored mips reach the GPU and distant
   ground does not shimmer. The job only calls `generate_mipmaps()` when a page arrives without
   mips, and the receipt reports `page_mipmaps` / `page_mips` so the chain is evidenced.
2. **Unresolved slots stay pinned.** A layer whose slot names neither a DDS nor a readable BGSM
   keeps its `status` and is left to the single-page fallback; the receipt's page count shows it.

## FO4 far ring through the product job (2026-12-10)

scene-data's `_load_lod_ring` (optional `lod_ring` pin, clipped against the near footprint) is
game-agnostic; FO4 needs only a tile set and its pages:

1. **Tiles come from `bgs-scene-terrain inspect-land`.** `inspect-land --game fallout4 --root
   <data root> --input meshes/terrain/commonwealth/commonwealth.<level>.<x>.<y>.btr` emits the
   tile-local positions/uvs/indices, `source_world_matrix_row_major` (whose diagonal is the level
   scale) and `texture_keys[0]` (the tile's diffuse page). A level-N tile covers N x N cells and
   its name carries cell coordinates that are multiples of N, which is exactly the origin rule
   `_load_lod_ring` applies.
2. **Use one LOD level per ring.** Levels 4/8/16/32 all exist for the Commonwealth. Mixing two
   levels draws one terrain over the other (the frame blurs), so a single level is used:
   level 16 (16x16 cells = 65536 BU per tile) with nine tiles reaches 196608 BU from the origin
   and closes the horizon around the (7,7) block; level 32 reaches 262144 BU but its 4096 BU
   vertex spacing is too coarse for the first ring.
3. **Pin each tile and its page by bytes and sha256**, page keyed by the tile's own
   `texture_keys[0]` string; pages go through the same DDS normaliser as LAND pages.
4. **Haze closes the last gap.** The ring has a hard edge where its tiles stop; the job's
   `fog_density` (already a config knob) at 4e-6 fades that edge into the sky without muting the
   near block.

## Ring validation and the near/ring seam

`_load_lod_ring` fails the job instead of quietly rendering garbage:

- `footprint_degenerate` when the ring rect is not positive in both axes, or when it does not
  match the near block's own bounding box (computed from the `"gx,gy"` cell keys). A wrong
  footprint order used to cut nothing and interleave coarse LOD terrain with the near ground.
- `lod_ring_inside_near_block` when any clipped ring triangle's centroid falls inside the near
  footprint; the receipt reports `terrain.ring.triangles_inside` (must be 0).

The seam between the two heightfields is handled by `LodRingLayer.ring_mesh` boundary stitching
plus `add_near_skirt`:

1. Stitching snaps ring vertices within `STITCH_DISTANCE_BU` of the footprint edge to the near
   LAND height. `sample_near_height` now clamps the cell lookup into the cells that exist: a ring
   vertex exactly on the block's *outer* edge falls one cell past the block
   (`floor(36864/4096) = 9` for cells 6..8), and the old exact-key lookup returned NAN there,
   leaving precisely the edge that needed stitching unstitched.
2. `add_near_skirt(parent, near_cells, depth)` hangs a 1200 BU wall down from every near-block
   edge that has no neighbouring near cell. The near edge is sampled every 128 BU while the ring
   edge is linear over 2048 BU vertex spacing, so the two polylines can still disagree by a few
   BU; the skirt covers that sliver. The receipt reports `terrain.ring.skirt_triangles`.

For a nested `lod_ring.levels` job, every level is cut at the exact inner footprint; the old
`overlap_bu` setting no longer insets that cut. The clipped edges carry a 1500 BU vertical skirt,
using the same tile's page and edge UVs. The skirt adds no horizontal terrain coverage and does
not cast shadows. The receipt separates surface and skirt triangle counts at each level. Optional
boundary stitching still aligns height profiles where requested. Per-tile pages remain the default;
when pages are declared but none can be loaded, the worker fails with `lod_ring_no_pages`, whether
or not `unified_page` is configured. BTR page UVs are tile-local: source `v = 1 − y/4096`
uses local mesh Y before the tile transform. In world coordinates, L4 spans 16,384 BU, L8
spans 32,768 BU, and Godot's flipped Z axis accounts for the V flip. At a same-level page
join, project world X/Z into the neighbour's own bounds, clamp to that page's edge, and fade
by world distance; the source tile still uses its authored BTR UVs.

The near LAND material receives directional shadows; steep slopes use a smooth up blend and a
small neutral diffuse fill. The ring keeps its own sun/ambient shading.

## Cell rosters: `cell.references` instead of the Pascal script

`view --cell` reads placements through the read-only `cell.references` command (contract 0.33)
instead of a `scripts.run` Pascal roster, so the worker no longer needs a daemon launched with
scripting consent. The command pages (`total` / `returned` / `hasMore`; `limit` 1..2000,
`maxRefs` 1..100000) and marks `rotationUnit:"degrees"`; the worker converts degrees to radians
exactly once at the roster boundary, so the exporter REFR list and the package matrix keep seeing
radians. Deleted and initially-disabled references are skipped, as are markers and references
without a model.

## Near-block footprint of `lod_ring` (units and order)

`LodRingLayer.cut_mesh_outside` reads its rect as **[x_min, x_max, z_min, z_max]** in the
terrain module's y-up frame (plane 0 keeps `x < rect[0]`, plane 1 keeps `x > rect[1]`,
plane 2 keeps `z < rect[2]`, plane 3 keeps `z > rect[3]`). `_load_lod_ring` converts a
job-supplied native footprint to that rect with

    ring_rect = [footprint[0], footprint[1], -footprint[3], -footprint[2]]

so the job must pass **`footprint = [x_min, x_max, y_min, y_max]` in native BU**. For the
(7,7) 3x3 block that is `[24576.0, 36864.0, 24576.0, 36864.0]` (cells 6..8, 4096 BU per cell).

Passing the intuitive `[x0, y0, x1, y1]` instead produces a degenerate rect, which silently
leaves **every** ring triangle in place: the near block then shows coarse LOD terrain
interleaved with the layered near ground. The top-down check pose is the fastest proof —
inside the footprint the frame must contain only the near terrain pages.

Receipt (`terrain.ring`): `tiles`, `tiles_loaded`, `textures`, `triangles_in`,
`triangles_drawn` (the difference is the near-block clip) and `skipped`.

## Starfield skip reasons (fixed while wiring the matrix-file input)

An export whose every model was skipped reported `Explicit scene model and instance lists must
both be nonempty`, which is the empty-*request* check firing on the loaded scene and hiding the
recorded causes. The starfield loader now raises `unsupported_feature: Every model in the roster
was skipped` with the `skipped` array first, matching the non-starfield loader, so a caller sees
`missing_asset`/parse reasons instead of an empty-list complaint.
## Multi-level rings (`lod_ring.levels`, 2026-12-10)

One `lod_ring` block may now carry `levels: [{level, footprint, tiles[], textures[]}]`
instead of the flat `footprint`/`tiles`/`textures` triple. Each level is its own clipped band:
its `footprint` is the rectangle **that level is cut outside of**, so bands nest instead of
overlapping:

```text
near LAND block
  └─ level 4   tiles, footprint = near-block bbox        (the accepted single-band behaviour)
      └─ level 32 tiles, footprint = the level-4 tile bbox
```

A block without `levels` keeps the pre-existing single-band behaviour byte for byte, which is
why every job written before this change keeps rendering identically. The receipt gains
`levels: [{level, tiles, triangles_drawn}]` on top of the existing totals.

Measured TES5 facts (classic install, 2026-12-10):

- `meshes/terrain/tamriel/tamriel.<N>.<X>.<Y>.btr` exists for N = 4, 8, 16, 32 with 2304 / 576 /
  144 / 36 tiles; X and Y are multiples of N and one tile covers N×N cells.
- The `inspect-land` envelope carries `source_world_matrix_row_major` = diag(N, N, N), so tile
  origin `(X*4096, Y*4096)` and the Godot frame `Vector3(origin_x + p.x*N, p.z*N, -(origin_y + p.y*N))`
  work unchanged for every level. The basename parser already yields that origin.
- One level-32 tile is cheap: ~1.2k vertices / 6.9k indices per tile. Its own atlas is
  `texture_keys[0] = textures/terrain/tamriel/tamriel.<N>.<X>.<Y>.dds` (slot 1 is the `_n`).
- `inspect-land` takes exactly `--game G --root R --input I`; an extra flag makes the CLI reject
  the call with `invalid_arguments` (its stdout is always JSON, there is no `--json`).
