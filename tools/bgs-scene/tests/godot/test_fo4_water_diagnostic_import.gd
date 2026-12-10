extends SceneTree

var checks := 0

func need(ok: bool, name: String) -> bool:
	if !ok:
		printerr("WATER CONTRACT FAILED: ", name)
		quit(1)
		return false
	checks += 1
	return true

func envelope(present: bool) -> Dictionary:
	var ident := [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
	var m := [2,0,0,4, 0,2,0,8, 0,0,2,10, 0,0,0,1]
	return {"ok":true,"tool":"bgs-scene-terrain","command":"inspect-water","error":null,"data":{
		"schema":"bgs-scene-fo4-terrain-water/v1","game":"fallout4","bs_version":130,
		"source":{"logical_path":"meshes/terrain/commonwealth/commonwealth.32.0.0.btr","sha256":"c".repeat(64),"size":2048,"physical_path":"C:/fixture/commonwealth.32.0.0.btr"},
		"provider_scope":"frozen-root","status":"complete" if present else "no_water_branch",
		"water":{"root_block":0,"water_root_block":4,"shape_block":5,"effect_block":6,
			"source_world_matrix_row_major":m.duplicate(),"ancestry":[{"block_index":0,"local_matrix_row_major":ident},{"block_index":4,"local_matrix_row_major":ident},{"block_index":5,"local_matrix_row_major":m}],
			"positions":[[0,0,2],[3,0,2],[0,3,2]],"indices":[2,0,1],"opaque_fourth_halfword_u16":[0,32768,65535],"vertex_count":3,"triangle_count":1,"effect":{"source_offset":1600,"bytes":104,"raw_hex":"00".repeat(104)}} if present else null}}

func inspect(mod: Script, e: Dictionary, scale: float=0.125) -> Dictionary:
	return mod.import_water(JSON.stringify(e).to_utf8_buffer(),"fallout4",Vector3(16,-8,0),Vector3(4,0,10),scale)

func refuses(mod: Script, e: Dictionary, name: String) -> bool:
	var z:=inspect(mod,e)
	return need(z.get("ok")==false and z.get("status")=="rejected" and z.get("mesh")==null and z.get("error") is Dictionary,name)

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"device-free headless"):return
	if not need(ResourceLoader.exists("res://fo4_water_diagnostic_import.gd"),"missing product WATER import module"):return
	var mod: Script=load("res://fo4_water_diagnostic_import.gd")
	var first:=inspect(mod,envelope(true))
	if not need(first.get("ok")==true and first.status=="complete" and first.mesh is ArrayMesh,"actual complete mesh"):return
	var arr: Array=first.mesh.surface_get_arrays(0)
	if not need(arr[Mesh.ARRAY_VERTEX]==PackedVector3Array([Vector3(2,0.5,0),Vector3(2.75,0.5,0),Vector3(2,0.5,-0.75)]) and arr[Mesh.ARRAY_INDEX]==PackedInt32Array([2,0,1]),"source basis, anchor and index order"):return
	if not need(first.mesh.surface_get_material(0)==null and first.metadata.effect.raw_hex=="00".repeat(104) and PackedInt32Array(first.metadata.opaque_fourth_halfword_u16)==PackedInt32Array([0,32768,65535]),"opaque facts not a material"):return
	var none:=inspect(mod,envelope(false));if not need(none.ok and none.status=="no_water_branch" and none.mesh==null,"no branch does not replay old geometry"):return
	var bad:=envelope(true);bad.ok=1;if not refuses(mod,bad,"nonboolean success fails"):return
	bad=envelope(true);bad.command="inspect-land";if not refuses(mod,bad,"LAND never treated as WATER"):return
	bad=envelope(true);bad.data.bs_version=100;if not refuses(mod,bad,"wrong native format"):return
	bad=envelope(false);bad.data.water={};if not refuses(mod,bad,"absent status cannot carry mesh"):return
	bad=envelope(true);bad.data.water=null;if not refuses(mod,bad,"complete status requires actual geometry"):return
	bad=envelope(true);bad.data.source.sha256="x".repeat(64);if not refuses(mod,bad,"nonhex hash"):return
	bad=envelope(true);bad.data.water.shape_block=0;if not refuses(mod,bad,"duplicate block IDs"):return
	bad=envelope(true);bad.data.water.ancestry[2].block_index=7;if not refuses(mod,bad,"ancestry order and identity"):return
	bad=envelope(true);bad.data.water.source_world_matrix_row_major[3]=1;if not refuses(mod,bad,"source matrix must compose from ancestry"):return
	bad=envelope(true);bad.data.water.indices=[0,1,3];if not refuses(mod,bad,"out-of-range triangle index"):return
	bad=envelope(true);bad.data.water.indices=[0,1.25,2];if not refuses(mod,bad,"non-integral indices"):return
	bad=envelope(true);bad.data.water.opaque_fourth_halfword_u16[0]=65536;if not refuses(mod,bad,"opaque word is u16"):return
	bad=envelope(true);bad.data.water.effect.source_offset=2000;if not refuses(mod,bad,"effect bytes within source"):return
	bad=envelope(true);bad.data.water.effect.raw_hex="z0".repeat(104);if not refuses(mod,bad,"malformed opaque hex"):return
	bad=envelope(true);bad.data.water.vertex_count=12;if not refuses(mod,bad,"declared and observed vertex count differ"):return
	var placement:=inspect(mod,envelope(true),0);if not need(not placement.ok and placement.mesh==null,"invalid placement"):return
	var duplicate:Dictionary=mod.import_water('{"ok":true,"ok":false}'.to_utf8_buffer(),"fallout4",Vector3.ZERO,Vector3.ZERO,1.0);if not need(not duplicate.ok and duplicate.mesh==null,"duplicate JSON key refused before decoding"):return
	var rr:=inspect(mod,envelope(true));if not need(rr.ok and rr.mesh!=first.mesh,"independent resource, no hidden mesh cache"):return
	var seg:=envelope(true);seg.data.schema="bgs-scene-fo4-terrain-water-segmented/v1"
	var rows:Array=[]
	for i in 16:rows.append({"segment_index":i,"start_index":0,"primitive_count":1 if i==1 else 0,"parent_array_index":-1,"subsegment_count":0})
	seg.data.water.segment_table={"raw_first_counter":3,"segment_count":16,"total_segments":16,"entries":rows}
	var sw:=inspect(mod,seg)
	if not need(sw.ok and sw.mesh is ArrayMesh and sw.segments.size()==16,"segmented full mesh and original slots"):return
	if not need(sw.segments[0].mesh==null and sw.segments[0].primitive_count==0 and sw.segments[1].mesh is ArrayMesh and sw.segments[1].mesh.surface_get_arrays(0)[Mesh.ARRAY_INDEX]==PackedInt32Array([2,0,1]),"empty slot has no mesh, active slot reads original index order"):return
	for defect in ["gap","overlap","wrong_unit","unknown_parent","nested","duplicate_id","empty_out_of_range","total","ordinary_smuggle","dry_smuggle","missing_table"]:
		bad=seg.duplicate(true)
		match defect:
			"gap":bad.data.water.segment_table.entries[1].primitive_count=0
			"overlap":bad.data.water.segment_table.entries[2].primitive_count=1
			"wrong_unit":bad.data.water.segment_table.entries[1].start_index=1
			"unknown_parent":bad.data.water.segment_table.entries[1].parent_array_index=0
			"nested":bad.data.water.segment_table.entries[1].subsegment_count=1
			"duplicate_id":bad.data.water.segment_table.entries[2].segment_index=1
			"empty_out_of_range":bad.data.water.segment_table.entries[0].start_index=999
			"total":bad.data.water.segment_table.total_segments=17
			"ordinary_smuggle":bad.data.schema="bgs-scene-fo4-terrain-water/v1"
			"dry_smuggle":bad.data.status="no_water_branch";bad.data.water=null
			"missing_table":bad.data.water.erase("segment_table")
		if not refuses(mod,bad,"segmented table guard: "+defect):return
	print("FO4_WATER_TEST checks=",checks)
	quit(0)
