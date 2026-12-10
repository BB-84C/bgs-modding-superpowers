extends RefCounted
## Read-only, Fallout 4 BS130 land envelope consumer. Does not open source
## paths, resolve placement, launch native tools, or select render materials.
const JsonAdmission = preload("res://scene_json_admission.gd")
const TerrainMesh = preload("res://skyrim_terrain_import.gd")
const SCHEMA := "bgs-scene-fo4-terrain-land/v1"
const GAME := "fallout4"
const MAX_JSON_BYTES := 16 * 1024 * 1024
const MAX_BS130_VERTICES := 65535
const MAX_BS130_TRIANGLES := 2000000

static func _take_block(used: Dictionary, id: Variant) -> bool:
	if not TerrainMesh._is_uint(id,0,199999) or used.has(int(id)): return false
	used[int(id)] = true
	return true

static func _binding(data: Dictionary) -> bool:
	var used: Dictionary = {}
	for k in ["root_block", "land_block", "bound_block", "shader_block", "texture_set_block"]:
		if not _take_block(used,data.get(k)): return false
	if not TerrainMesh._is_uint(data.get("shader_subtype"),18,18) or not data.has("ignored_water"): return false
	var water: Variant = data.ignored_water
	if water != null:
		if not water is Dictionary or water.get("status") != "unsupported_not_decoded" or not _take_block(used,water.get("root_block")): return false
		for k in ["shape_blocks","effect_blocks"]:
			var ids: Variant = water.get(k)
			if not ids is Array or ids.is_empty() or ids.size()>64: return false
			for id in ids:
				if not _take_block(used,id): return false
	var opaque: Variant = data.get("unknown_vertex_word")
	return opaque is Dictionary and TerrainMesh._is_uint(opaque.get("byte_offset"),6,6) and TerrainMesh._is_uint(opaque.get("byte_width"),2,2) and opaque.get("status")=="not_interpreted_or_exported"

static func _textures(data: Dictionary) -> bool:
	var keys: Variant = data.get("texture_keys")
	var slots: Variant = data.get("texture_slots")
	if not keys is Array or not slots is Array or keys.size()!=10 or slots.size()!=10: return false
	for i in 10:
		var raw: Variant = slots[i]
		if not raw is String: return false
		if raw.is_empty():
			if i<2 or keys[i]!=null: return false
		else:
			var canonical: String = raw.replace("\\","/").to_lower().trim_prefix("data/")
			if not TerrainMesh._logical_key(keys[i],"textures/",".dds") or keys[i]!=canonical: return false
	var flags: Variant=data.get("shader_flags")
	return flags is Array and flags.size()==2 and TerrainMesh._is_uint(flags[0],0,4294967295) and TerrainMesh._is_uint(flags[1],0,4294967295) and TerrainMesh._float_tuple(data.get("shader_uv_offset"),2) and TerrainMesh._float_tuple(data.get("shader_uv_scale"),2)

## The offset/center are caller-provided native coordinates, not inferred
## from file names, ESMs or world records. A refusal never supplies a mesh.
static func import_land(bytes: PackedByteArray, expected_game: String, tile_offset_native_xyz: Vector3, center_native_xyz: Vector3, units_per_native_unit: float) -> Dictionary:
	if expected_game!=GAME:
		return TerrainMesh._error("unsupported_game","expected_game","Select the explicit fallout4 BS130 line")
	if not tile_offset_native_xyz.is_finite() or not center_native_xyz.is_finite() or not is_finite(units_per_native_unit) or units_per_native_unit<=0:
		return TerrainMesh._error("invalid_placement","placement","Offset and center must be finite; scale must be finite and positive")
	var checked: Dictionary = JsonAdmission.new().admit(bytes,MAX_JSON_BYTES)
	if not checked.ok:
		return TerrainMesh._error(checked.error.code,checked.error.path,checked.error.message)
	var env: Variant=checked.value
	if not env is Dictionary or not env.get("ok") is bool or env.ok!=true or env.get("command")!="inspect-land" or not env.has("error") or env.error!=null or not env.get("data") is Dictionary:
		return TerrainMesh._error("producer_envelope","envelope","Requires one successful inspect-land envelope")
	var data: Dictionary=env.data
	if data.get("schema")!=SCHEMA or data.get("game")!=GAME or not TerrainMesh._is_uint(data.get("bs_version"),130,130):
		return TerrainMesh._error("producer_identity","data.schema/game/bs_version","Requires the Fallout 4-only BS130 terrain envelope")
	if not TerrainMesh._source(data.get("source")) or not _binding(data) or not _textures(data):
		return TerrainMesh._error("producer_binding","data.binding","Invalid source, ten texture slots, BS130 opaque word or WATER binding")
	return TerrainMesh._build_admitted_land(data,tile_offset_native_xyz,center_native_xyz,units_per_native_unit,MAX_BS130_VERTICES,MAX_BS130_TRIANGLES,"BS130")
