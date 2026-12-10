extends SceneTree

var checks := 0
const CLASSIC := "skyrim-se-classic"
const NG := "skyrim-ng"

func need(ok:bool,name:String) -> bool:
	if not ok:
		printerr("SKYRIM_WATER_FAILED ",name);quit(1);return false
	checks+=1;return true

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"no rendering device"):return
	if not need(ResourceLoader.exists("res://skyrim_water_diagnostic_import.gd"),"missing explicit BS100 WATER import module"):return
	var m:Script=load("res://skyrim_water_diagnostic_import.gd");var args:=OS.get_cmdline_user_args()
	if not need(args.size()==4,"four pinned real fixture paths required"):return
	var a:=FileAccess.get_file_as_bytes(args[0]);var b:=FileAccess.get_file_as_bytes(args[1]);var o:=FileAccess.get_file_as_bytes(args[2]);var n:=FileAccess.get_file_as_bytes(args[3]);var r:Dictionary=m.import_water(a,CLASSIC,Vector3.ZERO,Vector3.ZERO,1.0);var adj:Dictionary=m.import_water(b,CLASSIC,Vector3(0,16384,0),Vector3.ZERO,1.0)
	if not need(r.ok and r.status=="complete" and r.shapes.size()==3 and adj.ok and adj.shapes.size()==1,"three and one original shapes admitted"):return
	for i in 3:
		var s:Dictionary=r.shapes[i];var ordinal:int=[0,10,15][i]
		if not need(s.shape_block==i+5 and s.active_segment==ordinal and s.segments.size()==16 and s.mesh is ArrayMesh and s.mesh.surface_get_material(0)==null,"one materialless mesh per source-ordered shape"):return
		for j in 16:
			if not need(s.segments[j].draw==(j==ordinal),"empty segment metadata does not draw"):return
	var p:Dictionary=adj.shapes[0];var xy:PackedVector3Array=p.mesh.surface_get_arrays(0)[Mesh.ARRAY_VERTEX]
	if not need(p.shape_block==5 and p.active_segment==12 and p.id!=r.shapes[0].id and xy[0]==Vector3(12288,-5050,-16384) and xy[2]==Vector3(12288,-5050,-20480),"same block different source identity; offset exactly once"):return
	var nr:Dictionary=m.import_water(o,NG,Vector3.ZERO,Vector3.ZERO,1.0)
	if not need(nr.ok and nr.shapes.size()==1 and nr.shapes[0].segments.is_empty() and nr.shapes[0].active_segment==null and nr.shapes[0].mesh is ArrayMesh,"genuine NG ordinary, no synthetic segments"):return
	var absent:Dictionary=m.import_water(n,NG,Vector3.ZERO,Vector3.ZERO,1.0)
	if not need(absent.ok and absent.status=="no_water_branch" and absent.shapes.is_empty(),"genuine dry NG; no shapes allocated"):return
	for defect in ["wrong_format","late_index","fraction","wrong_count","duplicate_shape","shared_root_disagrees","matrix_mismatch","singular","tail_ordinal","empty_start","flags","two_nonempty","no_nonempty","unknown_field","wrong_branch","absolute_key"]:
		var e:Dictionary=JSON.parse_string(a.get_string_from_utf8());var t:Dictionary=e.data.water.shapes[2]
		match defect:
			"wrong_format": e.data.bs_version=130
			"late_index": t.indices[t.indices.size()-1]=65535
			"fraction": t.indices[0]=1.25
			"wrong_count": t.triangle_count+=1
			"duplicate_shape": e.data.water.shapes[2]=e.data.water.shapes[0].duplicate(true)
			"shared_root_disagrees": t.root_block=90;t.ancestry[0].block_index=90
			"matrix_mismatch": t.source_world_matrix_row_major[3]+=1
			"singular": t.ancestry[2].local_matrix_row_major[0]=0
			"tail_ordinal": t.segments[15].segment_index=0
			"empty_start": t.segments[0].start_index=1
			"flags": t.segments[15].flags=1
			"two_nonempty": t.segments[0].triangle_count=t.triangle_count
			"no_nonempty": t.segments[15].triangle_count=0
			"unknown_field": t["material"]=null
			"wrong_branch": e.data.status="no_water_branch"
			"absolute_key": e.data.source.logical_path="C:/world.btr"
		var x:Dictionary=m.import_water(JSON.stringify(e).to_utf8_buffer(),CLASSIC,Vector3.ZERO,Vector3.ZERO,1.0)
		if not need(not x.ok and x.shapes.is_empty() and x.error is Dictionary,"whole envelope fails atomically: "+defect):return
	for x in [m.import_water(o,CLASSIC,Vector3.ZERO,Vector3.ZERO,1.0),m.import_water(a,CLASSIC,Vector3.ZERO,Vector3.ZERO,1e100),m.import_water(a,CLASSIC,Vector3.ZERO,Vector3.ZERO,0.0),m.import_water('{"ok":true,"ok":false}'.to_utf8_buffer(),CLASSIC,Vector3.ZERO,Vector3.ZERO,1.0)]:
		if not need(not x.ok and x.shapes.is_empty(),"wrong edition, overflow, zero scale or malformed JSON"):return
	print("SKYRIM_WATER_TEST checks=",checks);quit(0)
