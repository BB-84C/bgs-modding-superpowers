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

func _test_cell_lighting() -> void:
	# Zero is a real authored fog distance, not a malformed package.
	var light := {"cell":{"file":"Skyrim.esm","formId":"0009AA4A","editorId":"NightcallerTemple01","interior":true},
		"ambient":[0.1,0.12,0.14],"directional":{"color":[0.25,0.27,0.33],"rotationDegrees":[0,0,0],"fade":1},
		"fog":{"color":[0.42,0.46,0.6],"near":0,"far":0,"power":1},
		"units":{"length":"native game units","angle":"degrees","color":"0..1 authored"}}
	var validator = Validation.new()
	validator.scene = {"cell_lighting":light.duplicate(true)}
	check(validator._cell_lighting(),"authored zero far disables distance fog")
	validator.scene.cell_lighting.fog.far = 128.0
	check(validator._cell_lighting(),"positive far remains valid")
	for item in [["fog","far",-3],["fog","near","bad_near"],["fog","power",false],
		["directional","fade","bad_fade"],["units","angle",101],["cell","file",""],
		["cell","interior",1],["cell","editorId",4]]:
		validator.error = {}
		validator.scene = {"cell_lighting":light.duplicate(true)}
		validator.scene.cell_lighting[item[0]][item[1]] = item[2]
		var location := "$/cell_lighting/%s/%s" % [item[0],item[1]]
		check(not validator._cell_lighting() and validator.error.get("path")==location and
			str(validator.error.get("message")).contains(JSON.stringify(item[2])),"bad lighting field: "+location)

func _test_environment(fixture: RefCounted) -> void:
	var bundle: Dictionary = fixture.make(false)
	var scene: Dictionary = bundle.scene
	scene.game = "skyrim-ng"
	scene.sources.remove_at(0)
	scene.assets[0].cdb_source_id = null
	var surface: Dictionary = scene.surfaces[0]
	surface.mesh_source_id = "nif0"
	surface.material_source_id = null
	var faces := []
	for i in 6:
		var tid := "cube%d" % i
		faces.append(tid)
		fixture.add_texture(scene,tid,"cube-src","lit-role","color","BC3",4,4,4,3,[i/6.0])
		if i == 0: scene.sources[-1].bytes = 128 + 6*48
		else: scene.sources.pop_back()
		for level in scene.textures[-1].mips: level.source_offset_bytes += i*48
	var m: Dictionary = surface.material
	m.tes5_specular = {"glossiness":200,"specularStrength":2,"specularColor":[0.55,0.5,0.71],
		"source":{"kind":"BSLightingShaderProperty","block":2,"offset":40}}
	m.tes5_environment = {"faces":faces,"specular_enabled":true,"scale":1.0}
	var v := Validation.new()
	check(v.validate_memory(fixture.encode(bundle),bundle.payloads),"six-face original DDS "+JSON.stringify(v.error))
	var part: Dictionary = v._set_namespace(m,"p2-")
	check(part.tes5_environment.faces[5]=="p2-cube5", "multipart cube references")
	for pair in [[1,"a"],[5,"r"]]:
		m.tes5_environment.mask = {"texture":"t0","slot":pair[0],"channel":pair[1]}
		check(v.validate_memory(fixture.encode(bundle),bundle.payloads),"real 2D environment mask "+JSON.stringify(v.error))
		m.tes5_environment.mask.channel = "r" if pair[0]==1 else "a"
		reject(bundle,fixture,"wrong mask channel")
	m.tes5_environment.mask = {"texture":"cube5","slot":5,"channel":"r"}
	reject(bundle,fixture,"cube face used as a 2D mask")
	m.tes5_environment.erase("mask")
	for key in ["short","misordered","alias","wrong_game","untyped","negative","size","offset","missing_specular","as_colour"]:
		var bad := bundle.duplicate(true)
		var mat: Dictionary = bad.scene.surfaces[0].material
		var cube: Dictionary = mat.tes5_environment
		match key:
			"short": cube.faces.pop_back()
			"misordered": cube.faces.reverse()
			"alias": cube.faces[3] = cube.faces[1]
			"wrong_game": bad.scene.game = "fallout4"
			"untyped": cube.specular_enabled = 1
			"negative": cube.scale = -1.0
			"size": bad.scene.sources[-1].bytes += 1
			"offset": bad.scene.textures[-1].mips[0].source_offset_bytes = 128
			"missing_specular": mat.erase("tes5_specular")
			"as_colour": mat.bindings[0] = fixture.binding("color","cube0")
		reject(bad, fixture, "invalid cube: "+key)

func _tests() -> void:
	_test_cell_lighting()
	var root=ProjectSettings.globalize_path("res://").replace("\\","/").trim_suffix("/").get_base_dir()
	var fixture_script=load(get_script().resource_path.get_base_dir().path_join("package_fixture.gd"))
	if fixture_script==null:
		check(false,"fixture source parse"); quit(1); return
	var fixture=fixture_script.new()
	_test_environment(fixture)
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
	# Real FaceGen adds an auxiliary lit-role color texture, not another
	# geometry layer. Reuse the synthetic color page to exercise the join.
	var face=fixture.make(false)
	face.scene.game="fallout4"
	face.scene.sources.remove_at(0)
	face.scene.assets[0].cdb_source_id=null
	face.scene.surfaces[0].mesh_source_id="nif0"
	face.scene.surfaces[0].material_source_id=null
	# Native single layers can consume RGB and alpha independently. Starfield
	# keeps using vertex lanes as explicit layered-material masks only.
	for game in ["skyrim-se-classic", "skyrim-ng", "fallout4"]:
		var painted = face.duplicate(true)
		painted.scene.game = game
		var surf = painted.scene.surfaces[0]
		var mat = surf.material
		mat.vertex_color_affects_material = true
		check(validator.validate_memory(fixture.encode(painted),painted.payloads),game+" single vertex colour "+JSON.stringify(validator.error))
		mat.vertex_alpha_affects_material = true
		reject(painted,fixture,game+" alpha needs a coverage operation")
		mat.raster.alpha_test = true
		mat.vertex_color_affects_material = false
		check(validator.validate_memory(fixture.encode(painted),painted.payloads),game+" alpha only cutout "+JSON.stringify(validator.error))
		mat.raster.merge({"alpha_blend":true,"alpha_test":false,"blend_mode":"alpha_blend","opacity":1,"z_write":false}, true)
		mat.vertex_color_affects_material = true
		check(validator.validate_memory(fixture.encode(painted),painted.payloads),game+" translucent vertex RGBA "+JSON.stringify(validator.error))
		mat.vertex_alpha_affects_material = 1
		reject(painted,fixture,game+" alpha flag must be a bool")
		mat.vertex_alpha_affects_material = true
		surf.geometry.rgba8 = {"count":0,"file_id":null,"stride_bytes":4}
		painted.scene.files = painted.scene.files.filter(func(f): return f.file_id != "s0-rgba8")
		painted.payloads.erase("geometry/s0-rgba8.bin")
		reject(painted,fixture,game+" enabled RGBA requires actual vertex bytes")
	var aux={"texture":"t0","logical_path":"textures/t0.dds"}
	face.scene.surfaces[0].material.facegen=aux
	check(validator.validate_memory(fixture.encode(face),face.payloads),"FaceGen base page "+JSON.stringify(validator.error))
	aux.hair_index=0.331
	check(validator.validate_memory(fixture.encode(face),face.payloads),"FaceGen LUT "+JSON.stringify(validator.error))
	aux.hair_index=1.1; reject(face,fixture,"out-of-range hair index")
	aux.hair_index=0.331; aux.logical_path="textures/wrong.dds"; reject(face,fixture,"wrong color source")
	aux.logical_path="textures/t0.dds"; aux.texture="missing"; reject(face,fixture,"missing color source")
	var one=fixture.make(false,"RGBA8",1,1,1)
	check(validator.validate_memory(fixture.encode(one),one.payloads),"synthetic 1x1 RGBA8 source/mip0")
	# Mirrored v1 pages can share the mip proof only after every physical
	# copy passes its own hash. No worker may treat a deferred check as OK.
	var validators := []
	for i in range(4):
		var other = Validation.new()
		var bundle = fixture.make(false)
		var encoded = fixture.encode(bundle)
		other._defer_payloads = true
		check(other.validate_memory(encoded,bundle.payloads) and other.buffers.is_empty(),"manifest admission precedes payload allocation")
		if i > 0: other._checked_mips["t0"]=true
		if i == 2:
			var wrong: PackedByteArray = bundle.payloads["textures/t0.bc"]
			wrong[0] ^= 1
			bundle.payloads["textures/t0.bc"] = wrong
		validators.append(other)
	var tasks := WorkerThreadPool.add_group_task(func(i: int) -> void:
		validators[i]._part_payloads(),validators.size(),4)
	WorkerThreadPool.wait_for_group_task_completion(tasks)
	for i in range(4):
		check(validators[i]._part_ok==(i!=2),"independent part outcome %d" % i)
	check(validators[2].error.get("code")=="payload_pin","corrupt duplicate cannot hide behind shared mip validation")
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
	b=fixture.make(false); var nan_data: PackedByteArray=b.payloads["geometry/s0-vertices.bin"]; nan_data.encode_float(4,NAN); b.payloads["geometry/s0-vertices.bin"]=nan_data; reject(b,fixture,"NaN in a float vertex with recomputed hashes")
	b=fixture.make(false); b.scene.textures[0].image_format="RGBAF"; reject(b,fixture,"decoded float format cannot masquerade as native BC3")
	b=fixture.make(false); b.scene.textures[0].mips[0].sha256="0".repeat(64); reject(b,fixture,"wrong compressed mip hash",false)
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
