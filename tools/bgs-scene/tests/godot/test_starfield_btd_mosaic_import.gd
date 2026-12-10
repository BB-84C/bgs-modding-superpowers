extends SceneTree

const MODULE := "res://starfield_btd_pair_import.gd"
const KEY := "terrain/settletheeleosretreatworld.btd"
const SOURCE_SHA := "06d7df4a86b2df865a941aaf2d9a72b2244ceebc414fcc109e76eb18b7b4cd0c"
const FULL_SHA := "19f03fb4056f6c4b00c5226f5f5d5c99cba9ff3d00f489f59ab9b2b3678cd6d3"
const SIDE := 128
const WIDTH := 640
var checks := 0

func need(ok: bool, why: String) -> bool:
	if not ok:
		printerr("BTD_MOSAIC_FAILED ",why); quit(1); return false
	checks += 1
	return true

func sha(bytes: PackedByteArray) -> String:
	var h := HashingContext.new(); h.start(HashingContext.HASH_SHA256); h.update(bytes)
	return h.finish().hex_encode()

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"no rendering device"):return
	var args := OS.get_cmdline_user_args()
	if not need(args.size()==26,"25 original CLI packets and independent 640x640 u16le lattice"):return
	var packets: Array[PackedByteArray] = []
	for i in 25:
		packets.append(FileAccess.get_file_as_bytes(args[i]))
		if not need(not packets[i].is_empty(),"actual CLI stdout file %d" % i):return
	var frozen := FileAccess.get_file_as_bytes(args[25])
	if not need(frozen.size()==WIDTH*WIDTH*2 and sha(frozen)==FULL_SHA,"exact independent frozen lattice"):return
	var prior: Script = load(MODULE)
	var has_region := false
	for method in prior.get_script_method_list():
		if method.name == "import_region": has_region = true
	if not need(has_region,"real 25-cell input requires missing rectangular import"):return
	var anchor := Vector2i(-2,-2);var size := Vector2i(5,5)
	var region: Dictionary = prior.import_region(packets,KEY,SOURCE_SHA,anchor,size)
	if not need(region.ok and region.mesh is ArrayMesh and region.source.logical_path==KEY and region.source.sha256==SOURCE_SHA and region.southwest_xy==anchor and region.cell_shape==size and region.sample_shape==Vector2i(WIDTH,WIDTH),"actual 5x5 mosaic and source: "+str(region.get("error"))):return
	var mesh: ArrayMesh = region.mesh;var box:=mesh.get_aabb()
	if not need(mesh.get_surface_count()==1 and mesh.surface_get_primitive_type(0)==Mesh.PRIMITIVE_TRIANGLES and mesh.surface_get_material(0)==null and box.position.x==0 and box.end.x==639 and box.position.z==-639 and box.end.z==0,"one materialless surface with original outer extent only"):return
	var a := mesh.surface_get_arrays(0);var v: PackedVector3Array=a[Mesh.ARRAY_VERTEX];var ix: PackedInt32Array=a[Mesh.ARRAY_INDEX]
	if not need(v.size()==WIDTH*WIDTH and ix.size()==6*(WIDTH-1)*(WIDTH-1),"actual whole array size"):return
	if not need(region.source_words_u16le==frozen and region.height_u16le_sha256==FULL_SHA and region.cell_xy.size()==25,"original raw plane and source order"):return
	for j in 25:
		if not need(region.cell_xy[j]==anchor+Vector2i(j%5,int(j/5.0)),"ordered recorded cell %d" % j):return
	for n in v.size():
		var y:=int(n/640.0);var x:=n%WIDTH
		if v[n]!=Vector3(x,float(frozen.decode_u16(2*n))/65535.0,-y):
			need(false,"actual XYZ at %d,%d differs" % [x,y]);return
	var crossing:=0;var junctions:=0;var outer:=0
	for y in WIDTH-1:
		for x in WIDTH-1:
			var n:=y*WIDTH+x;var at:=6*(y*(WIDTH-1)+x)
			if ix[at]!=n or ix[at+1]!=n+WIDTH or ix[at+2]!=n+1 or ix[at+3]!=n+1 or ix[at+4]!=n+WIDTH or ix[at+5]!=n+WIDTH+1:
				need(false,"actual triangle indices at %d,%d differ" % [x,y]);return
			var sx:=x%SIDE==SIDE-1;var sy:=y%SIDE==SIDE-1
			if sx or sy:crossing+=1
			if sx and sy:junctions+=1
			if x==0 or y==0 or x==WIDTH-2 or y==WIDTH-2:outer+=1
	if not need(crossing==5096 and junctions==16 and outer==2552,"all four-way junction quads, spanning quads and non-duplicated outer quad ring"):return
	var edges:Array=[]
	for cy in 5:
		for cx in 5:
			for direction in ["east","north"]:
				if (direction=="east" and cx==4) or (direction=="north" and cy==4):continue
				var words:=PackedByteArray();words.resize(SIDE*4)
				for j in SIDE:
					var n: int = (cy*SIDE+j)*WIDTH+(cx+1)*SIDE-1 if direction=="east" else ((cy+1)*SIDE-1)*WIDTH+cx*SIDE+j
					var m: int = n+(1 if direction=="east" else WIDTH)
					var u0:=roundi(v[n].y*65535.0);var u1:=roundi(v[m].y*65535.0)
					if u0!=frozen.decode_u16(2*n) or u1!=frozen.decode_u16(2*m):
						need(false,"original adjacent edge samples differ");return
					words.encode_u16(j*4,u0);words.encode_u16(j*4+2,u1)
				edges.append({"x":cx-2,"y":cy-2,"direction":direction,"pairs":SIDE,"sha256":sha(words)})
	if not need(edges.size()==40,"all 40 internal edges with exact 5120 adjacent pairs"):return
	var mini: Array[PackedByteArray] = [packets[0],packets[1],packets[5],packets[6]]
	var subset: Dictionary = prior.import_region(mini,KEY,SOURCE_SHA,anchor,Vector2i(2,2))
	if not need(subset.ok and subset.sample_shape==Vector2i(256,256) and subset.mesh.surface_get_array_len(0)==65536,"arbitrary rectangular subregion via exact file coordinates"):return
	for y in 256:
		if not need(subset.source_words_u16le.slice(y*512,(y+1)*512)==frozen.slice(y*1280,y*1280+512),"subset raw row %d" % y):return
	var refuses := {}
	for n in ["missing","duplicate","shuffled","wrong_origin","negative_size","overflow_size","beyond_extent","bad_last","wrong_last_source","other_physical_source","broken_last_row_chunk","oversized_packet"]:
		var t := packets.duplicate();var o:=anchor;var s:=size;var code: String
		match n:
			"missing":t.pop_back();code="packet_count"
			"duplicate":t[24]=t[23];code="cell_identity"
			"shuffled":t[0]=packets[1];t[1]=packets[0];code="cell_identity"
			"wrong_origin":o=Vector2i(-3,-2);code="expected_region"
			"negative_size":s=Vector2i(-1,5);code="expected_region"
			"overflow_size":s=Vector2i(2147483647,5);code="expected_region"
			"beyond_extent":o=Vector2i(-1,-2);code="expected_region"
			"bad_last":t[24]="{".to_utf8_buffer();code="json_string"
			"oversized_packet":var b:=PackedByteArray();b.resize(256*1024+1);t[24]=b;code="json_bytes"
			_:
				var d: Dictionary=JSON.parse_string(t[24].get_string_from_utf8())
				if n=="wrong_last_source":d.data.source.sha256="a".repeat(64);code="source_identity"
				elif n=="other_physical_source":d.data.source.physical_path="D:/other/same.btd";code="source_mismatch"
				else:d.data.location.compressed_offset-=1;code="chunk_mismatch"
				t[24]=JSON.stringify(d).to_utf8_buffer()
		var deny: Dictionary=prior.import_region(t,KEY,SOURCE_SHA,o,s)
		if not need(not deny.ok and deny.mesh==null and not deny.has("source_words_u16le") and deny.error.code==code,"atomic rejection "+n+": "+str(deny.get("error"))):return
		refuses[n]=deny.error.code
	print("BTD_MOSAIC_REAL ",JSON.stringify({"pid":OS.get_process_id(),"device_none":true,"vertices":v.size(),"triangles":ix.size()/3,"crossing_quads":crossing,"junction_quads":junctions,"outer_ring_quads":outer,"edge_pairs":40*SIDE,"edges":edges,"vertices_sha256":sha(v.to_byte_array()),"indices_sha256":sha(ix.to_byte_array()),"raw_sha256":region.height_u16le_sha256,"checks":checks,"refusals":refuses}))
	quit(0)
