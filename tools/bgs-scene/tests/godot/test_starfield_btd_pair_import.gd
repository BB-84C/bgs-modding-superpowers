extends SceneTree

const MODULE := "res://starfield_btd_pair_import.gd"
const KEY := "terrain/settletheeleosretreatworld.btd"
const SOURCE_SHA := "06d7df4a86b2df865a941aaf2d9a72b2244ceebc414fcc109e76eb18b7b4cd0c"
const WIDTH := 256
const HEIGHT := 128
var checks := 0

func need(ok: bool, why: String) -> bool:
	if not ok:
		printerr("BTD_PAIR_FAILED ", why); quit(1); return false
	checks += 1
	return true

func sha(bytes: PackedByteArray) -> String:
	var hash := HashingContext.new()
	hash.start(HashingContext.HASH_SHA256); hash.update(bytes)
	return hash.finish().hex_encode()

func _initialize() -> void:
	if not need(DisplayServer.get_name() == "headless" and RenderingServer.get_rendering_device() == null, "no rendering device"): return
	var args := OS.get_cmdline_user_args()
	if not need(args.size() == 3, "two original CLI stdout and frozen 640x640 u16le"): return
	var left := FileAccess.get_file_as_bytes(args[0]); var right := FileAccess.get_file_as_bytes(args[1]); var frozen := FileAccess.get_file_as_bytes(args[2])
	if not need(sha(left) == "ea4fea60fb2be9368e1a4901b17acb7cae5cb9af255efff57c8139a8058d6d9f" and sha(right) == "571f8b3f6bd902e47c39f490c720035a76b1af9a6a17f1e7d5e8d3f61bd8ce4d" and sha(frozen) == "19f03fb4056f6c4b00c5226f5f5d5c99cba9ff3d00f489f59ab9b2b3678cd6d3", "exact real inputs"): return
	if not need(FileAccess.file_exists(MODULE), "real pair requires the missing explicit BTDB consumer"): return
	var importer: Script = load(MODULE)
	var pair: Dictionary = importer.import_east_pair(left, right, KEY, SOURCE_SHA, Vector2i(0, 0))
	if not need(pair.ok and pair.mesh is ArrayMesh and pair.source.sha256 == SOURCE_SHA and pair.source.logical_path == KEY and pair.cell_xy == [Vector2i.ZERO, Vector2i(1,0)] and pair.sample_shape == Vector2i(WIDTH, HEIGHT) and pair.header_range[0] == -500.0 and pair.header_range[1] == 1000.0, "actual pair and stable source identity "+str(pair.get("error"))): return
	var mesh: ArrayMesh = pair.mesh
	if not need(mesh.get_surface_count() == 1 and mesh.surface_get_primitive_type(0) == Mesh.PRIMITIVE_TRIANGLES and mesh.surface_get_material(0) == null, "one materialless actual triangle surface"): return
	var arrays := mesh.surface_get_arrays(0); var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]; var ix: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	if not need(vertices.size() == WIDTH * HEIGHT and ix.size() == 6 * (WIDTH-1) * (HEIGHT-1), "actual vertex/index bounds; no edge extrapolation"): return
	var words := PackedByteArray(); words.resize(WIDTH * HEIGHT * 2)
	var seams := PackedByteArray(); seams.resize(HEIGHT * 4)
	for y in HEIGHT:
		for x in WIDTH:
			var n := WIDTH*y+x; var u := frozen.decode_u16(2*((y+256)*640+x+256)); words.encode_u16(2*n,u)
			if vertices[n] != Vector3(x, float(u)/65535.0, -y):
				need(false, "actual XYZ at %d,%d differs from frozen" % [x,y]); return
			if x == 127 or x == 128: seams.encode_u16(4*y+2*(x-127),u)
	var crossing := 0
	for y in HEIGHT-1:
		for x in WIDTH-1:
			var n := y*WIDTH+x; var i := 6*(y*(WIDTH-1)+x)
			if ix.slice(i,i+6) != PackedInt32Array([n,n+WIDTH,n+1,n+1,n+WIDTH,n+WIDTH+1]):
				need(false, "actual triangle winding/diagonal at quad %d,%d" % [x,y]); return
			if ix[i]%WIDTH == 127 and ix[i+2]%WIDTH == 128: crossing += 1
	if not need(crossing == 127 and pair.seam_quads == crossing and pair.mesh.get_aabb().position.x == 0 and pair.mesh.get_aabb().end.x == 255 and pair.mesh.get_aabb().position.z == -127 and pair.mesh.get_aabb().end.z == 0, "127 cross-cell quads, exact grid footprint"): return
	if not need(pair.height_u16le_sha256 == sha(words) and pair.source_words_u16le == words, "both unmodified packed raw arrays and source order"): return
	var rejects := {}
	for name in ["schema","game","source","source_path","coordinate","file_coordinate","count","negative","fractional","too_large","hash","broken_second","location","duplicate_key"]:
		var d: Dictionary = JSON.parse_string(right.get_string_from_utf8()); var r: PackedByteArray; var code: String
		match name:
			"schema": d.data.schema="wrong/v2"; code="producer_identity"
			"game": d.data.game="skyrim-ng"; code="producer_identity"
			"source": d.data.source.sha256="a".repeat(64); code="source_identity"
			"source_path": d.data.source.physical_path="D:/different/settletheeleosretreatworld.btd"; code="source_mismatch"
			"coordinate": d.data.cell_xy[0]=0; code="cell_identity"
			"file_coordinate": d.data.file_cell_xy[1]=3; code="cell_identity"
			"count": d.data.height_codes.pop_back(); code="height_count"
			"negative": d.data.height_codes[8192]=-1; code="height_value"
			"fractional": d.data.height_codes[8192]=1.5; code="height_value"
			"too_large": d.data.height_codes[8192]=65536; code="height_value"
			"hash": d.data.height_codes[8192]+=1; code="height_hash"
			"broken_second": code="json_string"
			"location": d.data.location.compressed_offset+=1; code="chunk_mismatch"
			"duplicate_key": code="json_duplicate_key"
		if name == "broken_second": r="{".to_utf8_buffer()
		elif name == "duplicate_key": r=("{\"ok\":true,"+right.get_string_from_utf8().substr(1)).to_utf8_buffer()
		else: r=JSON.stringify(d).to_utf8_buffer()
		var refuse: Dictionary = importer.import_east_pair(left, r, KEY, SOURCE_SHA, Vector2i.ZERO)
		if not need(not refuse.ok and refuse.mesh == null and not refuse.has("source_words_u16le") and refuse.error.code == code, "whole-pair rejection of "+name+": "+str(refuse.get("error"))): return
		rejects[name]=refuse.error.code
	var reversed: Dictionary = importer.import_east_pair(right, left, KEY, SOURCE_SHA, Vector2i.ZERO)
	if not need(not reversed.ok and reversed.mesh == null and reversed.error.code == "cell_identity", "caller order cannot be substituted"): return
	var wrong: Dictionary = importer.import_east_pair(left, right, KEY, "a".repeat(64), Vector2i.ZERO)
	if not need(not wrong.ok and wrong.mesh == null and wrong.error.code == "source_identity", "caller pin must agree"): return
	print("BTD_PAIR_REAL ",JSON.stringify({"pid":OS.get_process_id(),"device_none":true,"vertices":vertices.size(),"triangles":ix.size()/3,"crossing_quads":crossing,"words_sha256":sha(words),"seam_sha256":sha(seams),"vertices_sha256":sha(vertices.to_byte_array()),"indices_sha256":sha(ix.to_byte_array()),"checks":checks,"refusals":rejects}))
	quit(0)
