extends SceneTree

const CLASSIC := "skyrim-se-classic"
const NG := "skyrim-ng"
const CENTER := Vector3(1234,-3456,1024)
const SCALE := 0.25
var checks := 0

func need(ok:bool, name:String) -> bool:
	if not ok:
		printerr("SKYRIM_CLASSIC_FAILED ",name);quit(1);return false
	checks+=1;return true

func sha(data:PackedByteArray) -> String:
	var h:=HashingContext.new();h.start(HashingContext.HASH_SHA256);h.update(data)
	return h.finish().hex_encode()

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"device free"):return
	var a:=OS.get_cmdline_user_args();var m:Script=load("res://skyrim_object_lod_import.gd")
	if not need(a.size()==4,"two Classic originals, NG control and independent expected arrays"):return
	var e:Dictionary=JSON.parse_string(FileAccess.get_file_as_string(a[3]));var originals:Array=[];var accepted:Array=[];var rejects:Array=[]
	for i in 2:
		var b:=FileAccess.get_file_as_bytes(a[i]);originals.append(b);var v:Dictionary=m.import_objects(b,CLASSIC,CENTER,SCALE);accepted.append(v)
		if not v.ok:rejects.append({"sample":i,"error":v.error,"parts":v.parts.size()})
	if not need(rejects.is_empty(),"both real Classic originals must import; refusals="+JSON.stringify(rejects)):return
	var observed:Array=[]
	for i in 2:
		var b:PackedByteArray=originals[i];var v:Dictionary=accepted[i];var n:Dictionary=JSON.parse_string(b.get_string_from_utf8()).data;var x:Dictionary=e.cases[i];var tf:String="atlas" if i==0 else "texture_sets"
		if not need(v.edition==CLASSIC and v.source==n.source and v.parts.size()==x.parts.size() and v[tf]==n[tf] and not v.has("texture_sets" if i==0 else "atlas"),"exact Classic identity, separate source atlas contract and roster"):return
		for j in v.parts.size():
			var d:Dictionary=v.parts[j];var ex:Dictionary=x.parts[j];var native:Dictionary=n.parts[j];var mesh:ArrayMesh=d.mesh
			if not need(d.id==ex.id and d.block_index==int(ex.block) and d.texture_set_block==int(ex.texture) and d.segments==native.segments and d.segments.size()==16 and d.source_world_matrix_row_major==native.source_world_matrix_row_major and d.source_local_matrix_row_major==native.source_local_matrix_row_major and d.get("large_ref_annotation")==native.get("large_ref_annotation"),"original identity, transform, bindings, annotation and all ordered segment rows"):return
			if not need(mesh.get_surface_count()==1 and mesh.surface_get_material(0)==null and mesh.surface_get_primitive_type(0)==Mesh.PRIMITIVE_TRIANGLES,"one materialless triangle surface"):return
			var ar:Array=mesh.surface_get_arrays(0);var vx:PackedVector3Array=ar[Mesh.ARRAY_VERTEX];var uv:PackedVector2Array=ar[Mesh.ARRAY_TEX_UV];var ix:PackedInt32Array=ar[Mesh.ARRAY_INDEX];var q:=mesh.get_aabb()
			var hashes:Array=[sha(vx.to_byte_array()),sha(ix.to_byte_array()),sha(uv.to_byte_array())];var lo:=Vector3(ex.bounds[0][0],ex.bounds[0][1],ex.bounds[0][2]);var hi:=Vector3(ex.bounds[1][0],ex.bounds[1][1],ex.bounds[1][2]);var join:=PackedInt32Array()
			if not need(vx.size()==int(ex.vertices) and uv.size()==vx.size() and ix.size()==3*int(ex.triangles) and hashes==ex.hashes and q.position.distance_to(lo)<0.005 and q.end.distance_to(hi)<0.005,"exact actual XYZ/u16 widening/UV and placement bounds, no second tile offset"):return
			for t in d.segments:
				if t.triangle_count>0:join.append_array(ix.slice(int(t.start_index),int(t.start_index)+3*int(t.triangle_count)))
			if not need(join==ix,"original scalar starts cover the one actual surface exactly once"):return
			observed.append({"id":d.id,"vertices":vx.size(),"triangles":ix.size()/3,"hashes":hashes})
		var cross:Dictionary=m.import_objects(b,NG,CENTER,SCALE)
		if not need(not cross.ok and cross.error.code=="producer_identity" and cross.parts.is_empty(),"Classic packet cannot cross into the existing NG call"):return
	var ng_bytes:=FileAccess.get_file_as_bytes(a[2]);var opposite:Dictionary=m.import_objects(ng_bytes,CLASSIC,CENTER,SCALE)
	if not need(not opposite.ok and opposite.error.code=="producer_identity" and opposite.parts.is_empty(),"NG original cannot masquerade under explicit Classic expectation"):return
	var unknown:Dictionary=m.import_objects(originals[0],"skyrim-classic",CENTER,SCALE)
	if not need(not unknown.ok and unknown.error.code=="unsupported_game" and unknown.parts.is_empty(),"unknown expected edition never falls back"):return
	for defect in ["unknown_packet_game","bad_end_index","bad_end_start","bad_uv","missing_texture","wrong_schema"]:
		var b:PackedByteArray=originals[1];var z:Dictionary=JSON.parse_string(b.get_string_from_utf8());var d:Dictionary=z.data.parts[2]
		match defect:
			"unknown_packet_game":z.data.game="SkyrimClassic"
			"bad_end_index":d.indices[-1]=65535
			"bad_end_start":d.segments[15].start_index=5104
			"bad_uv":d.uvs.pop_back()
			"missing_texture":z.data.texture_sets.pop_back()
			"wrong_schema":z.data.schema="bgs-scene-skyrim-object-lod-mixed/v2"
		var nope:Dictionary=m.import_objects(JSON.stringify(z).to_utf8_buffer(),CLASSIC,CENTER,SCALE)
		if not need(not nope.ok and nope.parts.is_empty(),"reject whole malformed Classic mixed packet: "+defect):return
	print("SKYRIM_CLASSIC_READBACK ",JSON.stringify(observed))
	print("SKYRIM_CLASSIC_TEST checks=",checks);quit(0)
