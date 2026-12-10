extends RefCounted
## Opt-in consumer of asset-bound cell residency packages.
## Geometry, provenance and the seam profiles in the manifest are validated here; the
## caller owns the viewport, camera, material policy, device qualification and output.
const JsonAdmission = preload('res://scene_json_admission.gd')
const Cells = preload('res://scene_cell_residency.gd')
var _root: Node3D
var _camera: Camera3D
var _camera_request: Dictionary={}
var _cells := Cells.new()
var _catalog: Dictionary = {}
var _resources: Dictionary = {}
var _active: Dictionary = {}
var _coords: Dictionary = {}
var _edges: Dictionary = {}
var _path: String
var _length: float
var _revision := 0
var _stage_reads := 0
var _world: String
var _files: Dictionary = {}
var _sha_pattern := RegEx.create_from_string('^[0-9a-f]{64}$')
var _lane_pattern := RegEx.create_from_string('^[A-Za-z0-9_-]{1,70}\\.(f32|u32)$')
var _rational_pattern := RegEx.create_from_string('^-?(0|[1-9][0-9]{0,15})(/[1-9][0-9]{0,12})?$')

func _fail(code: String, detail: Variant = null) -> Dictionary: return {'ok':false,'code':code,'detail':detail}
func _keys(v: Variant, fields: Array) -> bool:
	return v is Dictionary and v.size()==fields.size() and fields.all(func(k):return v.has(k))
func _identifier(v: Variant) -> bool: return v is String and v.length()>0 and v.length()<=240
func _sha(v: Variant) -> bool: return v is String and _sha_pattern.search(v)!=null
func _number(v: Variant) -> bool: return (v is int or v is float) and is_finite(v) and abs(v)<1e8
func _integer(v: Variant) -> bool: return _number(v) and float(v)==floor(v)
func _vectors(v: Variant) -> bool: return v is Array and v.size()==3 and v.all(_number)
func _vec(v: Array) -> Vector3: return Vector3(v[0],v[1],v[2])
func _hash(b: PackedByteArray) -> String: return Cells._sha(b)
func _bounded(path: String, size: int, max_size: int) -> PackedByteArray:
	var f:=FileAccess.open(path,FileAccess.READ)
	if f==null:return PackedByteArray()
	var n:=f.get_length()
	if n<=0 or n>max_size or (size>=0 and size!=n):return PackedByteArray()
	return f.get_buffer(n)
func _lane(p: Variant, kind: String) -> bool:
	return _keys(p,['file','bytes','sha256']) and p.file is String and _lane_pattern.search(p.file)!=null and p.file.ends_with(kind) and _integer(p.bytes) and p.bytes>0 and p.bytes<=2097152 and _sha(p.sha256)
func _asset(key: String) -> Dictionary:
	var a: Dictionary = _resources[key]
	var x := _bounded(_path.path_join(a.xyz.file),int(a.xyz.bytes),2097152)
	var i := _bounded(_path.path_join(a.index.file),int(a.index.bytes),2097152)
	_stage_reads += 2
	if _hash(x)!=a.xyz.sha256 or _hash(i)!=a.index.sha256:return _fail('lane_mismatch')
	return {'ok':true,'vertices':x.to_vector3_array(),'indices':i.to_int32_array()}
func _gcd(a: int,b: int) -> int:
	while b:
		var p:=a%b
		a=b
		b=p
	return a
func _q(v: Variant) -> Variant:
	if not v is String or v.length()>31 or _rational_pattern.search(v)==null:return null
	var x:Array=v.split('/')
	var n:int=int(x[0])
	var d:int=int(x[1]) if x.size()==2 else 1
	if d<=0 or str(n)!=x[0] or (x.size()==2 and (d==1 or _gcd(absi(n),d)!=1)):return null
	return float(n)/float(d)
func _pair(k: String,l: String) -> String: return k+'\n'+l if k<l else l+'\n'+k
func _profile(p: Variant,key: String,n: String) -> bool:
	return _keys(p,['mesh','heights']) and p.mesh==key and p.heights is Array and p.heights.size()==int(n) and p.heights.all(func(h):return _q(h)!=null)
func _camera_check(v: Variant) -> bool:
	return _keys(v,['eye','target','up','span']) and _vectors(v.eye) and _vectors(v.target) and _vectors(v.up) and _number(v.span) and v.span>0 and (_vec(v.target)-_vec(v.eye)).cross(_vec(v.up)).length_squared()>0.000001
func _image() -> Dictionary:
	var current:=_cells.snapshot()
	var node_props: Dictionary = {}
	for n in _root.get_children():
		if n is not MeshInstance3D:continue
		var id:String=n.get_meta('instance_id','')
		var m:Mesh=n.mesh
		if id.is_empty() or m==null or m.get_surface_count()!=1:continue
		var a:=m.surface_get_arrays(0)
		var x:PackedVector3Array=a[Mesh.ARRAY_VERTEX]
		var i:PackedInt32Array=a[Mesh.ARRAY_INDEX]
		var t:Transform3D=n.global_transform
		node_props[id]={'node_id':str(n.get_instance_id()),'mesh_id':str(m.get_instance_id()),'in_tree':n.is_inside_tree(),'mesh':Cells.mesh_key(x,PackedVector2Array(),i),'vertices':x.size(),'indices':i.size(),'transform':[t.basis.x,t.basis.y,t.basis.z,t.origin],'source':_catalog[id].source.duplicate(true)}
	return {'revision':_revision,'instances':node_props,'resident_count':current.instances.size(),'camera':{'id':str(_camera.get_instance_id()),'position':_camera.position,'basis':_camera.global_basis,'span':_camera.size}}
func mount(host: SceneTree,path: String,manifest_sha: String,parent: Node3D = null,camera: Camera3D = null) -> Dictionary:
	# Scope and provenance are caller-supplied pinned data, never proof of loaded game state.
	if _revision or not path.is_absolute_path() or not _sha(manifest_sha):return _fail('manifest_arguments')
	var raw:=_bounded(path,-1,1048576)
	if _hash(raw)!=manifest_sha:return _fail('manifest_pin')
	var a:=JsonAdmission.new().admit(raw,1048576)
	if not a.ok:return _fail('manifest_json')
	var m:Variant=a.value
	if not _keys(m,['schema','world','cell_size_bu','cells','edges','camera']) or m.schema!='bgs-scene-cell-package/v1' or not _identifier(m.world) or not _integer(m.cell_size_bu) or m.cell_size_bu<=0 or not _camera_check(m.camera) or not m.cells is Array or m.cells.size()<2 or m.cells.size()>64 or not m.edges is Array or m.edges.size()>128:return _fail('manifest_shape')
	_world=m.world
	_length=m.cell_size_bu
	_path=path.get_base_dir()
	var placed:Dictionary={}
	var bytes:int=0
	for e in m.cells:
		if not _keys(e,['x','y','initial','versions']) or not _integer(e.x) or not _integer(e.y) or abs(e.x)>100000 or abs(e.y)>100000 or not e.versions is Array or e.versions.is_empty() or e.versions.size()>3 or not _identifier(e.initial):return _fail('manifest_cell')
		var q:='%d,%d'%[int(e.x),int(e.y)]
		if _coords.has(q):return _fail('duplicate_cell')
		_coords[q]=Vector2i(int(e.x),int(e.y))
		for v in e.versions:
			if not _keys(v,['id','mesh','xyz','index','origin','source']) or not _identifier(v.id) or _catalog.has(v.id) or not _sha(v.mesh) or not _lane(v.xyz,'.f32') or not _lane(v.index,'.u32') or int(v.xyz.bytes)%12!=0 or int(v.index.bytes)%12!=0 or not _vectors(v.origin) or not v.source is Dictionary:return _fail('manifest_version')
			bytes += int(v.xyz.bytes)+int(v.index.bytes)
			if bytes>16777216:return _fail('resource_budget')
			for lane in [v.xyz,v.index]:
				if _files.has(lane.file) and _files[lane.file]!=lane:return _fail('duplicate_lane_binding')
				_files[lane.file]=lane
			if _resources.has(v.mesh) and _resources[v.mesh]!={'xyz':v.xyz,'index':v.index}:return _fail('duplicate_mesh_binding')
			_resources[v.mesh]={'xyz':v.xyz,'index':v.index}
			_catalog[v.id]={'cell':q,'mesh':v.mesh,'origin':v.origin,'source':v.source}
			placed[v.id]=[{'id':v.id,'resource':v.mesh,'transform':Transform3D(Basis.IDENTITY,_vec(v.origin))}]
		if not _catalog.has(e.initial) or _catalog[e.initial].cell!=q:return _fail('initial_version')
		_active[q]=e.initial
	for e in m.edges:
		if not _keys(e,['cells','knots','profiles']) or not e.cells is Array or e.cells.size()!=2 or not e.cells.all(func(k):return _coords.has(k)) or not e.knots is Array or e.knots.size()<2 or e.knots.size()>513 or not e.profiles is Dictionary:return _fail('manifest_edge')
		var u:String=e.cells[0]
		var v:String=e.cells[1]
		var dir:Vector2i=_coords[u]-_coords[v]
		var k:=_pair(u,v)
		if absi(dir.x)+absi(dir.y)!=1 or _edges.has(k):return _fail('edge_scope')
		var last:float=-1
		for step in e.knots:
			var q:Variant=_q(step)
			if q==null or q<=last:return _fail('edge_partition')
			last=q
		if e.knots[0]!='0' or e.knots[-1]!=str(int(_length)):return _fail('edge_domain')
		for id in e.profiles:
			if not _catalog.has(id) or not _catalog[id].cell in e.cells or not _profile(e.profiles[id],_catalog[id].mesh,str(e.knots.size())):return _fail('edge_profile_binding')
		_edges[k]=e
	var host_parent: Node3D = parent if parent != null else host.root
	_root=Node3D.new()
	_root.name='ResidentCells'
	host_parent.add_child(_root)
	var c:=_cells.configure(_root,placed,_asset)
	if not c.ok:return c
	c=_cells.set_needed_cells(_active.values())
	if not c.ok:return c
	if camera != null:
		_camera=camera
	else:
		_camera=Camera3D.new()
		host_parent.add_child(_camera)
	_camera.projection=Camera3D.PROJECTION_ORTHOGONAL
	_camera.size=m.camera.span
	_camera_request={"eye":m.camera.eye,"look_at":m.camera.target,"up":m.camera.up,"span":m.camera.span}
	_camera.look_at_from_position(_vec(m.camera.eye),_vec(m.camera.target),_vec(m.camera.up))
	_camera.make_current()
	_revision=1
	return {'ok':true,'world':_world,'actual':_image(),'stage_reads':_stage_reads}
func apply(q: Variant) -> Dictionary:
	if not _revision or not _keys(q,['schema','expected_revision','changes']) or q.schema!='bgs-scene-cell-selection/v1' or not q.changes is Dictionary or q.changes.is_empty() or q.changes.size()>32:return _fail('selection_shape')
	if q.expected_revision!=_revision:return _fail('revision_conflict')
	var before:=_image()
	for k in _active:
		var current:String=_active[k]
		if not before.instances.has(current) or before.instances[current].mesh!=_catalog[current].mesh or not before.instances[current].in_tree:return _fail('resident_identity_mismatch')
	var next:=_active.duplicate()
	var affected:Dictionary={}
	for k in q.changes:
		var s:Variant=q.changes[k]
		if not next.has(k) or not _identifier(s) or not _catalog.has(s) or _catalog[s].cell!=k:return _fail('unknown_version')
		if next[k]==s:continue
		next[k]=s
		var c:Vector2i=_coords[k]
		for step in [Vector2i.LEFT,Vector2i.UP,Vector2i.DOWN,Vector2i.RIGHT]:
			var v:Vector2i=c+step
			var other:='%d,%d'%[v.x,v.y]
			if _active.has(other):affected[_pair(k,other)]=true
	var tests:Array=[]
	var pass_:=true
	var checks:=affected.keys()
	checks.sort()
	for key in checks:
		var sides:Array=key.split('\n')
		var a:String=next[sides[0]]
		var b:String=next[sides[1]]
		if _catalog[a]==_catalog[_active[sides[0]]] and _catalog[b]==_catalog[_active[sides[1]]]:
			tests.append({"cells":sides,"ok":true,"code":"identical_geometry","versions":[a,b]})
			continue
		var row:Dictionary=_edges.get(key,{})
		if row.is_empty() or not row.profiles.has(a) or not row.profiles.has(b):
			tests.append({'cells':sides,'ok':false,'code':'profile_unavailable'})
			pass_=false
			continue
		var l:Array=row.profiles[a].heights
		var r:Array=row.profiles[b].heights
		var good:=l==r
		var mm:=0.0
		for i in range(l.size()): mm=maxf(mm,absf(_q(l[i])-_q(r[i])))
		tests.append({'cells':sides,'ok':good,'code':'continuous' if good else 'discontinuous','max_abs_bu':mm,'versions':[a,b]})
		pass_=pass_ and good
	if not pass_:return {'ok':false,'code':'unproved_edges','edges':tests,'actual':_image(),'stage_reads':_stage_reads,'revision':_revision}
	var changed:=next!=_active
	if changed:
		var a:=_cells.set_needed_cells(next.values())
		if not a.ok:return a
		_active=next
		_revision+=1
	return {'ok':true,'edges':tests,'actual':_image(),'stage_reads':_stage_reads,'revision':_revision,'changed':changed}
func revision() -> int: return _revision
func root_node() -> Node3D: return _root
func camera() -> Camera3D: return _camera
func apply_camera(camera_state: Dictionary) -> bool:
	var v: Dictionary={"eye":camera_state.eye,"target":camera_state.look_at,"up":camera_state.up,"span":camera_state.span}
	if not _camera_check(v):return false
	_camera.size=v.span
	_camera.look_at_from_position(_vec(v.eye),_vec(v.target),_vec(v.up))
	_camera_request=camera_state.duplicate(true)
	return _camera.global_transform.is_finite()
func observe() -> Dictionary:
	var d:=_image()
	var marks: Dictionary={}
	for n in _root.get_children():
		if n is MeshInstance3D:
			var p:Vector2=_camera.unproject_position(n.global_transform*n.mesh.get_aabb().get_center())
			marks[n.get_meta('instance_id')]=[p.x,p.y]
	d.camera.projected_mesh_centroids=marks
	d.camera.request=_camera_request.duplicate(true)
	return d


## Vertical curtains on every shared edge whose two mounted sides differ in height.
## The game hides the near/LOD step with an original BTR skirt; a clipped LOD4 cell has
## no skirt on its clip edges, so the seam is opened. This closes it without editing
## either real surface: the curtain hangs from the higher of the two exact profiles and
## drops `margin_bu` below the lower one, so no viewing angle can see through.
func seal_seams(parent: Node3D, margin_bu: float, material: Material = null) -> Dictionary:
	var rows: Array = []
	var vertices := PackedVector3Array()
	var normals := PackedVector3Array()
	var indices := PackedInt32Array()
	var keys: Array = _edges.keys()
	keys.sort()
	for key in keys:
		var row: Dictionary = _edges[key]
		var sides: Array = key.split('\n')
		var a: String = _active[sides[0]]
		var b: String = _active[sides[1]]
		if not row.profiles.has(a) or not row.profiles.has(b): continue
		var la: Array = row.profiles[a].heights
		var lb: Array = row.profiles[b].heights
		var knots: Array = row.knots
		var n: int = knots.size()
		var ha := PackedFloat64Array(); ha.resize(n)
		var hb := PackedFloat64Array(); hb.resize(n)
		var step_max := 0.0
		for i in range(n):
			ha[i] = float(_q(la[i])); hb[i] = float(_q(lb[i]))
			step_max = maxf(step_max, absf(ha[i] - hb[i]))
		if step_max <= 0.0001:
			rows.append({'cells':sides,'max_abs_bu':0.0,'curtain':false})
			continue
		var ca: Vector2i = _coords[sides[0]]
		var cb: Vector2i = _coords[sides[1]]
		var along_x := ca.x != cb.x
		var plane := 0.0
		var origin := 0.0
		var normal := Vector3.ZERO
		if along_x:
			plane = float(maxi(ca.x, cb.x)) * _length
			origin = float(mini(ca.y, cb.y)) * _length
			normal = Vector3(1.0, 0.0, 0.0)
		else:
			plane = float(maxi(ca.y, cb.y)) * _length
			origin = float(mini(ca.x, cb.x)) * _length
			normal = Vector3(0.0, 0.0, -1.0)
		var depth := step_max + margin_bu
		# Pull the whole curtain 1 BU along its face normal: the far cell can carry its own
		# original tile skirt on the same plane, and two coplanar walls z-fight.
		var bias := normal * 1.0
		var base := vertices.size()
		for i in range(n):
			var s: float = float(_q(knots[i]))
			var upper: float = maxf(ha[i], hb[i])
			if along_x: vertices.append(Vector3(plane, upper, -(origin + s)) + bias)
			else: vertices.append(Vector3(origin + s, upper, -plane) + bias)
			normals.append(normal)
		for i in range(n):
			var s: float = float(_q(knots[i]))
			var upper: float = maxf(ha[i], hb[i])
			if along_x: vertices.append(Vector3(plane, upper - depth, -(origin + s)) + bias)
			else: vertices.append(Vector3(origin + s, upper - depth, -plane) + bias)
			normals.append(normal)
		for i in range(n - 1):
			var t0 := base + i
			var b0 := base + n + i
			var t1 := base + i + 1
			var b1 := base + n + i + 1
			indices.append_array(PackedInt32Array([t0, b0, t1, t1, b0, b1]))
			indices.append_array(PackedInt32Array([t0, t1, b0, t1, b1, b0]))
		rows.append({'cells':sides,'axis':'x' if along_x else 'y','plane_bu':plane,'max_abs_bu':step_max,
			'curtain':true,'depth_bu':depth,'knots':n,'lower_bound':minf(step_max,step_max)})
	if vertices.is_empty():
		return {'ok':true,'curtains':0,'triangles':0,'edges':rows}
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var node := MeshInstance3D.new()
	node.name = 'SeamCurtains'
	node.mesh = mesh
	if material != null: node.material_override = material
	node.set_meta('seam_curtains', true)
	parent.add_child(node)
	return {'ok':true,'curtains':rows.size(),'triangles':indices.size()/3,'vertices':vertices.size(),'edges':rows}
