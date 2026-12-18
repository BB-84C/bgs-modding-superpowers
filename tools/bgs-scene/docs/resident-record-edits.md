# Updating an xEdit room without restarting Godot

Start a room via `scene_start {session: "xs_…", cell: "000133C6"}`. After editing a REFR in an in-memory patch, supply its **actual load-order FormID**:

```json
{"session":"sc_…","records":["Patch.esp:05000800"]}
```

Use `scene_apply_records` for this request, then `scene_capture` on the same scene. Repeat with the same identifier after changing its base or marking it deleted. `records` is for winning REFRs, not base objects or ACHR. For a new REFR, set its base and placement before applying. The tool never writes or saves a plugin.

The original CELL and its winning roster determine membership. The current `sourceFile` must match the winner, IDs must be unique, and a wrong parent, missing record or failed page read is not a removal. Only explicit deletion or initial disablement removes a placement. Interior updates publish a single revision for up to 16 winning references; a batch containing only same-model transforms uses the existing placement path. New or replaced meshes reuse the session's frozen mirror and require just the relevant single-record package. Each package must match both the session path and its SHA-256 and contain exactly the expected placement. The worker stages the whole set before changing visibility, returns the adopted IDs, draw counts and digests, and retains GPU resources rather than the transient input package. Errors before admission keep the previous view.

`live_records` on a membership change and the subsequent interactive capture reports `original_draws` (remaining base room), `active_draws` (including replacements), `live_instances` (overlay references only) and the digest of active overlays. Reapplying a deletion cannot decrement the base count a second time. The initial package and authored light rig are not rebuilt. Updating a light, a landscape, an actor, an entire prefab hierarchy or a base object shared by many instances is outside this operation. Legacy raw placement batches cannot overwrite a record after its model was replaced; re-read the record instead. A resident exterior uses its existing near-window overlay and records off-window changes as pending. An explicit record list without a CELL retains the original placement-only path.
