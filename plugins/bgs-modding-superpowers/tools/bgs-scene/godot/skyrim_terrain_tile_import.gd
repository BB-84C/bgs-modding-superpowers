extends RefCounted
## Opt-in, one BS100 tile. No file reads, scene nodes, or LOD/budget decisions.
const Land = preload("res://skyrim_terrain_import.gd")
const Water = preload("res://skyrim_water_diagnostic_import.gd")

static func _reject(code: String, detail: Variant = null) -> Dictionary:
	return {"ok":false, "status":"rejected", "land":null, "water_shapes":[], "error":{"code":code,"detail":detail}}

## Both native packets must be provided, including a successful no-water packet
## when the source has no WATER branch. Constructed meshes stay private until
## both imports and their cross-packet source and branch checks succeed.
static func import_tile(land_bytes: PackedByteArray, water_bytes: PackedByteArray, expected_game: String,
		tile_offset_native_xyz: Vector3, center_native_xyz: Vector3, units_per_native_unit: float) -> Dictionary:
	if land_bytes.is_empty(): return _reject("missing_land_packet")
	if water_bytes.is_empty(): return _reject("missing_water_packet")
	# Both importers validate their command, schema and edition against this same
	# caller-selected edition, and use the identical native placement arguments.
	var land := Land.import_land(land_bytes, expected_game, tile_offset_native_xyz, center_native_xyz, units_per_native_unit)
	if not land.ok: return _reject("land_rejected", land.error)
	var water := Water.import_water(water_bytes, expected_game, tile_offset_native_xyz, center_native_xyz, units_per_native_unit)
	if not water.ok: return _reject("water_rejected", water.error)
	for field in ["logical_path","sha256","size"]:
		if land.source[field] != water.source[field]: return _reject("source_mismatch", field)
	# The validated land receipt exposes WATER root and original shape-block
	# order as ignored_water; it does not establish segment rows or water geometry.
	var binding: Variant = land.ignored_water
	if water.status == "no_water_branch":
		if binding != null: return _reject("water_binding_mismatch", "land has a WATER branch")
	else:
		if binding == null or binding.shape_blocks.size() != water.shapes.size():
			return _reject("water_binding_mismatch", "shape roster")
		for i in water.shapes.size():
			var s: Dictionary = water.shapes[i]
			if s.water_root_block != binding.root_block or s.shape_block != binding.shape_blocks[i]:
				return _reject("water_binding_mismatch", "root or shape order")
	return {"ok":true,"status":water.status,"edition":expected_game,
		"source":{"logical_path":land.source.logical_path, "sha256":land.source.sha256, "size":int(land.source.size)},
		"land":land,"water_shapes":water.shapes,"error":null}
