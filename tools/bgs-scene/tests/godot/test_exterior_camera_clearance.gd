extends SceneTree

const Clearance = preload("res://exterior_camera_clearance.gd")


func _initialize() -> void:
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
	print("PASS near-centre geometry clearance: clear, raise, second bearing, push")
	quit()


func _fail(message: String) -> void:
	printerr(message)
	quit(1)
