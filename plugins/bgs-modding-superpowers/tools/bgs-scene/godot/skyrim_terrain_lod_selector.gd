extends RefCounted
## Pure policy for one already-resident archive-grid parent and its immediate
## children. No scene, node visibility, resource loading or game LOD behavior.

const CELL_UNITS := 4096.0
const MAX_GRID := 1048576
const MAX_LOD := 1024
const MAX_NATIVE := 1.0e12

static func _number(value: Variant, limit: float) -> bool:
	return (value is int or value is float) and is_finite(float(value)) and absf(float(value)) <= limit

static func _integer(value: Variant, limit: int) -> bool:
	return _number(value, float(limit)) and floor(float(value)) == float(value)

static func _tile(value: Variant) -> Array:
	if not value is Array or value.size() != 3:
		return []
	if not _integer(value[0], MAX_GRID) or not _integer(value[1], MAX_GRID) or not _integer(value[2], MAX_LOD):
		return []
	var lod := int(value[2])
	if lod < 1 or (lod & (lod - 1)) != 0:
		return []
	return [int(value[0]), int(value[1]), lod]

static func _failure(parent: Array, code: String, message: String, detail: Variant = null) -> Dictionary:
	return {"ok":false, "state":"coarse", "selected":[] if parent.is_empty() else [parent],
		"distance":null, "reason":"invalid_input", "missing_children":[],
		"error":{"code":code, "message":message, "detail":detail}}

static func _success(state: String, selected: Array, distance: float, reason: String, missing: Array) -> Dictionary:
	return {"ok":true, "state":state, "selected":selected, "distance":distance,
		"reason":reason, "missing_children":missing, "error":null}

static func select_tiles(parent: Variant, ready_children: Variant, camera_xy: Variant,
		enter_distance: Variant, exit_distance: Variant, previous_state: Variant) -> Dictionary:
	var coarse := _tile(parent)
	if coarse.is_empty() or coarse[2] < 2 or coarse[0] + coarse[2] > MAX_GRID or coarse[1] + coarse[2] > MAX_GRID:
		return _failure([], "invalid_parent", "Expected [integer X, integer Y, power-of-two LOD >= 2] within the archive grid budget")
	if not camera_xy is Array or camera_xy.size() != 2 or not _number(camera_xy[0], MAX_NATIVE) or not _number(camera_xy[1], MAX_NATIVE):
		return _failure(coarse, "invalid_camera", "Expected two finite archive-space XY coordinates within the native-unit budget")
	if not _number(enter_distance, MAX_NATIVE) or not _number(exit_distance, MAX_NATIVE) or enter_distance < 0 or enter_distance >= exit_distance:
		return _failure(coarse, "invalid_thresholds", "Require finite native-unit distances 0 <= enter < exit within the budget")
	if not previous_state is String or previous_state not in ["coarse", "fine"]:
		return _failure(coarse, "invalid_previous_state", "Expected coarse or fine")
	if not ready_children is Array:
		return _failure(coarse, "invalid_children", "Expected an array of ready [X,Y,LOD] child coordinates for this parent only")

	var x := int(coarse[0])
	var y := int(coarse[1])
	var lod := int(coarse[2])
	var half := lod >> 1
	# Listed in numeric X, then Y order; no filename sorting or global grid phase assumption.
	var expected := [[x,y,half], [x,y+half,half], [x+half,y,half], [x+half,y+half,half]]
	var seen: Array[bool] = [false, false, false, false]
	for i in range(ready_children.size()):
		var child := _tile(ready_children[i])
		if child.is_empty():
			return _failure(coarse, "invalid_child", "Expected integer [X,Y,LOD] child coordinates", i)
		var slot := expected.find(child)
		if slot < 0:
			return _failure(coarse, "unexpected_child", "Ready tile is not an immediate child of this parent", child)
		if seen[slot]:
			return _failure(coarse, "duplicate_child", "A ready child coordinate was supplied more than once", child)
		seen[slot] = true
	var missing: Array = []
	for i in range(expected.size()):
		if not seen[i]:
			missing.append(expected[i])

	var cx := float(camera_xy[0])
	var cy := float(camera_xy[1])
	var dx := maxf(0.0, maxf(x * CELL_UNITS - cx, cx - (x + lod) * CELL_UNITS))
	var dy := maxf(0.0, maxf(y * CELL_UNITS - cy, cy - (y + lod) * CELL_UNITS))
	var distance := sqrt(dx * dx + dy * dy)
	if not missing.is_empty():
		return _success("coarse", [coarse], distance, "incomplete_children", missing)
	if distance <= float(enter_distance):
		return _success("fine", expected, distance, "within_enter", [])
	if distance >= float(exit_distance):
		return _success("coarse", [coarse], distance, "beyond_exit", [])
	return _success(previous_state, expected if previous_state == "fine" else [coarse], distance, "hysteresis", [])
