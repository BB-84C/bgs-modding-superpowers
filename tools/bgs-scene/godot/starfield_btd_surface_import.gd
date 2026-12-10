extends RefCounted
## Explicit Starfield BTDB LOD0 height + second-plane diagnostic import (no I/O or textures).
const Height = preload("res://starfield_btd_pair_import.gd")
const Admission = preload("res://scene_json_admission.gd")
const Bounds = preload("res://skyrim_terrain_import.gd")
const SCHEMA := "bgs-scene-starfield-btd-surface-cell/v1"
const DATA := ["schema","game","version","lod","cell_xy","file_cell_xy","file_cell_origin_xy","sample_shape","sample_order","location","compressed_sha256","surface_u16le_sha256","quadrant_u8_sha256","ltex_u32le_sha256","surface_codes","quadrants","ltex_form_ids","scope","source","provider_scope"]
const FRAME_FIELDS := ["directory_offset","directory_entries","chunk_index","compressed_offset","compressed_bytes","inflated_bytes"]
const LOCATION := ["directory_offset","directory_entries","chunk_index","compressed_offset","compressed_bytes","inflated_bytes","surface_plane_offset_in_frame","surface_plane_bytes","quadrant_table_offset","ltex_table_offset"]
const SIDE := Height.SIDE
const TILE_WORDS := SIDE*SIDE
const TILE_BYTES := TILE_WORDS*2

static func _reject(code: String, field: String) -> Dictionary:
	return Height._reject(code,field)

static func _cell(bytes: PackedByteArray, xy: Vector2i, source: Dictionary, frame: Dictionary, label: String) -> Dictionary:
	var a := Admission.new().admit(bytes,Height.MAX_PACKET)
	if not a.ok: return _reject(a.error.code,label+"."+a.error.path)
	var e: Variant = a.value
	if not Height._keys(e,["command","ok","data","error"]) or e.command!="inspect-btd-surface-cell" or not e.ok is bool or not e.ok or e.error!=null:
		return _reject("producer_envelope",label)
	var d: Variant = e.data
	if not Height._keys(d,DATA) or d.schema!=SCHEMA or d.game!="starfield" or d.provider_scope!="frozen-root" or not Bounds._is_uint(d.version,6,6) or not Bounds._is_uint(d.lod,0,0) or not d.scope is String or d.scope.is_empty() or d.scope.length()>512:
		return _reject("producer_identity",label)
	if not d.source is Dictionary or d.source!=source: return _reject("source_mismatch",label+".source")
	var file_xy := xy+Vector2i(2,2)
	if not Height._xy(d.cell_xy,xy) or not Height._xy(d.file_cell_xy,file_xy) or not Height._xy(d.file_cell_origin_xy,Vector2i(-2,-2)) or not Height._xy(d.sample_shape,Vector2i(SIDE,SIDE)) or d.sample_order!="row-major: increasing X in each row, increasing Y between rows":
		return _reject("cell_mismatch",label+".cell_xy")
	var l: Variant = d.location
	if not Height._keys(l,LOCATION) or d.compressed_sha256!=frame.compressed_sha256: return _reject("frame_mismatch",label+".location")
	for k in FRAME_FIELDS:
		if not Bounds._is_uint(l[k],frame[k],frame[k]): return _reject("frame_mismatch",label+".location."+k)
	# In the admitted 5x5 layout the quadrant table ends before 6400 legacy bytes.
	var table: int = frame.directory_offset-6400-800
	@warning_ignore("integer_division")
	var table_count: int = (table-200-44)/4
	if not Bounds._is_uint(l.surface_plane_offset_in_frame,TILE_BYTES,TILE_BYTES) or not Bounds._is_uint(l.surface_plane_bytes,TILE_BYTES,TILE_BYTES) or not Bounds._is_uint(l.quadrant_table_offset,table,table) or not Bounds._is_uint(l.ltex_table_offset,44,44):
		return _reject("frame_mismatch",label+".location")
	if not d.surface_codes is Array or d.surface_codes.size()!=TILE_WORDS: return _reject("surface_count",label+".surface_codes")
	var words:=PackedByteArray(); words.resize(TILE_BYTES)
	for i in TILE_WORDS:
		if not Bounds._is_uint(d.surface_codes[i],0,65535): return _reject("surface_value",label+".surface_codes[%d]"%i)
		words.encode_u16(2*i,int(d.surface_codes[i]))
	if Height._sha(words)!=d.surface_u16le_sha256: return _reject("surface_hash",label+".surface_u16le_sha256")
	if not d.quadrants is Array or d.quadrants.size()!=4: return _reject("quadrant_binding",label+".quadrants")
	var rows:Array=[]; var row_bytes:=PackedByteArray()
	for qy in 2:
		for qx in 2:
			var q: Variant = d.quadrants[2*qy+qx]; var local:=Vector2i(qx,qy);var f:=2*file_xy+local;var at:=table+8*(10*f.y+f.x)
			if not Height._keys(q,["cell_quadrant_xy","file_quadrant_xy","source_offset","raw_bytes"]) or not Height._xy(q.cell_quadrant_xy,local) or not Height._xy(q.file_quadrant_xy,f) or not Bounds._is_uint(q.source_offset,at,at) or not q.raw_bytes is Array or q.raw_bytes.size()!=8:
				return _reject("quadrant_binding",label+".quadrants")
			var b:=PackedByteArray()
			for v in q.raw_bytes:
				if not Bounds._is_uint(v,0,255): return _reject("quadrant_value",label+".quadrants")
				b.append(int(v))
			row_bytes.append_array(b);rows.append({"cell_xy":xy,"cell_quadrant_xy":local,"file_quadrant_xy":f,"source_offset":at,"raw_bytes":b})
	if Height._sha(row_bytes)!=d.quadrant_u8_sha256: return _reject("quadrant_hash",label+".quadrant_u8_sha256")
	if not d.ltex_form_ids is Array or d.ltex_form_ids.size()!=table_count: return _reject("ltex_count",label+".ltex_form_ids")
	var ltex:=PackedByteArray();ltex.resize(4*table_count);var ids:Array=[]
	for i in table_count:
		if not Bounds._is_uint(d.ltex_form_ids[i],0,4294967295): return _reject("ltex_value",label+".ltex_form_ids")
		var v:=int(d.ltex_form_ids[i]);ltex.encode_u32(4*i,v);ids.append(v)
	if Height._sha(ltex)!=d.ltex_u32le_sha256: return _reject("ltex_hash",label+".ltex_u32le_sha256")
	return {"ok":true,"words":words,"rows":rows,"ids":ids,"ltex_u32le":ltex,"cell_surface_sha256":d.surface_u16le_sha256}

## Both arrays are ordered +X then +Y from southwest_xy. No mesh is built until
## every height/surface packet and their matching compressed-frame identities pass.
static func import_surface_region(height_packets: Array[PackedByteArray], surface_packets: Array[PackedByteArray], expected_key: String, expected_source_sha256: String, southwest_xy: Vector2i, shape: Vector2i) -> Dictionary:
	if surface_packets.size()!=height_packets.size() or surface_packets.size()>25: return _reject("packet_count","surface_packets")
	for i in surface_packets.size():
		if surface_packets[i].is_empty() or surface_packets[i].size()>Height.MAX_PACKET: return _reject("json_bytes","surface_packets[%d]"%i)
	var p := Height._prepare_region(height_packets,expected_key,expected_source_sha256,southwest_xy,shape)
	if not p.ok: return p
	var cells:Array=[];var ltex:=PackedByteArray();var ids:Array=[];var digests:Array=[]
	for i in surface_packets.size():
		var c := _cell(surface_packets[i],p.cell_xy[i],p.source,p.frame_pins[i],"surface_packets[%d]"%i)
		if not c.ok: return c
		if i==0: ltex=c.ltex_u32le;ids=c.ids
		elif c.ltex_u32le!=ltex: return _reject("ltex_mismatch","surface_packets[%d].ltex_form_ids"%i)
		cells.append(c);digests.append(c.cell_surface_sha256)
	var qw := 2*shape.x;var quadrants:Array=[];quadrants.resize(4*cells.size())
	var words:=PackedByteArray()
	for row in shape.y:
		for col in shape.x:
			for qy in 2:
				for qx in 2:
					quadrants[(2*row+qy)*qw+2*col+qx]=cells[row*shape.x+col].rows[2*qy+qx]
		for y in SIDE:
			for col in shape.x:
				var b:PackedByteArray=cells[row*shape.x+col].words
				words.append_array(b.slice(2*y*SIDE,2*(y+1)*SIDE))
	var result:=Height._publish_region(p,southwest_xy,shape)
	if not result.ok: return result
	result.merge({"surface_codes_u16le":words,"surface_u16le_sha256":Height._sha(words),"cell_surface_sha256":digests,"cell_frames":p.frame_pins,"quadrants":quadrants,"quadrant_shape":2*shape,"ltex_form_ids":ids,"ltex_u32le_sha256":Height._sha(ltex),"surface_scope":"Opaque uint16, quadrant bytes and raw source IDs; no shader weights, material or world Z"})
	return result
