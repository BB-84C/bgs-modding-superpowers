extends SceneTree
## Parent-run CPU/memory tests. --headless is appropriate ONLY for these tests.
const JsonAdmission = preload("res://scene_json_admission.gd")
const Validation = preload("res://scene_package_validation.gd")
var failures: Array = []
var checks = 0

func check(value: bool, name: String) -> void:
	checks+=1
	if not value: failures.append(name); push_error("TEST: "+name)

func reject(bundle: Dictionary, fixture: RefCounted, name: String, rehash: bool = true) -> void:
	var validator=Validation.new()
	check(not validator.validate_memory(fixture.encode(bundle,rehash),bundle.payloads),name+" "+JSON.stringify(validator.error))

func _initialize() -> void:
	call_deferred("_tests")

func _tests() -> void:
	var root=ProjectSettings.globalize_path("res://").replace("\\","/").trim_suffix("/").get_base_dir()
	var fixture_script=load(get_script().resource_path.get_base_dir().path_join("package_fixture.gd"))
	if fixture_script==null:
		check(false,"fixture source parse"); quit(1); return
	var fixture=fixture_script.new()
	var importer_script=load("res://scene_import.gd")
	check(importer_script!=null and importer_script.can_instantiate(),"consumer script parse only; no consumer instance or graphics")
	for text in ['{"a":1,"a":2}','{"a":1,"\\u0061":2}','{"a":1,}','[1,]','{}x','/*x*/{}','1e309','{"x":"\\uD800"}','[01]']:
		check(not JsonAdmission.new().admit(text.to_utf8_buffer(),4096).ok,"strict-json "+text)
	check(not JsonAdmission.new().admit(PackedByteArray([0xff,0xfe]),4096).ok,"invalid UTF8")
	check(JsonAdmission.new().admit('{"n":1.0,"z":-0,"b":true,"s":"\\uD83D\\uDE00"}'.to_utf8_buffer(),4096).ok,"valid strict JSON")
	var validator=Validation.new()
	for two in [false,true]:
		var positive=fixture.make(two)
		var bytes=fixture.encode(positive)
		check(validator.validate_memory(bytes,positive.payloads),"synthetic positive "+str(two)+" "+JSON.stringify(validator.error))
		check(validator.tables.models.size()>validator.tables.assets.size(),"model aliases remain distinct")
	var one=fixture.make(false,"RGBA8",1,1,1)
	check(validator.validate_memory(fixture.encode(one),one.payloads),"synthetic 1x1 RGBA8 source/mip0")
	var owner_case=fixture.make(true)
	check(validator.validate_memory(fixture.encode(owner_case),owner_case.payloads),"owner helper setup")
	var inactive_surface=validator.scene.surfaces[1].duplicate(true)
	inactive_surface.material.detail_enabled=false
	inactive_surface.geometry.uv2={"file_id":null,"count":0,"stride_bytes":8}
	validator.error={}
	check(not validator._mask(inactive_surface.material.detail_mask,"global_detail",inactive_surface,"$inactive/detail_mask"),"inactive detail owner still validates selected UV2")
	check(validator.error.get("code")=="missing_uv2","inactive owner fails for UV2, not unrelated inventory")
	var b=fixture.make(true); b.scene.artifact_kind="source_grounded_example"; reject(b,fixture,"source example rejected")
	b=fixture.make(true); b.scene.unknown=1; reject(b,fixture,"unknown root")
	b=fixture.make(true); b.scene.revision=true; reject(b,fixture,"bool revision")
	b=fixture.make(true); b.scene.surfaces[0].vertex_count="3"; reject(b,fixture,"string count")
	b=fixture.make(true); b.scene.surfaces[0].vertex_count=3.5; reject(b,fixture,"fraction count")
	b=fixture.make(true); b.scene.draws.pop_back(); reject(b,fixture,"missing draw")
	b=fixture.make(true); b.scene.draws[1].model_id="alias"; reject(b,fixture,"wrong model join")
	b=fixture.make(true); b.scene.draws[0].effective_world_source[3]=4; reject(b,fixture,"root multiplied twice")
	b=fixture.make(true); b.scene.instances[0].placement_source[0]=-1; reject(b,fixture,"negative determinant")
	b=fixture.make(true); b.scene.surfaces[1].geometry.uv2={"file_id":null,"count":0,"stride_bytes":8}; b.scene.surfaces[1].material.detail_enabled=false; reject(b,fixture,"inactive owner missing UV2")
	b=fixture.make(true); b.scene.surfaces[1].geometry.rgba8.count=2; reject(b,fixture,"partial RGBA")
	b=fixture.make(true); b.scene.surfaces[0].material.vertex_color_affects_material=true; reject(b,fixture,"single not vertex tinted")
	b=fixture.make(true); b.scene.surfaces[1].material.detail_mask.purpose="blender"; reject(b,fixture,"mask purpose")
	b=fixture.make(true); b.scene.textures[2].file_id=b.scene.textures[1].file_id; reject(b,fixture,"cross purpose file alias")
	b=fixture.make(true); b.scene.files[0].path="../escape.bin"; reject(b,fixture,"traversal",false)
	b=fixture.make(true); b.scene.files[0].path="geometry/CON.bin"; reject(b,fixture,"DOS/case alias",false)
	b=fixture.make(true); b.scene.textures[0].mips[0].source_offset_bytes=129; reject(b,fixture,"source mip gap")
	b=fixture.make(true); b.scene.textures[0].mip_count=2; b.scene.textures[0].mips.resize(2); reject(b,fixture,"unsupported partial mip tail")
	b=fixture.make(false); var nan_data: PackedByteArray=b.payloads["textures/t0.f32le"]; nan_data.encode_float(4,NAN); b.payloads["textures/t0.f32le"]=nan_data; reject(b,fixture,"NaN with recomputed file/mip hashes")
	b=fixture.make(false); var bad_index: PackedByteArray=b.payloads["geometry/s0-indices.bin"]; bad_index.encode_u32(0,3); b.payloads["geometry/s0-indices.bin"]=bad_index; reject(b,fixture,"index with correct hash but out of range")
	b=fixture.make(false); var bad_sign: PackedByteArray=b.payloads["geometry/s0-frames.bin"]; bad_sign.encode_float(24,0); b.payloads["geometry/s0-frames.bin"]=bad_sign; reject(b,fixture,"invalid tangent sign with correct hash")
	b=fixture.make(false); var wrong_hash: PackedByteArray=b.payloads["geometry/s0-vertices.bin"]; wrong_hash[0] ^= 1; b.payloads["geometry/s0-vertices.bin"]=wrong_hash; reject(b,fixture,"payload wrong hash",false)
	b=fixture.make(false); b.payloads["extra.bin"]=PackedByteArray([1]); reject(b,fixture,"extra inventory")
	b=fixture.make(false); var bytes=fixture.encode(b)
	check(validator.validate_memory(bytes,b.payloads,{"geometry_bytes":int(b.scene.counts.geometry_bytes)}),"local equal budget")
	check(not validator.validate_memory(bytes,b.payloads,{"geometry_bytes":int(b.scene.counts.geometry_bytes)-1}),"local cap minus one")
	check(not validator.validate_memory(bytes,b.payloads,{"manifest_bytes":true}),"bool local limit")
	check(not validator.logical("textures/a.dds:ads","$test"),"ADS")
	check(validator.matrix(fixture.identity(-2),"$test"),"negative translation remains valid")
	if OS.get_name()=="Windows":
		var paths=Validation.new()
		check(paths._guard_absolute(root,"directory"),"ordinary owned DOS directory passes raw-prefix checks")
		check(paths._guard_absolute(ProjectSettings.globalize_path("res://scene_import.gd"),"file"),"ordinary owned DOS source leaf passes")
		paths.error={}
		check(not paths._guard_absolute(root.path_join("never-created-package/scene.json"),"file"),"missing/query-uncertain component refused")
		check(paths.error.get("code")=="path_missing_or_unqueryable","missing is not classified safe from not-is_link")
		paths.error={}
		check(not paths._guard_absolute(root,"file"),"directory cannot satisfy expected file type")
		check(paths.error.get("code")=="path_type","expected type failure")
	var shader=FileAccess.get_file_as_string("res://bgs_preview.gdshader")
	check(not shader.contains("source_color") and not shader.contains("NORMAL_MAP"),"linear/signed domains")
	check(not shader.contains("uniform int mip_count"),"no global mip range")
	for name in ["l0_color","l0_normal","l0_roughness","l0_metalness","l0_occlusion","l1_color","l1_normal","l1_roughness","l1_metalness","l1_occlusion","blender","detail"]:
		check(shader.contains("uniform int "+name+"_mips"),"independent sampler "+name)
	print(JSON.stringify({"test_scope":"synthetic memory / strict JSON / source; NOT native exporter or graphics acceptance","checks":checks,"failures":failures}))
	quit(0 if failures.is_empty() else 1)
