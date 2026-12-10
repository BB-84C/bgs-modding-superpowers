extends SceneTree
const IMPORTER="res://fo4_object_lod_import.gd"
const KEY="textures/terrain/commonwealth/objects/a.dds"
const SHADER="""shader_type spatial;
uniform sampler2D color_image : source_color;
uniform bool use_color_image;
uniform bool alpha_capable;
uniform bool clip_enabled;
uniform int alpha_compare;
uniform float alpha_threshold;
void fragment(){ vec4 c=texture(color_image,UV);if(clip_enabled && c.a<=alpha_threshold){discard;}ALBEDO=c.rgb; }
"""
var errors:Array[String]=[]
var refusals:Array[String]=[]
var seen:Array=[]
var importer:GDScript
var sh:Shader
var tex:ImageTexture
func _initialize():call_deferred("run")
func check(ok:bool,n:String):
	if not ok:errors.append(n)
func sha(b:PackedByteArray)->String:
	var h:=HashingContext.new();h.start(HashingContext.HASH_SHA256);h.update(b);return h.finish().hex_encode()
func part(i:int,alpha:Variant)->Dictionary:
	return {"block_index":i,"type":"BSSubIndexTriShape","name":"fixture","ancestors":[0,1],"positions":[[1,2,3],[2,2,3],[1,4,5]],
		"uvs":[[0.25,0.75],[1,0],[-0.00000011920928955078125,1]],"indices":[0,2,1],"vertex_count":3,"triangle_count":1,
		"source_local_matrix_row_major":[0,-2,0,15,2,0,0,20,0,0,2,30,0,0,0,1],"source_world_matrix_row_major":[0,-2,0,15,2,0,0,20,0,0,2,30,0,0,0,1],
		"shader_subtype":0,"shader_flags":[0,0],"shader_uv_offset":[0,0],"shader_uv_scale":[1,1],"shader_ref":4 if i==2 else 5,"alpha_ref":-1 if alpha==null else 7,"alpha":alpha,"texture_set_ref":6,
		"texture_slots":["Data\\Textures\\Terrain\\Commonwealth\\Objects\\A.DDS","","","","","","","","",""],"texture_keys":[KEY,null,null,null,null,null,null,null,null,null],
		"segment_table":{"raw_first_counter":2,"segment_count":1,"total_segments":1,"entries":[{"segment_index":0,"start_index":0,"primitive_count":1,"parent_array_index":-1,"subsegment_count":0}]}}
func specimen()->Dictionary:
	var inventory=[]
	for kind in ["NiNode","BSMultiBoundNode","BSSubIndexTriShape","BSSubIndexTriShape","BSLightingShaderProperty","BSLightingShaderProperty","BSShaderTextureSet","NiAlphaProperty"]:
		inventory.append({"block_index":inventory.size(),"type":kind})
	return {"ok":true,"command":"inspect-objects","error":null,"data":{"schema":"bgs-scene-fo4-object-lod/v1","game":"fallout4","bs_version":130,
		"source":{"logical_path":"meshes/terrain/commonwealth/objects/example.bto","size":221,"sha256":"0".repeat(64)},"root_block":0,
		"parts":[part(2,null),part(3,{"block_index":7,"flags":4844,"threshold_8bit":128,"blend_enabled":false,"test_enabled":true,"test_function":4,"test_name":"GREATER","source_blend_code":6,"destination_blend_code":7})],"blocks":inventory,
		"denominator":{"all_blocks":8,"classified_blocks":8,"all_shapes":2,"supported_mesh_streams":2,"skipped_mesh_streams":0}}}
func invoke_doc(d:Dictionary, bank:Dictionary)->Dictionary:
	return importer.import_objects(JSON.stringify(d).to_utf8_buffer(),"fallout4",Vector3(100,200,300),Vector3(10,20,30),0.5,bank,sh)
func refuse(d:Dictionary,label:String,code:String):
	var ok:bool=d.get("ok")==false and d.has("parts") and d.parts.is_empty() and d.error.code==code
	check(ok,"expected rejection "+label+": "+str(d.get("error")))
	if ok:refusals.append(label)
func synthetic():
	var bank={KEY:tex};var good:=invoke_doc(specimen(),bank)
	check(good.get("ok")==true,"2 real synthetic mesh parts: "+str(good.get("error")))
	if not good.get("ok"):return
	var a:Dictionary=good.parts[0];var b:Dictionary=good.parts[1]
	check(a.block_index==2 and b.block_index==3 and a.material!=b.material and a.mesh!=b.mesh,"different non-hardcoded part and resource identities")
	check(a.material.get_shader_parameter("color_image")==tex and b.material.get_shader_parameter("color_image")==tex,"same caller texture object, not duplicate atlas resources")
	var arrays:Array=b.mesh.surface_get_arrays(0)
	check(arrays[Mesh.ARRAY_VERTEX]==PackedVector3Array([Vector3(50.5,153,-101),Vector3(50.5,153,-102),Vector3(48.5,155,-101)]),"affine/axis/order")
	check(arrays[Mesh.ARRAY_INDEX]==PackedInt32Array([0,2,1]) and arrays[Mesh.ARRAY_TEX_UV][2].x<0,"exact signed UV and source index")
	check(not a.material.get_shader_parameter("clip_enabled") and b.material.get_shader_parameter("clip_enabled"),"authored clip default uses alpha reference, not block number")
	check(b.material.get_shader_parameter("alpha_compare")==4 and abs(b.material.get_shader_parameter("alpha_threshold")-128.0/255)<1e-6,"actual shader alpha uniforms")
	importer.set_alpha_test(b,false);importer.set_alpha_test(a,true)
	check(not a.material.get_shader_parameter("clip_enabled") and not b.material.get_shader_parameter("clip_enabled"),"cannot opt in a part without authored test")
	importer.set_alpha_test(b,true);check(b.material.get_shader_parameter("clip_enabled"),"restored authored clip")
	var bad:=specimen();bad.data.bs_version=100
	refuse(invoke_doc(bad,bank),"BS100","producer_identity")
	bad=specimen();bad.command="inspect-land";refuse(invoke_doc(bad,bank),"terrain envelope","producer_envelope")
	bad=specimen();bad.data.parts[1].texture_set_ref=7;refuse(invoke_doc(bad,bank),"texture reference wrong type","binding")
	bad=specimen();bad.data.parts[1].alpha.block_index=6;refuse(invoke_doc(bad,bank),"alpha reference mismatch","alpha")
	bad=specimen();bad.data.parts[1].alpha.flags=4845;bad.data.parts[1].alpha.blend_enabled=true;refuse(invoke_doc(bad,bank),"alpha blend unsupported","alpha")
	bad=specimen();bad.data.parts[1].alpha.test_function=6;refuse(invoke_doc(bad,bank),"comparator contradicts flags","alpha")
	bad=specimen();bad.data.parts[1].alpha.threshold_8bit=256;refuse(invoke_doc(bad,bank),"out of range threshold","alpha")
	bad=specimen();bad.data.parts[1].indices[2]=3;refuse(invoke_doc(bad,bank),"second part index failure atomic","triangle_index")
	bad=specimen();bad.data.parts[1].ancestors=[2,1];refuse(invoke_doc(bad,bank),"ancestry does not start at root","binding")
	refuse(invoke_doc(specimen(),{}),"missing atlas key","material_binding")
	check(b.mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]==arrays[Mesh.ARRAY_INDEX],"rejecting never mutates a previous mesh")
func finish():
	print("FO4_BTO_IMPORT_TEST ",JSON.stringify({"ok":errors.is_empty(),"errors":errors,"refusals":refusals,"parts":seen,"no_device":RenderingServer.get_rendering_device()==null}));quit(0 if errors.is_empty() else 1)
func run():
	check(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"requires actual no-device route")
	if not ResourceLoader.exists(IMPORTER):check(false,"FO4 product inspect-objects importer is missing");finish();return
	importer=load(IMPORTER)
	if importer==null:check(false,"FO4 importer cannot load");finish();return
	sh=Shader.new();sh.code=SHADER
	tex=ImageTexture.create_from_image(Image.create_empty(2,2,false,Image.FORMAT_RGBA8))
	synthetic()
	var argv:=OS.get_cmdline_user_args()
	if argv.size()==1 and argv[0]=="--synthetic-only":finish();return
	if argv.size()!=1 or not FileAccess.file_exists(argv[0]):check(false,"missing actual fresh BTO manifest");finish();return
	var p:Dictionary=JSON.parse_string(FileAccess.get_file_as_string(argv[0]));var rootdir:String=argv[0].get_base_dir()
	var wire:=FileAccess.get_file_as_bytes(rootdir.path_join(p.product.file));check(sha(wire)==p.product.sha256,"actual stdout SHA")
	var atlas_path:String=String(p.atlas.file).replace("\\","/")
	if not atlas_path.is_absolute_path(): atlas_path=rootdir.path_join(atlas_path)
	var atlas:=Image.new()
	if atlas.load(atlas_path)!=OK:check(false,"actual atlas bytes");finish();return
	atlas.convert(Image.FORMAT_RGBA8)
	check(sha(atlas.get_data())==p.atlas.rgba_sha256,"actual atlas decode SHA")
	var t:=ImageTexture.create_from_image(atlas);var c:Array=p.center
	var result:Dictionary=importer.import_objects(wire,"fallout4",Vector3.ZERO,Vector3(c[0],c[1],c[2]),float(p.scale),{p.atlas.key:t},sh)
	check(result.get("ok") and result.parts.size()==p.parts.size(),"actual BTO import: "+str(result.get("error")))
	if result.get("ok"):
		for i in result.parts.size():
			var row:Dictionary=result.parts[i];var m: Array=row.mesh.surface_get_arrays(0)
			var got:Dictionary={"block_index":row.block_index,"vertex_sha256":sha(m[Mesh.ARRAY_VERTEX].to_byte_array()),"uv_sha256":sha(m[Mesh.ARRAY_TEX_UV].to_byte_array()),"index_sha256":sha(m[Mesh.ARRAY_INDEX].to_byte_array()),"alpha_test":row.material.get_shader_parameter("clip_enabled")}
			for k in p.parts[i]:check(got[k]==p.parts[i][k],"actual BTO mismatch "+str(row.block_index)+"/"+k)
			check(row.material.get_shader_parameter("color_image")==t,"actual atlas not shared");seen.append(got)
	finish()
