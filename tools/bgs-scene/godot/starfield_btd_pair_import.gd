extends RefCounted
## Explicit diagnostic consumer for same-source Starfield BTDB v6 LOD0 cells.
## No I/O, worker wiring, scene/world placement, or engine altitude inference.
const Admission = preload("res://scene_json_admission.gd")
const Bounds = preload("res://skyrim_terrain_import.gd")
const SIDE := 128
const WIDTH := 2 * SIDE
const MAX_PACKET := 256 * 1024
const MAX_SOURCE := 8 * 1024 * 1024
const SCHEMA := "bgs-scene-starfield-btd-cell/v1"
const DATA_KEYS := ["schema", "game", "version", "lod", "cell_xy", "file_cell_xy", "file_cell_origin_xy", "sample_shape", "sample_order", "header_range", "cell_header_range", "location", "compressed_sha256", "height_u16le_sha256", "height_codes", "scope", "source", "provider_scope"]

static func _reject(code: String, field: String) -> Dictionary:
	return {"ok":false, "mesh":null, "error":{"code":code,"field":field}}

static func _keys(value: Variant, names: Array) -> bool:
	if not value is Dictionary or value.size() != names.size(): return false
	for field in names:
		if not value.has(field): return false
	return true

static func _hash(value: Variant) -> bool:
	if not value is String or value.length() != 64: return false
	for c in value:
		if not "0123456789abcdef".contains(c): return false
	return true

static func _sha(bytes: PackedByteArray) -> String:
	var hash := HashingContext.new()
	hash.start(HashingContext.HASH_SHA256)
	hash.update(bytes)
	return hash.finish().hex_encode()

static func _xy(value: Variant, expected: Vector2i) -> bool:
	return Bounds._float_tuple(value, 2) and value[0] == expected.x and value[1] == expected.y

static func _cell(bytes: PackedByteArray, cell: Vector2i, expected_key: String, expected_source_sha256: String, label: String) -> Dictionary:
	var a := Admission.new().admit(bytes, MAX_PACKET)
	if not a.ok: return _reject(a.error.code, label + "." + a.error.path)
	var e: Variant = a.value
	if not _keys(e,["command","ok","data","error"]) or e.command != "inspect-btd-cell" or not e.ok is bool or not e.ok or e.error != null:
		return _reject("producer_envelope",label)
	var d: Variant = e.data
	if not _keys(d,DATA_KEYS) or d.schema != SCHEMA or d.game != "starfield" or not Bounds._is_uint(d.version,6,6) or not Bounds._is_uint(d.lod,0,0) or d.provider_scope != "frozen-root" or not d.scope is String or d.scope.is_empty() or d.scope.length() > 512:
		return _reject("producer_identity",label)
	var src: Variant = d.source
	if not _keys(src,["logical_path","physical_path","size","sha256"]) or src.logical_path != expected_key or src.sha256 != expected_source_sha256 or not Bounds._is_uint(src.size,1,MAX_SOURCE) or not src.physical_path is String or src.physical_path.length() > 4096 or not src.physical_path.is_absolute_path() or src.physical_path.begins_with("res://") or src.physical_path.begins_with("user://"):
		return _reject("source_identity",label+".source")
	var file_cell := cell + Vector2i(2,2)
	if not _xy(d.cell_xy,cell) or not _xy(d.file_cell_xy,file_cell) or not _xy(d.file_cell_origin_xy,Vector2i(-2,-2)) or not _xy(d.sample_shape,Vector2i(SIDE,SIDE)) or d.sample_order != "row-major: increasing X in each row, increasing Y between rows":
		return _reject("cell_identity",label+".cell_xy")
	if not Bounds._float_tuple(d.header_range,2) or d.header_range[0] >= d.header_range[1] or not Bounds._float_tuple(d.cell_header_range,2) or d.cell_header_range[0] > d.cell_header_range[1] or d.cell_header_range[0] < d.header_range[0] or d.cell_header_range[1] > d.header_range[1]:
		return _reject("header_range",label+".header_range")
	var l: Variant = d.location
	var slot := file_cell.y * 5 + file_cell.x
	const TABLE_BASE := 44 + (8 + 32 + 2 * 128) * 25
	if not _keys(l,["cell_header_range_offset","directory_offset","directory_entries","chunk_index","compressed_offset","compressed_bytes","inflated_bytes","height_plane_offset_in_frame","height_plane_bytes"]) or not Bounds._is_uint(l.directory_offset,TABLE_BASE+4,TABLE_BASE+4*2048) or (int(l.directory_offset)-TABLE_BASE)%4 != 0:
		return _reject("location",label+".location")
	var cell_header_offset := int(l.directory_offset) - (8 + 32 + 2 * 128) * 25 + slot * 8
	if not Bounds._is_uint(l.cell_header_range_offset,cell_header_offset,cell_header_offset) or not Bounds._is_uint(l.directory_entries,39,39) or not Bounds._is_uint(l.chunk_index,slot+14,slot+14) or not Bounds._is_uint(l.compressed_offset,int(l.directory_offset)+39*8,int(src.size)) or not Bounds._is_uint(l.compressed_bytes,1,65536+128) or int(l.compressed_offset)+int(l.compressed_bytes) > int(src.size) or not Bounds._is_uint(l.inflated_bytes,65536,65536) or not Bounds._is_uint(l.height_plane_offset_in_frame,0,0) or not Bounds._is_uint(l.height_plane_bytes,32768,32768) or not _hash(d.compressed_sha256):
		return _reject("location",label+".location")
	if not d.height_codes is Array or d.height_codes.size() != SIDE*SIDE:
		return _reject("height_count",label+".height_codes")
	var words := PackedByteArray(); words.resize(2*SIDE*SIDE)
	for i in SIDE*SIDE:
		var value: Variant = d.height_codes[i]
		if not Bounds._is_uint(value,0,65535): return _reject("height_value",label+".height_codes[%d]" % i)
		words.encode_u16(2*i,int(value))
	if not _hash(d.height_u16le_sha256) or _sha(words) != d.height_u16le_sha256:
		return _reject("height_hash",label+".height_u16le_sha256")
	return {"ok":true,"source":src,"header":d.header_range,"cell_header":d.cell_header_range,"location":l,"compressed_sha256":d.compressed_sha256,"words":words}

## Each caller pins the expected source logical key and raw BTD SHA-256.
## West/east order is mandatory. Coordinates, triangulation and Y are diagnostic only.
static func import_east_pair(west_bytes: PackedByteArray, east_bytes: PackedByteArray, expected_key: String, expected_source_sha256: String, west_xy: Vector2i) -> Dictionary:
	if not Bounds._logical_key(expected_key,"terrain/",".btd") or not _hash(expected_source_sha256): return _reject("expected_source","expected_source")
	if west_xy.x < -2 or west_xy.x >= 2 or west_xy.y < -2 or west_xy.y > 2: return _reject("expected_pair","west_xy")
	var east_xy := west_xy + Vector2i(1,0)
	var west := _cell(west_bytes,west_xy,expected_key,expected_source_sha256,"west")
	if not west.ok: return west
	var east := _cell(east_bytes,east_xy,expected_key,expected_source_sha256,"east")
	if not east.ok: return east
	if west.source != east.source or west.header != east.header: return _reject("source_mismatch","pair.source/header")
	if west.location.directory_offset != east.location.directory_offset or int(west.location.compressed_offset) + int(west.location.compressed_bytes) != int(east.location.compressed_offset):
		return _reject("chunk_mismatch","pair.location")
	var result := _mesh_region([west.words,east.words],Vector2i(2,1))
	if not result.ok: return result
	result.merge({"source":west.source,"cell_xy":[west_xy,east_xy],"header_range":west.header,"cell_header_ranges":[west.cell_header,east.cell_header],"seam_quads":SIDE-1})
	return result

## Packets MUST be row-major from southwest, increasing X first and then Y.
## Each packet's actual cell/file coordinates must agree with its expected slot.
static func import_region(packets: Array[PackedByteArray], expected_key: String, expected_source_sha256: String, southwest_xy: Vector2i, shape: Vector2i) -> Dictionary:
	var prepared := _prepare_region(packets,expected_key,expected_source_sha256,southwest_xy,shape)
	if not prepared.ok: return prepared
	return _publish_region(prepared,southwest_xy,shape)

# Internal preparation reused by the explicitly paired surface importer. No mesh allocation.
static func _prepare_region(packets: Array[PackedByteArray], expected_key: String, expected_source_sha256: String, southwest_xy: Vector2i, shape: Vector2i) -> Dictionary:
	if not Bounds._logical_key(expected_key,"terrain/",".btd") or not _hash(expected_source_sha256): return _reject("expected_source","expected_source")
	# Check each operand before addition/multiplication or buffer allocation.
	if shape.x < 1 or shape.y < 1 or shape.x > 5 or shape.y > 5 or southwest_xy.x < -2 or southwest_xy.x > 2 or southwest_xy.y < -2 or southwest_xy.y > 2 or southwest_xy.x+shape.x > 3 or southwest_xy.y+shape.y > 3:
		return _reject("expected_region","southwest_xy/cell_shape")
	if packets.size() != shape.x*shape.y: return _reject("packet_count","packets")
	for i in packets.size():
		if packets[i].is_empty() or packets[i].size() > MAX_PACKET: return _reject("json_bytes","packets[%d]" % i)
	var words: Array = []; var coords: Array = []; var ranges: Array = []; var frames: Array = []
	var source: Dictionary = {}; var header: Array = []; var last: Dictionary = {}
	for row in shape.y:
		for col in shape.x:
			var i := row*shape.x+col
			var xy := southwest_xy+Vector2i(col,row)
			var c := _cell(packets[i],xy,expected_key,expected_source_sha256,"packets[%d]" % i)
			if not c.ok: return c
			if i == 0:
				source = c.source; header = c.header
			else:
				if c.source != source or c.header != header: return _reject("source_mismatch","packets[%d].source/header" % i)
				var gap := int(c.location.chunk_index) - int(last.chunk_index) - 1
				var bytes_between := int(c.location.compressed_offset) - int(last.compressed_offset) - int(last.compressed_bytes)
				if c.location.directory_offset != last.directory_offset or bytes_between < gap or bytes_between > gap*(65536+128):
					return _reject("chunk_mismatch","packets[%d].location" % i)
			last = c.location
			words.append(c.words); coords.append(xy); ranges.append(c.cell_header)
			frames.append({"directory_offset":int(last.directory_offset),"directory_entries":int(last.directory_entries),"chunk_index":int(last.chunk_index),"compressed_offset":int(last.compressed_offset),"compressed_bytes":int(last.compressed_bytes),"inflated_bytes":int(last.inflated_bytes),"compressed_sha256":c.compressed_sha256})
	return {"ok":true,"words":words,"frame_pins":frames,"source":source,"cell_xy":coords,"header_range":header,"cell_header_ranges":ranges}

static func _publish_region(p: Dictionary, southwest_xy: Vector2i, shape: Vector2i) -> Dictionary:
	var result := _mesh_region(p.words,shape)
	if not result.ok: return result
	result.merge({"source":p.source,"cell_xy":p.cell_xy,"southwest_xy":southwest_xy,"cell_shape":shape,"header_range":p.header_range,"cell_header_ranges":p.cell_header_ranges})
	return result

static func _mesh_region(cells: Array, shape: Vector2i) -> Dictionary:
	var width := shape.x*SIDE; var height := shape.y*SIDE
	var joined := PackedByteArray(); var vertices := PackedVector3Array(); var indices := PackedInt32Array()
	if joined.resize(2*width*height)!=OK or vertices.resize(width*height)!=OK or indices.resize(6*(width-1)*(height-1))!=OK:
		return _reject("mesh_construction","arrays")
	for y in height:
		@warning_ignore("integer_division")
		var tile_row := y / SIDE
		for x in width:
			@warning_ignore("integer_division")
			var tile_col := x / SIDE
			var raw: PackedByteArray = cells[tile_row*shape.x+tile_col]
			var code := raw.decode_u16(2*((y%SIDE)*SIDE+x%SIDE))
			var i := width*y+x
			joined.encode_u16(2*i,code)
			vertices[i] = Vector3(x,float(code)/65535.0,-y)
	for y in height-1:
		for x in width-1:
			var i := y*width+x
			var j := 6*(y*(width-1)+x)
			indices[j] = i; indices[j+1] = i+width; indices[j+2] = i+1
			indices[j+3] = i+1; indices[j+4] = i+width; indices[j+5] = i+width+1
	var arrays: Array = []; arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices; arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
	if mesh.get_surface_count() != 1: return _reject("mesh_construction","mesh")
	return {"ok":true,"mesh":mesh,"error":null,"sample_shape":Vector2i(width,height),"source_words_u16le":joined,"height_u16le_sha256":_sha(joined),"scope":"Diagnostic sample lattice only: X=column, Y=u16/65535, Z=-row; not engine coordinates or world Z"}
