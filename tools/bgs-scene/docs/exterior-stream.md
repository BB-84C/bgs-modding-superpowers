# Resident exterior streaming

## Live near-object edits

`scene_apply_records {session: "sc_…", records: ["Preview.esp:0002AD11"]}`
refreshes 1–16 distinct placed REFRs from the **original live xEdit session**.
For a temporary edit start xEdit in `stock-owned-edit` mode and edit a private
in-memory override. No save or renderer restart is required. The same command
handles a new model-backed REFR and a winning override marked deleted or initially
disabled. A record from another worldspace, a raw batch or a rebind request is
refused; a physically removed record has no winner to read. This operation does
not edit LAND, water planes or far LOD.

The controller verifies the winning record, its CELL/WRLD ancestry and the live
cell roster, and exports only the requested object packages. Godot acknowledges
their manifest hashes before the controller reclaims them. The override takes
precedence over any ordinary or prefetched draw with that full load-order ID.
`data.records.applied` lists overlays in visible cells, `pending` lists those
outside the window, and `removed` lists tombstones. A hidden prefetch is not
visible. The last explicitly applied version appears when its current position's
cell enters the window. `scene_capture` returns that same record state, the
renderer PID and the actual camera; compare those along with the PNG. Session
close discards the overlays. TES5 terrain contact lifts base placements only
for positive penetration up to and including 72 BU. Raised props and deeply
embedded piers, foundations and cliffs keep their authored world height.

## Live LAND edits (Skyrim SE and Fallout 4)

With the original `stock-owned-edit` session and a resident `stream:true`
scene, wait for the edited grid to be present in `scene_capture.data.resident_keys`.
After `terrain.set_heights` or `terrain.paint_layer` writes an in-memory patch,
pass the returned `affected` array to `scene_apply_records` instead of `records`:

```json
{"session":"sc_…","affected":[{"grid":[3,3],"cell":"0000DBC1","land":"0000F4C0","sourceFile":"Preview.esp","previousSourceFile":"Fallout4.esm"}]}
```

This example illustrates the shape. Use the actual winning locator, including
its full load-order ID. `records:["Preview.esp:0000F4C0"]` also works for a
mounted LAND. Do not mix LAND and REFR updates. Up to 16 receipt rows are
accepted; matching height and paint receipts for the same cell coalesce.
The scene re-reads the affected cell and its canonical LTEX links from xEdit,
never from client-supplied height arrays. Wrong grid, CELL, LAND, source file,
worldspace and unloaded selections fail before publication. No save is needed.

`data.land.applied` contains refreshed grid keys. `edges` identifies the facing
quadrants of mounted neighbours whose shared edge changed. Neighbour LAND data
is never edited. `regrounded` and `moved` count base placements sampled and
moved. The 72 BU contact tolerance is tested against the original ground, not
against the size of the edit. A tree resting on a hill can therefore follow a
400 BU rise without pulling a buried foundation or hanging prop along with it.
Skyrim still only lifts; Fallout 4 also follows a lowering. Each edit starts
from the authored placement. Explicit REFR overlays keep their edit. A later mount
uses the acknowledged revision without re-exporting its object packages. Check
`data.pid` against the pre-edit capture; the camera is still ground-relative,
so put the eye outside the edited patch for a fixed-eye comparison. This does
not regenerate distant LOD, water, precombined objects, or resample grass.
Starfield BTD, interiors, MO2 and read-only streams do not accept `affected`.

## Starfield fixed-world BTD

Use `scene_start {session, worldspace, grid, stream: true, windowSize}` with a stock read-only or stock-owned-edit xEdit session. Starfield uses the same perspective `scene_camera`, `scene_capture`, `scene_status` and `scene_close` calls. Coordinates are native Starfield units with 100 units per cell (Godot Z = −native Y); the camera stays within the authored BTD footprint. The odd window has the same meaning as for LAND, clipped to that footprint. Starfield defaults to 3×3; `windowSize: 1` measures one cell, and `windowSize: 5` requests a 5×5 object window.

The resident Godot worker loads BTD terrain once. Two background producers prioritize the camera cell and then the next two cells in the last movement direction (the initial heading comes from the camera). A prefetched cell is attached but hidden outside the visible window; crossing into it reveals the completed cell and does not repeat the export. Other cells in the window fill in the background. Mount ACK verifies the manifest SHA before deleting each on-disk package, and leaving a cell releases its object nodes and signed normal texture handles. Returning to a dropped cell re-exports its objects from the shared frozen cache. The camera reply lists entered cells, per-cell export/ready elapsed times, remaining pending cells, and the renderer PID. Fixed BTD terrain stays visible while object cells change. Stock fixed-world support only; MO2 and unattended CLI routes are still classic-only.

For a Starfield stream the controller builds one weather packet when the worldspace opens, before the first cell is mounted. The same Godot weather helper used for a finite view applies it once. The worker's ready and final receipts expose `weather`; `sky_material_id` on renderer frames identifies the live material across cell transitions. A change of worldspace starts a new session.

### Optional distant city geometry

`scene_view` and `scene_start` accept `objectLod:true` on a Starfield worldspace. Without that flag, no extra composite meshes or pages are requested. The object source is the archive's `meshes/lod/generated/composite/<world>/` group named by the authored BTD stem. An absent group gives zero distant surfaces, not invented scenery. Its native NIF and external mesh already contain positions in this world; the coordinates in the file name identify subdivisions, not placement translations. The optional color atlas is the matching `_color.dds` page. It is a diffuse approximation, not a complete evaluation of the LOD material.

Use one level per composite family. The coarse selection starts at level 3 and selects complete level-2 groups nearer than 220 native metres from the initial near grid. Omit extra geometry farther than 1,150 m. In a finite capture exclude a surface if its decoded world-space XY bounds overlap any part of the requested near rectangle; resident captures suppress the same intersections against actually visible cells as the camera crosses the grid. This conservative selection avoids double surfaces but can leave holes where a single composite spans multiple cells. LOD tiers stay fixed for the lifetime of the stream. The exporter limits discovery to 256 probes and the layer to 160 surfaces, 180,000 triangles, 12 MiB of packed geometry and 64 MiB of estimated color storage. The `object_lod` receipt distinguishes selected levels, colored surfaces, skipped near geometry, failed diagnostics and budget exclusions.

xEdit 0.42+ supplies RNAM coverage via paged `world.large_references`, independently of distant composite assets. A coverage cell is not an anchor: the near roster resolves the referenced IDs in their reported source cells, ignoring deleted and disabled winners. Older daemons returning `unknown_command` use the original `elements.children` path. An empty native page is authoritative; malformed pages and other errors do not silently use the legacy path.

## Fallout 4 and Skyrim SE exterior stream

`bgs_scene_worker.py stream-exterior` runs an ordered route, or serves an interactive camera session, in one persistent Godot viewport. From MCP, start with `scene_start {session: "xs_…", worldspace: "0000003C", grid: [6,6,10,8], stream: true, windowSize: 5}`. Then drive `scene_camera {session: "sc_…", camera: {eye, look_at, up, fov}}`, `scene_capture`, `scene_status` and `scene_close`. Keep a live Fallout 4 or Skyrim SE (Classic or NG) xEdit session until scene close. Stock uses its approved game Data; MO2 uses the instance and profile recorded by xEdit, including winning plugin/VFS assets for LOD, LAND pages and objects. A missing MO2 asset does not trigger a stock fallback. The grid defines the fixed LOD envelope; requests outside the resulting coverage are refused. The MCP owns this streaming controller via stdin (EOF ends the session); it does not adopt streams from a previous MCP process. The CLI caller owns xEdit and the work root.

```json
{
  "schema": "bgs-scene-exterior-stream/v1",
  "window_size": 5,
  "capture_cold_start": true,
  "wait_for_camera_cell_s": 0,
  "verify_return": true,
  "poses": [{
    "id": "walk-01",
    "ground_offset_bu": 180,
    "camera": {"eye": [31820, 0, -30200], "look_at": [32620, -28, -30200], "up": [0, 1, 0], "fov": 68}
  }]
}
```

- `window_size` is odd, 1–9 (default 5). Godot X/Z converts to native cell X/Y by floor, with native Y = −Godot Z. Only entering cells become eligible for export. At most two background cell builders run, prioritizing the camera cell, then one and two cells in the motion direction. Prefetch can build a cell before it enters the window, but it will not mount before the window reaches it. A completed cell is cached only for this session; reentry does not export it again. Workers share a frozen root and extend its hard-link mirror incrementally; xEdit, extraction and mirror publication are serialized, while native scans and exports can overlap. Exporters advertising the game in `collect_missing_games` use the shared closure convergence with scan-only rounds and final package emission; older binaries use the shared fallback convergence.
- For ground-relative classic streams a shallow forward line of sight (vertical change at most 20% of horizontal travel) can meet a steep LAND slope before the camera can see its surroundings. If the sightline enters loaded LAND within the first 512 BU, the camera and aim rise together above the sampled ridge, retaining the horizontal position, direction and FOV. The camera receipt's `terrain_clearance` gives the before/after pair, shift, first blocked sample and a warning. Missing neighbour samples, finite shots, deliberately steep inspections and Starfield are not adjusted.
- The same stream then tests opaque visible near REFRs using nine short mesh rays through the centre of the view. If the centre and at least four other rays hit solids within 600 BU, the eye and aim rise in 256 BU steps, sharing the 8192 BU maximum rise with LAND. The optional `camera.object_clearance` reports the first blocking instance, before/after coordinates, additional `shift_bu`, and (if `limited`) the `remaining_instance` still obstructing the view. An empty arch, hidden or dropped objects, alpha-tested foliage, blended glass, actors, grass and distant LOD do not count as solid obstructions.
- Build the fixed LOD4/16 set once for the route envelope. The finest LOD exists before any LAND arrives. Its world-space discard covers exactly the resident LAND cells; unready cells are still drawn by LOD. Downward, non-shadow-casting boundary skirts cover height mismatch on the exposed LAND edges. Unmounting removes LAND and its object nodes together and restores the fallback. No depth-test bypass.
- `wait_for_camera_cell_s` defaults to zero (capture immediately, even while exporting). An acceptance run can wait a bounded time for the cell under the camera; that wait is recorded separately from Godot rendering. `capture_cold_start` forces the first frame to avoid waiting, even when the other poses wait. `verify_return` captures one additional proof at the initial pose after the route. Frame receipts include actual camera, ground, resident keys, pending cells, per-cell failure reasons, PNG pin, Godot time and full request wall time. Transitions list entering, leaving, and reused cells; the export ledger lists durations by cell.
- Limit: the renderer applies completed cells at the next frame operation, and a fast route can leave cells unready. The CLI route is limited to 16 poses and the cached products are retained until close. This does not claim unbounded disk-cache retention, object LOD outside the desired window, or camera collision against objects.
