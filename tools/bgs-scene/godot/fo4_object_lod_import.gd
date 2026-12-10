extends RefCounted
## Fallout 4 BS130 object-LOD stdout -> one mesh and material per admitted part.
## The caller supplies a map of preloaded logical slot0 textures and a diagnostic
## shader. No native tool, file opens, texture decoding or placement inference.
const Admit = preload("res://scene_json_admission.gd")
const MeshBuild = preload("res://skyrim_terrain_import.gd")
const SCHEMA := "bgs-scene-fo4-object-lod/v1"
const PARTIAL_SCHEMA := "bgs-scene-fo4-object-lod-partial/v1"
const OMITTED_KEYS := ["block_index","type","ancestors","name","source_offset","vertex_count","triangle_count","reason","toggle_ref"]
const TOGGLE_KEYS := ["block_index","name","value_u32","source_offset","raw_hex","state"]
const MAX_JSON := 16 * 1024 * 1024
const MAX_PARTS := 64
const MAX_VERTICES := 1000000
const MAX_TRIANGLES := 500000
const TESTS := ["ALWAYS","LESS","EQUAL","LEQUAL","GREATER","NOTEQUAL","GEQUAL","NEVER"]
const UNIFORMS := {"color_image":TYPE_OBJECT,"use_color_image":TYPE_BOOL,"alpha_capable":TYPE_BOOL,"clip_enabled":TYPE_BOOL,"alpha_compare":TYPE_INT,"alpha_threshold":TYPE_FLOAT}

static func _fail(code:String,field:String,message:String)->Dictionary:
	return {"ok":false,"parts":[],"error":{"code":code,"field":field,"message":message}}

static func _uint(v:Variant,lo:int,hi:int)->bool:
	return MeshBuild._is_uint(v,lo,hi)

static func _source(value:Variant)->bool:
	if not value is Dictionary or not MeshBuild._logical_key(value.get("logical_path"),"meshes/terrain/",".bto") or not _uint(value.get("size"),1,32*1024*1024):return false
	var hash:Variant=value.get("sha256")
	if not hash is String or hash.length()!=64:return false
	for c in hash:
		if not "0123456789abcdef".contains(c):return false
	return true

static func _type_is(blocks:Dictionary,id:Variant,kind:String)->bool:
	return _uint(id,0,199999) and blocks.get(int(id))==kind

static func _directory(data:Dictionary,omitted:int=0,allow_empty:bool=false)->Dictionary:
	var fallback:Dictionary={}
	var rows:Variant=data.get("blocks")
	var n:Variant=data.get("denominator")
	var parts:Variant=data.get("parts")
	if not rows is Array or rows.is_empty() or rows.size()>4096 or not parts is Array or (not allow_empty and parts.is_empty()) or not n is Dictionary:return fallback
	var shapes:int=parts.size()+omitted
	if shapes<1 or shapes>MAX_PARTS:return fallback
	if not _uint(n.get("all_blocks"),rows.size(),rows.size()) or not _uint(n.get("classified_blocks"),rows.size(),rows.size()):return fallback
	if not _uint(n.get("all_shapes"),shapes,shapes) or not _uint(n.get("supported_mesh_streams"),parts.size(),parts.size()) or not _uint(n.get("skipped_mesh_streams"),omitted,omitted):return fallback
	var out:Dictionary={};var declared_shapes:=0
	for row in rows:
		if not row is Dictionary or not _uint(row.get("block_index"),0,rows.size()-1) or out.has(int(row.block_index)) or not row.get("type") is String:return fallback
		out[int(row.block_index)]=row.type
		if row.type=="BSSubIndexTriShape":declared_shapes+=1
	if declared_shapes!=shapes or not _type_is(out,data.get("root_block"),"NiNode"):return fallback
	return out

static func _ancestry(p:Dictionary,blocks:Dictionary,root:int)->bool:
	var parents:Variant=p.get("ancestors")
	if not parents is Array or parents.size()<2 or parents.size()>16 or not _uint(parents[0],root,root):return false
	var known:Dictionary={root:true}
	for i in range(1,parents.size()):
		var id:Variant=parents[i]
		if not _type_is(blocks,id,"BSMultiBoundNode") or known.has(int(id)):return false
		known[int(id)]=true
	return true

static func _texture_key(p:Dictionary)->String:
	var slots:Variant=p.get("texture_slots")
	var keys:Variant=p.get("texture_keys")
	if not slots is Array or not keys is Array or slots.size()!=10 or keys.size()!=10:return ""
	for i in 10:
		var raw:Variant=slots[i]
		if not raw is String:return ""
		if raw.is_empty():
			if i==0 or keys[i]!=null:return ""
		else:
			var key:String=raw.replace("\\","/").to_lower().trim_prefix("data/")
			if key!=keys[i] or not MeshBuild._logical_key(keys[i],"textures/",".dds"):return ""
	return keys[0]

static func _alpha(p:Dictionary,blocks:Dictionary)->Dictionary:
	if not p.has("alpha") or not p.has("alpha_ref"):return {}
	var id:Variant=p.alpha_ref
	var a:Variant=p.alpha
	if (id is int or id is float) and id==-1 and a==null:return {"enabled":false,"compare":0,"threshold":0.0}
	if not _type_is(blocks,id,"NiAlphaProperty") or not a is Dictionary or not _uint(a.get("block_index"),int(id),int(id)):
		return {}
	if not _uint(a.get("flags"),0,65535) or not _uint(a.get("threshold_8bit"),0,255):return {}
	var flags:int=int(a.flags)
	var enabled:bool=(flags&(1<<9))!=0
	var func_code:int=(flags>>10)&7
	if (flags&1)!=0 or not a.get("blend_enabled") is bool or a.blend_enabled or not a.get("test_enabled") is bool or a.test_enabled!=enabled:return {}
	if not _uint(a.get("test_function"),func_code,func_code) or a.get("test_name")!=TESTS[func_code] or not _uint(a.get("source_blend_code"),(flags>>1)&15,(flags>>1)&15) or not _uint(a.get("destination_blend_code"),(flags>>5)&15,(flags>>5)&15):return {}
	return {"enabled":enabled,"compare":func_code,"threshold":float(a.threshold_8bit)/255.0}

static func _shader_ok(shader:Shader)->bool:
	if shader==null:return false
	var found:Dictionary={}
	for u in shader.get_shader_uniform_list():found[u.name]=u.type
	for u in UNIFORMS:
		if found.get(u)!=UNIFORMS[u]:return false
	return true

static func _surface(m:Dictionary,source:Dictionary,o:Vector3,c:Vector3,scale:float)->Dictionary:
	var args:Dictionary={"source":source,"ignored_water":null}
	for k in ["positions","uvs","indices","vertex_count","triangle_count","source_world_matrix_row_major","texture_keys","texture_slots"]:args[k]=m.get(k)
	return MeshBuild._build_admitted_land(args,o,c,scale,65535,MAX_TRIANGLES,"BS130 object LOD")

## Change only whether this part's authored test participates in the diagnostic
## shader. Asking for test on an opaque part cannot enable it.
static func set_alpha_test(part:Dictionary,requested:bool)->bool:
	var enabled:bool=requested and part.get("alpha_test_enabled",false)==true
	part.material.set_shader_parameter("clip_enabled",enabled)
	return enabled

static func import_objects(bytes:PackedByteArray,expected_game:String,native_offset:Vector3,native_center:Vector3,scale:float,atlas_by_key:Dictionary,shader:Shader)->Dictionary:
	if expected_game!="fallout4":return _fail("unsupported_game","expected_game","Select the Fallout 4 BS130 line")
	if not native_offset.is_finite() or not native_center.is_finite() or not is_finite(scale) or scale<=0:return _fail("invalid_placement","placement","Need finite shared placement and a positive unit scale")
	var r:Dictionary=Admit.new().admit(bytes,MAX_JSON)
	if not r.ok:return _fail(r.error.code,r.error.path,r.error.message)
	var e:Variant=r.value
	if not e is Dictionary or not e.get("ok") is bool or not e.ok or e.get("command")!="inspect-objects" or not e.has("error") or e.error!=null or not e.get("data") is Dictionary:
		return _fail("producer_envelope","envelope","Need one successful inspect-objects envelope")
	var d:Dictionary=e.data
	if d.get("schema")!=SCHEMA or d.get("game")!=expected_game or not _uint(d.get("bs_version"),130,130):return _fail("producer_identity","data","Object LOD schema/game/BS130 mismatch")
	var blocks:=_directory(d)
	if blocks.is_empty() or not _source(d.get("source")):return _fail("binding","data.source/blocks/denominator","Need bounded complete BTO identity and inventory")
	return _build_parts(d,blocks,native_offset,native_center,scale,atlas_by_key,shader)

static func _build_parts(d:Dictionary,blocks:Dictionary,native_offset:Vector3,native_center:Vector3,scale:float,atlas_by_key:Dictionary,shader:Shader)->Dictionary:
	if not _shader_ok(shader):return _fail("material_binding","shader","Missing diagnostic shader uniforms")
	var descriptors:Array=[];var ids:Dictionary={};var texture_refs:Dictionary={};var alpha_refs:Dictionary={};var summed_v:=0;var summed_t:=0
	for p in d.parts:
		if not p is Dictionary or p.get("type")!="BSSubIndexTriShape" or not _type_is(blocks,p.get("block_index"),"BSSubIndexTriShape") or ids.has(int(p.block_index)) or not _ancestry(p,blocks,int(d.root_block)) or not _type_is(blocks,p.get("shader_ref"),"BSLightingShaderProperty") or not _type_is(blocks,p.get("texture_set_ref"),"BSShaderTextureSet"):
			return _fail("binding","data.parts","Invalid BTO part/ancestry/shader/texture reference")
		ids[int(p.block_index)]=true
		var a:=_alpha(p,blocks)
		if a.is_empty():return _fail("alpha","data.parts.alpha","Alpha absent/ref/flags disagree or blend is unsupported")
		var key:=_texture_key(p)
		var image:Variant=atlas_by_key.get(key)
		if key.is_empty() or not image is Texture2D or p.get("shader_uv_offset")!=[0.0,0.0] or p.get("shader_uv_scale")!=[1.0,1.0]:
			return _fail("material_binding","data.parts.texture_slots","Need native ten-slot binding, identity shader UV and one caller-loaded slot0 texture")
		var tr:int=int(p.texture_set_ref);var ar:int=int(p.alpha_ref)
		if texture_refs.has(tr) and texture_refs[tr]!=p.texture_slots:return _fail("binding","data.parts.texture_set_ref","Same texture-set reference disagrees across parts")
		if alpha_refs.has(ar) and alpha_refs[ar]!=p.alpha:return _fail("alpha","data.parts.alpha_ref","Same alpha reference disagrees across parts")
		texture_refs[tr]=p.texture_slots;alpha_refs[ar]=p.alpha
		if not _uint(p.get("vertex_count"),3,65535) or not _uint(p.get("triangle_count"),1,MAX_TRIANGLES):
			return _fail("geometry_counts","data.parts","Object mesh counts outside supported bounds")
		summed_v+=int(p.vertex_count);summed_t+=int(p.triangle_count)
		if summed_v>MAX_VERTICES or summed_t>MAX_TRIANGLES:return _fail("geometry_counts","data.parts","Aggregate object-LOD mesh budget exceeded")
		descriptors.append({"source":p,"alpha":a,"texture":image,"key":key})
	var out:Array=[]
	for desc in descriptors:
		var p:Dictionary=desc.source
		var built:=_surface(p,d.source,native_offset,native_center,scale)
		if not built.ok:return _fail(built.error.code,built.error.field,built.error.message)
		var mat:=ShaderMaterial.new();mat.shader=shader
		mat.set_shader_parameter("color_image",desc.texture)
		mat.set_shader_parameter("use_color_image",true)
		mat.set_shader_parameter("alpha_capable",desc.alpha.enabled)
		mat.set_shader_parameter("alpha_compare",desc.alpha.compare)
		mat.set_shader_parameter("alpha_threshold",desc.alpha.threshold)
		var part:Dictionary={"block_index":int(p.block_index),"mesh":built.mesh,"material":mat,"texture_key":desc.key,"alpha":p.alpha,"alpha_test_enabled":desc.alpha.enabled}
		set_alpha_test(part,true)
		out.append(part)
	return {"ok":true,"parts":out,"source":d.source,"denominator":d.denominator}

static func _exact_keys(v:Variant,keys:Array)->bool:
	if not v is Dictionary or v.size()!=keys.size():return false
	for key in keys:
		if not v.has(key):return false
	return true

static func _toggle_wire(t:Dictionary)->bool:
	var hex:Variant=t.get("raw_hex")
	if not hex is String or hex.length()!=16 or not _uint(t.get("value_u32"),0,4294967295):return false
	for c in hex:
		if not "0123456789abcdef".contains(c):return false
	var raw_id:=0
	for i in 4:
		raw_id|=hex.substr(8+i*2,2).hex_to_int()<<(8*i)
	return raw_id==int(t.value_u32)

static func _validate_partial_catalogue(d:Dictionary,types:Dictionary)->bool:
	var rows:Dictionary={};var seen:Dictionary={};var held_refs:Dictionary={}
	for row in d.blocks:rows[int(row.block_index)]=row
	for p in d.parts:
		if not p is Dictionary or not _type_is(types,p.get("block_index"),"BSSubIndexTriShape"):return false
		var id:int=int(p.block_index)
		if seen.has(id) or rows[id].get("status")=="omitted_conditional_mesh":return false
		seen[id]=true
	for p in d.omitted_parts:
		if not _exact_keys(p,OMITTED_KEYS) or p.type!="BSSubIndexTriShape" or not _type_is(types,p.block_index,"BSSubIndexTriShape") or not p.name is String or not _ancestry(p,types,int(d.root_block)) or p.reason!="unresolved_toggle_ref":return false
		var id:int=int(p.block_index)
		if seen.has(id) or rows[id].get("status")!="omitted_conditional_mesh" or not _uint(p.source_offset,0,int(d.source.size)-1) or p.source_offset!=rows[id].get("source_offset"):return false
		if not _uint(p.vertex_count,3,65535) or not _uint(p.triangle_count,1,MAX_TRIANGLES):return false
		var t:Variant=p.toggle_ref
		if not _exact_keys(t,TOGGLE_KEYS) or t.state!="unresolved" or t.name!="ToggleRefID" or not _type_is(types,t.block_index,"NiIntegerExtraData") or not _toggle_wire(t):return false
		var ref:int=int(t.block_index)
		if rows[ref].get("status")!="parsed_toggle_ref" or not _uint(t.source_offset,0,int(d.source.size)-8) or t.source_offset!=rows[ref].get("source_offset"):return false
		seen[id]=true;held_refs[ref]=true
	for id in rows:
		if rows[id].get("status")=="parsed_toggle_ref" and not held_refs.has(id):return false
	return seen.size()==int(d.denominator.all_shapes)

## Explicit opt-in. Omitted shapes are metadata only; no visibility is proved.
## Caller registers only returned `parts`; a refusal always returns no meshes.
static func import_partial_objects(bytes:PackedByteArray,expected_game:String,native_offset:Vector3,native_center:Vector3,scale:float,atlas_by_key:Dictionary,shader:Shader)->Dictionary:
	if expected_game!="fallout4":return _fail("unsupported_game","expected_game","Select the Fallout 4 BS130 line")
	if not native_offset.is_finite() or not native_center.is_finite() or not is_finite(scale) or scale<=0:return _fail("invalid_placement","placement","Need finite shared placement and a positive unit scale")
	var r:Dictionary=Admit.new().admit(bytes,MAX_JSON)
	if not r.ok:return _fail(r.error.code,r.error.path,r.error.message)
	var e:Variant=r.value
	if not e is Dictionary or not e.get("ok") is bool or not e.ok or e.get("command")!="inspect-objects-partial" or not e.has("error") or e.error!=null or not e.get("data") is Dictionary:
		return _fail("producer_envelope","envelope","Opt-in requires one successful inspect-objects-partial envelope")
	var d:Dictionary=e.data
	if d.get("schema")!=PARTIAL_SCHEMA or d.get("game")!=expected_game or not _uint(d.get("bs_version"),130,130):return _fail("producer_identity","data","Object LOD partial schema/game/BS130 mismatch")
	var omitted:Variant=d.get("omitted_parts")
	if not omitted is Array or omitted.size()>MAX_PARTS or not d.get("complete") is bool or d.complete!=omitted.is_empty():return _fail("partial_binding","data.complete/omitted_parts","Incomplete or contradictory omission inventory")
	var types:=_directory(d,omitted.size(),true)
	if types.is_empty() or not _source(d.get("source")) or not _validate_partial_catalogue(d,types):
		return _fail("partial_binding","data.blocks/omitted_parts","Drawable/omitted sets, source offsets, counts or unresolved ToggleRefID evidence disagree")
	var out:=_build_parts(d,types,native_offset,native_center,scale,atlas_by_key,shader)
	if not out.ok:return out
	out.complete=d.complete;out.omitted_parts=[]
	for p in omitted:
		var metadata:Dictionary=p.duplicate(true);metadata.runtime_visibility="unknown";out.omitted_parts.append(metadata)
	return out
