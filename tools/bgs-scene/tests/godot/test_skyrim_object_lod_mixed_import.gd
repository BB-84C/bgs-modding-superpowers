extends SceneTree

var checks := 0

func need(ok:bool,name:String) -> bool:
	if not ok:
		printerr("SKYRIM_MIXED_FAILED ",name);quit(1);return false
	checks+=1;return true

func digest(data:PackedByteArray) -> String:
	var h:=HashingContext.new();h.start(HashingContext.HASH_SHA256);h.update(data)
	return h.finish().hex_encode()

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"device free"):return
	var m:Script=load("res://skyrim_object_lod_import.gd");var a:=OS.get_cmdline_user_args()
	if not need(a.size()==2,"native case and raw-source expectation"):return
	var bytes:=FileAccess.get_file_as_bytes(a[0]);var expected:Dictionary=JSON.parse_string(FileAccess.get_file_as_string(a[1]));var d:Dictionary=JSON.parse_string(bytes.get_string_from_utf8()).data;var center:=Vector3(1234,-3456,1024)
	var hit:Dictionary=m.import_objects(bytes,"skyrim-ng",center,0.25)
	if not need(hit.ok and hit.parts.size()==3,"real mixed packet rejected "+str(hit.get("error"))):return
	if not need(not hit.has("atlas") and hit.texture_sets==d.texture_sets and hit.texture_sets.size()==2,"exact two ordered texture records; no synthetic atlas"):return
	var ids:Dictionary={};var actual:Array=[]
	for i in 3:
		var p:Dictionary=hit.parts[i];var ex:Dictionary=expected.parts[i];var o:Dictionary=d.parts[i];var g:ArrayMesh=p.mesh
		if not need(p.block_index==[2,8,14][i] and p.texture_set_block==[4,4,17][i] and p.id==ex.id and not ids.has(p.id) and p.source_world_matrix_row_major==o.source_world_matrix_row_major and p.source_local_matrix_row_major==o.source_local_matrix_row_major,"original order, unique identity, matrix and texture binding"):return
		ids[p.id]=true
		if not need(p.has("large_ref_annotation")==o.has("large_ref_annotation") and (i==0 or (p.large_ref_annotation==o.large_ref_annotation and p.large_ref_annotation.value is bool and p.large_ref_annotation.value)),"absence distinct from attached true annotation"):return
		if not need(g.get_surface_count()==1 and g.surface_get_material(0)==null and p.segments==o.segments and p.segments.size()==16,"one materialless mesh and all original segment rows"):return
		var ar:Array=g.surface_get_arrays(0);var v:PackedVector3Array=ar[Mesh.ARRAY_VERTEX];var x:PackedInt32Array=ar[Mesh.ARRAY_INDEX];var u:PackedVector2Array=ar[Mesh.ARRAY_TEX_UV]
		var hashes:Array=[digest(v.to_byte_array()),digest(x.to_byte_array()),digest(u.to_byte_array())];var bb:=g.get_aabb()
		var lo:=Vector3(ex.aabb[0][0],ex.aabb[0][1],ex.aabb[0][2]);var hi:=Vector3(ex.aabb[1][0],ex.aabb[1][1],ex.aabb[1][2]);var eps:=0.004
		if not need(v.size()==int(ex.vertices) and x.size()==3*int(ex.triangles) and u.size()==v.size() and hashes==ex.hashes and bb.position.distance_to(lo)<=eps and bb.end.distance_to(hi)<=eps,"original raw byte meshes and recomputed bounds"):return
		var join:=PackedInt32Array();var start:Array=[]
		for j in 16:
			var row:Dictionary=p.segments[j];var begin:=int(row.start_index);var count:=3*int(row.triangle_count)
			if count==0:continue
			start.append(begin);join.append_array(x.slice(begin,begin+count))
		if not need(PackedInt32Array(start)==PackedInt32Array(ex.starts) and join==x,"nonempty range join equals actual index stream exactly once"):return
		actual.append({"id":p.id,"block":p.block_index,"texture_set_block":p.texture_set_block,"annotated":p.has("large_ref_annotation"),"vertices":v.size(),"triangles":x.size()/3,"xyz_index_uv_sha256":hashes,"aabb":[[bb.position.x,bb.position.y,bb.position.z],[bb.end.x,bb.end.y,bb.end.z]],"nonempty_starts":start})
	for defect in ["swap_parts","mixed_first_wrong_set","mixed_second_wrong_set","mixed_last_wrong_set","alias_texture_rows","swap_texture_rows","add_ordinary_atlas","fake_annotation","remove_annotation","annotation_false","annotation_alias","bad_late_start","bad_late_overrun","bad_late_gap","bad_late_index","bad_late_uv","bad_late_matrix","last_shape_ordinary","wrong_schema","wrong_bs","wrong_game","two_parts"]:
		var z:Dictionary=JSON.parse_string(bytes.get_string_from_utf8());var q:Dictionary=z.data.parts[2]
		match defect:
			"swap_parts":var temp:Dictionary=z.data.parts[0];z.data.parts[0]=z.data.parts[1];z.data.parts[1]=temp
			"mixed_first_wrong_set":z.data.parts[0].texture_set_block=17
			"mixed_second_wrong_set":z.data.parts[1].texture_set_block=17
			"mixed_last_wrong_set":q.texture_set_block=4
			"alias_texture_rows":z.data.texture_sets[1].texture_set_block=4
			"swap_texture_rows":z.data.texture_sets.reverse()
			"add_ordinary_atlas":z.data["atlas"]=z.data.texture_sets[0]
			"fake_annotation":z.data.parts[0]["large_ref_annotation"]=z.data.parts[1].large_ref_annotation
			"remove_annotation":q.erase("large_ref_annotation")
			"annotation_false":q.large_ref_annotation.value=false
			"annotation_alias":q.large_ref_annotation=z.data.parts[1].large_ref_annotation.duplicate(true)
			"bad_late_start":q.segments[15].start_index=5104
			"bad_late_overrun":q.segments[15].triangle_count+=1
			"bad_late_gap":q.segments[15].triangle_count-=1
			"bad_late_index":q.indices[-1]=65535
			"bad_late_uv":q.uvs.pop_back()
			"bad_late_matrix":q.source_world_matrix_row_major[15]=0
			"last_shape_ordinary":q.vertex_stride=28;q.vertex_descriptor="0001b00000650407"
			"wrong_schema":z.data.schema="bgs-scene-skyrim-object-lod-segmented-large-ref/v1"
			"wrong_bs":z.data.bs_version=130
			"wrong_game":z.data.game="skyrim-se-classic"
			"two_parts":z.data.parts.pop_back()
		var r:Dictionary=m.import_objects(JSON.stringify(z).to_utf8_buffer(),"skyrim-ng",center,0.25)
		if not need(not r.ok and r.parts.is_empty(),"whole packet rejected: "+defect):return
	var again:Dictionary=m.import_objects(bytes,"skyrim-ng",center,0.25)
	if not need(again.ok and again.parts.size()==3 and again.parts[0].id==hit.parts[0].id and again.parts[0].mesh!=hit.parts[0].mesh,"fresh whole result, no half packet leakage"):return
	print("SKYRIM_MIXED_READBACK ",JSON.stringify(actual))
	print("SKYRIM_MIXED_TEST checks=",checks);quit(0)
