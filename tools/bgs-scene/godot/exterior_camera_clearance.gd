extends RefCounted
## Geometry-only preview estimate: sample the middle half of the viewport on
## each axis. A ray counts once, for the nearest placed mesh within 600 BU.
const MAX_DISTANCE := 600.0
const SAMPLES := 15
const LIMIT := 0.20
const MAX_RISE_BU := 8192.0
const SOLID_GROUP := &"resident_clearance_solids"


static func _vec(a: Array) -> Vector3:
	return Vector3(float(a[0]), float(a[1]), float(a[2]))


static func _array(v: Vector3) -> Array:
	return [v.x, v.y, v.z]


static func score(camera: Dictionary, objects: Array, aspect: float) -> Dictionary:
	var eye := _vec(camera.eye)
	var forward := (_vec(camera.look_at) - eye).normalized()
	var right := forward.cross(_vec(camera.up)).normalized()
	var up := right.cross(forward).normalized()
	var extent := tan(deg_to_rad(float(camera.fov)) * 0.5) * 0.5
	var nearby: Array = []
	var reach := Vector3.ONE * MAX_DISTANCE
	var volume := AABB(eye - reach, reach * 2.0)
	for item: Dictionary in objects:
		var box: AABB = item.bounds
		if box.intersects(volume):
			nearby.append(item)
	var hits := 0
	var blockers := {}
	for y in SAMPLES:
		for x in SAMPLES:
			var u := (2.0 * (x + 0.5) / SAMPLES - 1.0) * extent * aspect
			var v := (2.0 * (y + 0.5) / SAMPLES - 1.0) * extent
			var target := eye + (forward + right * u + up * v).normalized() * MAX_DISTANCE
			var first := ""
			var distance := INF
			for item: Dictionary in nearby:
				var box: AABB = item.bounds
				var entry: Variant = eye if box.has_point(eye) else box.intersects_segment(eye, target)
				if entry == null:
					continue
				var d := eye.distance_squared_to(entry)
				if d < distance:
					distance = d
					first = str(item.instance)
			if not first.is_empty():
				hits += 1
				blockers[first] = int(blockers.get(first, 0)) + 1
	var worst := ""
	var worst_count := 0
	for id: String in blockers:
		if int(blockers[id]) > worst_count:
			worst = id
			worst_count = blockers[id]
	return {"fraction": float(hits) / (SAMPLES * SAMPLES), "instance": worst, "hit_count": hits}


static func _translate(camera: Dictionary, offset: Vector3) -> Dictionary:
	var result := camera.duplicate()
	result.eye = _array(_vec(camera.eye) + offset)
	result.look_at = _array(_vec(camera.look_at) + offset)
	return result


## Only ground-relative classic streams opt into this. A shallow view that hits
## LAND within 512 BU is unusable; clear the slope ahead without changing aim.
static func over_terrain(camera: Dictionary, height_at: Callable) -> Dictionary:
	var eye := _vec(camera.eye)
	var aim := _vec(camera.look_at) - eye
	var horizontal := Vector2(aim.x, aim.z).length()
	if horizontal < 1.0 or absf(aim.y) > 0.20 * horizontal:
		return camera
	var ray := aim / horizontal
	var first := 0
	var lift := 0.0
	# Half the LAND vertex spacing; do not lift for distant mountain scenery.
	for distance in range(64, 3073, 64):
		if first == 0 and distance > 512:
			return camera
		var p := eye + ray * float(distance)
		var floor_y: float = height_at.call(p.x, p.z)
		if not is_finite(floor_y):
			break
		if floor_y >= p.y and first == 0:
			first = distance
		lift = maxf(lift, floor_y + 384.0 - p.y)
	if not first:
		return camera
	var shift := minf(ceilf(lift), MAX_RISE_BU)
	var raised := _translate(camera, Vector3.UP * shift)
	raised.terrain_clearance = {"message":"镜头被地形遮挡，已自动抬高", "shift_bu":shift,
		"first_blocked_sample_bu":first, "before":{"eye":camera.eye,"look_at":camera.look_at},
		"after":{"eye":raised.eye,"look_at":raised.look_at}, "limited":shift < lift}
	return raised


## The box is only a broad phase; a doorway or an arch can have a large
## enclosing volume and still allow an unobstructed view through its middle.
static func _blocked_by(eye: Vector3, rays: Array[Vector3], candidates: Array) -> String:
	var hits := 0
	var centre := ""
	for index in rays.size():
		var end := eye + rays[index]
		var nearest := INF
		for item: Dictionary in candidates:
			var box: AABB = item.box
			if not box.has_point(eye) and box.intersects_segment(eye,end) == null:
				continue
			var node: MeshInstance3D = item.node
			if not item.has("triangles"):
				item.triangles = node.mesh.generate_triangle_mesh()
				item.inverse = node.global_transform.affine_inverse()
			if item.triangles == null:
				continue
			var inv: Transform3D = item.inverse
			var hit: Dictionary = item.triangles.intersect_segment(inv * eye, inv * end)
			if hit.is_empty():
				continue
			var distance := eye.distance_squared_to(node.global_transform * Vector3(hit.position))
			if distance < nearest:
				nearest = distance
				if index == 0:
					centre = str(node.get_meta("clearance_ref"))
		if is_finite(nearest):
			hits += 1
		elif index == 0:
			return ""
	# Ignore thin poles, incidental edges and transparent gaps.
	return centre if hits >= 5 else ""


## Share the existing vertical budget with LAND. Only current resident nodes
## participate: removed cells, tombstones and superseded originals are invisible.
static func over_objects(camera: Dictionary, draws: Array, aspect: float) -> Dictionary:
	var eye := _vec(camera.eye)
	var aim := _vec(camera.look_at) - eye
	var horizontal := Vector2(aim.x, aim.z).length()
	if horizontal < 1.0 or absf(aim.y) > 0.20 * horizontal:
		return camera
	var remaining := maxf(0.0, MAX_RISE_BU - float(camera.get("terrain_clearance",{}).get("shift_bu",0.0)))
	var radius := Vector3.ONE * MAX_DISTANCE
	var volume := AABB(eye-radius, radius*2.0 + Vector3.UP*remaining)
	var candidates := []
	for node: MeshInstance3D in draws:
		if not node.is_visible_in_tree():
			continue
		var bounds := node.global_transform * node.mesh.get_aabb()
		if bounds.intersects(volume) and not is_zero_approx(node.global_basis.determinant()):
			candidates.append({"node":node,"box":bounds})
	if candidates.is_empty():
		return camera
	var forward := aim.normalized()
	var right := forward.cross(_vec(camera.up)).normalized()
	var up := right.cross(forward)
	var extent := tan(deg_to_rad(float(camera.fov))*0.5) * 0.25
	var rays: Array[Vector3] = [forward * MAX_DISTANCE]
	for y in range(-1,2):
		for x in range(-1,2):
			if x or y:
				rays.append((forward + (right*x*aspect + up*y)*extent).normalized()*MAX_DISTANCE)
	var first := _blocked_by(eye, rays, candidates)
	if first.is_empty():
		return camera
	var blocker := first
	var shift := 0.0
	while not blocker.is_empty() and shift < remaining:
		shift = minf(remaining,shift + 256.0)
		blocker = _blocked_by(eye + Vector3.UP*shift, rays, candidates)
	var raised := _translate(camera, Vector3.UP*shift)
	raised.object_clearance = {"instance":first, "shift_bu":shift, "limited":not blocker.is_empty(),
		"remaining_instance":blocker if not blocker.is_empty() else null,
		"before":{"eye":camera.eye,"look_at":camera.look_at},"after":{"eye":raised.eye,"look_at":raised.look_at},
		"message":"镜头被近景物件遮挡，已自动抬高" if blocker.is_empty() else "已达到抬高上限，镜头仍被 %s 遮挡" % blocker}
	return raised


static func choose(camera: Dictionary, alternate: Dictionary, objects: Array, aspect: float) -> Dictionary:
	var initial := score(camera, objects, aspect)
	var result := camera.duplicate()
	var best := initial
	var action := "none"
	var attempts: Array = []
	if initial.fraction > LIMIT:
		var forward := (_vec(camera.look_at) - _vec(camera.eye)).normalized()
		var choices := [
			{"camera": _translate(camera, Vector3.UP * 200.0), "action": "raise", "shift_bu": 200},
			{"camera": _translate(camera, Vector3.UP * 400.0), "action": "raise", "shift_bu": 400},
		]
		if not alternate.is_empty():
			choices.append({"camera": alternate, "action": "second_bearing", "shift_bu": 0})
		for distance in [200, 400, 600, 800]:
			# Advance along the bearing without dropping below the original eye altitude.
			var push := Vector3(forward.x, 0.0, forward.z).normalized() * float(distance)
			choices.append({"camera": _translate(camera, push), "action": "push_forward", "shift_bu": distance})
		for choice: Dictionary in choices:
			var trial := score(choice.camera, objects, aspect)
			attempts.append({"action": choice.action, "shift_bu": choice.shift_bu, "fraction": trial.fraction})
			if trial.fraction < best.fraction:
				result = choice.camera.duplicate()
				action = choice.action
				best = trial
				if action == "raise" and result.has("height"):
					result.height = float(result.height) + choice.shift_bu
			if trial.fraction <= LIMIT:
				break
	result.occluder = {"instance": initial.instance if not initial.instance.is_empty() else null,
		"action": action, "before_fraction": initial.fraction, "after_fraction": best.fraction,
		"remaining_instance": best.instance if not best.instance.is_empty() else null,
		"within_limit": best.fraction <= LIMIT, "limit": LIMIT, "distance_bu": MAX_DISTANCE,
		"sample_grid": [SAMPLES, SAMPLES], "centre_fraction_per_axis": 0.5, "attempts": attempts}
	return result
