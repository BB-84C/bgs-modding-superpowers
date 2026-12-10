extends SceneTree

var checks := 0

func need(ok:bool,name:String) -> bool:
	if not ok:
		printerr("SKYRIM_SEGMENTED_FAILED ",name);quit(1);return false
	checks+=1;return true

func digest(data:PackedByteArray) -> String:
	var h:=HashingContext.new()
	h.start(HashingContext.HASH_SHA256);h.update(data)
	return h.finish().hex_encode()

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"device free"):return
	var m:Script=load("res://skyrim_object_lod_import.gd")
	var a:=OS.get_cmdline_user_args()
	if not need(a.size()==2,"native case and independent expected digest paths"):return
	var bytes:=FileAccess.get_file_as_bytes(a[0]);var expect:Dictionary=JSON.parse_string(FileAccess.get_file_as_string(a[1]));var native:Dictionary=JSON.parse_string(bytes.get_string_from_utf8());var center:=Vector3(1234,-3456,1024)
	var hit:Dictionary=m.import_objects(bytes,"skyrim-ng",center,0.25)
	if not need(hit.ok and hit.parts.size()==1,"real segmented packet rejected "+str(hit.get("error"))):return
	var p:Dictionary=hit.parts[0];var arr:Array=p.mesh.surface_get_arrays(0);var vx:PackedVector3Array=arr[Mesh.ARRAY_VERTEX];var ix:PackedInt32Array=arr[Mesh.ARRAY_INDEX];var uv:PackedVector2Array=arr[Mesh.ARRAY_TEX_UV]
	var ann:Dictionary=p.large_ref_annotation
	if not need(p.id==expect.id and p.source_world_matrix_row_major==native.data.parts[0].source_world_matrix_row_major and ann==native.data.parts[0].large_ref_annotation and ann.value is bool and ann.value and ann.raw_value_u8==1 and hit.atlas==native.data.atlas and p.mesh.surface_get_material(0)==null,"source matrix, identity, annotation and material-free texture metadata"):return
	if not need(vx.size()==1340 and ix.size()==4026 and uv.size()==1340 and p.mesh.get_surface_count()==1 and digest(vx.to_byte_array())==expect.xyz and digest(ix.to_byte_array())==expect.indices and digest(uv.to_byte_array())==expect.uv,"single actual Mesh, all geometry streams match independently reconstructed original bytes"):return
	var b:AABB=p.mesh.get_aabb();var exact:Array=[Vector3(expect.aabb[0][0],expect.aabb[0][1],expect.aabb[0][2]),Vector3(expect.aabb[1][0],expect.aabb[1][1],expect.aabb[1][2])]
	if not need(b.position.is_equal_approx(exact[0]) and b.end.is_equal_approx(exact[1]) and p.segments==native.data.parts[0].segments and p.segments.size()==16,"actual original placement bounds and unchanged 16 segment rows"):return
	var joined:=PackedInt32Array();var starts:Array=[]
	for i in p.segments.size():
		var r:Dictionary=p.segments[i];var at:=int(r.start_index);var n:=3*int(r.triangle_count)
		if n==0:continue
		var sub:=ix.slice(at,at+n);var fact:Dictionary=expect.nonempty[starts.size()];starts.append(at)
		if not need(i==int(fact.ordinal) and at==int(fact.start_index) and sub.size()==int(fact.index_count) and sub.slice(0,3)==PackedInt32Array(fact.first) and sub.slice(sub.size()-3,sub.size())==PackedInt32Array(fact.last) and digest(sub.to_byte_array())==fact.sha256,"segment first/last, count, and original scalar indexing "+str(i)):return
		joined.append_array(sub)
	if not need(starts==[0,1776,2616] and joined==ix,"empty rows emit no geometry; expanded nonempty segments cover entire stream exactly once"):return
	for defect in ["wrong_unit","last_short","last_overrun","overlap","empty_nonzero","wrong_flags","drop_row","annotation_bool_int","annotation_false","annotation_raw","annotation_offset","annotation_alias","fake_type","wrong_extra_extent","last_index","wrong_schema","wrong_game","wrong_bs","mixed_ordinary","extra_part","wrong_texture"]:
		var z:Dictionary=JSON.parse_string(bytes.get_string_from_utf8());var q:Dictionary=z.data.parts[0]
		match defect:
			"wrong_unit":q.segments[15].start_index=872
			"last_short":q.segments[15].triangle_count-=1
			"last_overrun":q.segments[15].triangle_count+=1
			"overlap":q.segments[15].start_index-=3
			"empty_nonzero":q.segments[0].start_index=3
			"wrong_flags":q.segments[12].flags=1
			"drop_row":q.segments.pop_back()
			"annotation_bool_int":q.large_ref_annotation.value=1
			"annotation_false":q.large_ref_annotation.value=false
			"annotation_raw":q.large_ref_annotation.raw_value_u8=2
			"annotation_offset":q.large_ref_annotation.source_offset+=1
			"annotation_alias":q.large_ref_annotation.block_index=q.shader_block
			"fake_type":z.data.blocks[3].type="NiBooleanExtraData"
			"wrong_extra_extent":z.data.blocks[3].bytes=4;z.data.blocks[4].source_offset-=1;z.data.blocks[4].bytes+=1
			"last_index":q.indices[-1]=65535
			"wrong_schema":z.data.schema="bgs-scene-skyrim-object-lod/v1"
			"wrong_game":z.data.game="skyrim-se-classic"
			"wrong_bs":z.data.bs_version=130
			"mixed_ordinary":q.vertex_descriptor="0001b00000650407";q.vertex_stride=28
			"extra_part":z.data.parts.append(q.duplicate(true))
			"wrong_texture":q.texture_set_block=q.shader_block
		var rejected:Dictionary=m.import_objects(JSON.stringify(z).to_utf8_buffer(),"skyrim-ng",center,0.25)
		if not need(not rejected.ok and rejected.parts.is_empty() and rejected.error is Dictionary,"whole packet rejected: "+defect):return
	var again:Dictionary=m.import_objects(bytes,"skyrim-ng",center,0.25)
	if not need(again.ok and again.parts[0].mesh!=p.mesh and again.parts[0].id==p.id,"same validated packet retries without leakage/cache alias"):return
	print("SKYRIM_SEGMENTED_TEST checks=",checks)
	quit(0)
