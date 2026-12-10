extends SceneTree
var api:GDScript = preload("res://fo4_object_lod_import.gd")
const KEY="textures/terrain/commonwealth/objects/a.dds"
const CODE="""shader_type spatial;
uniform sampler2D color_image : source_color;
uniform bool use_color_image;
uniform bool alpha_capable;
uniform bool clip_enabled;
uniform int alpha_compare;
uniform float alpha_threshold;
void fragment(){ vec4 c=texture(color_image,UV);if(clip_enabled && c.a<=alpha_threshold){discard;}ALBEDO=c.rgb; }
"""
var errors:Array[String]=[]
var outcomes:Array=[]
var pipe:Shader
var bank:Dictionary
func _initialize():call_deferred("run")
func check(b:bool,m:String):
	if not b:errors.append(m)
func sha_bytes(b:PackedByteArray)->String:
	var s:=HashingContext.new();s.start(HashingContext.HASH_SHA256);s.update(b);return s.finish().hex_encode()
func fixture()->Dictionary:
	var m=[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1];var blocks=[]
	for s in ["NiNode","BSMultiBoundNode","BSSubIndexTriShape","BSSubIndexTriShape","BSLightingShaderProperty","BSShaderTextureSet","NiIntegerExtraData"]:
		blocks.append({"block_index":blocks.size(),"type":s,"source_offset":100+20*blocks.size()})
	blocks[3].status="omitted_conditional_mesh";blocks[6].status="parsed_toggle_ref"
	return {"ok":true,"command":"inspect-objects-partial","error":null,"data":{"schema":"bgs-scene-fo4-object-lod-partial/v1","game":"fallout4","bs_version":130,"root_block":0,
		"source":{"logical_path":"meshes/terrain/commonwealth/objects/test.bto","size":300,"sha256":"0".repeat(64)},"blocks":blocks,"complete":false,
		"denominator":{"all_blocks":7,"classified_blocks":7,"all_shapes":2,"supported_mesh_streams":1,"skipped_mesh_streams":1},
		"parts":[{"block_index":2,"type":"BSSubIndexTriShape","ancestors":[0,1],"name":"fixture","positions":[[1,2,3],[2,4,3],[3,2,4]],"uvs":[[0,0],[1,0],[0,1]],"indices":[0,2,1],"vertex_count":3,"triangle_count":1,
			"source_world_matrix_row_major":m,"shader_ref":4,"alpha_ref":-1,"alpha":null,"texture_set_ref":5,"shader_uv_offset":[0,0],"shader_uv_scale":[1,1],
			"texture_slots":[KEY,"","","","","","","","",""],"texture_keys":[KEY,null,null,null,null,null,null,null,null,null]}],
		"omitted_parts":[{"block_index":3,"type":"BSSubIndexTriShape","name":"held","source_offset":160,"ancestors":[0,1],"vertex_count":3,"triangle_count":1,
			"reason":"unresolved_toggle_ref","toggle_ref":{"block_index":6,"name":"ToggleRefID","value_u32":2335750,"source_offset":220,"raw_hex":"0300000006a42300","state":"unresolved"}}]}}
func run_out(d:Dictionary)->Dictionary:
	return api.import_partial_objects(JSON.stringify(d).to_utf8_buffer(),"fallout4",Vector3.ZERO,Vector3.ZERO,1.0,bank,pipe)
func strict(b:PackedByteArray)->Dictionary:
	return api.import_objects(b,"fallout4",Vector3.ZERO,Vector3.ZERO,1.0,bank,pipe)
func refused(r:Dictionary,n:String):
	check(not r.ok and r.parts.is_empty(),n+": expected atomic refusal")
func assertions(r:Dictionary,want:Array,unknown:int):
	check(r.ok,"valid explicit partial rejected: "+str(r.get("error")))
	if not r.ok:return
	var ids=[]
	for p in r.parts:
		ids.append(int(p.block_index));check(p.mesh is ArrayMesh,"drawable missing mesh")
	var wanted:Array=[]
	for v in want:wanted.append(int(v))
	check(ids==wanted and r.omitted_parts.size()==1,"actual drawable/excluded inventory")
	if r.omitted_parts.size()==1:
		var ex:Dictionary=r.omitted_parts[0];check(ex.block_index==unknown and ex.runtime_visibility=="unknown" and ex.toggle_ref.value_u32==2335750 and not ex.has("mesh") and not ex.has("node"),"omission evidence or visibility lost")
func finish():
	print("PARTIAL_RESULT ",JSON.stringify({"ok":errors.is_empty(),"errors":errors,"cases":outcomes,"no_device":RenderingServer.get_rendering_device()==null}));quit(0 if errors.is_empty() else 1)
func run():
	check(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"headless without device required")
	if not api.has_method("import_partial_objects"):
		check(false,"explicit partial import method missing");finish();return
	pipe=Shader.new();pipe.code=CODE
	bank={KEY:ImageTexture.create_from_image(Image.create_empty(2,2,false,Image.FORMAT_RGBA8))}
	# The raw form ref is 0x0023a406 (2335750), not a visibility decision.
	var good:=run_out(fixture());assertions(good,[2],3)
	refused(strict(JSON.stringify(fixture()).to_utf8_buffer()),"strict rejects partial")
	var bad:=fixture();bad.data.complete=true;refused(run_out(bad),"complete contradicts omissions")
	bad=fixture();bad.data.denominator.skipped_mesh_streams=0;refused(run_out(bad),"denominator not closed")
	bad=fixture();bad.data.omitted_parts[0].block_index=2;refused(run_out(bad),"overlap between sets")
	bad=fixture();bad.data.omitted_parts[0].positions=[[1,2,3]];refused(run_out(bad),"mesh smuggled in omission")
	bad=fixture();bad.data.omitted_parts[0].toggle_ref.value_u32=1;refused(run_out(bad),"raw ID mismatch")
	bad=fixture();bad.data.omitted_parts[0].toggle_ref.state="hidden";refused(run_out(bad),"invented game visibility")
	bad=fixture();bad.data.omitted_parts[0].toggle_ref.block_index=5;refused(run_out(bad),"wrong toggle ref type")
	if good.ok:check(good.parts[0].mesh.surface_get_array_len(0)==3,"a rejection altered prior mesh")
	var av:=OS.get_cmdline_user_args()
	if av.size()==1 and av[0]=="--synthetic-only":finish();return
	if av.size()!=1:check(false,"manifest required");finish();return
	var p:Dictionary=JSON.parse_string(FileAccess.get_file_as_string(av[0]));var base:String=av[0].replace("\\","/").get_base_dir()
	var wire:=FileAccess.get_file_as_bytes(base.path_join(p.partial.file));check(sha_bytes(wire)==p.partial.sha256,"actual partial stdout pin")
	var tex:=Image.new();if tex.load(p.atlas.path)!=OK:check(false,"actual atlas unavailable");finish();return
	tex.convert(Image.FORMAT_RGBA8);check(sha_bytes(tex.get_data())==p.atlas.rgba_sha256,"actual single atlas RGBA")
	var shared:=ImageTexture.create_from_image(tex);bank={p.atlas.key:shared}
	var r:Dictionary=api.import_partial_objects(wire,"fallout4",Vector3.ZERO,Vector3.ZERO,1.0,bank,pipe);assertions(r,p.drawable,int(p.omitted))
	refused(strict(wire),"strict rejects actual same envelope")
	var strict_fail:=FileAccess.get_file_as_bytes(base.path_join(p.strict_failure.file));check(sha_bytes(strict_fail)==p.strict_failure.sha256,"strict failure pin");refused(strict(strict_fail),"strict authoritative failure does not create objects")
	if r.ok:
		for mesh in r.parts:check(mesh.material.get_shader_parameter("color_image")==shared,"actual atlas not shared")
		outcomes.append({"drawables":p.drawable,"omitted":r.omitted_parts,"denominator":r.denominator})
	finish()
