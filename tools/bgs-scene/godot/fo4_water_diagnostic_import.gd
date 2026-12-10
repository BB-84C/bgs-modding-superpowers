extends RefCounted
## Opt-in BS130 WATER geometry only. No file access, water material, or runtime claim.
const Admission = preload("res://scene_json_admission.gd")
const Bounds = preload("res://skyrim_terrain_import.gd")
const SCHEMA := "bgs-scene-fo4-terrain-water/v1"
const SEGMENTED := "bgs-scene-fo4-terrain-water-segmented/v1"
const SEGMENT_SLOTS := 16 # Bounded observed flat table, not a general segment hierarchy.
const MAX_JSON := 16 * 1024 * 1024
const EFFECT_BYTES := 104

static func _reject(code: String, field: String, message: String) -> Dictionary:
	return {"ok":false,"status":"rejected","mesh":null,"error":{"code":code,"field":field,"message":message}}

static func _matrix(a: Variant) -> bool:
	return Bounds._float_tuple(a,16) and a[12]==0 and a[13]==0 and a[14]==0 and a[15]==1

static func _multiply(a: Array, b: Array) -> Array:
	var p: Array=[]
	for row in 4:
		for col in 4:
			var v := 0.0
			for k in 4:v += float(a[row*4+k])*float(b[k*4+col])
			p.append(v)
	return p

static func _effect(value: Variant, n: int) -> bool:
	if not value is Dictionary or not Bounds._is_uint(value.get("bytes"),EFFECT_BYTES,EFFECT_BYTES) or not Bounds._is_uint(value.get("source_offset"),0,n-EFFECT_BYTES):return false
	var hex: Variant=value.get("raw_hex")
	if not hex is String or hex.length()!=2*EFFECT_BYTES:return false
	for i in hex.length():
		if not "0123456789abcdefABCDEF".contains(hex[i]):return false
	return true

static func _bindings(w: Dictionary, source_size: int) -> bool:
	var ids: Array=[]
	for k in ["root_block","water_root_block","shape_block","effect_block"]:
		var id: Variant=w.get(k)
		if not Bounds._is_uint(id,0,199999) or ids.has(int(id)):return false
		ids.append(int(id))
	var chain: Variant=w.get("ancestry");var result: Variant=w.get("source_world_matrix_row_major")
	if not _matrix(result) or not chain is Array or chain.size()!=3 or not _effect(w.get("effect"),source_size):return false
	var acc: Array=[1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
	for index in 3:
		var node: Variant=chain[index]
		if not node is Dictionary or not Bounds._is_uint(node.get("block_index"),ids[index],ids[index]) or not _matrix(node.get("local_matrix_row_major")):return false
		acc=_multiply(acc,node.local_matrix_row_major)
	for i in 16:
		if not is_finite(acc[i]) or absf(acc[i]-float(result[i]))>0.000001*maxf(1.0,absf(float(result[i]))):return false
	return true

static func _ranges(table: Variant, index_count: int) -> Array:
	if not table is Dictionary or not Bounds._is_uint(table.get("raw_first_counter"),0,4294967295) or not Bounds._is_uint(table.get("segment_count"),SEGMENT_SLOTS,SEGMENT_SLOTS) or not Bounds._is_uint(table.get("total_segments"),SEGMENT_SLOTS,SEGMENT_SLOTS):return []
	var entries: Variant=table.get("entries")
	if not entries is Array or entries.size()!=SEGMENT_SLOTS:return []
	var cursor:=0;var result:Array=[]
	for i in SEGMENT_SLOTS:
		var e: Variant=entries[i]
		if not e is Dictionary or not Bounds._is_uint(e.get("segment_index"),i,i) or not Bounds._is_uint(e.get("start_index"),0,index_count) or not Bounds._is_uint(e.get("primitive_count"),0,index_count/3) or not Bounds._is_number(e.get("parent_array_index")) or e.parent_array_index!=-1 or not Bounds._is_uint(e.get("subsegment_count"),0,0):return []
		var start:=int(e.start_index);var triangles:=int(e.primitive_count)
		if triangles==0:
			if start!=0:return []
		else:
			if start!=cursor or start+triangles*3>index_count:return []
			cursor+=triangles*3
		result.append({"segment_index":i,"start_index":start,"primitive_count":triangles,"mesh":null})
	return result if cursor==index_count else []

static func _build(vertices: PackedVector3Array, indices: PackedInt32Array) -> ArrayMesh:
	var arrays: Array=[];arrays.resize(Mesh.ARRAY_MAX);arrays[Mesh.ARRAY_VERTEX]=vertices;arrays[Mesh.ARRAY_INDEX]=indices
	var mesh:=ArrayMesh.new();mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
	return mesh if mesh.get_surface_count()==1 else null

## Placement is explicit; coordinates are (X,Z,-Y) after one external offset and center.
static func import_water(bytes: PackedByteArray, expected_game: String, offset: Vector3, center: Vector3, scale: float) -> Dictionary:
	if expected_game!="fallout4":return _reject("unsupported_game","expected_game","Requires explicit fallout4")
	if not offset.is_finite() or not center.is_finite() or not is_finite(scale) or scale<=0:return _reject("invalid_placement","placement","Expected finite placement and positive scale")
	var decoder: Dictionary=Admission.new().admit(bytes,MAX_JSON)
	if not decoder.ok:return _reject(decoder.error.code,decoder.error.path,decoder.error.message)
	var env: Variant=decoder.value
	if not env is Dictionary or not env.get("ok") is bool or env.ok!=true or env.get("command")!="inspect-water" or not env.has("error") or env.error!=null or not env.get("data") is Dictionary:return _reject("producer_envelope","envelope","Requires one successful inspect-water envelope")
	var d: Dictionary=env.data
	var segmented: bool=d.get("schema")==SEGMENTED
	if (not segmented and d.get("schema")!=SCHEMA) or d.get("game")!=expected_game or not Bounds._is_uint(d.get("bs_version"),130,130):return _reject("producer_identity","data","Requires the explicit FO4 BS130 WATER schema")
	if not Bounds._source(d.get("source")) or d.get("provider_scope")!="frozen-root" or not d.has("water"):return _reject("producer_source","data.source","Requires bounded frozen BTR identity and an explicit WATER field")
	var w: Variant=d.water
	if not segmented and d.get("status")=="no_water_branch" and w==null:return {"ok":true,"status":"no_water_branch","mesh":null,"source":d.source,"metadata":null,"error":null}
	if d.get("status")!="complete" or not w is Dictionary:return _reject("branch_status","data.water","Branch status and WATER payload contradict")
	if not _bindings(w,int(d.source.size)):return _reject("water_binding","data.water.ancestry/effect","Malformed block binding, affine chain, or opaque effect range/bytes")
	var vc: Variant=w.get("vertex_count");var tc: Variant=w.get("triangle_count"); var pos: Variant=w.get("positions");var ix: Variant=w.get("indices");var opaque: Variant=w.get("opaque_fourth_halfword_u16")
	if not Bounds._is_uint(vc,3,65535) or not Bounds._is_uint(tc,1,2000000) or not pos is Array or not ix is Array or not opaque is Array or pos.size()!=int(vc) or ix.size()!=3*int(tc) or opaque.size()!=int(vc):return _reject("mesh_counts","data.water","Declared and actual WATER stream extents must agree")
	var ranges:Array=[]
	if segmented:
		ranges=_ranges(w.get("segment_table"),ix.size())
		if ranges.is_empty():return _reject("segment_table","data.water.segment_table","Need ordered, exact, disjoint original flat segment ranges")
	elif w.has("segment_table"):return _reject("segment_table","data.water.segment_table","Ordinary WATER must not carry a segment table")
	var vertices:=PackedVector3Array();vertices.resize(int(vc));var indices:=PackedInt32Array();indices.resize(ix.size());var matrix: Array=w.source_world_matrix_row_major
	for i in pos.size():
		var v: Variant=pos[i]
		if not Bounds._float_tuple(v,3) or not Bounds._is_uint(opaque[i],0,65535):return _reject("vertex_values","data.water.positions/opaque","Need finite XYZ and raw fourth u16 words")
		var x: float=(matrix[0]*v[0]+matrix[1]*v[1]+matrix[2]*v[2]+matrix[3]+offset.x-center.x)*scale
		var y: float=(matrix[8]*v[0]+matrix[9]*v[1]+matrix[10]*v[2]+matrix[11]+offset.z-center.z)*scale
		var z: float=-(matrix[4]*v[0]+matrix[5]*v[1]+matrix[6]*v[2]+matrix[7]+offset.y-center.y)*scale
		if not Bounds._float_tuple([x,y,z],3):return _reject("placement_overflow","data.water.positions","Transformed XYZ exceeds finite f32")
		vertices[i]=Vector3(x if x!=0 else 0.0,y if y!=0 else 0.0,z if z!=0 else 0.0)
	for j in ix.size():
		if not Bounds._is_uint(ix[j],0,int(vc)-1):return _reject("index_range","data.water.indices","Need exact in-range original triangle indices")
		indices[j]=int(ix[j])
	var mesh:=_build(vertices,indices)
	if mesh==null:return _reject("mesh_construction","data.water","Expected exactly one WATER triangle surface")
	var out: Dictionary={"ok":true,"status":"complete","mesh":mesh,"source":d.source,"metadata":{"root_block":w.root_block,"water_root_block":w.water_root_block,"shape_block":w.shape_block,"effect_block":w.effect_block,"ancestry":w.ancestry,"source_world_matrix_row_major":matrix,"opaque_fourth_halfword_u16":opaque,"effect":w.effect,"material_semantics":"unknown_not_interpreted"},"error":null}
	if segmented:
		for row in ranges:
			if row.primitive_count==0:continue
			var sub:=_build(vertices,indices.slice(row.start_index,row.start_index+3*row.primitive_count))
			if sub==null:return _reject("mesh_construction","data.water.segment_table","Segment did not build one triangle surface")
			row.mesh=sub
		out["segments"]=ranges
		out.metadata["segment_table"]=w.segment_table
	return out
