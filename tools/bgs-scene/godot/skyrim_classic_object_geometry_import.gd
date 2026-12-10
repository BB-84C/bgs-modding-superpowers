extends RefCounted
## Opt-in, materialless Classic BS100 diagnostic consumer. Never used by the default worker.
const Ordinary = preload("res://skyrim_object_lod_import.gd")
const Admission = preload("res://scene_json_admission.gd")
const Bounds = preload("res://skyrim_terrain_import.gd")
const GAME := "skyrim-se-classic"
const SCHEMA := "bgs-scene-skyrim-classic-object-geometry/v1"
const DATA := ["schema","game","bs_version","root_block","parts","blocks","scope","source","provider_scope"]
const PART := ["block_index","name","ancestors","shape_type","source_local_matrix_row_major","source_world_matrix_row_major","positions","uvs","indices","vertex_count","triangle_count","vertex_descriptor","vertex_stride","segments","av_flags"]
const TYPES := ["NiNode","BSMultiBoundNode","BSSubIndexTriShape","BSLightingShaderProperty","BSShaderTextureSet","BSMultiBound","BSMultiBoundAABB"]

static func _reject(code:String, field:String) -> Dictionary:
	return Ordinary._reject(code,field)

static func _segment_rows(rows:Variant, triangles:int, block_end:int) -> bool:
	if not rows is Array: return false
	if rows.size()==1: return Ordinary._segments(rows,triangles,false)
	if rows.size()!=2: return false
	for i in 2:
		var s:Variant=rows[i];var count:=0 if i==0 else triangles;var at:=block_end-18+i*9
		if not Ordinary._keys(s,["flags","start_index","triangle_count","source_offset"]) or not Bounds._is_uint(s.flags,0,0) or not Bounds._is_uint(s.start_index,0,0) or not Bounds._is_uint(s.triangle_count,count,count) or not Bounds._is_uint(s.source_offset,at,at): return false
	return true

## Caller pins the original edition, logical key and raw BTO SHA reported by the producer.
## The BTO's original matrix already includes tile origin: no tile offset is applied here.
static func import_geometry(bytes:PackedByteArray, expected_game:String, expected_key:String, expected_sha256:String, center_native_xyz:Vector3, units_per_native_unit:float) -> Dictionary:
	if expected_game!=GAME: return _reject("unsupported_game","expected_game")
	if not center_native_xyz.is_finite() or not is_finite(units_per_native_unit) or units_per_native_unit<=0: return _reject("invalid_placement","placement")
	var a:=Admission.new().admit(bytes,Bounds.MAX_JSON_BYTES)
	if not a.ok: return _reject(a.error.code,a.error.path)
	var e:Variant=a.value
	if not Ordinary._keys(e,["ok","command","error","data"]) or not e.ok is bool or not e.ok or e.command!="inspect-objects-geometry" or e.error!=null: return _reject("producer_envelope","envelope")
	var d:Variant=e.data
	if not Ordinary._keys(d,DATA) or d.schema!=SCHEMA or d.game!=GAME or not Bounds._is_uint(d.bs_version,100,100) or d.provider_scope!="frozen-root" or not d.scope is String or d.scope.is_empty() or d.scope.length()>512: return _reject("producer_identity","data")
	if not Ordinary._source(d.source) or d.source.sha256!=expected_sha256 or d.source.logical_path!=expected_key or not expected_key.contains("/objects/"): return _reject("source_identity","data.source")
	if not d.parts is Array or d.parts.size()!=1: return _reject("shape_roster","data.parts")
	var blocks:=Ordinary._blocks(d.blocks,int(d.source.size),1,0);var seen:Dictionary={}
	if blocks.size()!=TYPES.size(): return _reject("packet_binding","data.blocks")
	for type in TYPES:
		if blocks.count(type)!=1: return _reject("packet_binding","data.blocks")
	if not Ordinary._take(d.root_block,"NiNode",blocks,seen): return _reject("packet_binding","data.root_block")
	var p:Variant=d.parts[0]
	if not Ordinary._keys(p,PART) or p.shape_type!="BSSubIndexTriShape" or p.name not in ["Obj","objsnow"] or not p.ancestors is Array or p.ancestors.size()!=2 or p.ancestors[0]!=d.root_block or not Ordinary._take(p.ancestors[1],"BSMultiBoundNode",blocks,seen) or not Ordinary._take(p.block_index,"BSSubIndexTriShape",blocks,seen): return _reject("shape_binding","data.parts[0]")
	if p.vertex_descriptor!=Ordinary.DESCRIPTOR or not Bounds._is_uint(p.vertex_stride,28,28): return _reject("shape_layout","vertex_descriptor")
	if not Ordinary._geometry_counts(p): return _reject("geometry_counts","positions/uvs/indices")
	var block:Dictionary=d.blocks[int(p.block_index)];var flag_at:=int(block.source_offset)+12;var flags:Variant=p.av_flags
	if not Ordinary._keys(flags,["raw_u32","source_offset","uninterpreted_mask_u32","uninterpreted_bits_lsb0"]) or not Bounds._is_uint(flags.raw_u32,0x2080000e,0x2080000e) or not Bounds._is_uint(flags.source_offset,flag_at,flag_at) or not Bounds._is_uint(flags.uninterpreted_mask_u32,0x20800000,0x20800000) or not flags.uninterpreted_bits_lsb0 is Array or flags.uninterpreted_bits_lsb0.size()!=2 or not Bounds._is_uint(flags.uninterpreted_bits_lsb0[0],23,23) or not Bounds._is_uint(flags.uninterpreted_bits_lsb0[1],29,29): return _reject("av_flags","data.parts[0].av_flags")
	if not _segment_rows(p.segments,int(p.triangle_count),int(block.source_offset)+int(block.bytes)): return _reject("segment_table","data.parts[0].segments")
	# 72 B AV + 44 B shape header + arrays + zero particle count + segment count/rows.
	if int(block.bytes)!=124+28*int(p.vertex_count)+6*int(p.triangle_count)+9*p.segments.size(): return _reject("shape_extent","data.blocks")
	var g:=Ordinary._geometry_arrays(p,center_native_xyz,units_per_native_unit)
	if not g.ok: return g
	var mesh:=ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,g.arrays)
	if mesh.get_surface_count()!=1: return _reject("mesh_construction","data.parts")
	var part:Dictionary={"id":JSON.stringify([GAME,expected_key,expected_sha256,int(p.block_index)]),"mesh":mesh,"name":p.name,"block_index":int(p.block_index),"ancestors":p.ancestors,"av_flags":flags,"segments":p.segments,"source_local_matrix_row_major":p.source_local_matrix_row_major,"source_world_matrix_row_major":p.source_world_matrix_row_major}
	return {"ok":true,"error":null,"edition":GAME,"source":d.source,"parts":[part],"scope":"Materialless Classic object geometry diagnostic only; no visibility, shadow or segment behavior inferred."}
