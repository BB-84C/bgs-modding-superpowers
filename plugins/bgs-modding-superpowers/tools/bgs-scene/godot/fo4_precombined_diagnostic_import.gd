extends RefCounted
## Explicit archived FO4 geometry only. No file access, provider discovery or persistent cache.
const Admission=preload("res://scene_json_admission.gd")
const Bounds=preload("res://skyrim_terrain_import.gd")
const SCHEMA:="bgs-scene-fo4-precombined-shared/v1"
const MAX_PACKET:=2*1024*1024
const MAX_GEOMETRIES:=256
const MAX_INSTANCES:=4096
const AXIS:=Basis(Vector3(1,0,0),Vector3(0,0,-1),Vector3(0,1,0))

static func _fail(code:String) -> Dictionary:
	return {"ok":false,"error":{"code":code},"bands":[],"instances":[]}

static func _hex(v:Variant,n:int) -> bool:
	if not v is String or v.length()!=n:return false
	for i in n:
		if not "0123456789abcdefABCDEF".contains(v[i]):return false
	return true

static func _path(v:Variant,suffix:String) -> bool:
	return v is String and v.length()>suffix.length() and v.length()<=2048 and v.to_lower().ends_with(suffix) and 0 not in v.to_utf8_buffer()

static func _csg_hash(path:String) -> int:
	var name:=path.replace("\\","/").get_file().get_basename().to_lower().to_utf8_buffer();var c:=0
	for b in name:
		if b>=128:return -1
		c^=b
		for i in 8:c=(c>>1)^(0xedb88320 if c&1 else 0)
	return c

static func _geometry(g:Variant,ordinal:int,key:int) -> Dictionary:
	if not g is Dictionary or not Bounds._is_uint(g.get("id"),ordinal,ordinal) or not Bounds._is_uint(g.get("filename_hash_u32"),key,key) or not Bounds._is_uint(g.get("psg_offset"),0,4294967295) or not Bounds._is_uint(g.get("range_bytes"),1,1048576) or int(g.psg_offset)+int(g.range_bytes)>4294967296 or not _hex(g.get("range_sha256"),64) or not _hex(g.get("vertex_desc_hex"),16):return {}
	var desc:int=g.vertex_desc_hex.hex_to_int();var stride:int=(desc&15)*4-(8 if desc&(1<<54) else 0)
	var valid_layout:bool=(desc==0x0003b00005430206 and stride==24 and not g.has("vertex_stride_bytes")) or (desc==0x0001b00000430205 and stride==20 and Bounds._is_uint(g.get("vertex_stride_bytes"),20,20))
	if not valid_layout or not Bounds._is_uint(g.get("vertex_count"),3,65535) or not Bounds._is_uint(g.get("triangle_count"),1,131072):return {}
	var n:=int(g.vertex_count);var triangles:=int(g.triangle_count);var positions:Variant=g.get("positions");var indices:Variant=g.get("indices"); var bands:Variant=g.get("bands")
	if not positions is Array or not indices is Array or not bands is Array or positions.size()!=n or indices.size()!=3*triangles or bands.size()!=3 or int(g.range_bytes)!=n*stride+triangles*6:return {}
	var cursor:=0;var keep:Array=[]
	for i in 3:
		var b:Variant=bands[i]
		if not b is Dictionary or not Bounds._is_uint(b.get("band"),i,i) or not Bounds._is_uint(b.get("triangle_count"),0,triangles) or not Bounds._is_uint(b.get("index_start"),0,indices.size()):return {}
		var count:=int(b.triangle_count);var start:=int(b.index_start)
		if count>0:
			if start!=cursor or cursor+3*count>indices.size():return {}
			cursor+=3*count
		keep.append([i,start,count])
	if cursor!=indices.size():return {}
	for v in positions:
		if not Bounds._float_tuple(v,3):return {}
	for i in indices:
		if not Bounds._is_uint(i,0,n-1):return {}
	# Retain original parsed numeric streams during admission as well as the producer's raw range pin.
	return {"length":int(g.range_bytes),"raw_sha":g.range_sha256.to_lower(),"desc":desc,"stride":stride,"positions":positions,"indices":indices,"bands":keep}

static func _vec(a:Array) -> Vector3:
	return Vector3(a[0],a[1],a[2])

static func _transform(u:Dictionary,center:Vector3,preview:float) -> Variant:
	var r:Variant=u.get("rotation_row_major");var p:Variant=u.get("translation");var m:Variant=u.get("matrix_row_major");var s:Variant=u.get("scale")
	if not Bounds._float_tuple(r,9) or not Bounds._float_tuple(p,3) or not Bounds._float_tuple(m,16) or not Bounds._is_number(s) or not is_finite(s) or s<=0.0 or s>10000 or not Bounds._float_tuple(u.get("bounding_sphere_center"),3) or not Bounds._float_tuple([u.get("bounding_sphere_radius"),u.get("grayscale_to_palette_scale")],2) or u.bounding_sphere_radius<0:return null
	if m[12]!=0 or m[13]!=0 or m[14]!=0 or m[15]!=1:return null
	for i in 3:
		if absf(p[i]-m[4*i+3])>0.0001:return null
		for j in 3:
			if absf(r[i*3+j]*s-m[i*4+j])>0.000001*maxf(1,absf(m[i*4+j])):return null
	var rb:=Basis(Vector3(r[0],r[3],r[6]),Vector3(r[1],r[4],r[7]),Vector3(r[2],r[5],r[8]))
	if absf(rb.determinant()-1.0)>0.005 or absf(rb.x.length_squared()-1.0)>0.005 or absf(rb.y.length_squared()-1.0)>0.005 or absf(rb.z.length_squared()-1.0)>0.005 or absf(rb.x.dot(rb.y))>0.005 or absf(rb.x.dot(rb.z))>0.005 or absf(rb.y.dot(rb.z))>0.005:return null
	var b:=AXIS*Basis(Vector3(m[0]*preview,m[4]*preview,m[8]*preview),Vector3(m[1]*preview,m[5]*preview,m[9]*preview),Vector3(m[2]*preview,m[6]*preview,m[10]*preview))
	var origin:=AXIS*Vector3((m[3]-center.x)*preview,(m[7]-center.y)*preview,(m[11]-center.z)*preview)
	if not b.is_finite() or not origin.is_finite() or not is_finite(b.determinant()) or b.determinant()<=0:return null
	return Transform3D(b,origin)

const DEFAULT_BATCH_PACKETS:=12
const MAX_EXPLICIT_BATCH_PACKETS:=22
const WHOLE_CAPS:={"packet_bytes":8*1024*1024,"reported_geometries":128,"vertices":65536,"triangles":131072,"instances":512,"draw_triangles":500000}

# One shared validation path; never materialize a mesh until all packets are admitted.
static func _admit(packets:Array,expected_game:String,center_native_xyz:Vector3,units_per_native_unit:float,max_packets:int,caps:Dictionary) -> Dictionary:
	if expected_game!="fallout4" or packets.is_empty() or packets.size()>max_packets or not center_native_xyz.is_finite() or not is_finite(units_per_native_unit) or units_per_native_unit<=0:return _fail("request")
	var bytes:=0
	for raw in packets:
		if not raw is PackedByteArray:return _fail("packet_type")
		if raw.is_empty() or raw.size()>MAX_PACKET:return _fail("strict_json")
		bytes+=raw.size()
		if not caps.is_empty() and bytes>caps.packet_bytes:return _fail("budget_packet_bytes")
	var csg:Dictionary={};var tables:Dictionary={};var roles:Dictionary={};var nif_seen:Dictionary={};var instances:Array=[];var count_geoms:=0;var count_uses:=0;var vertices:=0;var triangles:=0
	for raw in packets:
		var res:Dictionary=Admission.new().admit(raw,MAX_PACKET)
		if not res.ok:return _fail("strict_json")
		var e:Variant=res.value
		if not e is Dictionary or e.get("command")!="inspect-precombined" or not e.get("ok") is bool or not e.ok or not e.has("error") or e.error!=null or not e.get("data") is Dictionary:return _fail("producer_envelope")
		var d:Dictionary=e.data
		if d.get("schema")!=SCHEMA or d.get("game")!=expected_game or not Bounds._is_uint(d.get("bs_version"),130,130) or d.get("scope")!="archival_geometry_only":return _fail("producer_identity")
		var nf:Variant=d.get("source_nif");var cf:Variant=d.get("source_csg")
		if not nf is Dictionary or not _path(nf.get("path"),".nif") or not _hex(nf.get("sha256"),64) or not Bounds._is_uint(nf.get("bytes"),1,32*1024*1024):return _fail("nif_identity")
		if nif_seen.has(nf.path) or nif_seen.has(nf.sha256.to_lower()):return _fail("duplicate_nif")
		nif_seen[nf.path]=true;nif_seen[nf.sha256.to_lower()]=true
		if not cf is Dictionary or not _path(cf.get("path"),".csg") or not _hex(cf.get("directory_sha256"),64) or not Bounds._is_uint(cf.get("bytes"),1,4294967295) or not Bounds._is_uint(cf.get("filename_hash_u32"),0,4294967295) or int(cf.filename_hash_u32)!=_csg_hash(cf.path):return _fail("csg_identity")
		var cp:Dictionary={"path":cf.path,"bytes":int(cf.bytes),"directory_sha256":cf.directory_sha256.to_lower(),"filename_hash_u32":int(cf.filename_hash_u32)}
		if csg.is_empty():csg=cp
		elif cp!=csg:return _fail("csg_identity_collision")
		var gg:Variant=d.get("geometries");var uu:Variant=d.get("instances")
		if not gg is Array or gg.is_empty() or not uu is Array or uu.is_empty() or count_geoms+gg.size()>MAX_GEOMETRIES or count_uses+uu.size()>MAX_INSTANCES:return _fail("roster_budget")
		count_geoms+=gg.size();count_uses+=uu.size()
		if not caps.is_empty():
			if count_geoms>caps.reported_geometries:return _fail("budget_reported_geometries")
			if count_uses>caps.instances:return _fail("budget_instances")
		var local:Array=[];var local_offsets:Dictionary={}
		for i in gg.size():
			var g:Variant=gg[i];var q:=_geometry(g,i,cp.filename_hash_u32)
			if q.is_empty():return _fail("geometry_binding")
			var k:=int(g.psg_offset)
			if local_offsets.has(k):return _fail("duplicate_packet_geometry")
			local_offsets[k]=true;local.append(k)
			if tables.has(k):
				if tables[k]!=q:return _fail("window_collision")
			else:
				for other in tables:
					if k<other+tables[other].length and other<k+q.length:return _fail("overlapping_windows")
				vertices+=q.positions.size();triangles+=int(q.indices.size()/3.0)
				if not caps.is_empty():
					if vertices>caps.vertices:return _fail("budget_vertices")
					if triangles>caps.triangles:return _fail("budget_triangles")
				tables[k]=q
		var seen:Dictionary={};var used:Dictionary={}
		for u in uu:
			if not u is Dictionary or not Bounds._is_uint(u.get("geometry_id"),0,gg.size()-1) or not Bounds._is_uint(u.get("shape_block"),0,199999) or not Bounds._is_uint(u.get("extra_block"),0,199999) or u.shape_block==u.extra_block or not Bounds._is_uint(u.get("combined_source_offset"),0,int(nf.bytes)-72):return _fail("instance_binding")
			var ord:=int(u.combined_source_offset)
			if seen.has(ord):return _fail("duplicated_source_use")
			seen[ord]=true;var k:int=local[int(u.geometry_id)];used[k]=true
			var tr:Variant=_transform(u,center_native_xyz,units_per_native_unit)
			if tr==null:return _fail("instance_transform")
			var ordinary:bool=u.has("shape_kind")
			if ordinary and u.shape_kind!="BSTriShape":return _fail("shape_kind")
			if ordinary:
				var slots:Array=tables[k].bands
				if slots[0][1]!=0 or slots[0][2]<=0 or slots[1]!=[1,0,0] or slots[2]!=[2,0,0]:return _fail("ordinary_source_slots")
			roles[k]=int(roles.get(k,0)) | (2 if ordinary else 1)
			var ins:Dictionary={"psg_offset":k,"transform":tr,"source_nif":nf,"shape_block":int(u.shape_block),"extra_block":int(u.extra_block),"combined_source_offset":ord}
			if ordinary:ins["shape_kind"]="BSTriShape"
			instances.append(ins)
		if used.size()!=local.size():return _fail("unused_geometry")
	return {"ok":true,"csg":csg,"tables":tables,"roles":roles,"instances":instances,"stats":{"reported_geometries":count_geoms,"unique_geometries":tables.size(),"reported_instances":count_uses,"packet_bytes":bytes,"unique_vertices":vertices,"unique_triangles":triangles}}

static func _vertices(g:Dictionary) -> PackedVector3Array:
	var v:=PackedVector3Array();v.resize(g.positions.size())
	for i in v.size():v[i]=_vec(g.positions[i])
	return v

static func _band_mesh(v:PackedVector3Array,ii:PackedInt32Array,b:Array) -> ArrayMesh:
	var arr:Array=[];arr.resize(Mesh.ARRAY_MAX);arr[Mesh.ARRAY_VERTEX]=v;arr[Mesh.ARRAY_INDEX]=ii.slice(b[1],b[1]+3*b[2]);var mesh:=ArrayMesh.new();mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arr)
	return mesh if mesh.get_surface_count()==1 else null

## Legacy: at most four packets, one caller-selected offset, return all three available bands.
static func import_precombined(packets:Array,expected_game:String,center_native_xyz:Vector3,units_per_native_unit:float,psg_offset:int) -> Dictionary:
	if not Bounds._is_uint(psg_offset,0,4294967295):return _fail("request")
	var a:=_admit(packets,expected_game,center_native_xyz,units_per_native_unit,4,{})
	if not a.ok:return a
	if not a.tables.has(psg_offset):return _fail("locator_not_in_batch")
	var instances:Array=[]
	for i in a.instances:
		if i.psg_offset==psg_offset and not i.has("shape_kind"):
			i.erase("psg_offset");instances.append(i)
	if instances.is_empty():return _fail("locator_not_in_batch")
	var g:Dictionary=a.tables[psg_offset];var v:=_vertices(g);var ii:=PackedInt32Array(g.indices);var result:Array=[]
	for b in g.bands:
		var mesh:ArrayMesh=null
		if b[2]>0:
			mesh=_band_mesh(v,ii,b)
			if mesh==null:return _fail("mesh_construction")
		result.append({"band":b[0],"index_start":b[1],"triangle_count":b[2],"mesh":mesh})
	return {"ok":true,"error":null,"csg":a.csg,"psg_offset":psg_offset,"range_sha256":g.raw_sha,"bands":result,"instances":instances,"stats":{"reported_geometries":a.stats.reported_geometries,"unique_geometries":a.stats.unique_geometries,"reported_instances":a.stats.reported_instances,"selected_instances":instances.size()}}

static func _whole_failure(code:String) -> Dictionary:
	return {"ok":false,"error":{"code":code},"windows":[],"instances":[]}

## Whole grouping: validate 12 packets by default, with a bounded explicit packet_count.
## Empty windows remain mesh:null with their use rows. Caller limits narrow ceilings only.
static func import_precombined_band_batch(packets:Array,expected_game:String,center_native_xyz:Vector3,units_per_native_unit:float,band:int,limits:Dictionary={},include_ordinary:bool=false) -> Dictionary:
	if band<0 or band>2:return _whole_failure("band_request")
	var caps:Dictionary=WHOLE_CAPS.duplicate()
	var packet_count:=DEFAULT_BATCH_PACKETS
	for k in limits:
		if k=="packet_count":
			if not Bounds._is_uint(limits[k],1,MAX_EXPLICIT_BATCH_PACKETS):return _whole_failure("budget_request")
			packet_count=int(limits[k])
		else:
			if not caps.has(k) or not Bounds._is_uint(limits[k],1,caps[k]):return _whole_failure("budget_request")
			caps[k]=int(limits[k])
	var a:=_admit(packets,expected_game,center_native_xyz,units_per_native_unit,packet_count,caps)
	if not a.ok:return _whole_failure(a.error.code)
	var drawn:=0;var draw_triangles:=0
	for u in a.instances:
		var ordinary:bool=u.has("shape_kind")
		var n:int=0 if ordinary and not include_ordinary else a.tables[u.psg_offset].bands[0 if ordinary else band][2]
		u["draw"]=n>0
		if n>0:drawn+=1;draw_triangles+=n
		if draw_triangles>caps.draw_triangles:return _whole_failure("budget_draw_triangles")
	var windows:Array=[];var order:Array=a.tables.keys();order.sort()
	for k in order:
		var g:Dictionary=a.tables[k];var b:Array=g.bands[band];var mesh:ArrayMesh=null
		var lod:bool=(a.roles[k]&1)!=0
		if lod and b[2]>0:
			mesh=_band_mesh(_vertices(g),PackedInt32Array(g.indices),b)
			if mesh==null:return _whole_failure("mesh_construction")
		var w:Dictionary={"psg_offset":k,"range_sha256":g.raw_sha,"band":band,"index_start":b[1],"triangle_count":b[2] if lod else 0,"mesh":mesh}
		if a.roles[k]&2:
			var src:Array=g.bands[0];var plain:ArrayMesh=null
			if include_ordinary:
				plain=mesh if band==0 and mesh!=null else _band_mesh(_vertices(g),PackedInt32Array(g.indices),src)
				if plain==null:return _whole_failure("mesh_construction")
			w["ordinary"]={"source_slot":0,"index_start":src[1],"triangle_count":src[2],"mesh":plain}
		windows.append(w)
	a.stats["draw_instances"]=drawn;a.stats["empty_instances"]=a.instances.size()-drawn;a.stats["draw_triangles"]=draw_triangles
	return {"ok":true,"error":null,"csg":a.csg,"band":band,"windows":windows,"instances":a.instances,"stats":a.stats}
