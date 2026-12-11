extends RefCounted
## Opt-in main-thread residency for caller-defined cell sets. No camera, file or game policy.

var _parent: Node3D
var _cells: Dictionary = {}
var _source: Callable
var _active: Dictionary = {}
var _pool: Dictionary = {}
var _busy := false
var _configured := false


func configure(parent: Node3D, cells: Dictionary, source: Callable) -> Dictionary:
	if not _main_thread():
		return _fail("wrong_thread")
	if _configured:
		return _fail("already_configured")
	if not is_instance_valid(parent) or not parent.is_inside_tree() or not source.is_valid():
		return _fail("invalid_configuration")
	var ids: Dictionary = {}
	for cell in cells:
		if not _id(cell) or not cells[cell] is Array:
			return _fail("invalid_cell", cell)
		for placement in cells[cell]:
			if not placement is Dictionary or not _id(placement.get("id")) or not _content_key(placement.get("resource")) or not placement.get("transform") is Transform3D:
				return _fail("invalid_placement", cell)
			var pose: Transform3D = placement.transform
			if not pose.is_finite() or ids.has(placement.id):
				return _fail("invalid_placement", placement.id)
			ids[placement.id] = true
	_parent = parent
	_cells = cells.duplicate(true)
	_source = source
	_configured = true
	return {"ok": true}


func set_needed_cells(cells: Array) -> Dictionary:
	if not _main_thread():
		return _fail("wrong_thread")
	if _busy:
		return _fail("busy")
	if not _configured or not is_instance_valid(_parent) or not _parent.is_inside_tree() or _parent.is_queued_for_deletion():
		return _fail("unavailable_parent")
	var wanted: Dictionary = {}
	var counts: Dictionary = {}
	var consulted: Dictionary = {}
	for cell in cells:
		if not _id(cell) or not _cells.has(cell):
			return _fail("unknown_cell", cell)
		if consulted.has(cell):
			continue
		consulted[cell] = true
		for placement in _cells[cell]:
			wanted[placement.id] = {"placement": placement, "cell": cell}
			counts[placement.resource] = int(counts.get(placement.resource, 0)) + 1
	if _same_members(wanted):
		return {"ok": true, "changed": false}
	_busy = true
	var result := _apply(wanted, counts)
	_busy = false
	return result


func _apply(wanted: Dictionary, counts: Dictionary) -> Dictionary:
	# Validate/build all missing resources before touching current scene or cache.
	# Failed callbacks can still have performed I/O; staged meshes do not escape.
	var next_pool: Dictionary = {}
	for resource in counts:
		var mesh: ArrayMesh
		if _pool.has(resource):
			mesh = _pool[resource].mesh
		else:
			if not _source.is_valid():
				return _fail("asset_unavailable", resource)
			var result := _load_mesh(resource)
			if not result.ok:
				return result
			mesh = result.mesh
		next_pool[resource] = {"mesh": mesh, "users": counts[resource]}
	if not is_instance_valid(_parent) or not _parent.is_inside_tree() or _parent.is_queued_for_deletion():
		return _fail("unavailable_parent")
	for id in _active.keys():
		if not wanted.has(id):
			var node: MeshInstance3D = _active[id].node
			_active.erase(id)
			_parent.remove_child(node)
			node.queue_free()
	for id in wanted:
		if not _active.has(id):
			var row: Dictionary = wanted[id]
			var placement: Dictionary = row.placement
			var node := MeshInstance3D.new()
			node.set_meta("instance_id", id)
			node.mesh = next_pool[placement.resource].mesh
			node.transform = placement.transform
			_parent.add_child(node)
			_active[id] = {"node": node, "resource": placement.resource, "cell": row.cell}
	_pool = next_pool
	return {"ok": true, "changed": true}


func snapshot() -> Dictionary:
	# Return scalars only, never references that could keep an unloaded mesh alive.
	var instances: Dictionary = {}
	var resources: Dictionary = {}
	for id in _active:
		var row: Dictionary = _active[id]
		var node: MeshInstance3D = row.node
		instances[id] = {"cell": row.cell, "resource": row.resource, "node_id": node.get_instance_id(), "in_tree": node.is_inside_tree()}
	for resource in _pool:
		var row: Dictionary = _pool[resource]
		resources[resource] = {"mesh_id": row.mesh.get_instance_id(), "users": row.users}
	return {"instances": instances, "resources": resources}


func _same_members(wanted: Dictionary) -> bool:
	if _active.size() != wanted.size():
		return false
	for id in wanted:
		if not _active.has(id):
			return false
	return true


func _load_mesh(resource: String) -> Dictionary:
	var payload: Variant = _source.call(resource)
	if not payload is Dictionary or payload.get("ok") != true:
		return _fail("asset_unavailable", resource)
	var vertices: Variant = payload.get("vertices")
	var uv: Variant = payload.get("uv", PackedVector2Array())
	var indices: Variant = payload.get("indices", PackedInt32Array())
	if not vertices is PackedVector3Array or not uv is PackedVector2Array or not indices is PackedInt32Array:
		return _fail("invalid_mesh", resource)
	if vertices.size() < 3 or (not uv.is_empty() and uv.size() != vertices.size()) or (indices.size() if not indices.is_empty() else vertices.size()) % 3 != 0:
		return _fail("invalid_mesh", resource)
	for point: Vector3 in vertices:
		if not point.is_finite():
			return _fail("invalid_mesh", resource)
	for tex_coord: Vector2 in uv:
		if not tex_coord.is_finite():
			return _fail("invalid_mesh", resource)
	for index: int in indices:
		if index < 0 or index >= vertices.size():
			return _fail("invalid_mesh", resource)
	if mesh_key(vertices, uv, indices) != resource:
		return _fail("content_mismatch", resource)
	var surface: Array = []
	surface.resize(Mesh.ARRAY_MAX)
	surface[Mesh.ARRAY_VERTEX] = vertices
	if not uv.is_empty():
		surface[Mesh.ARRAY_TEX_UV] = uv
	if not indices.is_empty():
		surface[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, surface)
	if mesh.get_surface_count() != 1:
		return _fail("invalid_mesh", resource)
	return {"ok": true, "mesh": mesh}


static func mesh_key(vertices: PackedVector3Array, uv := PackedVector2Array(), indices := PackedInt32Array()) -> String:
	# Hash wire is sorted by lane and includes lane roles, not just the concatenated bytes.
	var wire := ""
	if not indices.is_empty():
		wire += "index=" + _sha(indices.to_byte_array()) + ";"
	if not uv.is_empty():
		wire += "uv=" + _sha(uv.to_byte_array()) + ";"
	wire += "xyz=" + _sha(vertices.to_byte_array()) + ";"
	return _sha(wire.to_ascii_buffer())


static func _sha(bytes: PackedByteArray) -> String:
	var hash := HashingContext.new()
	hash.start(HashingContext.HASH_SHA256)
	hash.update(bytes)
	return hash.finish().hex_encode()


static func _id(value: Variant) -> bool:
	return value is String and not value.is_empty()


static func _content_key(value: Variant) -> bool:
	return value is String and value.length() == 64 and value.is_valid_hex_number(false) and value == value.to_lower()


static func _main_thread() -> bool:
	return OS.get_thread_caller_id() == OS.get_main_thread_id()


static func _fail(code: String, detail: Variant = null) -> Dictionary:
	return {"ok": false, "error": {"code": code, "detail": detail}}
