extends SceneTree
## Acceptance driver: use r278's exact source lanes; the second REFR is synthetic.
var _library: Script
var _fixture: Dictionary
var _events: Array[Dictionary] = []
var _reads: int = 0
var _calls: int = 0
var _fault: String = ""
var _key: String
var _out: String
var _done := false

func _initialize() -> void:
	call_deferred("_run")

func _expect(ok: bool, message: String) -> bool:
	if ok:
		return true
	if not _done:
		_done = true
		printerr("CELL_RESIDENCY_FAIL ", message)
		quit(2)
	return false

func _asset(resource_key: String) -> Dictionary:
	_calls += 1
	if _fault == "missing":
		return {"ok": false}
	if _fault == "malformed":
		return {"ok": true, "vertices": PackedVector3Array([Vector3.ZERO])}
	var raw: Dictionary = {}
	for name in ["xyz", "uv", "index"]:
		var lane: Dictionary = _fixture.lanes[name]
		var bytes := FileAccess.get_file_as_bytes(lane.path)
		_reads += 1
		if bytes.size() != int(lane.bytes) or _sha(bytes) != lane.sha256:
			return {"ok": false}
		raw[name] = bytes
	var positions: PackedVector3Array = raw.xyz.to_vector3_array()
	if _fault == "hash-mismatch":
		positions[0] += Vector3.ONE
	return {"ok": true, "vertices": positions, "uv": raw.uv.to_vector2_array(), "indices": raw.index.to_int32_array()}

func _transform(source: Dictionary) -> Transform3D:
	var b: Array = source.basis
	return Transform3D(Basis(_vec(b[0]), _vec(b[1]), _vec(b[2])), _vec(source.origin))

func _vec(a: Array) -> Vector3:
	return Vector3(a[0], a[1], a[2])

func _record(name: String, controller: RefCounted) -> void:
	_events.append({"name": name, "snapshot": controller.snapshot(), "calls": _calls, "reads": _reads})

func _node(parent: Node3D, id: String) -> MeshInstance3D:
	for child in parent.get_children():
		if child.get_meta("instance_id", "") == id:
			return child
	return null

func _hashes(n: MeshInstance3D) -> Dictionary:
	var a: Array = n.mesh.surface_get_arrays(0)
	return {"xyz": _sha(a[Mesh.ARRAY_VERTEX].to_byte_array()), "uv": _sha(a[Mesh.ARRAY_TEX_UV].to_byte_array()), "index": _sha(a[Mesh.ARRAY_INDEX].to_byte_array())}

func _sha(b: PackedByteArray) -> String:
	var h := HashingContext.new()
	h.start(HashingContext.HASH_SHA256)
	h.update(b)
	return h.finish().hex_encode()

func _run() -> void:
	var args := OS.get_cmdline_user_args()
	if not _expect(args.size() == 3 and DisplayServer.get_name() == "headless" and RenderingServer.get_rendering_device() == null and not RenderingServer.is_render_loop_enabled(), "owned headless fixture, module and receipt required"): return
	var data: Variant = JSON.parse_string(FileAccess.get_file_as_string(args[0]))
	_library = load(args[1])
	_out = args[2]
	if not _expect(data is Dictionary and _library != null and not FileAccess.file_exists(_out), "input fixture, module, exclusive receipt"): return
	_fixture = data
	_key = _fixture.resource_key
	var target := Node3D.new()
	root.add_child(target)
	var camera := Camera3D.new()
	root.add_child(camera)
	camera.current = true
	var actual_pose := _transform(_fixture)
	var synthetic_pose := actual_pose.translated(Vector3(31, 1, -4))
	var absent := "b".repeat(64)
	var cells := {
		"north-test": [{"id": "synthetic-second-instance", "resource": _key, "transform": synthetic_pose}],
		"true-south": [{"id": "original-south-instance", "resource": _key, "transform": actual_pose}],
		"known-missing": [{"id": "missing-instance", "resource": absent, "transform": Transform3D.IDENTITY}],
	}
	var manager: RefCounted = _library.new()
	if not _expect(manager.configure(target, cells, _asset).ok, "valid declarative cells accepted"): return
	if not _expect(not manager.configure(target, cells, _asset).ok, "reconfigure refused"): return
	camera.position.z = -20
	if not _expect(manager.set_needed_cells(_demand(camera)).ok, "first instance loaded on north approach"): return
	var n := _node(target, "synthetic-second-instance")
	if not _expect(n != null and n.is_inside_tree() and n.transform == synthetic_pose and _calls == 1 and _reads == 3, "synthetic instance has its own pose and one read set"): return
	var first_node := n.get_instance_id()
	var first_mesh := n.mesh.get_instance_id()
	var weak_node : WeakRef = weakref(n)
	var weak_mesh : WeakRef = weakref(n.mesh)
	var expected: Dictionary = {}
	for lane in _fixture.lanes:
		expected[lane] = _fixture.lanes[lane].sha256
	if not _expect(_hashes(n) == expected, "first ArrayMesh returns exact source XYZ UV index"): return
	_record("north-synthetic-only", manager)
	camera.position.z = 0
	if not _expect(manager.set_needed_cells(_demand(camera)).ok, "both adjacent cells demanded"): return
	var south := _node(target, "original-south-instance")
	if not _expect(south != null and south.get_instance_id() != first_node and south.transform == actual_pose and south.transform != synthetic_pose and south.mesh.get_instance_id() == first_mesh, "two distinct instances in different cells must share the same actual ArrayMesh"): return
	var south_id := south.get_instance_id()
	var south_ref : WeakRef = weakref(south)
	if not _expect(manager.snapshot().resources[_key].users == 2 and _calls == 1 and _reads == 3, "one mesh and two refs, no second allocation or I/O"): return
	_record("boundary-shares-arraymesh", manager)
	if not _expect(manager.set_needed_cells(["true-south", "north-test", "north-test"]).ok and _calls == 1 and _reads == 3 and _node(target, "original-south-instance").get_instance_id() == south_id, "idempotent repeated set even when reordered and duplicated"): return
	camera.position.z = 20
	if not _expect(manager.set_needed_cells(_demand(camera)).ok, "south retains only the original placement"): return
	await process_frame
	await process_frame
	if not _expect(weak_node.get_ref() == null and not is_instance_id_valid(first_node) and weak_mesh.get_ref() != null and is_instance_id_valid(first_mesh) and south_ref.get_ref() != null and south.is_inside_tree() and south.mesh.get_instance_id() == first_mesh and manager.snapshot().resources[_key].users == 1 and _calls == 1, "first retirement frees only the node while the real neighbor still owns the same mesh"): return
	_record("north-unloaded-mesh-survives", manager)
	var keep: Dictionary = manager.snapshot()
	if not _expect(manager.set_needed_cells(["unknown-cell"]).error.code == "unknown_cell" and _calls == 1 and manager.snapshot() == keep, "unknown cell fails without loader or mutation"): return
	for item in [["missing", "asset_unavailable"], ["malformed", "invalid_mesh"], ["hash-mismatch", "content_mismatch"]]:
		_fault = item[0]
		var result: Dictionary = manager.set_needed_cells(["known-missing"])
		if not _expect(not result.ok and result.error.code == item[1] and manager.snapshot() == keep and _node(target, "original-south-instance").mesh.get_instance_id() == first_mesh, "bad asset fails closed: "+_fault): return
		_record("refused-"+_fault, manager)
	_fault = ""
	if not _expect(manager.set_needed_cells([]).ok and target.get_child_count() == 0, "last holder detached"): return
	await process_frame
	await process_frame
	if not _expect(south_ref.get_ref() == null and weak_mesh.get_ref() == null and not is_instance_id_valid(south_id) and not is_instance_id_valid(first_mesh) and manager.snapshot().resources.is_empty(), "last holder releases actual mesh and node, weak refs and IDs invalid"): return
	_record("last-holder-released", manager)
	if not _expect(manager.set_needed_cells(_demand(camera)).ok and _calls == 5 and _reads == 9, "reload reads exact source again after last holder instead of using stale cache"): return
	var fresh := _node(target, "original-south-instance")
	if not _expect(fresh != null and fresh.get_instance_id() != south_id and fresh.mesh.get_instance_id() != first_mesh and _hashes(fresh) == expected and fresh.transform == actual_pose, "reconstructed resource/instance IDs are fresh, arrays and source pose unchanged"): return
	_record("reload-new-identities-identical-bytes", manager)
	if not _expect(manager.set_needed_cells([]).ok, "final cleanup"): return
	await process_frame
	await process_frame
	var f := FileAccess.open(_out, FileAccess.WRITE)
	if not _expect(f != null, "write receipt"): return
	f.store_string(JSON.stringify({"schema":"cell-residency-279-headless/v1", "ok":true, "no_device":true, "pid":OS.get_process_id(), "camera_id":camera.get_instance_id(), "source_is_real_r278_south":true, "second_instance_is_synthetic":true, "resource_key":_key, "lanes":expected, "events":_events}, "\t")+"\n")
	f.close()
	_done = true
	print("CELL_RESIDENCY_OK")
	quit(0)

func _demand(camera: Camera3D) -> Array:
	var cells: Array = []
	if camera.global_position.z <= 5: cells.append("north-test")
	if camera.global_position.z >= -5: cells.append("true-south")
	return cells
