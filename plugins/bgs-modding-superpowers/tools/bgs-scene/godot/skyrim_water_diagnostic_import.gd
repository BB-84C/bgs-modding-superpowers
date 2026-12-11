extends RefCounted
## Explicit BS100 WATER geometry only. No file lookup, material semantics or scene setup.
const Admission = preload("res://scene_json_admission.gd")
const Land = preload("res://skyrim_terrain_import.gd")
const ORDINARY := "bgs-scene-skyrim-terrain-water/v1"
const SEGMENTED := "bgs-scene-skyrim-terrain-water-segmented/v1"
const MAX_SHAPES := 3
const SEGMENT_SLOTS := 16
const MAX_BLOCK := 199999
const SHAPE_FIELDS := ["root_block", "water_root_block", "shape_block", "ancestry", "source_world_matrix_row_major", "positions", "indices", "triangle_count", "vertex_count"]

static func _reject(code: String, field: String) -> Dictionary:
	return {"ok":false, "status":"rejected", "shapes":[], "error":{"code":code,"field":field}}

static func _keys(v: Variant, wanted: Array) -> bool:
	if not v is Dictionary or v.size() != wanted.size(): return false
	for k in wanted:
		if not v.has(k): return false
	return true

static func _chain(s: Dictionary) -> bool:
	var ids: Array=[]
	for k in ["root_block", "water_root_block", "shape_block"]:
		if not Land._is_uint(s[k],0,MAX_BLOCK) or ids.has(int(s[k])): return false
		ids.append(int(s[k]))
	var ancestry: Variant=s.ancestry
	var expected: Variant=s.source_world_matrix_row_major
	if not ancestry is Array or ancestry.size()!=3 or not Land._matrix(expected): return false
	var accum: Array=[1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
	for i in 3:
		var node: Variant=ancestry[i]
		if not _keys(node,["block_index","local_matrix_row_major"]) or not Land._is_uint(node.block_index,ids[i],ids[i]) or not Land._matrix(node.local_matrix_row_major): return false
		var next: Array=[]
		for row in 4:
			for col in 4:
				var cell := 0.0
				for k in 4:
					cell+=float(accum[row*4+k])*float(node.local_matrix_row_major[k*4+col])
				next.append(cell)
		accum=next
	for i in 16:
		if not is_finite(accum[i]) or absf(accum[i]-float(expected[i]))>1e-6*maxf(1.0,absf(float(expected[i]))): return false
	return true

static func _segments(v: Variant, count: int) -> Array:
	if not v is Array or v.size()!=SEGMENT_SLOTS: return []
	var active:=0
	var rows:Array=[]
	for i in SEGMENT_SLOTS:
		var e:Variant=v[i]
		if not _keys(e,["segment_index","flags","start_index","triangle_count"]) or not Land._is_uint(e.segment_index,i,i) or not Land._is_uint(e.start_index,0,0) or not Land._is_uint(e.flags,0,0) or not Land._is_uint(e.triangle_count,0,count): return []
		var n:=int(e.triangle_count)
		if n!=0:
			if n!=count: return []
			active+=1
		rows.append({"segment_index":i,"flags":0,"start_index":0,"triangle_count":n,"draw":n>0})
	return rows if active==1 else []

static func _admit_shape(s:Variant, segmented:bool, offset:Vector3, center:Vector3, scale:float) -> Dictionary:
	var fields:=SHAPE_FIELDS+["segments"] if segmented else SHAPE_FIELDS
	if not _keys(s,fields) or not _chain(s): return _reject("water_binding","ancestry/fields")
	if not Land._is_uint(s.vertex_count,3,Land.MAX_BS100_COUNT) or not Land._is_uint(s.triangle_count,1,Land.MAX_BS100_COUNT) or not s.positions is Array or not s.indices is Array or s.positions.size()!=int(s.vertex_count) or s.indices.size()!=3*int(s.triangle_count): return _reject("mesh_counts","positions/indices")
	var rows:Array=[]
	var active:Variant=null
	if segmented:
		rows=_segments(s.segments,int(s.triangle_count))
		if rows.is_empty(): return _reject("segment_table","segments")
		for e in rows:
			if e.draw: active=e.segment_index
	var vertices:=PackedVector3Array()
	var indices:=PackedInt32Array()
	vertices.resize(int(s.vertex_count))
	indices.resize(s.indices.size())
	var m:Array=s.source_world_matrix_row_major
	for i in s.positions.size():
		var a:Variant=s.positions[i]
		if not Land._float_tuple(a,3): return _reject("vertex_values","positions")
		# Match inspect-land's scalar placement order; add the external offset once.
		var x:float=(m[0]*a[0]+m[1]*a[1]+m[2]*a[2]+m[3]+offset.x-center.x)*scale
		var y:float=(m[8]*a[0]+m[9]*a[1]+m[10]*a[2]+m[11]+offset.z-center.z)*scale
		var z:float=(m[4]*a[0]+m[5]*a[1]+m[6]*a[2]+m[7]+offset.y-center.y)*-scale
		if not Land._float_tuple([x,y,z],3): return _reject("placement_overflow","positions")
		vertices[i]=Vector3(x,y,z if z!=0.0 else 0.0)
	for i in s.indices.size():
		if not Land._is_uint(s.indices[i],0,int(s.vertex_count)-1): return _reject("index_range","indices")
		indices[i]=int(s.indices[i])
	return {"ok":true,"vertices":vertices,"indices":indices,"segments":rows,"active_segment":active}

## Explicit opt-in. Validate the entire packet before allocating any ArrayMesh.
static func import_water(bytes:PackedByteArray, expected_game:String, tile_offset_native_xyz:Vector3, center_native_xyz:Vector3, units_per_native_unit:float) -> Dictionary:
	if not expected_game in Land.GAMES: return _reject("unsupported_game","expected_game")
	if not tile_offset_native_xyz.is_finite() or not center_native_xyz.is_finite() or not is_finite(units_per_native_unit) or units_per_native_unit<=0: return _reject("invalid_placement","placement")
	var checked:Dictionary=Admission.new().admit(bytes,Land.MAX_JSON_BYTES)
	if not checked.ok: return _reject(checked.error.code,checked.error.path)
	var e:Variant=checked.value
	if not _keys(e,["ok","command","error","data"]) or not e.ok is bool or not e.ok or e.command!="inspect-water" or e.error!=null: return _reject("producer_envelope","envelope")
	var d:Variant=e.data
	if not _keys(d,["schema","game","bs_version","status","provider_scope","scope","source","water"]) or d.game!=expected_game or not Land._is_uint(d.bs_version,100,100) or not d.schema in [ORDINARY,SEGMENTED]: return _reject("producer_identity","data")
	if not _keys(d.source,["logical_path","sha256","size","physical_path"]) or not Land._source(d.source) or not d.source.physical_path is String or d.source.physical_path.is_empty() or d.source.physical_path.length()>4096 or not d.scope is String or d.scope.is_empty() or d.scope.length()>512 or d.provider_scope!="frozen-root": return _reject("producer_source","data.source")
	var segmented:bool=d.schema==SEGMENTED
	if not segmented and d.status=="no_water_branch" and d.water==null:
		return {"ok":true,"status":"no_water_branch","source":d.source,"shapes":[],"error":null}
	if d.status!="complete" or not d.water is Dictionary: return _reject("branch_status","data.water")
	var shapes:Array
	if segmented:
		if not _keys(d.water,["shapes"]) or not d.water.shapes is Array or d.water.shapes.is_empty() or d.water.shapes.size()>MAX_SHAPES: return _reject("shape_roster","data.water.shapes")
		shapes=d.water.shapes
	else: shapes=[d.water]
	var roster:Dictionary={}
	var packets:Array=[]
	for i in shapes.size():
		var s:Variant=shapes[i]
		var a:=_admit_shape(s,segmented,tile_offset_native_xyz,center_native_xyz,units_per_native_unit)
		if not a.ok: return _reject(a.error.code,"data.water[%d].%s" % [i,a.error.field])
		var id:=int(s.shape_block)
		if roster.has(id) or (i>0 and (s.ancestry[0]!=shapes[0].ancestry[0] or s.ancestry[1]!=shapes[0].ancestry[1])): return _reject("shape_roster","data.water.shapes")
		roster[id]=true
		packets.append(a)
	var out:Array=[]
	for i in shapes.size():
		var s:Dictionary=shapes[i]
		var a:Dictionary=packets[i]
		var arrays:Array=[]
		arrays.resize(Mesh.ARRAY_MAX)
		arrays[Mesh.ARRAY_VERTEX]=a.vertices
		arrays[Mesh.ARRAY_INDEX]=a.indices
		var mesh:=ArrayMesh.new()
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
		if mesh.get_surface_count()!=1: return _reject("mesh_construction","data.water")
		out.append({"id":JSON.stringify([expected_game,d.source.logical_path,d.source.sha256,int(s.shape_block)]),"shape_block":int(s.shape_block),"root_block":int(s.root_block),"water_root_block":int(s.water_root_block),"ancestry":s.ancestry,"source_world_matrix_row_major":s.source_world_matrix_row_major,"vertex_count":int(s.vertex_count),"triangle_count":int(s.triangle_count),"active_segment":a.active_segment,"segments":a.segments,"mesh":mesh})
	return {"ok":true,"status":"complete","source":d.source,"shapes":out,"error":null}
