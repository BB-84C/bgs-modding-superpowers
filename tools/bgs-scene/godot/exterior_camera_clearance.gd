extends RefCounted
## Geometry-only preview estimate: sample the middle half of the viewport on
## each axis. A ray counts once, for the nearest placed mesh within 600 BU.
const MAX_DISTANCE := 600.0
const SAMPLES := 15
const LIMIT := 0.20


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
