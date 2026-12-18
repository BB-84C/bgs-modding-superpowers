extends SceneTree

const View = preload("res://exterior_view.gd")


func _initialize() -> void:
	var view := View.new()
	var id := "refr-0028c186"
	var handles := [Node3D.new(), Node3D.new(), Node3D.new()]
	var a := Node3D.new()
	var b := Node3D.new()
	a.add_child(handles[0])
	a.add_child(handles[1])
	b.add_child(handles[2])
	view._stream_cell_roots = {"1,3": a, "2,3": b}
	view._stream_base_draws = {"1,3": {id: [handles[0], handles[1]]}, "2,3": {id: [handles[2]]}}
	view._stream_visible_btd(["1,3", "2,3"])
	var ok: bool = handles[0].visible and handles[1].visible and not handles[2].visible \
		and view._stream_suppressed_duplicates == 1
	view._stream_visible_btd(["2,3"])
	ok = ok and not a.visible and b.visible and handles[2].visible
	var original := MeshInstance3D.new()
	var mesh := BoxMesh.new()
	original.mesh = mesh
	original.material_override = StandardMaterial3D.new()
	original.position = Vector3(205, 340, 242)
	a.add_child(original)
	view._stream_base_draws["1,3"][id] = [original]
	view._stream_cell_seen["2,3"] = {}
	view._stream_base_draws["2,3"].erase(id)
	view._stream_reuse_btd("2,3", {id: "1,3"})
	var copy: MeshInstance3D = view._stream_base_draws["2,3"][id][0]
	ok = ok and copy.mesh == original.mesh and copy.material_override == original.material_override \
		and copy.transform == original.transform and copy != original
	view._stream_edits[id] = {"action": "deleted"}
	view._stream_visible_btd(["1,3", "2,3"])
	ok = ok and not original.visible and not copy.visible
	a.free()
	b.free()
	view.free()
	if not ok:
		printerr("RNAM visibility must transfer all base surfaces once, and never undo a live edit")
		quit(1)
		return
	print("PASS: overlapping RNAM, hidden prefetch, handoff and live edit precedence")
	quit(0)
