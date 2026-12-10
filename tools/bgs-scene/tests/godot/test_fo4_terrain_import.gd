extends SceneTree
## Owned headless test only; actual input manifest must point to fresh C++ stdout.
const PATH = "res://fo4_terrain_import.gd"
const SKYRIM = preload("res://skyrim_terrain_import.gd")
var importer: GDScript
var errors: Array[String] = []
var observed: Array = []
var refusals: Array[String] = []

func _initialize() -> void:
	call_deferred("run")

func check(ok: bool, reason: String) -> void:
	if not ok: errors.append(reason)

func digest(bytes: PackedByteArray) -> String:
	var ctx := HashingContext.new()
	ctx.start(HashingContext.HASH_SHA256);ctx.update(bytes);return ctx.finish().hex_encode()

func serialize(x: Dictionary) -> PackedByteArray:
	return JSON.stringify(x).to_utf8_buffer()

func shape() -> Dictionary:
	return {"command":"inspect-land","ok":true,"error":null,"data":{
		"schema":"bgs-scene-fo4-terrain-land/v1","game":"fallout4","bs_version":130,"provider_scope":"frozen-root",
		"source":{"logical_path":"meshes/terrain/commonwealth/example.btr","size":221,"sha256":"0".repeat(64)},
		"root_block":0,"land_block":1,"bound_block":9,"shader_block":2,"texture_set_block":3,"shader_subtype":18,
		"positions":[[1,2,3],[2,2,3],[1,4,5]],"uvs":[[-0.00000011920928955078125,0.75],[1,0],[0,1]],"indices":[0,2,1],
		"source_world_matrix_row_major":[0,-2,0,15,2,0,0,20,0,0,2,30,0,0,0,1],"vertex_count":3,"triangle_count":1,
		"texture_slots":["Data\\Textures\\Terrain\\Commonwealth\\D.DDS","Data\\Textures\\Terrain\\Commonwealth\\D_msn.DDS","","","","","","","",""],
		"texture_keys":["textures/terrain/commonwealth/d.dds","textures/terrain/commonwealth/d_msn.dds",null,null,null,null,null,null,null,null],
		"shader_uv_offset":[0,0],"shader_uv_scale":[1,1],"shader_flags":[2151682048,3],
		"ignored_water":{"root_block":4,"shape_blocks":[5],"effect_blocks":[6],"status":"unsupported_not_decoded"},
		"unknown_vertex_word":{"byte_offset":6,"byte_width":2,"status":"not_interpreted_or_exported"}}}

func call_doc(d: Dictionary, game := "fallout4") -> Dictionary:
	return importer.import_land(serialize(d),game,Vector3(100,200,300),Vector3(10,20,30),0.5)

func refused(answer: Dictionary,label: String,code: String) -> void:
	var valid: bool = answer.get("ok") == false and answer.has("mesh") and answer.mesh == null and answer.get("error") is Dictionary and answer.error.code == code
	check(valid,"expected atomic refusal for " + label + ": " + str(answer.get("error")))
	if valid: refusals.append(label)

func synthetic() -> void:
	var result := call_doc(shape())
	check(result.get("ok") == true and result.get("mesh") is ArrayMesh,"FO4 synthetic must produce its own mesh: " + str(result.get("error")))
	if not result.get("ok"): return
	var mesh: ArrayMesh = result.mesh
	var a := mesh.surface_get_arrays(0)
	check(a[Mesh.ARRAY_VERTEX] == PackedVector3Array([Vector3(50.5,153,-101), Vector3(50.5,153,-102), Vector3(48.5,155,-101)]),"FO4 f64 placement matrix/offset/center/axis order")
	check(a[Mesh.ARRAY_INDEX] == PackedInt32Array([0,2,1]),"stored source winding unchanged")
	check(a[Mesh.ARRAY_TEX_UV] == PackedVector2Array([Vector2(-0.00000011920928955078125,0.75),Vector2(1,0),Vector2(0,1)]),"signed near-zero UV preserved without clamp or flip")
	check(mesh.get_surface_count()==1 and int(result.ignored_water.effect_blocks[0])==6,"water metadata not a second surface")
	var other := call_doc(shape());check(other.ok and other.mesh != mesh,"successful imports do not reuse old mesh")
	var bad := shape();bad.data.schema="bgs-scene-skyrim-terrain-land/v1"
	refused(call_doc(bad),"Skyrim schema","producer_identity")
	bad=shape();bad.data.game="fallout4ng"
	refused(call_doc(bad),"unsupported NG wire","producer_identity")
	refused(call_doc(shape(),"skyrim-se-classic"),"unsupported expected-game","unsupported_game")
	bad=shape();bad.data.bs_version=100
	refused(call_doc(bad),"BS100 header marker","producer_identity")
	bad=shape();bad.data.texture_slots.pop_back();bad.data.texture_keys.pop_back()
	refused(call_doc(bad),"nine Skyrim slots","producer_binding")
	bad=shape();bad.data.texture_keys[0]="textures/terrain/commonwealth/other.dds"
	refused(call_doc(bad),"wrong slot0 normalization","producer_binding")
	bad=shape();bad.data.texture_keys[9]="textures/extra.dds"
	refused(call_doc(bad),"nonempty key for empty tenth slot","producer_binding")
	bad=shape();bad.data.unknown_vertex_word={"byte_offset":12,"byte_width":4,"status":"not_interpreted_or_exported"}
	refused(call_doc(bad),"Skyrim opaque word layout","producer_binding")
	bad=shape();bad.data.ignored_water.effect_blocks=[1]
	refused(call_doc(bad),"water effect aliases land","producer_binding")
	bad=shape();bad.data.indices[1]=3
	refused(call_doc(bad),"out of range index","triangle_index")
	bad=shape();bad.data.vertex_count=2
	refused(call_doc(bad),"injected count","geometry_counts")
	bad=shape();bad.data.source_world_matrix_row_major[15]=2
	refused(call_doc(bad),"nonaffine source matrix","source_matrix")
	bad=shape();bad.ok=1
	refused(call_doc(bad),"truthy numeric producer ok","producer_envelope")
	refused(SKYRIM.import_land(serialize(shape()),"skyrim-se-classic",Vector3.ZERO,Vector3.ZERO,1.0),"FO4 not accepted by Skyrim importer","producer_identity")
	check(mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]==a[Mesh.ARRAY_INDEX],"negative inputs may not mutate previous actual mesh")

func run() -> void:
	check(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"requires headless without device")
	if not ResourceLoader.exists(PATH):
		check(false,"FO4 product inspect-land importer is missing");finish();return
	importer=load(PATH)
	if importer==null:
		check(false,"FO4 product importer failed to load");finish();return
	synthetic()
	var argv := OS.get_cmdline_user_args()
	if argv.size()==1 and argv[0]=="--synthetic-only": finish();return
	if argv.size()!=1 or not FileAccess.file_exists(argv[0]):
		check(false,"need owned actual fresh stdout manifest");finish();return
	var doc: Variant=JSON.parse_string(FileAccess.get_file_as_string(argv[0]))
	if not doc is Dictionary or not doc.get("cases") is Array or doc.cases.size()!=2:
		check(false,"need exact two-case manifest");finish();return
	for row in doc.cases:
		var raw:=FileAccess.get_file_as_bytes(argv[0].get_base_dir().path_join(row.file))
		check(digest(raw)==row.stdout_sha256,row.id+" actual stdout hash")
		var o: Array=row.offset;var c: Array=row.center
		var q: Dictionary=importer.import_land(raw,"fallout4",Vector3(o[0],o[1],o[2]),Vector3(c[0],c[1],c[2]),row.scale)
		check(q.get("ok") and q.get("mesh") is ArrayMesh,row.id+" actual import: "+str(q.get("error")))
		if not q.get("ok"):continue
		var mesh: ArrayMesh=q.mesh;var a:=mesh.surface_get_arrays(0)
		var got={"vertex_sha256":digest(a[Mesh.ARRAY_VERTEX].to_byte_array()),"index_sha256":digest(a[Mesh.ARRAY_INDEX].to_byte_array()),
			"uv_sha256":digest(a[Mesh.ARRAY_TEX_UV].to_byte_array()),"vertices":a[Mesh.ARRAY_VERTEX].size(),"indices":a[Mesh.ARRAY_INDEX].size(),
			"source_sha256":q.source.sha256,"texture_keys":q.texture_keys}
		for k in row.expected:check(got[k]==row.expected[k],row.id+" actual mesh/provenance differs: "+k)
		observed.append(got)
	check(observed.size()==2,"need both actual mesh readbacks")
	finish()

func finish() -> void:
	print("FO4_TERRAIN_IMPORT_TEST ",JSON.stringify({"ok":errors.is_empty(),"errors":errors,"refusals":refusals,"real_cases":observed,"no_device":RenderingServer.get_rendering_device()==null}))
	quit(0 if errors.is_empty() else 1)
