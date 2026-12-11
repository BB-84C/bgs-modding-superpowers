extends RefCounted
## Read-only consumer of one native inspect-land stdout envelope. No file I/O,
## BTR/record parsing, world placement inference, textures or render setup.
const JsonAdmission = preload("res://scene_json_admission.gd")
const SCHEMA := "bgs-scene-skyrim-terrain-land/v1"
const GAMES := ["skyrim-se-classic", "skyrim-ng"]
const MAX_JSON_BYTES := 16 * 1024 * 1024
const MAX_BS100_COUNT := 65535
const MAX_F32 := 3.4028234663852886e38

static func _error(code: String, field: String, message: String) -> Dictionary:
	return {"ok":false, "mesh":null, "error":{"code":code, "field":field, "message":message}}

static func _is_number(value: Variant) -> bool:
	return (value is int or value is float) and is_finite(float(value))

static func _is_uint(value: Variant, lo: int, hi: int) -> bool:
	return _is_number(value) and float(value) >= lo and float(value) <= hi and floor(float(value)) == float(value)

static func _float_tuple(value: Variant, count: int) -> bool:
	if not value is Array or value.size() != count: return false
	for v in value:
		if not _is_number(v) or absf(float(v)) > MAX_F32: return false
	return true

static func _logical_key(value: Variant, prefix: String, extension: String) -> bool:
	if not value is String or not value.begins_with(prefix) or not value.ends_with(extension): return false
	for c in ["\\", ":", "*", "?", "\"", "<", ">", "|"]:
		if value.contains(c): return false
	for c in value.length():
		if value.unicode_at(c) < 32: return false
	for part in value.split("/", true):
		if part.is_empty() or part == "." or part == "..": return false
	return true

static func _source(value: Variant) -> bool:
	if not value is Dictionary or not _logical_key(value.get("logical_path"), "meshes/terrain/", ".btr") or not _is_uint(value.get("size"), 1, 32 * 1024 * 1024): return false
	var digest: Variant = value.get("sha256")
	if not digest is String or digest.length() != 64: return false
	for i in digest.length():
		if not "0123456789abcdef".contains(digest[i]): return false
	return true

static func _binding(data: Dictionary) -> bool:
	var used: Dictionary = {}
	for k in ["root_block", "land_block", "bound_block", "shader_block", "texture_set_block"]:
		var id: Variant = data.get(k)
		if not _is_uint(id, 0, 199999) or used.has(int(id)): return false
		used[int(id)] = true
	if data.get("shader_subtype") != 18 or not data.has("ignored_water"): return false
	var water: Variant = data.ignored_water
	if water != null:
		if not water is Dictionary or water.get("status") != "unsupported_not_decoded" or not water.get("shape_blocks") is Array: return false
		if water.shape_blocks.is_empty() or water.shape_blocks.size() > 64: return false
		for raw in [water.get("root_block")] + water.shape_blocks:
			if not _is_uint(raw, 0, 199999) or used.has(int(raw)): return false
			used[int(raw)] = true
	var unknown: Variant = data.get("unknown_vertex_word")
	return unknown is Dictionary and unknown.get("byte_offset") == 12 and unknown.get("byte_width") == 4 and unknown.get("status") == "not_interpreted_or_exported"

static func _textures(data: Dictionary) -> bool:
	var keys: Variant = data.get("texture_keys")
	var slots: Variant = data.get("texture_slots")
	if not keys is Array or not slots is Array or keys.size() != 9 or slots.size() != 9: return false
	for i in 9:
		if not slots[i] is String: return false
		if slots[i].is_empty():
			if i < 2 or keys[i] != null: return false
		elif not _logical_key(keys[i], "textures/", ".dds"): return false
	return true

static func _matrix(value: Variant) -> bool:
	if not _float_tuple(value, 16): return false
	var v: Array = value
	if float(v[12]) != 0.0 or float(v[13]) != 0.0 or float(v[14]) != 0.0 or float(v[15]) != 1.0: return false
	var det: float = float(v[0]) * (v[5]*v[10] - v[6]*v[9]) - float(v[1]) * (v[4]*v[10] - v[6]*v[8]) + float(v[2]) * (v[4]*v[9] - v[5]*v[8])
	return is_finite(det) and det > 0.0

## The placement inputs are caller-supplied native coordinates, not absolute
## CELL/world guesses. The scalar is Godot units per native unit; no physical
## meter conversion is assumed. The source-to-Godot axis map has determinant +1.
static func import_land(bytes: PackedByteArray, expected_game: String, tile_offset_native_xyz: Vector3, center_native_xyz: Vector3, units_per_native_unit: float) -> Dictionary:
	if not expected_game in GAMES:
		return _error("unsupported_game", "expected_game", "Select Classic or NG explicitly")
	if not tile_offset_native_xyz.is_finite() or not center_native_xyz.is_finite() or not is_finite(units_per_native_unit) or units_per_native_unit <= 0:
		return _error("invalid_placement", "placement", "Offset and center must be finite; scale must be finite and positive")
	var checked: Dictionary = JsonAdmission.new().admit(bytes, MAX_JSON_BYTES)
	if not checked.ok:
		return _error(checked.error.code, checked.error.path, checked.error.message)
	var env: Variant = checked.value
	if not env is Dictionary or not env.get("ok") is bool or env.ok != true or env.get("command") != "inspect-land" or not env.has("error") or env.error != null or not env.get("data") is Dictionary:
		return _error("producer_envelope", "envelope", "Requires one successful inspect-land envelope")
	var data: Dictionary = env.data
	if data.get("schema") != SCHEMA or data.get("game") != expected_game:
		return _error("producer_identity", "data.schema/game", "Unsupported schema or wrong edition")
	if not _source(data.get("source")) or not _binding(data) or not _textures(data):
		return _error("producer_binding", "data.binding", "Invalid source identity, land/ignored-water binding or texture slots")
	return _build_admitted_land(data, tile_offset_native_xyz, center_native_xyz, units_per_native_unit, MAX_BS100_COUNT, MAX_BS100_COUNT, "BS100")

## Shared CPU mesh construction. Call only after version-specific wire,
## source/binding/material and placement admission. No game dispatch here.
static func _build_admitted_land(data: Dictionary, tile_offset_native_xyz: Vector3, center_native_xyz: Vector3, units_per_native_unit: float, max_vertices: int, max_triangles: int, dialect: String) -> Dictionary:
	var vc: Variant = data.get("vertex_count")
	var tc: Variant = data.get("triangle_count")
	var p: Variant = data.get("positions")
	var u: Variant = data.get("uvs")
	var ix: Variant = data.get("indices")
	if not _is_uint(vc,3,max_vertices) or not _is_uint(tc,1,max_triangles) or not p is Array or not u is Array or not ix is Array or p.size() != int(vc) or u.size() != int(vc) or ix.size() != 3*int(tc):
		return _error("geometry_counts", "data.positions/uvs/indices", "Invalid " + dialect + " triangle counts or array lengths")
	var wire_matrix: Variant = data.get("source_world_matrix_row_major")
	if not _matrix(wire_matrix):
		return _error("source_matrix", "data.source_world_matrix_row_major", "Requires a finite positive-orientation affine source matrix")
	# Explicit scalar f64 arithmetic preserves the historical diagnostic sequence;
	# form Vector3 only after the final scale, to avoid early engine f32 narrowing.
	var m: Array = wire_matrix
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var indices := PackedInt32Array()
	vertices.resize(int(vc)); uvs.resize(int(vc)); indices.resize(ix.size())
	for i in int(vc):
		if not _float_tuple(p[i],3) or not _float_tuple(u[i],2):
			return _error("vertex_value", "data.positions/uvs[%d]" % i, "Invalid finite source XYZ or UV")
		var x := float(p[i][0]); var y := float(p[i][1]); var z := float(p[i][2])
		var px: float = (m[0]*x + m[1]*y + m[2]*z + m[3] + tile_offset_native_xyz.x - center_native_xyz.x) * units_per_native_unit
		var py: float = (m[8]*x + m[9]*y + m[10]*z + m[11] + tile_offset_native_xyz.z - center_native_xyz.z) * units_per_native_unit
		# Preserve positive zero (the historical matrix dot did not negate it).
		var pz: float = (m[4]*x + m[5]*y + m[6]*z + m[7] + tile_offset_native_xyz.y - center_native_xyz.y) * -units_per_native_unit
		if not is_finite(px) or not is_finite(py) or not is_finite(pz) or absf(px)>MAX_F32 or absf(py)>MAX_F32 or absf(pz)>MAX_F32:
			return _error("placed_vertex", "data.positions[%d]" % i, "Mapped XYZ exceeds finite packed precision")
		vertices[i] = Vector3(px,py,pz if pz != 0 else 0.0)
		uvs[i] = Vector2(u[i][0],u[i][1])
	for k in ix.size():
		if not _is_uint(ix[k],0,int(vc)-1):
			return _error("triangle_index", "data.indices[%d]" % k, "Index lies outside the admitted vertices")
		indices[k] = int(ix[k])
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	if mesh.get_surface_count() != 1:
		return _error("mesh_construction", "mesh", "Engine did not construct exactly one land surface")
	return {"ok":true, "mesh":mesh, "source":data.source, "texture_keys":data.texture_keys, "texture_slots":data.texture_slots,
		"ignored_water":data.ignored_water, "vertex_count":int(vc), "triangle_count":int(tc)}
