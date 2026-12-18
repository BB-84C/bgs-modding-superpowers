extends SceneTree

const Clearance = preload("res://exterior_camera_clearance.gd")


func _initialize() -> void:
	call_deferred("_test_clearance")


func _test_clearance() -> void:
	var camera := {"eye": [0, 0, 0], "look_at": [0, 0, -2600], "up": [0, 1, 0], "fov": 70}
	var alternate := {"eye": [0, 0, 0], "look_at": [0, 0, 2600], "up": [0, 1, 0], "fov": 70}
	var far := [{"instance": "distant", "bounds": AABB(Vector3(-300, -500, -901), Vector3(600, 1000, 50))}]
	var result := Clearance.choose(camera, alternate, far, 16.0 / 9.0)
	if result.occluder.action != "none" or result.occluder.before_fraction != 0.0:
		_fail("distant geometry cannot trigger near clearance")
		return
	var short := [{"instance": "refr-tree", "bounds": AABB(Vector3(-90, -80, -130), Vector3(180, 160, 50))}]
	result = Clearance.choose(camera, alternate, short, 16.0 / 9.0)
	if result.occluder.action != "raise" or result.eye[1] != 200.0 or result.occluder.instance != "refr-tree" \
			or not result.occluder.within_limit or result.occluder.before_fraction <= 0.20:
		_fail("raise first, keep the blocking instance and validate against the limit")
		return
	var tall := [{"instance": "refr-wall", "bounds": AABB(Vector3(-220, -160, -370), Vector3(440, 1100, 310))}]
	result = Clearance.choose(camera, alternate, tall, 16.0 / 9.0)
	if result.occluder.action != "second_bearing" or result.look_at[2] != 2600 or not result.occluder.within_limit:
		_fail("try the second bearing after the tall blocker defeats vertical shifts")
		return
	result = Clearance.choose(camera, {}, tall, 16.0 / 9.0)
	if result.occluder.action != "push_forward" or result.eye[2] > -370 or not result.occluder.within_limit:
		_fail("push beyond the obstruction if the earlier candidates do not clear it")
		return
	# East-facing sample from the trial camera. The target is under a steep LAND slope.
	var trial := {"eye":[26624,380,43008],"look_at":[27424,352,43008],"up":[0,1,0],"fov":68}
	var heights := [200,264,344,632,1008,1400,1576,1864,2024,2168,2304,2536,2928,3192,3184,3376,3720]
	var ridge := func(x: float, _z: float) -> float:
		var u := clampf((x-26624.0)/128.0,0.0,16.0)
		var low := floori(u)
		return lerpf(float(heights[low]),float(heights[mini(low+1,16)]),u-low)
	result = Clearance.over_terrain(trial, ridge)
	if not result.has("terrain_clearance") or result.eye[1] < 3900 or result.look_at[1] - result.eye[1] != -28 \
			or result.eye[0]!=26624 or result.look_at[0]!=27424 or result.fov!=68 or trial.eye[1]!=380:
		_fail("lift eye and aim together above the ridge; do not move the camera horizontally")
		return
	for height in [0.0, NAN]:
		if Clearance.over_terrain(trial, func(_x: float, _z: float) -> float: return height)!=trial:
			_fail("flat and missing LAND must not move a clear camera")
			return
	var steep := trial.duplicate(true)
	steep.look_at[1]=-1000.0
	if Clearance.over_terrain(steep, ridge)!=steep:
		_fail("intentional downward inspection must not trigger a lift")
		return
	# A wall in the line of sight must be cleared without a horizontal push.
	var wall := MeshInstance3D.new()
	var box := BoxMesh.new()
	box.size = Vector3(700,450,80)
	wall.mesh = box
	wall.position = Vector3(0,0,-300)
	root.add_child(wall)
	wall.set_meta("clearance_ref", "refr-00022469")
	result = Clearance.over_objects(camera,[wall],16.0/9.0)
	if not result.has("object_clearance") or result.eye[1] <= 225 or result.look_at[1]!=result.eye[1] \
			or result.object_clearance.instance!="refr-00022469" or result.object_clearance.limited:
		_fail("opaque near wall must be cleared, keeping the original bearing and reporting the blocker")
		return
	var capped := camera.duplicate(true)
	capped.terrain_clearance = {"shift_bu":8096.0}
	result = Clearance.over_objects(capped,[wall],16.0/9.0)
	if result.eye[1]!=96 or not result.object_clearance.limited \
			or result.object_clearance.remaining_instance!="refr-00022469":
		_fail("a terrain lift consumes the shared budget; report the REFR if still blocked")
		return
	wall.visible = false
	if Clearance.over_objects(camera,[wall],1.0)!=camera:
		_fail("disabled or replaced placements must not block the camera")
		return
	wall.visible = true
	wall.position = Vector3(0,0,-900)
	if Clearance.over_objects(camera,[wall],1.0)!=camera:
		_fail("distant scenery must not lift the camera")
		return
	wall.free()
	print("PASS near-centre geometry and steep terrain clearance")
	quit()


func _fail(message: String) -> void:
	printerr(message)
	quit(1)
