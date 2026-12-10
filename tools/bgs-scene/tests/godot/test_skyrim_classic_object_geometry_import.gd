extends SceneTree
const Normal = preload("res://skyrim_object_lod_import.gd")
const TARGET := "res://skyrim_classic_object_geometry_import.gd"
const GAME := "skyrim-se-classic"
const CENTER := Vector3(1234,-3456,1024)
const SCALE := 0.25

func need(ok: bool, label: String) -> bool:
	if not ok:
		printerr("CLASSIC_DIAG_FAILED ",label)
		quit(1)
	return ok

func hash_bytes(b: PackedByteArray) -> String:
	var h := HashingContext.new(); h.start(HashingContext.HASH_SHA256); h.update(b)
	return h.finish().hex_encode()

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	if not need(args.size()==5 and DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"true no-device arguments"): return
	var e: Dictionary=JSON.parse_string(FileAccess.get_file_as_string(args[4])); var packets: Array[PackedByteArray]=[]
	for i in 3:
		var b:=FileAccess.get_file_as_bytes(args[i]);packets.append(b)
		if not need(hash_bytes(b)==e.cases[i].packet_sha,"pinned real CLI packet"): return
	if not need(FileAccess.file_exists(TARGET),"explicit diagnostic consumer is absent"): return
	var d:Script=load(TARGET);var actual:=[]
	for i in 3:
		var p: Dictionary=e.cases[i]; var v: Dictionary=d.import_geometry(packets[i],GAME,p.key,p.source_sha,CENTER,SCALE)
		if not need(v.ok and v.parts.size()==1 and v.edition==GAME and v.source.sha256==p.source_sha and v.source.logical_path==p.key,"actual diagnostic accepted "+str(v.get("error"))):return
		var part:Dictionary=v.parts[0]; var m: ArrayMesh=part.mesh
		if not need(m.get_surface_count()==1 and m.surface_get_material(0)==null and part.segments==p.segments and part.av_flags==p.flags and part.source_local_matrix_row_major==p.local and part.source_world_matrix_row_major==p.world,"source flags/segments and unmodified matrices"):return
		var ar:=m.surface_get_arrays(0);var xyz:PackedVector3Array=ar[Mesh.ARRAY_VERTEX];var uv:PackedVector2Array=ar[Mesh.ARRAY_TEX_UV];var ix:PackedInt32Array=ar[Mesh.ARRAY_INDEX];var hs:Array=[hash_bytes(xyz.to_byte_array()),hash_bytes(uv.to_byte_array()),hash_bytes(ix.to_byte_array())]
		if not need(xyz.size()==int(p.vertices) and uv.size()==xyz.size() and ix.size()==3*int(p.triangles) and hs==p.hashes and m.surface_get_primitive_type(0)==Mesh.PRIMITIVE_TRIANGLES,"all actual XYZ/UV/u16-index readback; no duplicate offset or empty-segment draw"):return
		var old:=Normal.import_objects(packets[i],GAME,CENTER,SCALE)
		if not need(not old.ok and old.error.code=="producer_envelope" and old.parts.is_empty(),"ordinary importer refuses diagnostic envelope"):return
		actual.append({"id":part.id,"counts":[xyz.size(),ix.size()/3],"hashes":hs,"segments":part.segments})
	var p: Dictionary=e.cases[0];var nbytes:=FileAccess.get_file_as_bytes(args[3]);var ne:Dictionary=JSON.parse_string(nbytes.get_string_from_utf8());var reverse:Dictionary=d.import_geometry(nbytes,GAME,ne.data.source.logical_path,ne.data.source.sha256,CENTER,SCALE)
	if not need(not reverse.ok and reverse.error.code=="producer_envelope" and reverse.parts.is_empty(),"diagnostic importer refuses ordinary envelope"):return
	var failures:Dictionary={}
	for k in ["not_json","wrong_game","wrong_expected_game","wrong_expected_source","wrong_key","index","count","matrix","segment_count","segment_start","segment_flags","segment_offset","flag_mask","block_length","too_many_parts","budget"]:
		var z:Dictionary=JSON.parse_string(packets[0].get_string_from_utf8());var a:Dictionary=z.data.parts[0];var g:=GAME;var key:String=p.key;var source:String=p.source_sha;var coding:String;var bytes:PackedByteArray
		match k:
			"not_json":coding="json_string"
			"wrong_game":z.data.game="skyrim-ng";coding="producer_identity"
			"wrong_expected_game":g="skyrim-ng";coding="unsupported_game"
			"wrong_expected_source":source="a".repeat(64);coding="source_identity"
			"wrong_key":key="meshes/terrain/frozen/objects/other.bto";coding="source_identity"
			"index":a.indices[-1]=65535;coding="index_range"
			"count":a.vertex_count+=1;coding="geometry_counts"
			"matrix":a.source_world_matrix_row_major[15]=0;coding="shape_matrix"
			"segment_count":a.segments[1].triangle_count-=1;coding="segment_table"
			"segment_start":a.segments[0].start_index=3;coding="segment_table"
			"segment_flags":a.segments[0].flags=1;coding="segment_table"
			"segment_offset":a.segments[0].source_offset+=1;coding="segment_table"
			"flag_mask":a.av_flags.uninterpreted_mask_u32=0;coding="av_flags"
			"block_length":z.data.blocks[2].bytes+=1;coding="packet_binding"
			"too_many_parts":z.data.parts.append(a.duplicate(true));coding="shape_roster"
			"budget":coding="json_bytes"
		if k=="not_json":bytes="{".to_utf8_buffer()
		elif k=="budget":bytes.resize(16*1024*1024+1)
		else:bytes=JSON.stringify(z).to_utf8_buffer()
		var f:Dictionary=d.import_geometry(bytes,g,key,source,CENTER,SCALE)
		if not need(not f.ok and f.parts.is_empty() and f.error.code==coding,"atomic rejection "+k+" "+str(f.get("error"))):return
		failures[k]=coding
	print("CLASSIC_DIAG_REAL ",JSON.stringify({"pid":OS.get_process_id(),"parts":actual,"refusals":failures,"normal_cross_rejected":3,"diagnostic_cross_rejected":1}))
	quit(0)
