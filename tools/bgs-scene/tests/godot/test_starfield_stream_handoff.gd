extends SceneTree

const LOD = preload("res://starfield_object_lod.gd")

func _initialize() -> void:
	# The surface straddles x=0, y=0. Owning one quadrant must never
	# make the three other quadrants disappear along with it.
	var node := MeshInstance3D.new()
	var box := BoxMesh.new()
	box.size = Vector3(36.0, 90.0, 36.0)
	node.mesh = box
	node.material_override = ShaderMaterial.new()
	var state := {"nodes":[node], "window_size":3}
	var count := LOD.update_resident(state, ["-1,0"])
	var good := node.visible and count == 1
	if not good:
		printerr("FAIL: one mounted cell removed a composite that also covers pending cells")
	else:
		print("PASS: a partially resident composite keeps its distant footprint")
	node.free()
	quit(0 if good else 1)
