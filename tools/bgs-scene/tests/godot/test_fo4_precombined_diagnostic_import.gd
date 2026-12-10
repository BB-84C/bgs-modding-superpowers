extends SceneTree
var checks:=0
func need(ok: bool, label: String) -> bool:
	if not ok:
		printerr("PRECOMBINED CONTRACT FAILED: ",label)
		quit(1)
		return false
	checks+=1
	return true

func offer(label: String, x: float) -> Dictionary:
	return {"ok":true,"command":"inspect-precombined","error":null,"data":{
		"schema":"bgs-scene-fo4-precombined-shared/v1","game":"fallout4","bs_version":130,"scope":"archival_geometry_only",
		"source_nif":{"path":"fixture/"+label+".nif","bytes":1024,"sha256":label.repeat(64)},
		"source_csg":{"path":"fixture/Fallout4 - Geometry.csg","bytes":240043177,"filename_hash_u32":3723598439,"directory_sha256":"1".repeat(64)},
		"geometries":[{"id":0,"filename_hash_u32":3723598439,"psg_offset":2054,"range_bytes":84,"range_sha256":"2".repeat(64),"vertex_desc_hex":"0003B00005430206","positions":[[0,0,0],[3,0,0],[0,2,0]],"indices":[0,1,2,2,0,1],"bands":[{"band":0,"index_start":0,"triangle_count":0},{"band":1,"index_start":0,"triangle_count":1},{"band":2,"index_start":3,"triangle_count":1}],"vertex_count":3,"triangle_count":2}],
		"instances":[{"geometry_id":0,"shape_block":2,"extra_block":3,"combined_source_offset":128,"rotation_row_major":[0,-1,0,1,0,0,0,0,1],"translation":[x,-8,4],"scale":0.5,"grayscale_to_palette_scale":1.0,"bounding_sphere_center":[x,-8,4],"bounding_sphere_radius":50,"matrix_row_major":[0,-0.5,0,x,0.5,0,0,-8,0,0,0.5,4,0,0,0,1]}],"read_statistics":{}}}

func consume(mod: Script,a: Array,off: int=2054) -> Dictionary:
	var wire:Array=[]
	for v in a:wire.append(JSON.stringify(v).to_utf8_buffer())
	return mod.import_precombined(wire,"fallout4",Vector3(8,0,0),0.25,off)

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"no device"):return
	if not need(ResourceLoader.exists("res://fo4_precombined_diagnostic_import.gd"),"missing FO4 producer consumer"):return
	var mod: Script=load("res://fo4_precombined_diagnostic_import.gd")
	var a:=offer("a",12);var b:=offer("b",20);var first:=consume(mod,[a,b]);
	if not need(first.get("ok")==true and first.instances.size()==2 and first.stats.unique_geometries==1 and first.stats.reported_geometries==2 and first.stats.reported_instances==2,"same CSG and exact window reuse across NIFs"):return
	if not need(first.bands[0].mesh==null and first.bands[0].triangle_count==0 and first.bands[1].mesh is ArrayMesh and first.bands[2].mesh!=first.bands[1].mesh,"empty slot no draw; alternate nonempty meshes not layers"):return
	if not need(first.bands[1].mesh.surface_get_material(0)==null and first.bands[1].mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]==PackedInt32Array([0,1,2]) and first.bands[2].mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]==PackedInt32Array([2,0,1]),"true original slices and no manufactured shader"):return
	if not need(first.instances[0].transform.origin==Vector3(1,1,2) and first.instances[1].transform.origin==Vector3(3,1,2) and first.instances[0].transform.basis.x==Vector3(0,0,-0.125),"source rotation and translation once"):return
	for k in ["csg_hash","csg_path","csg_directory","window_collision","raw_range_collision","band_gap","index_range","wrong_transform","duplicate_use","missing_geometry","native_failure","missing_slot","wrong_command","different_leaf_window_overlap"]:
		var bad:=b.duplicate(true)
		match k:
			"csg_hash":bad.data.source_csg.filename_hash_u32=0
			"csg_path":bad.data.source_csg.path="fixture/Different.csg"
			"csg_directory":bad.data.source_csg.directory_sha256="3".repeat(64)
			"window_collision":bad.data.geometries[0].positions[0][0]=1
			"raw_range_collision":bad.data.geometries[0].range_sha256="4".repeat(64)
			"band_gap":bad.data.geometries[0].bands[2].index_start=4
			"index_range":bad.data.geometries[0].indices[0]=3
			"wrong_transform":bad.data.instances[0].matrix_row_major[3]=40
			"duplicate_use":bad.data.instances.append(bad.data.instances[0].duplicate(true))
			"missing_geometry":bad.data.instances[0].geometry_id="unknown"
			"native_failure":bad.ok=false;bad.data=null;bad.error={"code":"malformed_input"}
			"missing_slot":bad.data.geometries[0].bands.pop_back()
			"wrong_command":bad.command="inspect"
			"different_leaf_window_overlap":bad.data.geometries[0].psg_offset=2056
		var r:=consume(mod,[a,bad]);if not need(r.get("ok")==false and r.get("bands")==[] and r.get("instances")==[],"whole batch refusal/no leftovers: "+k):return
	var absent:=consume(mod,[a,b],9043);if not need(absent.get("ok")==false and absent.get("bands")==[],"unknown locator not an empty band"):return
	var valid:=consume(mod,[a,b]);if not need(valid.ok and valid.bands[1].mesh!=first.bands[1].mesh,"pure calls do not retain old resources"):return
	var dup:Dictionary=mod.import_precombined(['{"ok":true,"ok":true}'.to_utf8_buffer()],"fallout4",Vector3.ZERO,1,2054);if not need(not dup.ok and dup.instances.is_empty(),"strict duplicate JSON admission"):return
	if not need(mod.has_method("import_precombined_band_batch"),"bounded whole-band API missing"):return
	var batch:Array=[];var src:Array=[]
	for j in 9:
		var x:=offer(str(j+1),float(12+j));var y:Dictionary=x.data.instances[0].duplicate(true);y.combined_source_offset=256;y.translation[0]+=1;y.matrix_row_major[3]+=1;x.data.instances.append(y);src.append(x);batch.append(JSON.stringify(x).to_utf8_buffer())
	var b9:Dictionary=mod.import_precombined_band_batch(batch,"fallout4",Vector3(8,0,0),0.25,2)
	if not need(b9.ok and b9.stats.reported_geometries==9 and b9.stats.unique_geometries==1 and b9.instances.size()==18 and b9.stats.draw_instances==18 and b9.windows.size()==1,"nine packets atomic shared mesh with all 18 transforms"):return
	if not need(b9.windows[0].psg_offset==2054 and b9.windows[0].mesh is ArrayMesh and b9.windows[0].mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]==PackedInt32Array([2,0,1]) and b9.instances[17].transform.origin.x==3.25,"fixed caller band, ordered uses and original indices"):return
	var empty:Dictionary=mod.import_precombined_band_batch(batch,"fallout4",Vector3.ZERO,1.0,0)
	if not need(empty.ok and empty.windows[0].mesh==null and empty.stats.draw_instances==0 and empty.stats.empty_instances==18 and empty.instances.size()==18,"empty band zero draw; all source uses retained"):return
	var bad_tail:Array=batch.duplicate();var tail:Dictionary=src[8].duplicate(true);tail.data.geometries[0].positions[0][2]=7;bad_tail[8]=JSON.stringify(tail).to_utf8_buffer()
	var denied:Dictionary=mod.import_precombined_band_batch(bad_tail,"fallout4",Vector3.ZERO,1.0,2)
	if not need(not denied.ok and denied.error.code=="window_collision" and denied.windows.is_empty() and denied.instances.is_empty(),"bad last packet discards earlier decoded geometry"):return
	for k in ["packet_bytes","reported_geometries","vertices","triangles","instances","draw_triangles"]:
		var bound:Dictionary={k:1};var lim:Dictionary=mod.import_precombined_band_batch(batch,"fallout4",Vector3.ZERO,1.0,2,bound)
		if not need(not lim.ok and lim.error.code=="budget_"+k and lim.windows.is_empty() and lim.instances.is_empty(),"independent hard budget: "+k):return
	var refused:Dictionary=mod.import_precombined(batch,"fallout4",Vector3.ZERO,1.0,2054)
	if not need(not refused.ok and refused.error.code=="request","legacy four-packet boundary unchanged"):return
	var outband:Dictionary=mod.import_precombined_band_batch(batch,"fallout4",Vector3.ZERO,1.0,3)
	if not need(not outband.ok and outband.windows.is_empty(),"unknown band not guessed or replaced"):return
	var higher:Dictionary=mod.import_precombined_band_batch(batch,"fallout4",Vector3.ZERO,1.0,2,{"instances":999999})
	if not need(not higher.ok and higher.error.code=="budget_request","caller cannot raise caps"):return
	var ordinary:=offer("c",16);var g:Dictionary=ordinary.data.geometries[0]
	g.vertex_desc_hex="0001b00000430205";g.vertex_stride_bytes=20;g.range_bytes=72;g.psg_offset=9030;g.bands[0].triangle_count=2;g.bands[1].triangle_count=0;g.bands[2].triangle_count=0;g.bands[2].index_start=0
	ordinary.data.instances[0].shape_kind="BSTriShape"
	var raw_o:=JSON.stringify(ordinary).to_utf8_buffer();var test_o:Array=[JSON.stringify(a).to_utf8_buffer(),raw_o]
	var def0:Dictionary=mod.import_precombined_band_batch(test_o,"fallout4",Vector3.ZERO,1.0,0)
	if not need(def0.ok and def0.windows[1].mesh==null and not def0.instances[1].draw,"default even band0 must not draw ordinary source slot0"):return
	var inc:Dictionary=mod.import_precombined_band_batch(test_o,"fallout4",Vector3.ZERO,1.0,2,{},true)
	if not need(inc.ok and inc.windows[1].mesh==null and inc.windows[1].ordinary.source_slot==0 and inc.windows[1].ordinary.mesh is ArrayMesh and inc.instances[1].draw and inc.instances[1].shape_kind=="BSTriShape" and inc.windows[1].ordinary.mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX].size()==6,"explicit ordinary source slot while LOD stays band2, exact 20-byte layout"):return
	var old_o:Dictionary=mod.import_precombined([raw_o],"fallout4",Vector3.ZERO,1,9030);if not need(not old_o.ok and old_o.bands.is_empty(),"legacy single locator never returns ordinary fallback"):return
	var shared:=offer("d",16);var sd:Dictionary=shared.data.geometries[0];sd.bands[0].triangle_count=2;sd.bands[1].triangle_count=0;sd.bands[2].triangle_count=0;sd.bands[2].index_start=0
	var twin:=shared.duplicate(true);twin.data.source_nif.path="fixture/e.nif";twin.data.source_nif.sha256="e".repeat(64);twin.data.instances[0].shape_kind="BSTriShape"
	var eq:Dictionary=mod.import_precombined_band_batch([JSON.stringify(shared).to_utf8_buffer(),JSON.stringify(twin).to_utf8_buffer()],"fallout4",Vector3.ZERO,1.0,0,{},true)
	if not need(eq.ok and eq.stats.unique_geometries==1 and eq.stats.draw_instances==2 and eq.windows[0].ordinary.mesh==eq.windows[0].mesh,"selected same byte-identical slot shares same mesh across source shape kinds"):return
	for defect in ["stride_missing","wrong_stride","byte_extent","unknown_kind","ordinary_has_lod","ordinary_start","type_conflict"]:
		var bad_o:=ordinary.duplicate(true);var b0:Dictionary=bad_o.data.geometries[0];var u0:Dictionary=bad_o.data.instances[0]
		match defect:
			"stride_missing":b0.erase("vertex_stride_bytes")
			"wrong_stride":b0.vertex_stride_bytes=24
			"byte_extent":b0.range_bytes=84
			"unknown_kind":u0.shape_kind="guessed_object"
			"ordinary_has_lod":b0.bands[0].triangle_count=1;b0.bands[2].triangle_count=1;b0.bands[2].index_start=3
			"ordinary_start":b0.bands[2].index_start=6
			"type_conflict":b0.psg_offset=2054
		var denied_o:Dictionary=mod.import_precombined_band_batch([JSON.stringify(a).to_utf8_buffer(),JSON.stringify(bad_o).to_utf8_buffer()],"fallout4",Vector3.ZERO,1.0,2,{},true)
		if not need(not denied_o.ok and denied_o.windows.is_empty() and denied_o.instances.is_empty(),"invalid ordinary tail returns no old resources: "+defect):return
	var fourteen:Array=[];var fixture:Array=[]
	for i in 14:
		var u:=offer("%x" % i,12.0+i);fixture.append(u);fourteen.append(JSON.stringify(u).to_utf8_buffer())
	var strict_default:Dictionary=mod.import_precombined_band_batch(fourteen,"fallout4",Vector3.ZERO,1.0,2)
	if not need(not strict_default.ok and strict_default.windows.is_empty() and strict_default.instances.is_empty(),"default still rejects fourteen"):return
	var explicit:Dictionary=mod.import_precombined_band_batch(fourteen,"fallout4",Vector3.ZERO,1.0,2,{"packet_count":14})
	if not need(explicit.ok and explicit.stats.reported_geometries==14 and explicit.instances.size()==14 and explicit.windows.size()==1,"explicit fourteen: no splitting, one shared mesh"):return
	for limit in [23,13.5,0,true,"14"]:
		var bad_limit:Dictionary=mod.import_precombined_band_batch(fourteen,"fallout4",Vector3.ZERO,1.0,2,{"packet_count":limit})
		if not need(not bad_limit.ok and bad_limit.error.code=="budget_request" and bad_limit.windows.is_empty(),"invalid explicit packet limit"):return
	var smaller:Dictionary=mod.import_precombined_band_batch(fourteen,"fallout4",Vector3.ZERO,1.0,2,{"packet_count":13})
	if not need(not smaller.ok and smaller.windows.is_empty() and smaller.instances.is_empty(),"explicit count exceeded before resources"):return
	var over:Array=fourteen.duplicate();over.resize(23)
	var denied23:Dictionary=mod.import_precombined_band_batch(over,"fallout4",Vector3.ZERO,1.0,2,{"packet_count":22})
	if not need(not denied23.ok and denied23.error.code=="request" and denied23.windows.is_empty(),"twenty-three packets refuse before packet content"):return
	var bad14:=fourteen.duplicate();bad14[13]="{".to_utf8_buffer()
	var malformed:Dictionary=mod.import_precombined_band_batch(bad14,"fallout4",Vector3.ZERO,1.0,2,{"packet_count":14})
	if not need(not malformed.ok and malformed.error.code=="strict_json" and malformed.windows.is_empty() and malformed.instances.is_empty(),"malformed tail is atomic"):return
	var coll:Dictionary=fixture[13].duplicate(true);coll.data.geometries[0].indices[1]=2;bad14[13]=JSON.stringify(coll).to_utf8_buffer()
	var conflict:Dictionary=mod.import_precombined_band_batch(bad14,"fallout4",Vector3.ZERO,1.0,2,{"packet_count":14})
	if not need(not conflict.ok and conflict.error.code=="window_collision" and conflict.windows.is_empty() and conflict.instances.is_empty(),"cross-packet conflict still atomic"):return
	bad14[0]="{".to_utf8_buffer()
	var early:Dictionary=mod.import_precombined_band_batch(bad14,"fallout4",Vector3.ZERO,1.0,2,{"packet_count":14,"packet_bytes":10})
	if not need(not early.ok and early.error.code=="budget_packet_bytes","total bytes checked before decoding any packet"):return
	for k in ["reported_geometries","vertices","triangles","instances","draw_triangles"]:
		var caps:Dictionary={"packet_count":14,k:1};var limited:Dictionary=mod.import_precombined_band_batch(fourteen,"fallout4",Vector3.ZERO,1.0,2,caps)
		if not need(not limited.ok and limited.error.code=="budget_"+k and limited.windows.is_empty() and limited.instances.is_empty(),"explicit count retains existing budget "+k):return
	print("FO4_PRECOMBINED_TEST checks=",checks);quit(0)
