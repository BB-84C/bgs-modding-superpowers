extends SceneTree

const CLASSIC := "skyrim-se-classic"
const NG := "skyrim-ng"
var checks := 0

func need(ok: bool, detail: String) -> bool:
	if not ok:
		printerr("SKYRIM_TILE_FAILED ",detail)
		quit(1)
		return false
	checks+=1
	return true

func bytes(e: Dictionary) -> PackedByteArray:
	return JSON.stringify(e).to_utf8_buffer()

func refused(z: Dictionary, code: String) -> bool:
	return need(not z.ok and z.status=="rejected" and z.land==null and z.water_shapes.is_empty() and z.error.code==code, "atomic rejection: "+code+" (actual "+str(z.get("error"))+")")

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"no rendering device"):return
	if not need(ResourceLoader.exists("res://skyrim_terrain_tile_import.gd"),"missing explicit paired Skyrim tile import"):return
	var m:Script=load("res://skyrim_terrain_tile_import.gd")
	var a:=OS.get_cmdline_user_args()
	if not need(a.size()==10,"expected ten real stdout paths"):return
	var f:Array=[]
	for n in a:f.append(FileAccess.get_file_as_bytes(n))
	var pair:=func(l:PackedByteArray,w:PackedByteArray,g:String) -> Dictionary:return m.import_tile(l,w,g,Vector3(0,16384,0),Vector3.ZERO,1.0)
	var classic:Dictionary=pair.call(f[0],f[1],CLASSIC)
	if not need(classic.ok and classic.status=="complete" and classic.land.mesh is ArrayMesh and classic.water_shapes.size()==3 and classic.source.logical_path.ends_with(".4.0.0.btr"),"real Classic three segmented shapes with land"):return
	for i in 3:
		if not need(classic.water_shapes[i].shape_block==i+5 and classic.water_shapes[i].active_segment==[0,10,15][i],"exact source order and segment"):return
	var v:PackedVector3Array=classic.water_shapes[0].mesh.surface_get_arrays(0)[Mesh.ARRAY_VERTEX]
	if not need(v[0]==Vector3(0,-6070,-16384) and v[2]==Vector3(0,-6070,-20480),"same offset applied once"):return
	var ng:Dictionary=pair.call(f[2],f[3],NG)
	if not need(ng.ok and ng.land.mesh is ArrayMesh and ng.water_shapes.size()==3 and ng.source.logical_path==classic.source.logical_path and ng.source.sha256!=classic.source.sha256,"real same-key NG does not alias Classic"):return
	var normal:Dictionary=pair.call(f[6],f[7],NG)
	if not need(normal.ok and normal.land.mesh is ArrayMesh and normal.water_shapes.size()==1 and normal.water_shapes[0].active_segment==null,"real NG ordinary 117 water plus 120 land"):return
	var dry:Dictionary=pair.call(f[4],f[5],NG)
	if not need(dry.ok and dry.status=="no_water_branch" and dry.land.mesh is ArrayMesh and dry.water_shapes.is_empty(),"only explicit dry returns land-only"):return
	if not refused(pair.call(f[0],f[3],CLASSIC),"water_rejected"):return
	if not refused(pair.call(f[2],f[1],NG),"water_rejected"):return
	if not refused(pair.call(f[4],PackedByteArray(),NG),"missing_water_packet"):return
	if not refused(pair.call(f[6],f[9],NG),"source_mismatch"):return
	var other:Dictionary=JSON.parse_string(f[7].get_string_from_utf8());other.data.source.sha256="f".repeat(64)
	if not refused(pair.call(f[6],bytes(other),NG),"source_mismatch"):return
	other=JSON.parse_string(f[7].get_string_from_utf8());other.data.source.size+=1
	if not refused(pair.call(f[6],bytes(other),NG),"source_mismatch"):return
	other=JSON.parse_string(f[1].get_string_from_utf8());other.data.water.shapes[2].indices[5]=65535
	if not refused(pair.call(f[0],bytes(other),CLASSIC),"water_rejected"):return
	other=JSON.parse_string(f[6].get_string_from_utf8());other.data.indices[0]=65535
	if not refused(pair.call(bytes(other),f[7],NG),"land_rejected"):return
	if not refused(pair.call(PackedByteArray(),f[7],NG),"missing_land_packet"):return
	other=JSON.parse_string(f[7].get_string_from_utf8());other.data.status="no_water_branch";other.data.water=null
	if not refused(pair.call(f[6],bytes(other),NG),"water_binding_mismatch"):return
	other=JSON.parse_string(f[1].get_string_from_utf8());other.data.water.shapes.reverse()
	if not refused(pair.call(f[0],bytes(other),CLASSIC),"water_binding_mismatch"):return
	other=JSON.parse_string(f[7].get_string_from_utf8());other.data.water.water_root_block=199;other.data.water.ancestry[1].block_index=199
	if not refused(pair.call(f[6],bytes(other),NG),"water_binding_mismatch"):return
	var same:Dictionary=pair.call(f[8],f[9],NG)
	if not need(same.ok and same.land.mesh is ArrayMesh and same.water_shapes.size()==1,"second true NG tile works with own packet"):return
	print("SKYRIM_TILE_TEST checks=",checks)
	quit(0)
