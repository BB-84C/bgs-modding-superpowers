extends SceneTree
const API := "res://skyrim_classic_camera_mip.gd"
const Diffuse = preload("res://skyrim_classic_land_diffuse_import.gd")
const CENTER := Vector3(-255552,-32768,14900)
const SCALE := 1.0/1024.0

func _initialize()->void:
	call_deferred("_run")
func vec(a:Array)->Vector3:
	return Vector3(a[0],a[1],a[2])
func sha(data:PackedByteArray)->String:
	var h:=HashingContext.new();h.start(HashingContext.HASH_SHA256);h.update(data);return h.finish().hex_encode()
func need(ok:bool,label:String)->bool:
	if not ok:
		printerr("CLASSIC_CAMERA_MIP_FAILED ",label);quit(1)
	return ok

func _run()->void:
	var args:=OS.get_cmdline_user_args()
	if not need(args.size()==5 and DisplayServer.get_name()=="headless" and RenderingServer.get_rendering_device()==null,"real device-free test"):return
	var manifest:Dictionary=JSON.parse_string(FileAccess.get_file_as_string(args[4]));var land:Array[PackedByteArray]=[];var dds:Array[PackedByteArray]=[]
	for i in 2:
		var x:=FileAccess.get_file_as_bytes(args[i*2]);var y:=FileAccess.get_file_as_bytes(args[i*2+1]);land.append(x);dds.append(y)
		if not need(sha(x)==manifest.cases[i].packet_sha and sha(y)==manifest.cases[i].pins.dds_sha256,"two original packet/DDS source pairs"):return
	var vp:=SubViewport.new();vp.size=Vector2i(1280,720);root.add_child(vp)
	var cam:=Camera3D.new();vp.add_child(cam);cam.current=true;cam.keep_aspect=Camera3D.KEEP_HEIGHT
	cam.set_orthogonal(68,.05,200.);cam.look_at_from_position(Vector3(9.5625,55,0),Vector3(9.5625,0,0),Vector3(0,0,-1));cam.force_update_transform()
	if not need(absf(cam.unproject_position(Vector3(25.5625,0,16)).x-cam.unproject_position(Vector3(-6.4375,0,16)).x-338.8235294)<.002,"actual camera projects original reference before product dispatch"):return
	if not need(FileAccess.file_exists(API),"explicit reusable policy absent after real Camera3D projection"):return
	var policy:Script=load(API);var reports:Dictionary={};var transforms:Dictionary={}
	for item:Dictionary in manifest.poses:
		var c:Dictionary=item.camera
		if item.projection=="perspective":cam.set_perspective(c.fov,c.near,c.far)
		else:cam.set_orthogonal(c.span,c.near,c.far)
		cam.look_at_from_position(vec(c.eye),vec(c.target),vec(c.up));cam.force_update_transform();transforms[item.id]=cam.global_transform
		var r:Array=[]
		for i in 2:
			var e:Dictionary=item.tiles[i];var x:=vec(e.reference[0]);var y:=vec(e.reference[1]);var tex:=Vector2i(256,256)
			var z:Dictionary=policy.select_mip(cam,x,y,tex,8)
			if not need(z.ok and z.level==int(e.level) and absf(z.span_pixels-float(e.span))<.002 and absf(z.texels_per_pixel-float(e.footprint))<.0001 and z.basis=="reference_u_segment_screen_distance" and z.projection==item.projection and z.texture_size==tex and z.available_mips==8 and z.depths[0]>cam.near and z.depths[1]>cam.near,"real measured camera and independent stage prediction "+item.id+" "+str(z)):return
			var e0:Dictionary=manifest.cases[i];var imp:=Diffuse.import_diffuse(land[i],dds[i],e0.pins,vec(e0.offset),CENTER,SCALE,z.level)
			if not need(imp.ok and imp.source.sha256==e0.pins.btr_sha256 and imp.binding.dds_sha256==e0.pins.dds_sha256 and imp.binding.selected_mip==int(e.level) and int(imp.binding.selected_mip_offset)==int(e.offset) and sha(imp.image.get_data())==e.sha and not imp.image.has_mipmaps() and not imp.binding.gpu_uploaded,"actual policy result used by formal DDS importer "+item.id):return
			r.append({"span":z.span_pixels,"footprint":z.texels_per_pixel,"level":z.level,"source_sha":sha(imp.image.get_data()),"offset":imp.binding.selected_mip_offset})
		reports[item.id]=r
	# Compare the same real perspective reference under a camera optical roll.
	var a:Dictionary=manifest.poses[4];var e:Dictionary=a.tiles[1];var x:=vec(e.reference[0]);var y:=vec(e.reference[1]);cam.set_perspective(a.camera.fov,a.camera.near,a.camera.far);cam.global_transform=transforms[a.id];cam.force_update_transform()
	var b0:Dictionary=policy.select_mip(cam,x,y,Vector2i(256,256),8);var tr:=cam.global_transform;cam.global_transform=Transform3D(tr.basis.rotated(tr.basis.z,PI/2),tr.origin);cam.force_update_transform()
	var b1:Dictionary=policy.select_mip(cam,x,y,Vector2i(256,256),8);var flip:Dictionary=policy.select_mip(cam,y,x,Vector2i(256,256),8)
	if not need(b0.ok and b1.ok and flip.ok and b0.level==b1.level and flip.level==b1.level and absf(b0.span_pixels-b1.span_pixels)<.002 and absf(flip.span_pixels-b1.span_pixels)<.002 and absf(b1.screen_end.x-b1.screen_start.x)<.01 and absf(b1.screen_end.y-b1.screen_start.y)>100.,"roll and reverse preserve Euclidean projected length and mip (X-only fails) "+str([b0,b1,flip])):return
	var b2:Dictionary={"before_span":b0.span_pixels,"after_span":b1.span_pixels,"level":b1.level,"reverse_span":flip.span_pixels,"rolled_delta_x":absf(b1.screen_end.x-b1.screen_start.x),"rolled_delta_y":absf(b1.screen_end.y-b1.screen_start.y)}
	# Ortho: one native unit per screen pixel at this viewport. No clipped AABB.
	cam.set_orthogonal(720,.05,100.);cam.global_transform=Transform3D(Basis.IDENTITY,Vector3(0,0,10));cam.force_update_transform();var thresholds:Dictionary={}
	for t in [["above_width",128.25,8,0],["on",128.,8,1],["below_width",127.75,8,1],["magnifying",512.,8,0],["upper",.5,8,7],["available_cap",.5,3,2],["one_available",.5,1,0]]:
		var r:Dictionary=policy.select_mip(cam,Vector3(-t[1]/2,0,0),Vector3(t[1]/2,0,0),Vector2i(256,256),t[2]);
		if not need(r.ok and r.level==t[3] and absf(r.span_pixels-t[1])<.001,"actual projection at threshold or clamp "+str(t)+" "+str(r)):return
		thresholds[t[0]]=[r.span_pixels,r.level]
	var outside:Dictionary=policy.select_mip(cam,Vector3(600,0,0),Vector3(900,0,0),Vector2i(256,256),8)
	if not need(outside.ok and absf(outside.span_pixels-300)<.001 and outside.screen_end.x>1280 and outside.level==0,"no artificial coarsening by viewport clipping"):return
	thresholds.unclipped=[outside.span_pixels,outside.level]
	var detached:=Camera3D.new();var wrong_node:=Node3D.new();var invalid:Dictionary={}
	var a0:=Vector3(-64,0,0);var a1:=Vector3(64,0,0);var sz:=Vector2i(256,256)
	for q in [["null_camera",null,a0,a1,sz,8,"camera_invalid"],["non_camera",wrong_node,a0,a1,sz,8,"camera_invalid"],["detached",detached,a0,a1,sz,8,"camera_not_in_tree"],["wrong_endpoint",cam,"no point",a1,sz,8,"reference_invalid"],["nonfinite",cam,Vector3(NAN,0,0),a1,sz,8,"reference_invalid"],["same_point",cam,a0,a0,sz,8,"reference_degenerate"],["same_projection",cam,Vector3(0,0,0),Vector3(0,0,1),sz,8,"reference_degenerate"],["both_behind",cam,Vector3(-1,0,11),Vector3(1,0,11),sz,8,"near_plane"],["cross_near",cam,a0,Vector3(1,0,9.99),sz,8,"near_plane"],["bad_size",cam,a0,a1,Vector2i(0,256),8,"texture_size"],["float_mips",cam,a0,a1,sz,2.5,"mip_count"],["zero_mips",cam,a0,a1,sz,0,"mip_count"],["beyond_chain",cam,a0,a1,sz,10,"mip_count"]]:
		var z:Dictionary=policy.select_mip(q[1],q[2],q[3],q[4],q[5])
		if not need(not z.ok and z.get("level")==null and z.get("span_pixels")==null and z.error.code==q[6],"atomic rejection "+str(q[0])+" "+str(z)):return
		invalid[q[0]]=z.error.code
	detached.free();wrong_node.free()
	cam.set_frustum(2.,Vector2.ZERO,.05,100.);var ff:Dictionary=policy.select_mip(cam,a0,a1,sz,8)
	if not need(not ff.ok and ff.error.code=="projection_unsupported","unsupported camera mode stays explicit"):return
	invalid.frustum=ff.error.code
	print("CLASSIC_CAMERA_MIP_REAL ",JSON.stringify({"pid":OS.get_process_id(),"reports":reports,"roll":b2,"thresholds":thresholds,"invalid":invalid}));quit(0)
