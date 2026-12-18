extends RefCounted
## Explicit geometry-only consumer for qualified Skyrim SE Classic and NG BS100 BTO packets.
const Admission = preload("res://scene_json_admission.gd")
const Bounds = preload("res://skyrim_terrain_import.gd")
const SCHEMA := "bgs-scene-skyrim-object-lod/v1"
const GAME := "skyrim-ng"
const CLASSIC := "skyrim-se-classic"
const MAX_BTO_BYTES := 1024 * 1024
const DESCRIPTOR := "0001b00000650407"
const SEGMENTED_SCHEMA := "bgs-scene-skyrim-object-lod-segmented-large-ref/v1"
const MIXED_SCHEMA := "bgs-scene-skyrim-object-lod-mixed/v1"
const MIXED_ROLES := ["Obj", "obj-LargeRef", "objHD-LargeRef"]
const SEGMENTED_DESCRIPTOR := "0003b00007650408"
const SEGMENTED_TEXTURE := "textures/landscape/mountains/mountainslab02.dds"
const PART_KEYS := ["block_index","name","shape_type","ancestors","bound","shader_block","shader_subtype","shader_flags","texture_set_block","vertex_descriptor","vertex_stride","vertex_count","triangle_count","source_local_matrix_row_major","source_world_matrix_row_major","positions","uvs","indices","segments"]
## Generator output (DynDOLOD / xLODGen LODGen family): one published part may bind its own
## authored texture set, so the packet carries per-part keys and recorded degradations
## instead of the single stock atlas contract. Source sizes are the generator's, not 1 MiB.
const DEGRADED_SCHEMA := "bgs-scene-skyrim-object-lod-degraded/v1"
const MAX_BTO_BYTES_DEGRADED := 16 * 1024 * 1024
const DEGRADED_PART_KEYS := ["block_index","name","shape_type","ancestors","shader_block","shader_subtype","shader_flags","texture_set_block","vertex_descriptor","vertex_stride","vertex_count","triangle_count","source_local_matrix_row_major","source_world_matrix_row_major","positions","uvs","indices","segments","texture_keys"]

static func _reject(code:String, field:String) -> Dictionary:
	return {"ok":false,"parts":[],"error":{"code":code,"field":field}}

static func _keys(v:Variant, keys:Array) -> bool:
	if not v is Dictionary or v.size()!=keys.size(): return false
	for k in keys:
		if not v.has(k): return false
	return true

static func _source(d:Variant) -> bool:
	if not _keys(d,["logical_path","physical_path","sha256","size"]) or not Bounds._logical_key(d.logical_path,"meshes/terrain/",".bto") or not Bounds._is_uint(d.size,1,MAX_BTO_BYTES): return false
	if not d.physical_path is String or d.physical_path.is_empty() or d.physical_path.length()>4096 or not d.sha256 is String or d.sha256.length()!=64: return false
	for c in d.sha256:
		if not "0123456789abcdef".contains(c): return false
	return true

static func _blocks(rows:Variant, length:int, parts:int, extra_blocks:int) -> Array:
	if not rows is Array or rows.size()!=2+5*parts+extra_blocks: return []
	var out:Array=[]
	var end:=0
	for i in rows.size():
		var b:Variant=rows[i]
		if not _keys(b,["block_index","type","source_offset","bytes"]) or not Bounds._is_uint(b.block_index,i,i) or not b.type is String or not Bounds._is_uint(b.source_offset,1,length-8) or not Bounds._is_uint(b.bytes,1,length-int(b.source_offset)-8): return []
		if i>0 and b.source_offset!=end: return []
		out.append(b.type)
		end=int(b.source_offset)+int(b.bytes)
	return out if end==length-8 else []

static func _take(id:Variant, type:String, blocks:Array, used:Dictionary) -> bool:
	if not Bounds._is_uint(id,0,blocks.size()-1) or blocks[int(id)]!=type or used.has(int(id)): return false
	used[int(id)]=true
	return true

static func _atlas(a:Variant, segmented:bool) -> bool:
	if not _keys(a,["texture_set_block","texture_keys","texture_slots"]) or not a.texture_keys is Array or not a.texture_slots is Array or a.texture_keys.size()!=9 or a.texture_slots.size()!=9: return false
	for i in 9:
		var slot:Variant=a.texture_slots[i]
		var key:Variant=a.texture_keys[i]
		if not slot is String: return false
		if i>=2:
			if slot!="" or key!=null: return false
		else:
			var prefix: String = "textures/landscape/mountains/" if segmented else "textures/terrain/"
			if not Bounds._logical_key(key,prefix,".dds") or slot.replace("\\","/").to_lower().trim_prefix("data/")!=key: return false
	return (not segmented or a.texture_keys[0]==SEGMENTED_TEXTURE) and a.texture_keys[1]==a.texture_keys[0].trim_suffix(".dds")+"_n.dds"

static func _segments(rows:Variant, triangles:int, segmented:bool) -> bool:
	if not rows is Array or rows.size()!=(16 if segmented else 1): return false
	var cursor:=0
	var total:=triangles*3
	for s in rows:
		if not _keys(s,["flags","start_index","triangle_count"]) or not Bounds._is_uint(s.flags,0,0) or not Bounds._is_uint(s.start_index,0,total) or not Bounds._is_uint(s.triangle_count,0,triangles): return false
		if s.triangle_count==0:
			if s.start_index!=0: return false
			continue
		# The wire start is a position in the scalar u16 stream, not a triangle ordinal.
		if s.start_index!=cursor or cursor+3*int(s.triangle_count)>total: return false
		cursor+=3*int(s.triangle_count)
	return cursor==total

static func _annotation(value:Variant, rows:Array, blocks:Array, used:Dictionary) -> bool:
	if not _keys(value,["block_index","source_offset","raw_value_u8","value"]) or not value.value is bool or not value.value or not Bounds._is_uint(value.raw_value_u8,1,1): return false
	if not _take(value.block_index,"BSDistantObjectLargeRefExtraData",blocks,used): return false
	var row:Dictionary=rows[int(value.block_index)]
	return row.bytes==5 and Bounds._is_uint(value.source_offset,int(row.source_offset),int(row.source_offset))

static func _prepare(p:Variant, atlas_block:int, blocks:Array, used:Dictionary, root:int, center:Vector3, scale:float, segmented:bool, mixed_slot:int) -> Dictionary:
	var annotated:=segmented or mixed_slot>0
	var hd:=segmented or mixed_slot==2
	var fields:Array=PART_KEYS+["large_ref_annotation"] if annotated else PART_KEYS
	var names:Array=[MIXED_ROLES[mixed_slot]] if mixed_slot>=0 else (["objsnowHD-LargeRef"] if segmented else ["Obj","objsnow"])
	if not _keys(p,fields) or p.shape_type!="BSSubIndexTriShape" or p.name not in names or not p.ancestors is Array or p.ancestors.size()!=2 or p.ancestors[0]!=root: return _reject("shape_binding","ancestors")
	if not _take(p.ancestors[1],"BSMultiBoundNode",blocks,used) or not _take(p.block_index,"BSSubIndexTriShape",blocks,used) or not _take(p.shader_block,"BSLightingShaderProperty",blocks,used) or p.texture_set_block!=atlas_block: return _reject("shape_binding","block/atlas")
	var b:Variant=p.bound
	if not _keys(b,["block_index","aabb_block_index","center_extents"]) or not _take(b.block_index,"BSMultiBound",blocks,used) or not _take(b.aabb_block_index,"BSMultiBoundAABB",blocks,used) or not Bounds._float_tuple(b.center_extents,6): return _reject("shape_binding","bound")
	for i in range(3,6):
		if b.center_extents[i]<0: return _reject("shape_binding","bound")
	if not Bounds._is_uint(p.shader_subtype,0,0) or not p.shader_flags is Array or p.shader_flags.size()!=2 or not Bounds._is_uint(p.shader_flags[0],0,4294967295) or not Bounds._is_uint(p.shader_flags[1],0,4294967295) or p.vertex_descriptor!=(SEGMENTED_DESCRIPTOR if hd else DESCRIPTOR) or not Bounds._is_uint(p.vertex_stride,32 if hd else 28,32 if hd else 28): return _reject("shape_layout","shader/vertex")
	if mixed_slot>=0 and (int(p.shader_flags[0])!=0x80400000 or int(p.shader_flags[1])!=(0x80000021 if hd else 5)): return _reject("shape_layout","shader_flags")
	if not _geometry_counts(p): return _reject("geometry_counts","positions/uvs/indices")
	if not _segments(p.segments,int(p.triangle_count),segmented or mixed_slot>=0): return _reject("segment_table","segments")
	return _geometry_arrays(p,center,scale)

# Internal geometry helpers: callers independently validate the envelope and segments.
static func _geometry_counts(p:Dictionary) -> bool:
	return Bounds._is_uint(p.vertex_count,3,Bounds.MAX_BS100_COUNT) and Bounds._is_uint(p.triangle_count,1,Bounds.MAX_BS100_COUNT) and p.positions is Array and p.uvs is Array and p.indices is Array and p.positions.size()==int(p.vertex_count) and p.uvs.size()==int(p.vertex_count) and p.indices.size()==3*int(p.triangle_count)

static func _geometry_arrays(p:Dictionary, center:Vector3, scale:float) -> Dictionary:
	if not Bounds._matrix(p.source_local_matrix_row_major) or not Bounds._matrix(p.source_world_matrix_row_major): return _reject("shape_matrix","source_matrix")
	var m:Array=p.source_world_matrix_row_major
	var v:=PackedVector3Array();var u:=PackedVector2Array();var ix:=PackedInt32Array()
	v.resize(p.positions.size());u.resize(p.uvs.size());ix.resize(p.indices.size())
	for i in v.size():
		var a:Variant=p.positions[i];var b0:Variant=p.uvs[i]
		if not Bounds._float_tuple(a,3) or not Bounds._float_tuple(b0,2) or absf(b0[0])>65504 or absf(b0[1])>65504: return _reject("vertex_stream","positions/uvs")
		# The authored composed BTO placement already contains its grid translation.
		var x:float=(m[0]*a[0]+m[1]*a[1]+m[2]*a[2]+m[3]-center.x)*scale
		var y:float=(m[8]*a[0]+m[9]*a[1]+m[10]*a[2]+m[11]-center.z)*scale
		var z:float=(m[4]*a[0]+m[5]*a[1]+m[6]*a[2]+m[7]-center.y)*-scale
		if not Bounds._float_tuple([x,y,z],3): return _reject("placement_overflow","positions")
		v[i]=Vector3(x if x!=0.0 else 0.0,y if y!=0.0 else 0.0,z if z!=0.0 else 0.0)
		u[i]=Vector2(b0[0],b0[1])
	for i in ix.size():
		if not Bounds._is_uint(p.indices[i],0,v.size()-1): return _reject("index_range","indices")
		ix[i]=int(p.indices[i])
	var arrays:Array=[];arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX]=v;arrays[Mesh.ARRAY_TEX_UV]=u;arrays[Mesh.ARRAY_INDEX]=ix
	return {"ok":true,"arrays":arrays}

## Degraded generator packet: every published part is validated on its own, and the per-part
## authored keys are returned as texture_sets so the layer can bind one atlas per part.
static func _segments_relaxed(rows:Variant, triangles:int) -> bool:
	if not rows is Array or rows.is_empty() or rows.size()>16: return false
	var cursor:=0
	var total:=triangles*3
	for s in rows:
		if not (_keys(s,["flags","start_index","triangle_count"]) or _keys(s,["flags","start_index","triangle_count","source_offset"])): return false
		if not Bounds._is_uint(s.flags,0,4294967295) or not Bounds._is_uint(s.start_index,0,total) or not Bounds._is_uint(s.triangle_count,0,triangles): return false
		if int(s.triangle_count)==0: continue
		if int(s.start_index)!=cursor or cursor+3*int(s.triangle_count)>total: return false
		cursor+=3*int(s.triangle_count)
	return cursor==total

static func _source_degraded(d:Variant) -> bool:
	if not _keys(d,["logical_path","physical_path","sha256","size"]) or not Bounds._logical_key(d.logical_path,"meshes/terrain/",".bto") or not Bounds._is_uint(d.size,1,MAX_BTO_BYTES_DEGRADED): return false
	if not d.physical_path is String or d.physical_path.is_empty() or d.physical_path.length()>4096 or not d.sha256 is String or d.sha256.length()!=64: return false
	for c in d.sha256:
		if not "0123456789abcdef".contains(c): return false
	return true

static func _import_degraded(d:Dictionary, expected_game:String, center:Vector3, scale:float) -> Dictionary:
	if not _keys(d,["schema","game","bs_version","provider_scope","scope","source","root_block","parts","degradations","ignored_blocks","complete"]): return _reject("producer_identity","data")
	if d.game!=expected_game or not Bounds._is_uint(d.bs_version,100,100) or d.provider_scope!="frozen-root" or not d.scope is String or d.scope.is_empty() or d.scope.length()>1024: return _reject("producer_identity","data")
	if not _source_degraded(d.source): return _reject("producer_identity","data.source")
	if not d.parts is Array or not d.degradations is Array or not d.ignored_blocks is Array or not d.complete is bool: return _reject("producer_identity","data")
	if d.parts.size()>512: return _reject("shape_roster","data.parts")
	var arrays_by_part:Array=[]
	var texture_sets:Dictionary={}
	for i in d.parts.size():
		var p:Variant=d.parts[i]
		if not _keys(p,DEGRADED_PART_KEYS) or p.shape_type!="BSSubIndexTriShape": return _reject("shape_binding","data.parts[%d]" % i)
		if not p.name is String or p.name.length()>64: return _reject("shape_binding","data.parts[%d].name" % i)
		if not p.ancestors is Array or p.ancestors.size()!=2 or p.ancestors[0]!=d.root_block: return _reject("shape_binding","data.parts[%d].ancestors" % i)
		if not Bounds._is_uint(p.texture_set_block,0,4294967295): return _reject("shape_binding","data.parts[%d].texture_set_block" % i)
		if not p.texture_keys is Array or p.texture_keys.size()!=9 or not p.texture_keys[0] is String: return _reject("atlas_binding","data.parts[%d].texture_keys" % i)
		var diffuse:=str(p.texture_keys[0])
		if not diffuse.contains("textures/") or not diffuse.ends_with(".dds"): return _reject("atlas_binding","data.parts[%d].texture_keys" % i)
		if not Bounds._is_uint(p.shader_subtype,0,1) or not p.shader_flags is Array or p.shader_flags.size()!=2 or not Bounds._is_uint(p.shader_flags[0],0,4294967295) or not Bounds._is_uint(p.shader_flags[1],0,4294967295): return _reject("shape_layout","data.parts[%d].shader" % i)
		if not p.vertex_descriptor is String or p.vertex_descriptor.length()!=16 or not Bounds._is_uint(p.vertex_stride,28,32): return _reject("shape_layout","data.parts[%d].descriptor" % i)
		if not _geometry_counts(p): return _reject("geometry_counts","data.parts[%d]" % i)
		if not _segments_relaxed(p.segments,int(p.triangle_count)): return _reject("segment_table","data.parts[%d].segments" % i)
		var built:=_geometry_arrays(p,center,scale)
		if not built.ok: return _reject(built.error.code,"data.parts[%d].%s" % [i,built.error.field])
		arrays_by_part.append(built.arrays)
		texture_sets[int(p.texture_set_block)]={"texture_set_block":int(p.texture_set_block),"texture_keys":p.texture_keys,"texture_slots":[]}
	var parts:Array=[]
	for i in arrays_by_part.size():
		var mesh:=ArrayMesh.new()
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays_by_part[i])
		if mesh.get_surface_count()!=1: return _reject("mesh_construction","data.parts")
		var p:Dictionary=d.parts[i]
		parts.append({"id":JSON.stringify([expected_game,d.source.logical_path,d.source.sha256,int(p.block_index)]),
			"name":p.name,"block_index":int(p.block_index),"ancestors":p.ancestors,
			"source_local_matrix_row_major":p.source_local_matrix_row_major,"source_world_matrix_row_major":p.source_world_matrix_row_major,
			"texture_set_block":int(p.texture_set_block),"segments":p.segments,"mesh":mesh})
	var binding_rows:Array=[]
	for key in texture_sets: binding_rows.append(texture_sets[key])
	return {"ok":true,"edition":expected_game,"source":d.source,"texture_sets":binding_rows,"parts":parts,"error":null}

## Validate the full bounded wire packet before allocating any ArrayMesh.
## Center and scale convert source coordinates only; there is no tile offset parameter.
static func import_objects(bytes:PackedByteArray, expected_game:String, center_native_xyz:Vector3, units_per_native_unit:float) -> Dictionary:
	if expected_game!=GAME and expected_game!=CLASSIC: return _reject("unsupported_game","expected_game")
	if not center_native_xyz.is_finite() or not is_finite(units_per_native_unit) or units_per_native_unit<=0: return _reject("invalid_placement","placement")
	var checked:Dictionary=Admission.new().admit(bytes,Bounds.MAX_JSON_BYTES)
	if not checked.ok: return _reject(checked.error.code,checked.error.path)
	var e:Variant=checked.value
	if not _keys(e,["ok","command","error","data"]) or not e.ok is bool or not e.ok or e.command not in ["inspect-objects","inspect-objects-partial"] or e.error!=null: return _reject("producer_envelope","envelope")
	var d:Variant=e.data
	if d is Dictionary and d.get("schema")==DEGRADED_SCHEMA:
		return _import_degraded(d,expected_game,center_native_xyz,units_per_native_unit)
	var mixed:bool=d is Dictionary and d.get("schema")==MIXED_SCHEMA
	var texture_field:="texture_sets" if mixed else "atlas"
	if not _keys(d,["schema","game","bs_version","provider_scope","scope","source","root_block",texture_field,"blocks","parts"]) or d.schema not in [SCHEMA,SEGMENTED_SCHEMA,MIXED_SCHEMA] or d.game!=expected_game or not Bounds._is_uint(d.bs_version,100,100) or d.provider_scope!="frozen-root" or not d.scope is String or d.scope.is_empty() or d.scope.length()>512 or not _source(d.source): return _reject("producer_identity","data")
	var segmented:bool=d.schema==SEGMENTED_SCHEMA
	if not d.parts is Array or ((d.parts.size()!=3) if mixed else (d.parts.is_empty() or d.parts.size()>(1 if segmented else 2))): return _reject("shape_roster","data.parts")
	# Mixed adds a second texture set and two attached annotations to the ordinary directory.
	var blocks:=_blocks(d.blocks,int(d.source.size),d.parts.size(),3 if mixed else int(segmented))
	var used:Dictionary={}
	if blocks.is_empty() or not _take(d.root_block,"NiNode",blocks,used): return _reject("packet_binding","data.blocks" if mixed else "data.blocks/atlas")
	var atlas_ids:Array=[]
	if mixed:
		if not d.texture_sets is Array or d.texture_sets.size()!=2: return _reject("packet_binding","data.texture_sets")
		for i in 2:
			var a:Variant=d.texture_sets[i]
			if not _atlas(a,i==1) or (i==0 and not a.texture_keys[0].contains("/objects/")) or not _take(a.texture_set_block,"BSShaderTextureSet",blocks,used): return _reject("packet_binding","data.texture_sets[%d]" % i)
			atlas_ids.append(int(a.texture_set_block))
	else:
		if not _atlas(d.atlas,segmented) or not _take(d.atlas.texture_set_block,"BSShaderTextureSet",blocks,used): return _reject("packet_binding","data.blocks/atlas")
		atlas_ids.append(int(d.atlas.texture_set_block))
	var data:Array=[]
	for i in d.parts.size():
		var p:=_prepare(d.parts[i],atlas_ids[1 if mixed and i==2 else 0],blocks,used,int(d.root_block),center_native_xyz,units_per_native_unit,segmented,i if mixed else -1)
		if not p.ok: return _reject(p.error.code,"data.parts[%d].%s" % [i,p.error.field])
		if (segmented or (mixed and i>0)) and not _annotation(d.parts[i].large_ref_annotation,d.blocks,blocks,used): return _reject("large_ref_annotation","data.parts[%d].large_ref_annotation" % i)
		data.append(p.arrays)
	if used.size()!=blocks.size(): return _reject("packet_binding","data.blocks")
	var parts:Array=[]
	for i in data.size():
		var mesh:=ArrayMesh.new()
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,data[i])
		if mesh.get_surface_count()!=1: return _reject("mesh_construction","data.parts")
		var p:Dictionary=d.parts[i]
		var part:Dictionary={"id":JSON.stringify([expected_game,d.source.logical_path,d.source.sha256,int(p.block_index)]),"name":p.name,"block_index":int(p.block_index),"ancestors":p.ancestors,"source_local_matrix_row_major":p.source_local_matrix_row_major,"source_world_matrix_row_major":p.source_world_matrix_row_major,"texture_set_block":int(p.texture_set_block),"bound":p.bound,"segments":p.segments,"mesh":mesh}
		# Segment rows are metadata over the only surface; never emit duplicate geometry.
		if segmented or (mixed and i>0): part["large_ref_annotation"]=p.large_ref_annotation
		parts.append(part)
	if mixed: return {"ok":true,"edition":expected_game,"source":d.source,"texture_sets":d.texture_sets,"parts":parts,"error":null}
	return {"ok":true,"edition":expected_game,"source":d.source,"atlas":d.atlas,"parts":parts,"error":null}


static func import_partial(bytes: PackedByteArray, game: String) -> Dictionary:
	var checked := Admission.new().admit(bytes, 16777216)
	if not checked.ok or not checked.value is Dictionary:
		return _reject("partial_json", "envelope")
	var envelope: Dictionary = checked.value
	var data: Variant = envelope.get("data")
	if game not in [GAME, CLASSIC] or envelope.get("ok") != true or envelope.get("command") != "inspect-objects-partial" or not data is Dictionary or data.get("game") != game or data.get("bs_version") != 100:
		return _reject("partial_identity", "data")
	if data.get("schema") == DEGRADED_SCHEMA:
		if not _keys(envelope, ["ok","command","error","data"]) or envelope.error != null:
			return _reject("producer_envelope", "envelope")
		return _import_degraded(data, game, Vector3.ZERO, 1.0)
	if data.get("schema") != "bgs-scene-skyrim-object-lod-partial/v1":
		return _reject("partial_identity", "data")
	if not data.get("parts") is Array or data.parts.size()>96 or not data.get("texture_sets") is Array or data.texture_sets.size()>96:
		return _reject("partial_budget", "data")
	var textures := {}
	for binding in data.texture_sets:
		if not binding is Dictionary or not Bounds._is_uint(binding.get("texture_set_block"),0,511) or not binding.get("texture_keys") is Array or binding.texture_keys.size()!=1 or not Bounds._logical_key(binding.texture_keys[0],"textures/",".dds"):
			return _reject("partial_texture", "texture_sets")
		textures[int(binding.texture_set_block)] = true
	var rows := []
	var triangles := 0
	for p in data.parts:
		if not p is Dictionary or not Bounds._is_uint(p.get("block_index"),0,511) or not p.get("name") is String or not textures.has(int(p.get("texture_set_block",-1))) or not _geometry_counts(p):
			return _reject("partial_geometry", "parts")
		triangles += int(p.triangle_count)
		if triangles > 150000:
			return _reject("partial_budget", "parts")
		var parsed := _geometry_arrays(p,Vector3.ZERO,1.0)
		if not parsed.ok: return parsed
		var authored := false
		if p.get("normals") is Array and p.normals.size()==int(p.vertex_count):
			var m: Array=p.source_world_matrix_row_major
			var f:=Basis(Vector3(m[0],m[4],m[8]),Vector3(m[1],m[5],m[9]),Vector3(m[2],m[6],m[10]))
			if absf(f.determinant())>0.000001:
				var normals:=PackedVector3Array()
				var basis:=f.inverse().transposed()
				for n in p.normals:
					if not Bounds._float_tuple(n,3): return _reject("partial_normal", "parts.normals")
					var v: Vector3=basis*Vector3(n[0],n[1],n[2])
					normals.append(Vector3(v.x,v.z,-v.y).normalized())
				parsed.arrays[Mesh.ARRAY_NORMAL]=normals
				authored=true
		var mesh := ArrayMesh.new()
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,parsed.arrays)
		rows.append({"mesh":mesh,"name":p.name,"block_index":p.block_index,"texture_set_block":p.texture_set_block,"authored_normals":authored})
	return {"ok":true,"parts":rows,"texture_sets":data.texture_sets}
