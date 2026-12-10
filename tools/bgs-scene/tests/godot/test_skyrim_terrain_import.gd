extends SceneTree
## Headless ArrayMesh readback, never a renderer or BTR reader.
const IMPORTER = "res://skyrim_terrain_import.gd"
var importer: GDScript
var errors: Array[String] = []
var observed: Array = []

func _initialize() -> void:
	call_deferred("_run")

func _check(condition: bool, message: String) -> void:
	if not condition:
		errors.append(message)

func _sha(bytes: PackedByteArray) -> String:
	var ctx := HashingContext.new()
	ctx.start(HashingContext.HASH_SHA256)
	ctx.update(bytes)
	return ctx.finish().hex_encode()

func _vec(a: Array) -> Vector3:
	return Vector3(a[0], a[1], a[2])

func _synthetic() -> Dictionary:
	return {"command":"inspect-land", "ok":true, "error":null, "data":{
		"schema":"bgs-scene-skyrim-terrain-land/v1", "game":"skyrim-se-classic", "provider_scope":"frozen-root",
		"source":{"logical_path":"meshes/terrain/test/tile.btr", "physical_path":"synthetic-not-read", "size":221, "sha256":"0".repeat(64)},
		"root_block":0, "land_block":1, "bound_block":4, "shader_block":2, "texture_set_block":3,
		"positions":[[1,2,3],[2,2,3],[1,4,5]], "uvs":[[0.25,0.75],[1,0],[0,1]], "indices":[0,2,1],
		"source_world_matrix_row_major":[0,-2,0,15,2,0,0,20,0,0,2,30,0,0,0,1], "vertex_count":3, "triangle_count":1,
		"texture_slots":["Data\\Textures\\Terrain\\Test\\A.DDS","textures/terrain/test/a_n.dds","","","","","","",""],
		"texture_keys":["textures/terrain/test/a.dds","textures/terrain/test/a_n.dds",null,null,null,null,null,null,null],
		"ignored_water":{"root_block":6,"shape_blocks":[7], "status":"unsupported_not_decoded"},
		"unknown_vertex_word":{"byte_offset":12,"byte_width":4,"status":"not_interpreted_or_exported"}, "shader_subtype":18}}

func _import_doc(doc: Dictionary) -> Dictionary:
	return importer.import_land(JSON.stringify(doc).to_utf8_buffer(), "skyrim-se-classic", Vector3(100,200,300), Vector3(10,20,30), 0.5)

func _arrays(result: Dictionary, label: String) -> Array:
	if not result.get("ok",false) or not result.get("mesh") is ArrayMesh:
		_check(false, label + " did not produce ArrayMesh: " + str(result.get("error")))
		return []
	var mesh: ArrayMesh = result.mesh
	_check(mesh.get_surface_count() == 1 and mesh.surface_get_primitive_type(0) == Mesh.PRIMITIVE_TRIANGLES, label + " must have exactly one land triangle surface")
	return mesh.surface_get_arrays(0) if mesh.get_surface_count() == 1 else []

func _synthetic_checks() -> void:
	var ok := _import_doc(_synthetic())
	var arrays := _arrays(ok,"synthetic")
	if arrays.is_empty(): return
	_check(arrays[Mesh.ARRAY_VERTEX] == PackedVector3Array([Vector3(50.5,153,-101), Vector3(50.5,153,-102), Vector3(48.5,155,-101)]), "source rotation/translation then offset/center/axis/scale")
	_check(arrays[Mesh.ARRAY_INDEX] == PackedInt32Array([0,2,1]), "exact source index order, not a rewound triangle")
	_check(arrays[Mesh.ARRAY_TEX_UV] == PackedVector2Array([Vector2(0.25,0.75),Vector2(1,0),Vector2(0,1)]), "no V flip or shader UV transform")
	_check(ok.ignored_water.shape_blocks.size() == 1 and int(ok.ignored_water.shape_blocks[0]) == 7, "water evidence retained but not meshed")
	var wrong := _synthetic(); wrong.data.game = "skyrim-ng"
	_expect_refusal(_import_doc(wrong),"game")
	wrong = _synthetic(); wrong.data.vertex_count = 2
	_expect_refusal(_import_doc(wrong),"counts")
	wrong = _synthetic(); wrong.data.indices[1] = 3
	_expect_refusal(_import_doc(wrong),"index")
	wrong = _synthetic(); wrong.data.source_world_matrix_row_major[15] = 2
	_expect_refusal(_import_doc(wrong),"matrix")
	wrong = _synthetic(); wrong.data.source_world_matrix_row_major[1] = 0
	_expect_refusal(_import_doc(wrong),"singular_matrix")
	wrong = _synthetic(); wrong.data.schema = "bgs-tes5-tamriel-lod4-cpu-land/v1"
	_expect_refusal(_import_doc(wrong),"research_schema")
	wrong = _synthetic(); wrong.ok = false
	_expect_refusal(_import_doc(wrong),"producer_failure")
	var raw: String = JSON.stringify(_synthetic()).replace("[1,2,3]", "[1e400,2,3]")
	_check(raw.contains("1e400"),"nonfinite fixture mutation reached position")
	_expect_refusal(importer.import_land(raw.to_utf8_buffer(),"skyrim-se-classic",Vector3.ZERO,Vector3.ZERO,1.0),"nonfinite")
	_expect_refusal(importer.import_land(JSON.stringify(_synthetic()).to_utf8_buffer(),"skyrim-se-classic",Vector3(INF,0,0),Vector3.ZERO,1.0),"nonfinite_placement")
	_expect_refusal(importer.import_land(JSON.stringify(_synthetic()).to_utf8_buffer(),"skyrim-se-classic",Vector3.ZERO,Vector3.ZERO,0.0),"zero_scale")
	_expect_refusal(importer.import_land(JSON.stringify(_synthetic()).to_utf8_buffer(),"skyrim-se-classic",Vector3.ZERO,Vector3.ZERO,1e40),"position_f32_overflow")
	_check(ok.mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX] == arrays[Mesh.ARRAY_INDEX], "failed imports cannot mutate previous mesh")

func _expect_refusal(result: Dictionary, label: String) -> void:
	_check(result.get("ok") == false and result.has("mesh") and result.mesh == null and result.get("error") is Dictionary, "Expected atomic refusal for " + label)

func _run() -> void:
	_check(DisplayServer.get_name() == "headless" and RenderingServer.get_rendering_device() == null,"Requires actual headless route with no device")
	if not ResourceLoader.exists(IMPORTER):
		_check(false, "Existing Godot product has no inspect-land consumer")
		_finish();return
	importer = load(IMPORTER)
	if importer == null:
		_check(false, "Cannot load terrain importer")
		_finish();return
	_synthetic_checks()
	var argv := OS.get_cmdline_user_args()
	if argv.size() == 1 and argv[0] == "--synthetic-only":
		_finish();return
	if argv.size() != 1 or not FileAccess.file_exists(argv[0]):
		_check(false,"Expected owned fresh C++ stdout manifest")
		_finish();return
	var manifest: Variant = JSON.parse_string(FileAccess.get_file_as_string(argv[0]))
	if not manifest is Dictionary or not manifest.get("cases") is Array or manifest.cases.size() != 10:
		_check(false,"Expected ten pinned C++ stdout cases")
		_finish();return
	for c in manifest.cases:
		var f: PackedByteArray = FileAccess.get_file_as_bytes(argv[0].get_base_dir().path_join(c.file))
		_check(_sha(f) == c.cpp_stdout_sha256,c.id + " consumes exact new stdout")
		var result: Dictionary = importer.import_land(f,c.game,_vec(c.offset),_vec(c.center),float(c.scale))
		var a := _arrays(result,c.id)
		if a.is_empty():continue
		var actual := {"id":c.id, "positions_sha256":_sha(a[Mesh.ARRAY_VERTEX].to_byte_array()), "indices_sha256":_sha(a[Mesh.ARRAY_INDEX].to_byte_array()),
			"uv_sha256":_sha(a[Mesh.ARRAY_TEX_UV].to_byte_array()), "vertex_count":a[Mesh.ARRAY_VERTEX].size(), "triangle_count":a[Mesh.ARRAY_INDEX].size()/3,
			"source_sha256":result.source.sha256, "texture_keys":result.texture_keys, "ignored_water":result.ignored_water}
		for field in c.expected:
			_check(actual[field] == c.expected[field], c.id + " differs on " + field + ": " + str(actual[field]))
		observed.append(actual)
	_check(observed.size() == 10,"Expected ten actual Godot ArrayMesh readbacks")
	_finish()

func _finish() -> void:
	print("TERRAIN_IMPORT_TEST ",JSON.stringify({"ok":errors.is_empty(),"cases":observed,"errors":errors,"display":DisplayServer.get_name(),"no_device":RenderingServer.get_rendering_device()==null}))
	quit(0 if errors.is_empty() else 1)
