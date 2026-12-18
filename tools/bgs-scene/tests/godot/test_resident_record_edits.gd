extends SceneTree
## Exercise actual node membership and resource lifetime, without a renderer.
const Runtime = preload("res://scene_runtime.gd")
const Validation = preload("res://scene_package_validation.gd")
const ID = "refr-05000800"
const ORIGINAL = "refr-000800"

func _part(sha: String) -> RefCounted:
	var data = Runtime.new()
	data._v = Validation.new()
	data._v.scene_pin = {"sha256":sha}
	data._meshes["surface"] = ArrayMesh.new()
	data._materials["surface"] = ShaderMaterial.new()
	data._nodes["draw"] = {"source":{"surface_id":"surface"},
		"applied_source_world":[1,0,0,42,0,1,0,24,0,0,1,36,0,0,0,1]}
	return data

func _initialize() -> void:
	call_deferred("_run")

func _run() -> void:
	var rt = Runtime.new()
	rt._world = Node3D.new()
	root.add_child(rt._world)
	var old := MeshInstance3D.new()
	old.mesh = ArrayMesh.new()
	rt._world.add_child(old)
	rt._nodes["old"] = {"source":{"instance_id":ORIGINAL},"node":old}
	var row := {"id":ID,"action":"upsert","original":""}
	var a = _part("first")
	var b = _part("second")
	var checks := []
	var ack = rt.adopt_records([row], {ID:a})
	var first = rt._record_edits[ID].holder.get_child(0)
	checks.append(ack[0].draws == 1 and ack[0].sha256 == "first" and first.is_visible_in_tree())
	checks.append(first.mesh == a._meshes.surface and first.position == Vector3(42,36,-24))
	var initial := rt.live_record_summary()
	checks.append(initial.active_draws == 2 and initial.live_instances == 1)
	checks.append(old.visible and old.mesh != null)
	ack = rt.adopt_records([row], {ID:b})
	checks.append(not is_instance_valid(first) and ack[0].sha256 == "second")
	checks.append(rt.live_record_summary().overlay_sha256 != initial.overlay_sha256)
	checks.append(rt._record_edits[ID].holder.get_child(0).mesh == b._meshes.surface)
	row.action = "deleted"
	ack = rt.adopt_records([row], {})
	checks.append(ack[0].draws == 0 and rt._record_edits.is_empty() and old.visible)
	row.original = ORIGINAL
	row.action = "disabled"
	rt.adopt_records([row], {})
	checks.append(not old.visible and old.mesh == null and rt._world.get_child_count() == 1)
	rt.adopt_records([row], {})
	checks.append(rt.live_record_summary().active_draws == 0 and rt.live_record_summary().original_draws == 0)
	print(JSON.stringify({"suite":"resident_record_edits","checks":checks}))
	quit(1 if checks.has(false) else 0)
