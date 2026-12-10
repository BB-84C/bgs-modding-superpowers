# Opt-in cell residency

[`scene_cell_residency.gd`](scene_cell_residency.gd) is an independent main-thread component. It is not loaded by the default scene worker. The caller selects demanded cells (from a camera or any other policy); the component turns that set into `MeshInstance3D` membership and shares content-addressed `ArrayMesh` resources.

```gdscript
const CellResidency = preload("res://scene_cell_residency.gd")
var residency := CellResidency.new()

# parent is a dedicated Node3D already inside the tree.
# mesh_key is the known key from the package/manifest, not a placement ID.
var configured := residency.configure(parent, {
    "cell-a": [{"id": "placement-a", "resource": mesh_key, "transform": pose_a}],
    "cell-b": [{"id": "placement-b", "resource": mesh_key, "transform": pose_b}],
}, load_arrays)
if configured.ok:
    var result := residency.set_needed_cells(["cell-a", "cell-b"])
    if not result.ok:
        push_error(str(result.error))
```

- Configure once with nonempty string cell keys, globally unique nonempty placement IDs, and finite Godot-space `Transform3D` values relative to the given parent. Placement membership is not inferred from coordinates or geometry bounds. The component copies the catalog; it does not inspect game data.
- `load_arrays(key)` is a synchronous, non-reentrant callable returning `{"ok": true, "vertices": PackedVector3Array, "uv": PackedVector2Array, "indices": PackedInt32Array}` (`uv` and `indices` are optional), or `{"ok": false}`. The component validates a single triangle surface and checks the actual arrays against the declared lowercase SHA-256 key, computed with `CellResidency.mesh_key(vertices, uv, indices)`. The key binds lane roles and bytes, not path, pose or cell. Materials, normals, textures, collision, and other surface formats are not part of this interface.
- `set_needed_cells()` treats its argument as a set. Unchanged membership preserves node and mesh identities without a loader call. A bad cell, unavailable payload, malformed surface or content mismatch returns `ok: false` with `error.code`; already active instances and resource references stay unchanged. A loader or mesh build earlier in the same failed transition may still have done work; its staged mesh is not retained. No retries or fallback geometry occur.
- `snapshot()` reports instance IDs, membership, mesh IDs and live user counts without returning resource references. Treat the dedicated parent and its children as owned by this component; do not free, reparent, modify or retain their meshes. An unneeded node detaches immediately and is queued for deletion. The pool drops a mesh when the final demanded reference disappears; pending deletion or external holders can delay destruction. Clear with `set_needed_cells([])` before disposal. If the caller tears down the parent tree instead, discard the residency component with it; keeping the component alive also keeps its pool alive. No background scheduler is installed.
- This is a local geometry lifecycle primitive, not the game's cell membership, camera prefetch, LOD, VFS or renderer allocation behavior. The application owns policy, file admission, thread scheduling and asset budgets.

## Headless acceptance test

[`tests/cell_residency_headless.gd`](tests/cell_residency_headless.gd) uses original source arrays for one placement and explicitly marks the second placement synthetic. Stage the module, test, and project in a scratch project. Run with `godot --headless --audio-driver Dummy --disable-render-loop --path <scratch-project> --script res://cell_residency_headless.gd -- <fixture.json> res://scene_cell_residency.gd <new-receipt.json>`. The fixture supplies a `resource_key`, `basis` (columns), `origin`, and `lanes` entries for `xyz`, `uv`, and `index` with absolute `path`, `bytes`, and `sha256`. The binary lanes are packed little-endian f32 XYZ, f32 UV, and int32 triangle indices. Use a task-owned scratch/temp directory and an unused receipt path.
