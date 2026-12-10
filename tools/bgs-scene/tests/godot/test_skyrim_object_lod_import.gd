extends SceneTree

var checks := 0

func need(ok:bool,name:String) -> bool:
	if not ok:
		printerr("SKYRIM_OBJECT_FAILED ",name);quit(1);return false
	checks+=1;return true

func _initialize() -> void:
	if not need(DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"device free"):return
	if not need(ResourceLoader.exists("res://skyrim_object_lod_import.gd"),"missing explicit Skyrim BTO geometry importer"):return
	var mod:Script=load("res://skyrim_object_lod_import.gd");var a:=OS.get_cmdline_user_args()
	if not need(a.size()==2,"two frozen native packets required"):return
	var west:=FileAccess.get_file_as_bytes(a[0]);var east:=FileAccess.get_file_as_bytes(a[1]);var f:=func(bytes:PackedByteArray,game:String="skyrim-ng") -> Dictionary:return mod.import_objects(bytes,game,Vector3.ZERO,1.0)
	var w:Dictionary=f.call(west);var e:Dictionary=f.call(east)
	if not need(w.ok and e.ok and w.parts.size()==2 and e.parts.size()==2 and w.atlas==e.atlas,"both real BTOs and their shared authored atlas keys"):return
	if not need(w.parts[0].block_index==2 and w.parts[1].block_index==8 and e.parts[0].block_index==2 and w.parts[0].id!=e.parts[0].id,"original order and distinct same-block identity"):return
	var mm:Dictionary=JSON.parse_string(east.get_string_from_utf8());var x:Dictionary=mm.data.parts[0];var arr:Array=e.parts[0].mesh.surface_get_arrays(0);var v:PackedVector3Array=arr[Mesh.ARRAY_VERTEX];var u:PackedVector2Array=arr[Mesh.ARRAY_TEX_UV];var h:PackedInt32Array=arr[Mesh.ARRAY_INDEX];var vv:Array=x.positions[0];var uv:Array=x.uvs[0]
	if not need(v[0]==Vector3(16*vv[0]-65536,16*vv[2],-16*vv[1]-131072) and u[0]==Vector2(uv[0],uv[1]) and h==PackedInt32Array(x.indices) and e.parts[0].mesh.surface_get_material(0)==null,"original XYZ placement once, raw UV and order, no material"):return
	for defect in ["wrong_edition","wrong_schema","wrong_command","bad_index","wrong_indices_len","bad_uv","bad_uv_len","bad_matrix","bad_local_matrix","atlas_alias","atlas_key","bad_bound","late_segment","dup_shape","late_stream","bad_block_extent","unknown_key"]:
		var z:Dictionary=JSON.parse_string(west.get_string_from_utf8());var p:Dictionary=z.data.parts[1]
		match defect:
			"wrong_edition":z.data.game="skyrim-se-classic"
			"wrong_schema":z.data.schema="bgs-scene-fo4-object-lod/v1"
			"wrong_command":z.command="inspect-land"
			"bad_index":p.indices[p.indices.size()-1]=65535
			"wrong_indices_len":p.indices.pop_back()
			"bad_uv":p.uvs[p.uvs.size()-1][1]="NaN"
			"bad_uv_len":p.uvs.pop_back()
			"bad_matrix":p.source_world_matrix_row_major[15]=0
			"bad_local_matrix":p.source_local_matrix_row_major[0]=0
			"atlas_alias":p.texture_set_block=p.shader_block
			"atlas_key":z.data.atlas.texture_keys[0]="textures/terrain/other.dds"
			"bad_bound":p.bound.center_extents[3]=-1
			"late_segment":p.segments[0].triangle_count-=1
			"dup_shape":z.data.parts[1]=z.data.parts[0].duplicate(true)
			"late_stream":p.positions.pop_back()
			"bad_block_extent":z.data.blocks[-1].bytes=z.data.source.size
			"unknown_key":p["material"]=null
		var ans:Dictionary=f.call(JSON.stringify(z).to_utf8_buffer())
		if not need(not ans.ok and ans.parts.is_empty() and ans.error is Dictionary,"whole packet fails without shape: "+defect):return
	var other:Dictionary=f.call(west,"skyrim-se-classic")
	if not need(not other.ok and other.parts.is_empty(),"unsupported requested game without fabricating a Classic positive"):return
	print("SKYRIM_OBJECT_TEST checks=",checks);quit(0)
