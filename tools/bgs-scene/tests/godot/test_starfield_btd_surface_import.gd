extends SceneTree
const MODULE := "res://starfield_btd_surface_import.gd"
const KEY := "terrain/settletheeleosretreatworld.btd"
const SHA := "06d7df4a86b2df865a941aaf2d9a72b2244ceebc414fcc109e76eb18b7b4cd0c"
const LTEX := [67681,67680,67679,67678,67677,67676,1193410]

func ensure(ok:bool, what:String)->bool:
	if not ok: printerr("BTD_SURFACE_FAILED ",what);quit(1)
	return ok

func digest(bytes:PackedByteArray)->String:
	var h:=HashingContext.new();h.start(HashingContext.HASH_SHA256);h.update(bytes);return h.finish().hex_encode()

func _initialize()->void:
	var args:=OS.get_cmdline_user_args()
	if not ensure(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null and args.size()==53,"actual no-device test arguments"):return
	var heights:Array[PackedByteArray]=[];var surfaces:Array[PackedByteArray]=[]
	for i in 25:
		heights.append(FileAccess.get_file_as_bytes(args[i]));surfaces.append(FileAccess.get_file_as_bytes(args[25+i]))
		if not ensure(not heights[i].is_empty() and not surfaces[i].is_empty(),"all real paired packets present"):return
	var hf:=FileAccess.get_file_as_bytes(args[50]);var sf:=FileAccess.get_file_as_bytes(args[51]);var qf:=FileAccess.get_file_as_bytes(args[52]);
	if not ensure(digest(hf)=="19f03fb4056f6c4b00c5226f5f5d5c99cba9ff3d00f489f59ab9b2b3678cd6d3" and digest(sf)=="db2be63ce354a3f5221c73d4af323130a93d6c4ecb6c6aaeaf4fbfef0b6e2b20" and digest(qf)=="f38b8ffd07a46656319bfb5a64a997536301aaf8068223148594e3935c9c8908","independent frozen height/surface/table"):return
	if not ensure(FileAccess.file_exists(MODULE),"real 25 pairs require missing surface consumer"):return
	var importer:Script=load(MODULE);var anchor:=Vector2i(-2,-2);var shape:=Vector2i(5,5)
	var p:Dictionary=importer.import_surface_region(heights,surfaces,KEY,SHA,anchor,shape)
	if not ensure(p.ok and p.mesh is ArrayMesh and p.source.sha256==SHA and p.sample_shape==Vector2i(640,640) and p.cell_xy.size()==25,"actual paired result "+str(p.get("error"))):return
	var m:ArrayMesh=p.mesh;var arrays:=m.surface_get_arrays(0);var v:PackedVector3Array=arrays[Mesh.ARRAY_VERTEX]; var ix:PackedInt32Array=arrays[Mesh.ARRAY_INDEX]
	if not ensure(m.get_surface_count()==1 and m.surface_get_material(0)==null and v.size()==409600 and ix.size()==2449926 and digest(v.to_byte_array())=="1cbfbe22af84a78840422ac2ccf6fa97b01f0afcda4814d2908398a76b7b7826" and digest(ix.to_byte_array())=="4bcdffb47b91b1a9ad7ac3a2ae1a8d0be92a23ea344b61723fbf17e19fe42fa0" and p.source_words_u16le==hf,"actual 197 geometry byte unchanged"):return
	if not ensure(p.surface_codes_u16le==sf and p.surface_u16le_sha256==digest(sf),"actual all 409600 exact surface words"):return
	if not ensure(p.quadrant_shape==Vector2i(10,10) and p.quadrants.size()==100 and p.ltex_form_ids==LTEX,"actual table order and seven unsigned IDs"):return
	var rare:Array=[];var qr:=PackedByteArray()
	for i in p.quadrants.size():
		var x:int=i%10;var y:=int(i/10.0);var row:Dictionary=p.quadrants[i];var bb:PackedByteArray=row.raw_bytes
		if not ensure(row.file_quadrant_xy==Vector2i(x,y) and row.source_offset==272+i*8 and bb==qf.slice(i*8,i*8+8),"exact quadrant row %d" % i):return
		qr.append_array(bb)
		if bb!=PackedByteArray([6,5,4,3,2,0,1,0]):
			rare.append([x,y]);var ri:int=i
			if not ensure(((p.surface_codes_u16le.decode_u16(2*(64*y*640+64*x))>>12)&7)==7,"rare raw lane aligned at row %d" % ri):return
	if not ensure(rare==[[2,0],[1,9],[9,9]],"rare positions not transposed or cell-major"):return
	var mapped:=[]
	for j in 25:
		var a:Dictionary=JSON.parse_string(heights[j].get_string_from_utf8()).data;var bx:Dictionary=p.cell_frames[j]
		if not ensure(bx.compressed_sha256==a.compressed_sha256 and bx.chunk_index==int(a.location.chunk_index) and bx.compressed_offset==int(a.location.compressed_offset) and bx.compressed_bytes==int(a.location.compressed_bytes),"per-cell paired frame receipt"):return
		mapped.append(bx.compressed_sha256)
	var rejected:Dictionary={}
	for defect in ["bad_tail","wrong_source","wrong_frame","wrong_frame_span","wrong_order","word_count","word_range","word_hash","quadrant_coord","quadrant_offset","quadrant_hash","ltex_hash","ltex_order"]:
		var full:bool=defect=="bad_tail";var hh:Array[PackedByteArray]=[];var ss:Array[PackedByteArray]=[];var expected:String
		for i in (25 if full else 1):
			hh.append(heights[i]);ss.append(surfaces[i])
		if full: ss[24]="{".to_utf8_buffer();expected="json_string"
		else:
			var d:Dictionary=JSON.parse_string(ss[0].get_string_from_utf8()); var q:Dictionary=d.data
			match defect:
				"wrong_source":q.source.sha256="a".repeat(64);expected="source_mismatch"
				"wrong_frame":q.compressed_sha256="a".repeat(64);expected="frame_mismatch"
				"wrong_frame_span":q.location.compressed_offset+=1;expected="frame_mismatch"
				"wrong_order": q.cell_xy=[-1,-2];expected="cell_mismatch"
				"word_count":q.surface_codes.pop_back();expected="surface_count"
				"word_range":q.surface_codes[0]=65536;expected="surface_value"
				"word_hash":q.surface_codes[0]=int(q.surface_codes[0])^1;expected="surface_hash"
				"quadrant_coord":q.quadrants[0].file_quadrant_xy=[2,0];expected="quadrant_binding"
				"quadrant_offset":q.quadrants[0].source_offset+=16;expected="quadrant_binding"
				"quadrant_hash":q.quadrants[0].raw_bytes[0]=255;expected="quadrant_hash"
				"ltex_hash":q.ltex_form_ids[0]=123;expected="ltex_hash"
				"ltex_order":q.ltex_form_ids.reverse();expected="ltex_hash"
			ss[0]=JSON.stringify(d).to_utf8_buffer()
		var skip:Dictionary=importer.import_surface_region(hh,ss,KEY,SHA,anchor,shape if full else Vector2i.ONE)
		if not ensure(not skip.ok and skip.mesh==null and not skip.has("surface_codes_u16le") and not skip.has("quadrants") and skip.error.code==expected,"atomic refusal "+defect+" "+str(skip.get("error"))):return
		rejected[defect]=expected
	print("BTD_SURFACE_REAL ",JSON.stringify({"pid":OS.get_process_id(),"device_none":true,"vertices":v.size(),"triangles":ix.size()/3,"vertex_sha":digest(v.to_byte_array()),"index_sha":digest(ix.to_byte_array()),"raw_sha":digest(p.surface_codes_u16le),"quadrant_sha":digest(qr),"rare":rare,"ltex":p.ltex_form_ids,"frames":mapped,"negative":rejected}));quit(0)
