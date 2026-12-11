# FO4 exterior stream

`bgs_scene_worker.py stream-exterior` runs a camera route in one persistent Godot viewport. It is a route/CLI operation, not yet a replacement for the MCP's interactive `scene_start` / `scene_camera` exterior APIs. Use the approved, live read-only FO4 xEdit session, and keep it running until the route closes. The caller owns its xEdit session and work root. The streaming controller owns its Godot process and shuts it down when the route completes or fails.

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

- `window_size` is odd, 1–9 (default 5). Godot X/Z converts to native cell X/Y by floor, with native Y = −Godot Z. Only entering cells become eligible for export. A single background producer prioritizes the camera cell; work not yet started is no longer eligible after it leaves the desired window. A completed cell is cached only for this session and can be reattached without exporting. Assets share one frozen root; no plugin parsing or game writes occur in the worker.
- Build the fixed LOD4/16 set once for the route envelope. The finest LOD exists before any LAND arrives. Its world-space discard covers exactly the resident LAND cells; unready cells are still drawn by LOD. Downward, non-shadow-casting boundary skirts cover height mismatch on the exposed LAND edges. Unmounting removes LAND and its object nodes together and restores the fallback. No depth-test bypass.
- `wait_for_camera_cell_s` defaults to zero (capture immediately, even while exporting). An acceptance run can wait a bounded time for the cell under the camera; that wait is recorded separately from Godot rendering. `capture_cold_start` forces the first frame to avoid waiting, even when the other poses wait. `verify_return` captures one additional proof at the initial pose after the route. Frame receipts include actual camera, ground, resident keys, pending cells, per-cell failure reasons, PNG pin, Godot time and full request wall time. Transitions list entering, leaving, and reused cells; the export ledger lists durations by cell.
- Limit: the renderer applies completed cells at the next frame operation, and a fast route can leave cells unready. The CLI route is limited to 16 poses and the cached products are retained until close. This does not claim unbounded disk-cache retention, object LOD outside the desired window, or camera collision against objects.
