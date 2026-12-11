extends SceneTree

const Water = preload("res://exterior_water_layer.gd")

func _initialize() -> void:
	var parent := Node3D.new()
	var near := {"bounds_bu": [0,4096,-4096,0], "height_bu": -250.0, "scope":"near"}
	var lod := {"bounds_bu": [4096,8192,-4096,0], "height_bu": 0.0, "scope":"lod"}
	var layer := {"schema": Water.SCHEMA, "planes":[near, lod]}
	var receipt := Water.attach(parent, layer)
	var a := parent.get_node("water_planes/Water_near_0") as MeshInstance3D
	var b := parent.get_node("water_planes/Water_lod_1") as MeshInstance3D
	var malformed := Water.attach(parent, {"schema": Water.SCHEMA, "planes": [near, near]})
	var ok: bool = receipt.ok and receipt.near == 1 and receipt.lod == 1 \
		and a.position == Vector3(2048,-250,2048) and b.position == Vector3(6144,0,2048) \
		and (a.mesh as PlaneMesh).size == Vector2(4096,4096) \
		and a.material_override.shader == b.material_override.shader \
		and not a.material_override.get_shader_parameter("lod_scope") \
		and b.material_override.get_shader_parameter("lod_scope") \
		and a.cast_shadow == GeometryInstance3D.SHADOW_CASTING_SETTING_OFF \
		and not malformed.ok and malformed.code == "duplicate_plane" and parent.get_child_count() == 1
	parent.free()
	if not ok:
		printerr("water planes: extent, native height, optional LOD, or atomic rejection mismatch")
		quit(1)
		return
	print("PASS near and LOD water planes, native heights, depth-respecting shared material, duplicate rejection")
	quit(0)
