extends RefCounted

const SignedNormalTexture = preload("res://signed_normal_texture.gd")
## Shared main-thread renderer. Callers own scheduling, output and process exit.
const Validation = preload("res://scene_package_validation.gd")
const CaptureConfig = preload("res://scene_capture_config.gd")
const DrawMap = preload("res://scene_draw_map.gd")
var _diagnostic := false
var _draw_map: RefCounted = DrawMap.new() if DrawMap.enabled() else null
const P = Basis(Vector3(1,0,0),Vector3(0,0,-1),Vector3(0,1,0))
const ROLES = ["color","normal","roughness","metalness","occlusion"]
var _v
var _tree: SceneTree
var _args: Dictionary = {}
var _scene: Dictionary = {}
var _tables: Dictionary = {}
var _scene_pin: Dictionary = {}
var _budget_report: Dictionary = {}
var _textures: Dictionary = {}
var _uploaded_mips: Dictionary = {}
var _biased_normal_textures: Dictionary = {}
var _owned_texture_rids: Array[RID] = []
# Compressed payload formats the package may carry. Payload bytes are the
# authored source slices, so the upload hands them to Godot unchanged.
const _bc_image_formats = {"DXT1":Image.FORMAT_DXT1,"DXT3":Image.FORMAT_DXT3,"DXT5":Image.FORMAT_DXT5,"RGTC_R":Image.FORMAT_RGTC_R,"RGTC_RG":Image.FORMAT_RGTC_RG,"BPTC_RGBA":Image.FORMAT_BPTC_RGBA,"BPTC_RGBFU":Image.FORMAT_BPTC_RGBFU,"RGBA8":Image.FORMAT_RGBA8}
const _bc_rd_formats = {"DXT1":"DATA_FORMAT_BC1_RGB_UNORM_BLOCK","DXT3":"DATA_FORMAT_BC2_UNORM_BLOCK","DXT5":"DATA_FORMAT_BC3_UNORM_BLOCK","RGTC_R":"DATA_FORMAT_BC4_UNORM_BLOCK","RGTC_RG":"DATA_FORMAT_BC5_UNORM_BLOCK","BPTC_RGBA":"DATA_FORMAT_BC7_UNORM_BLOCK","BPTC_RGBFU":"DATA_FORMAT_BC6H_UFLOAT_BLOCK","RGBA8":"DATA_FORMAT_R8G8B8A8_UNORM"}
var _meshes: Dictionary = {}
var _materials: Dictionary = {}
var _nodes: Dictionary = {}
var _viewport: SubViewport
var _world: Node3D
var _camera: Camera3D
var _shader: Shader
var _three_layer_shader: Shader
var _layered_materials: Dictionary = {"two_layers":0,"three_layers":0,"layer0_fallback":0}
var _three_layer_budget: Dictionary = {}
var _blend_shaders: Dictionary = {}
var _decal_shaders: Dictionary = {}
var _bc1_alpha_textures: Dictionary = {}
var _bc1_cutout_shader: Shader
var _facegen_shaders: Dictionary = {}
var _environment_shaders: Dictionary = {}
const TextureUpload = preload("res://scene_texture_upload.gd")
var _rd: RenderingDevice
var _capture_effective: Dictionary = {}
var _capture_origins: Dictionary = {}
var _capture_preflight: Dictionary = {}
var _device_limit_2d = 0
var _depth_usage_observation: Dictionary = {}
var _expected_msaa_samples = 0
var _quality_history: Array = []
var _uploads: Array = []
var _preview_fog: Dictionary = {}
var _preview_synthetic_lights: Dictionary = {}
var _room_reflections: Dictionary = {}
var _return_sources: Array = []
var _return_grid: ImageTexture3D
var _return_low := Vector3.ZERO
var _return_span := Vector3.ONE
var _normal_sources: Dictionary = {}
var _fill_light: DirectionalLight3D = null
var _lights_root: Node3D = null
var _light_entries: Array = []
var _light_limit: int = 8
var _omni_lights: Array = []
var _starfield_lamps: Array = []
const SHADOW_LIGHT_LIMIT := 4
var _native_shadow_roles: Dictionary = {}
var _shadow_casters: Dictionary = {}
var _attempted = false
var _assembled = false
var _ready = false
var _busy = false
var _initialization_exit_code = 79
var _draw_quality: Dictionary = {}
var _draw_members: Dictionary = {}
var _draw_started = 0
var _snapshot_begin_us := 0
var _draw_compact := false
var _placement_epoch := 0
# The base room projection is immutable. Each replacement owns just its new
# meshes and textures; removing one never disposes a shared original surface.
var _record_edits: Dictionary = {}
var _retired_draws := 0
var _ready_us := {}


func _notification(what: int) -> void:
	if what==NOTIFICATION_PREDELETE and is_instance_valid(_viewport):
		# SceneTree owns child nodes, not this RefCounted. Release our viewport
		# subtree on final reference release; never close the tree/process here.
		if OS.get_thread_caller_id()==OS.get_main_thread_id(): _viewport.free()
		else: _viewport.call_deferred("free")
	if what==NOTIFICATION_PREDELETE and is_instance_valid(_rd):
		for rid in _owned_texture_rids:
			if OS.get_thread_caller_id()==OS.get_main_thread_id(): _rd.free_rid(rid)
			else: _rd.call_deferred("free_rid",rid)


func initialize(tree: SceneTree, validation: RefCounted, arguments: Dictionary, effective: Dictionary, origins: Dictionary) -> bool:
	if _attempted: return _v.fail("$runtime","initialize_once","Runtime cannot be rebuilt or rebound")
	_attempted=true
	_v=validation
	if not _main_thread() or not _v.error.is_empty(): return false
	_tree=tree
	_args=arguments.duplicate(true)
	_capture_effective=effective.duplicate(true)
	_capture_origins=origins.duplicate(true)
	# Keep package/source metadata private. Only the admitted payload buffers are
	# consumed from validation; they are released after their real uploads.
	_scene=_v.scene.duplicate(true)
	_tables=_v.tables.duplicate(true)
	_scene_pin=_v.scene_pin.duplicate(true)
	_budget_report=_v.budget_report.duplicate(true)
	_initialization_exit_code=65
	_capture_preflight=CaptureConfig.preflight(_capture_effective)
	if not _capture_preflight.ok:
		_v.error=_capture_preflight.error.duplicate(true)
		return false
	for key in ["width","height","eye","target","up","span","--expected-device-name"]:
		if not _args.has(key): return _v.fail("$runtime/arguments","record_keys","Missing initial capture argument: "+key)
	for key in ["width","height","eye","up","span"]:
		if _args[key]!=_capture_effective[key]: return _v.fail("$runtime/arguments/"+key,"capture_settings","Arguments differ from admitted effective capture settings")
	if _args.target!=_capture_effective.look_at: return _v.fail("$runtime/arguments/target","capture_settings","Target differs from admitted look_at")
	_expected_msaa_samples=int(_capture_effective.msaa_samples)
	_initialization_exit_code=78
	if not _device(): return false
	_initialization_exit_code=65
	if not _device_capture_preflight(): return false
	_initialization_exit_code=79
	var upload_start := Time.get_ticks_usec()
	if not _upload(): return false
	_ready_us["texture_upload"] = Time.get_ticks_usec() - upload_start
	if not _assemble(): return false
	_assembled=true
	var placements: Dictionary = {}
	for id in _tables.instances: placements[id]=_tables.instances[id].placement_source.duplicate()
	if not apply_absolute({"eye":_args.eye,"look_at":_args.target,"up":_args.up,"span":_args.span},placements): return false
	_ready=true
	_initialization_exit_code=0
	return true


func _main_thread() -> bool:
	return OS.get_thread_caller_id()==OS.get_main_thread_id() or _v.fail("$runtime","main_thread","Rendering operations require the main thread")


func setup_receipt() -> Dictionary:
	var receipt := {"ready_us":_ready_us.duplicate(),"uploads":_uploads.duplicate(true),"resource_counts":{"meshes":_meshes.size(),"materials":_materials.size(),"textures":_textures.size()},
		"capture_preflight":_capture_preflight.duplicate(true),"quality_observed":_quality_history.duplicate(true),
		"fixed_quality":_fixed_quality(),"initialization_exit_code":_initialization_exit_code}
	if not _three_layer_budget.is_empty() or _layered_materials.two_layers > 0:
		receipt["layered_materials"] = {"surfaces":_layered_materials.duplicate(),"three_layer_budget":_three_layer_budget.duplicate()}
	if not _preview_fog.is_empty(): receipt["preview_fog"] = _preview_fog.duplicate()
	if not _room_reflections.is_empty(): receipt["room_reflections"] = _room_reflections.duplicate(true)
	if not _preview_synthetic_lights.is_empty():
		receipt["preview_synthetic_lights"] = _preview_synthetic_lights.duplicate()
	if not _starfield_lamps.is_empty():
		var adopted: Array = []
		for lamp in _starfield_lamps:
			if lamp.visible:
				adopted.append({"name": str(lamp.name), "kind": lamp.get_class(), "energy": lamp.light_energy,
					"range": lamp.spot_range if lamp is SpotLight3D else lamp.omni_range,
					"position": [lamp.position.x,lamp.position.y,lamp.position.z]})
		receipt["starfield_lights"] = {"available":_starfield_lamps.size(),"active":adopted,
			"reflections":_room_reflections.get("source","uniform studio approximation; no authored probe data"),
			"rendering_method":RenderingServer.get_current_rendering_method(),
			"configured_cluster_elements":ProjectSettings.get_setting("rendering/limits/cluster_builder/max_clustered_elements",512)}
	if not _shadow_casters.is_empty():
		receipt["authored_shadows"] = {"limit": SHADOW_LIGHT_LIMIT, "atlas_size": _viewport.positional_shadow_atlas_size,
			"active": _shadow_casters.duplicate()}
	return receipt


func camera_fov() -> Variant:
	return _camera.fov if _camera.projection == Camera3D.PROJECTION_PERSPECTIVE else null


func shadow_light_ids() -> Array:
	return _shadow_casters.keys()


func apply_absolute(camera: Dictionary, placements: Dictionary, camera_only: bool = false, fov: Variant = null) -> bool:
	if not _main_thread() or not _v.error.is_empty(): return false
	if not _assembled or _busy: return _v.fail("$runtime","state_busy","Apply requires an assembled runtime without an in-flight draw")
	# This is a full merged state, not a patch. Prepare every matrix before any
	# camera/node mutation. Caller request admission uses its own fresh validator.
	if not _v.keys(camera,["eye","look_at","up","span"],"$runtime/camera"): return false
	var checked=CaptureConfig._layer(camera,"$runtime/camera",false)
	if not checked.error.is_empty(): _v.error=checked.error.duplicate(true); return false
	var c: Dictionary = checked.values
	# Same finite/f32/nondegenerate camera arithmetic as CaptureConfig, without
	# the finite CLI's mandatory distinct changed_eye experiment.
	var up=CaptureConfig._direction(c.up)
	if up.is_empty(): return _v.fail("$runtime/camera/up","camera","Up must be nonzero in f32")
	var delta: Array = []
	for i in range(3):
		var component=c.look_at[i]-c.eye[i]
		if not CaptureConfig._finite_f32(component): return _v.fail("$runtime/camera/eye","camera","Eye-target difference exceeds f32")
		delta.append(_v.fp(component))
	var forward=CaptureConfig._direction(delta)
	if forward.is_empty(): return _v.fail("$runtime/camera/eye","camera","Eye must differ from look_at in f32")
	var cross=[forward[1]*up[2]-forward[2]*up[1],forward[2]*up[0]-forward[0]*up[2],forward[0]*up[1]-forward[1]*up[0]]
	if cross[0]==0.0 and cross[1]==0.0 and cross[2]==0.0: return _v.fail("$runtime/camera/eye","camera","Eye-target direction and up must not be parallel")
	var products: Dictionary = {}
	if not camera_only:
		if not _v.keys(placements,_tables.instances.keys(),"$runtime/placements"): return false
		for id in placements:
			if not _v.matrix(placements[id],"$runtime/placements/"+str(id)): return false
		for id in _nodes:
			var d=_nodes[id].source
			var product=_v.mul_f32(placements[d.instance_id],_tables.surfaces[d.surface_id].source_world)
			if not _v.matrix(product,"$runtime/draws/"+str(id)): return false
			products[id]=product
	if fov != null:
		if camera_fov() == null or not _v.f(fov) or float(fov) < 1.0 or float(fov) > 179.0:
			return _v.fail("$runtime/camera/fov","camera","Explicit FOV requires a perspective camera and 1..179 degrees")
		if _camera.fov != float(fov): _camera.fov = float(fov)
	_camera.position=P*_vec(c.eye)
	_camera.size=float(c.span); _camera.look_at(P*_vec(c.look_at),P*_vec(c.up)); _camera.force_update_transform()
	_place_cell_lights(_camera.position)
	if _fill_light != null:
		_fill_light.look_at(P*_vec(c.look_at),P*_vec(c.up)); _fill_light.force_update_transform()
	for id in products:
		_nodes[id].node.transform=_convert(products[id]); _nodes[id].node.force_update_transform()
		_nodes[id].applied_source_world=products[id]
	if not products.is_empty(): _placement_epoch += 1
	return true


func set_diagnostic(enabled: bool) -> void:
	if not _main_thread() or not _v.error.is_empty(): return
	if not _assembled or _busy:
		_v.fail("$runtime","state_busy","Diagnostic change requires an assembled runtime without an in-flight draw")
		return
	_diagnostic = enabled
	for id in _materials: _materials[id].set_shader_parameter("diagnostic_normals",enabled)
	for edit in _record_edits.values():
		for mat in edit.resources._materials.values(): mat.set_shader_parameter("diagnostic_normals",enabled)


func set_msaa(samples: int) -> bool:
	if not _main_thread() or not _v.error.is_empty(): return false
	if _viewport==null or _busy: return _v.fail("$runtime","state_busy","MSAA change requires a viewport without an in-flight draw")
	var value=_msaa_enum(samples)
	if value<0: return _v.fail("$quality/msaa","msaa_samples","Unknown named MSAA sample count")
	_expected_msaa_samples=samples
	_viewport.msaa_3d=value
	var observed=quality_snapshot()
	_quality_history.append({"event":"setter_getter","quality":observed})
	return quality_matches(observed)


func _frame_stamp() -> Dictionary:
	# The worker already verified every resource/member at admission. Placement
	# changes are only possible through apply_absolute(), which rejects while busy.
	return {"epoch":_placement_epoch,"viewport":_viewport.get_viewport_rid(),
		"world":_viewport.find_world_3d().scenario,"camera":_camera.global_transform,
		"projection":_camera.projection,"size":_camera.size,"fov":_camera.fov,
		"near":_camera.near,"far":_camera.far,"nodes":_nodes.size()}


func draw(callback: Callable, compact: bool = false) -> bool:
	if not _main_thread() or not _v.error.is_empty(): return false
	if not _ready or _busy or not callback.is_valid(): return _v.fail("$runtime","draw_admission","Draw requires ready, single-flight runtime and valid callback")
	_draw_quality=quality_snapshot()
	if not quality_matches(_draw_quality): return false
	var snap := Time.get_ticks_usec()
	_draw_compact=compact
	_draw_members=_frame_stamp() if compact else members()
	_snapshot_begin_us=Time.get_ticks_usec()-snap
	_busy=true
	_draw_started=Time.get_ticks_usec()
	# The one-shot bound argument retains this RefCounted until deferred readback
	# and callback complete, even if the caller drops its own runtime reference.
	if RenderingServer.frame_post_draw.connect(_capture.bind(self,callback),CONNECT_ONE_SHOT|CONNECT_DEFERRED)!=OK:
		_busy=false
		return _v.fail("$runtime","draw_signal","Cannot connect one-shot post-draw readback")
	RenderingServer.force_draw(false,0.0)
	return true


func _capture(_keep_alive: RefCounted, callback: Callable) -> void:
	var result=_readback()
	if _draw_map != null and not _diagnostic and result.get("ok",false) and not _draw_map.capture(_viewport):
		_v.fail("$frame", "draw_map", "Could not save the comparison draw map")
		result=_draw_failure()
	_busy=false
	callback.call(result)


func _readback() -> Dictionary:
	if not _main_thread() or not _v.error.is_empty(): return _draw_failure()
	var image = _viewport.get_texture().get_image()
	if image==null or image.is_empty() or image.get_size()!=Vector2i(_args.width,_args.height):
		_v.fail("$frame","capture","Empty/wrong real viewport image"); return _draw_failure()
	var quality_after=quality_snapshot()
	if not quality_matches(quality_after): return _draw_failure()
	if quality_after!=_draw_quality:
		_v.fail("$quality","quality_readback","Quality changed during draw/readback"); return _draw_failure()
	var snapshot_started := Time.get_ticks_usec()
	var members_after=_frame_stamp() if _draw_compact else members()
	var snapshot_end_us := Time.get_ticks_usec()-snapshot_started
	# These dictionaries come from the same in-process typed readback, not wire
	# JSON. Deep equality keeps the same invariant without serializing the scene.
	if members_after != _draw_members:
		_v.fail("$frame","members_changed","Viewport/camera/node/resource state changed during draw/readback"); return _draw_failure()
	var original=image.get_format(); image.convert(Image.FORMAT_RGBA8); var data=image.get_data()
	if data.size()!=int(_args.width)*int(_args.height)*4:
		_v.fail("$frame","raw_bytes","Actual RGBA8 image length differs"); return _draw_failure()
	var rid := _viewport.get_viewport_rid()
	var timing := {"viewport_cpu_ms": RenderingServer.viewport_get_measured_render_time_cpu(rid),
		"viewport_gpu_ms": RenderingServer.viewport_get_measured_render_time_gpu(rid),
		"engine_fps": Performance.get_monitor(Performance.TIME_FPS),
		"engine_draw_calls": Performance.get_monitor(Performance.RENDER_TOTAL_DRAW_CALLS_IN_FRAME),
		"viewport_visible_draw_calls": _viewport.get_render_info(Viewport.RENDER_INFO_TYPE_VISIBLE, Viewport.RENDER_INFO_DRAW_CALLS_IN_FRAME),
		"viewport_shadow_draw_calls": _viewport.get_render_info(Viewport.RENDER_INFO_TYPE_SHADOW, Viewport.RENDER_INFO_DRAW_CALLS_IN_FRAME),
		"video_memory_bytes": Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED),
		"capture_mode":"manual_draw", "shadow_lights":_shadow_casters.size(), "shadow_light_ids":_shadow_casters.keys(),
		"snapshot_begin_us":_snapshot_begin_us, "snapshot_end_us":snapshot_end_us,
		"draw_state_check":"frame_stamp" if _draw_compact else "full_members"}
	return {"ok":true,"image":image,"raw":data,"original_format":original,"quality_before":_draw_quality.duplicate(true),
		"quality_after":quality_after,"members":members_after,"compact_snapshot_verified":_draw_compact,
		"draw_to_capture_us":Time.get_ticks_usec()-_draw_started,
		"render_performance":timing}


func _draw_failure() -> Dictionary:
	return {"ok":false,"error":_v.error.duplicate(true)}


func _members_hash(value: Dictionary) -> String:
	return _v.sha(JSON.stringify(value,"",true,true).to_utf8_buffer())


func device_facts() -> Dictionary:
	return {"driver":RenderingServer.get_current_rendering_driver_name(),"method":RenderingServer.get_current_rendering_method(),
		"adapter_type":RenderingServer.get_video_adapter_type(),"name":RenderingServer.get_video_adapter_name(),
		"vendor":RenderingServer.get_video_adapter_vendor(),"api_version":RenderingServer.get_video_adapter_api_version(),
		"render_loop_enabled":RenderingServer.call("is_render_loop_enabled"),
		"fallbacks":{"d3d12":ProjectSettings.get_setting("rendering/rendering_device/fallback_to_d3d12",null),
			"vulkan":ProjectSettings.get_setting("rendering/rendering_device/fallback_to_vulkan",null),
			"opengl3":ProjectSettings.get_setting("rendering/rendering_device/fallback_to_opengl3",null)}}


func _device() -> bool:
	var version = Engine.get_version_info()
	if version.major!=4 or version.minor!=7 or version.patch!=2 or version.status!="stable" or OS.has_feature("mono"): return _v.fail("$device","version","Requires qualified standard Godot 4.7.2 stable")
	for name in ["get_current_rendering_driver_name","get_current_rendering_method","get_video_adapter_type","get_video_adapter_name","get_video_adapter_vendor","get_video_adapter_api_version","is_render_loop_enabled","texture_get_rd_texture"]:
		if not RenderingServer.has_method(name): return _v.fail("$device","api","Required actual API unavailable: "+name)
	var facts = device_facts()
	print("BGS_SCENE_DEVICE ",JSON.stringify(facts))
	if not _capture_effective.device_kind in ["hardware","software-regression"]: return _v.fail("$device","device_kind","Unknown resolved device kind; no implicit CPU policy")
	var expected_type=RenderingDevice.DEVICE_TYPE_DISCRETE_GPU if _capture_effective.device_kind=="hardware" else RenderingDevice.DEVICE_TYPE_CPU
	# Both RD backends are admitted here; the parent pins and checks the exact
	# requested method against ready.json, so renderer fallback cannot pass.
	if facts.driver!="d3d12" or not facts.method in ["mobile", "forward_plus"] or facts.adapter_type!=expected_type or facts.name!=_args["--expected-device-name"] or typeof(facts.render_loop_enabled)!=TYPE_BOOL or facts.render_loop_enabled:
		return _v.fail("$device","device","Actual D3D12/kind/exact-name/loop-disabled device differs; no hardware/software/backend fallback")
	for key in ["d3d12","vulkan","opengl3"]:
		var value = facts.fallbacks[key]
		if typeof(value)!=TYPE_BOOL or value: return _v.fail("$device","fallback","Fallback not explicitly disabled")
	_rd = RenderingServer.get_rendering_device()
	return _rd!=null or _v.fail("$device","device","No actual RenderingDevice")


func _device_capture_preflight() -> bool:
	# Qualified Godot RenderingDevice API; never substitute a guessed capability.
	if not _rd.has_method("limit_get") or not _rd.has_method("texture_is_format_supported_for_usage"):
		return _v.fail("$capture_preflight/device","capture_api","RenderingDevice limit_get/texture format usage API unavailable")
	var maximum=_rd.limit_get(RenderingDevice.LIMIT_MAX_TEXTURE_SIZE_2D)
	if typeof(maximum)!=TYPE_INT or maximum<=0 or maximum>Validation.MAX_U: return _v.fail("$capture_preflight/device","device_limit",JSON.stringify({"api":"limit_get(LIMIT_MAX_TEXTURE_SIZE_2D)","observed":maximum,"reason":"invalid/unavailable"}))
	_device_limit_2d=maximum
	if _args.width>maximum or _args.height>maximum: return _v.fail("$capture_preflight/device","device_limit","Requested native viewport exceeds actual 2D texture limit")
	if _args.width>2147483647 or _args.height>2147483647: return _v.fail("$capture_preflight/device","viewport_integer_domain","Requested native viewport cannot be represented by Vector2i")
	var usage=RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT | RenderingDevice.TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	var supported=_rd.texture_is_format_supported_for_usage(RenderingDevice.DATA_FORMAT_D24_UNORM_S8_UINT,usage)
	if typeof(supported)!=TYPE_BOOL: return _v.fail("$capture_preflight/depth","format_usage","D24 usage query did not return actual bool")
	_depth_usage_observation={"format":"D24_UNORM_S8_UINT","format_enum":RenderingDevice.DATA_FORMAT_D24_UNORM_S8_UINT,
		"usage_names":["sampling","depth_stencil_attachment","can_copy_from"],"usage_bits":usage,"supported":supported,
		"authority":"actual RenderingDevice texture_is_format_supported_for_usage",
		"native_attachment_format_observed":null,"native_attachment_samples_observed":null}
	if _expected_msaa_samples>0 and supported: return _v.fail("$capture_preflight/depth","msaa_format_profile","D24 usage is supported; approved Mobile D32S8 MSAA derivation profile does not apply")
	_capture_preflight["device_texture_limit_2d"]={"api":"RenderingDevice.limit_get(LIMIT_MAX_TEXTURE_SIZE_2D)","value":maximum,"authority":"observed"}
	var package_estimate=_budget_report.working_set_estimate_bytes.consumer_observed
	if not _v.uint(package_estimate,0,Validation.MAX_U,"$capture_preflight/package_estimate"): return false
	var combined=_v.add(int(package_estimate),int(_capture_preflight.capture_estimated_bytes),"$capture_preflight/combined_estimate")
	if combined<0: return false
	_capture_preflight["package_cpu_estimated_bytes"]=int(package_estimate)
	_capture_preflight["combined_estimated_bytes"]=combined
	_capture_preflight["combined_scope"]="sum of conservative stage estimates, not simultaneous resident bytes/VRAM and NOT an additional capture-limit gate"
	_capture_preflight["native_attachment_samples_observed"]=null
	_capture_preflight["parent_adoption_authority"]="parent actual format-capability probe + pinned source merge/clamp profile; not the frontend getter"
	return true


func _fixed_quality() -> Dictionary:
	return CaptureConfig.FIXED_QUALITY.duplicate(true)


func _msaa_enum(samples: int) -> int:
	if samples==0: return Viewport.MSAA_DISABLED
	if samples==2: return Viewport.MSAA_2X
	if samples==4: return Viewport.MSAA_4X
	if samples==8: return Viewport.MSAA_8X
	return -1


func _msaa_name(value: int) -> String:
	if value==Viewport.MSAA_DISABLED: return "MSAA_DISABLED"
	if value==Viewport.MSAA_2X: return "MSAA_2X"
	if value==Viewport.MSAA_4X: return "MSAA_4X"
	if value==Viewport.MSAA_8X: return "MSAA_8X"
	return "unknown"


func quality_snapshot() -> Dictionary:
	return {"requested_msaa_samples":_expected_msaa_samples,"requested_msaa_name":_msaa_name(_msaa_enum(_expected_msaa_samples)),
		"msaa_3d_enum":_viewport.msaa_3d,"msaa_3d_name":_msaa_name(_viewport.msaa_3d),
		"viewport_size":[_viewport.size.x,_viewport.size.y],"viewport_rid":str(_viewport.get_viewport_rid()),"viewport_instance_id":_viewport.get_instance_id(),
		"scaling_3d_scale":_viewport.scaling_3d_scale,"scaling_3d_mode_enum":_viewport.scaling_3d_mode,
		"screen_space_aa_enum":_viewport.screen_space_aa,"use_taa":_viewport.use_taa,"use_hdr_2d":_viewport.use_hdr_2d,
		"d24_usage_query":_depth_usage_observation.duplicate(true),"native_attachment_samples_observed":null,"effective_samples_derived":null,
		"scope":"frontend properties/usage query observed; native sample adoption belongs to parent source+capability derivation"}


func quality_matches(snapshot: Dictionary) -> bool:
	if snapshot.viewport_size[0]!=_args.width or snapshot.viewport_size[1]!=_args.height or snapshot.msaa_3d_enum!=_msaa_enum(_expected_msaa_samples) or snapshot.scaling_3d_scale!=1.0 or snapshot.scaling_3d_mode_enum!=Viewport.SCALING_3D_MODE_BILINEAR or snapshot.screen_space_aa_enum!=Viewport.SCREEN_SPACE_AA_DISABLED or snapshot.use_taa or snapshot.use_hdr_2d:
		return _v.fail("$quality","quality_readback",JSON.stringify({"expected_size":[_args.width,_args.height],"expected_msaa_name":_msaa_name(_msaa_enum(_expected_msaa_samples)),"fixed_quality":_fixed_quality(),"observed":snapshot,"reason":"no downgrade/repair"}))
	return true


## Upload-side marking only: BC1 punch-through needs a CPU decode to RGBA8 before
## it reaches the GPU. Every other authored-alpha format (BC3 and above) samples
## its alpha from the authored payload unchanged.
func _bc1_alpha_source(material: Dictionary) -> String:
	var texture_id := TextureUpload.alpha_test_texture(material,_tables.textures)
	if texture_id.is_empty() or _tables.textures[texture_id].image_format != "DXT1":
		return ""
	return texture_id


## Surface whose authored alpha test the runtime must trim, independent of codec.
func _cutout_source(surface: Dictionary) -> String:
	return TextureUpload.cutout_texture(surface.material,String(surface.get("logical_material","")),_tables.textures)


func _upload() -> bool:
	for surface in _scene.surfaces:
		var alpha := _bc1_alpha_source(surface.material)
		if not alpha.is_empty(): _bc1_alpha_textures[alpha] = true
	if not _rd.has_method("texture_get_data"): return _v.fail("$device","texture_readback_api","RenderingDevice.texture_get_data unavailable; no upload-data fallback")
	# A cube is six logical texture IDs but only one sampled GPU resource.
	for surface in _scene.surfaces:
		if not surface.material.has("tes5_environment"): continue
		var faces: Array = surface.material.tes5_environment.faces
		if not _textures.has(faces[0]) and not _upload_environment(faces): return false
	var verified := {}
	for t in _scene.textures:
		if _textures.has(t.texture_id): continue
		if _bc_image_formats.has(t.image_format):
			# Each physical page has passed the file and complete mip checks.
			# Reuse a GPU readback only for the identical sampler contract in
			# this one scene/device. Keep every logical texture ID and receipt.
			var key := JSON.stringify([_tables.files[t.file_id].sha256,t.source_format,t.image_format,
				t.width,t.height,t.mip_count,t.qualifier,t.srgb_tagged,_bc1_alpha_textures.has(t.texture_id)])
			if verified.has(key):
				var info: Dictionary = verified[key].duplicate()
				var original: String = info.texture_id
				_textures[t.texture_id] = _textures[original]
				_uploaded_mips[t.texture_id] = _uploaded_mips[original]
				if _biased_normal_textures.has(original): _biased_normal_textures[t.texture_id] = true
				info.texture_id=t.texture_id; info.file_id=t.file_id; info["shared_upload"]=original
				_uploads.append(info)
			else:
				if not _upload_texture_bc(t,_v.buffers[t.file_id]): return false
				verified[key]=_uploads[-1]
			_v.buffers.erase(t.file_id)
			continue
		var image_format = {"RF":Image.FORMAT_RF,"RGF":Image.FORMAT_RGF,"RGBAF":Image.FORMAT_RGBAF}[t.image_format]
		var rd_format = {"RF":RenderingDevice.DATA_FORMAT_R32_SFLOAT,"RGF":RenderingDevice.DATA_FORMAT_R32G32_SFLOAT,"RGBAF":RenderingDevice.DATA_FORMAT_R32G32B32A32_SFLOAT}[t.image_format]
		if not _rd.texture_is_format_supported_for_usage(rd_format,RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT): return _v.fail(t.texture_id,"unsupported_float_format",t.image_format)
		var data: PackedByteArray = _v.buffers[t.file_id]
		var image = Image.create_from_data(int(t.width),int(t.height),int(t.mip_count)>1,image_format,data)
		if image==null or image.is_empty() or image.get_format()!=image_format or image.get_mipmap_count()+1!=int(t.mip_count) or image.get_data()!=data: return _v.fail(t.texture_id,"image_upload","Actual Image bytes/format/mips differ")
		var texture = ImageTexture.create_from_image(image)
		if texture==null or not texture.get_rid().is_valid(): return _v.fail(t.texture_id,"image_upload","ImageTexture creation failed")
		var rid = RenderingServer.texture_get_rd_texture(texture.get_rid())
		if not rid.is_valid() or not _rd.texture_is_valid(rid): return _v.fail(t.texture_id,"image_upload","No actual RD texture")
		var actual = _rd.texture_get_format(rid)
		if actual.format!=rd_format or actual.width!=int(t.width) or actual.height!=int(t.height) or actual.mipmaps!=int(t.mip_count): return _v.fail(t.texture_id,"image_upload","RD format/dimensions/mips differ; no conversion fallback")
		var uploaded_bytes = _rd.call("texture_get_data",rid,0)
		if not uploaded_bytes is PackedByteArray or uploaded_bytes!=data: return _v.fail(t.texture_id,"texture_data_readback","Actual RD layer0/all-mip bytes differ or readback unsupported")
		_textures[t.texture_id] = texture
		_uploads.append({"texture_id":t.texture_id,"file_id":t.file_id,"qualifier":t.qualifier,"image_format_enum":image_format,
		"declared_mips":int(t.mip_count),"rd_format_enum":actual.format,"mips":actual.mipmaps,"bytes":data.size(),"rd_readback_sha256":_v.sha(uploaded_bytes)})
		_v.buffers.erase(t.file_id)
	return true


# DXT5 faces arrive in DDS order +X,-X,+Y,-Y,+Z,-Z, also the order
# expected by Godot. Verify the actual six-layer resource we bind, not six
# independent 2D proxies. A truncated authored chain uses its level zero.
func _upload_environment(faces: Array) -> bool:
	var page: Dictionary = _tables.textures[faces[0]]
	var side := int(page.width)
	var declared := int(page.mip_count)
	var levels := declared if (side >> (declared-1)) == 1 else 1
	var images: Array[Image] = []
	for id in faces:
		var t: Dictionary = _tables.textures[id]
		var bytes: PackedByteArray = _v.buffers[t.file_id]
		if levels < declared: bytes = bytes.slice(0, int(t.mips[0].bytes))
		var image := Image.create_from_data(side,side,levels>1,Image.FORMAT_DXT5,bytes)
		if image == null or image.is_empty() or image.get_data()!=bytes:
			return _v.fail(id,"cube_image","Environment face does not match the DXT5 slice")
		images.append(image)
	var cube := Cubemap.new()
	if cube.create_from_images(images)!=OK: return _v.fail(faces[0],"cube_image","Cubemap upload failed")
	var rid := RenderingServer.texture_get_rd_texture(cube.get_rid())
	if not rid.is_valid() or not _rd.texture_is_valid(rid): return _v.fail(faces[0],"cube_image","Missing cubemap RD texture")
	var fmt := _rd.texture_get_format(rid)
	if fmt.array_layers!=6 or fmt.width!=side or fmt.height!=side or fmt.mipmaps!=levels or fmt.format!=RenderingDevice.DATA_FORMAT_BC3_UNORM_BLOCK:
		return _v.fail(faces[0],"cube_format","Unexpected cubemap RD dimensions, layers or format")
	for i in 6:
		var id: String = faces[i]
		var t: Dictionary = _tables.textures[id]
		var raw: PackedByteArray = _rd.texture_get_data(rid,i)
		if raw!=images[i].get_data(): return _v.fail(id,"texture_data_readback","Cube face readback mismatch")
		_textures[id] = cube
		_uploaded_mips[id] = levels
		_uploads.append({"texture_id":id,"file_id":t.file_id,"qualifier":t.qualifier,"cube_face":i,
			"image_format_enum":Image.FORMAT_DXT5,"rd_format_enum":fmt.format,"source_format":t.source_format,
			"mips":levels,"declared_mips":declared,"bytes":raw.size(),"rd_readback_sha256":_v.sha(raw),
			"mip_source":"bc-source-chain" if levels==declared else "level0-only-truncated-source"})
		_v.buffers.erase(t.file_id)
	return true


## Compressed-source texture upload: the payload is the authored mip chain, so the
## bytes reach the GPU unmodified and no texel is reconstructed on the CPU. Godot
## only accepts a full chain for `mipmaps=true`, so a truncated authored chain is
## uploaded as level 0 alone and the receipt records which case happened.
func _upload_texture_bc(t: Dictionary, data: PackedByteArray) -> bool:
	var image_format = _bc_image_formats[t.image_format]
	var signed_bc5: bool = t.source_format == "BC5_SNORM" and t.image_format == "RGTC_RG"
	var use_alpha: bool = t.image_format == "DXT1" and _bc1_alpha_textures.has(t.texture_id)
	var rd_name = "DATA_FORMAT_R8G8B8A8_UNORM" if use_alpha else ("DATA_FORMAT_BC5_SNORM_BLOCK" if signed_bc5 else _bc_rd_formats[t.image_format])
	if not ClassDB.class_has_integer_constant("RenderingDevice",rd_name): return _v.fail(t.texture_id,"unsupported_compressed_format",rd_name)
	var rd_format = ClassDB.class_get_integer_constant("RenderingDevice",rd_name)
	if not _rd.texture_is_format_supported_for_usage(rd_format,RenderingDevice.TEXTURE_USAGE_SAMPLING_BIT): return _v.fail(t.texture_id,"unsupported_compressed_format",t.image_format)
	var w = int(t.width); var h = int(t.height)
	var maximum = 1; var side = maxi(w,h)
	while side > 1:
		side = maxi(1,side >> 1); maximum += 1
	var mips: Array = t.mips
	var declared_mips = int(t.mip_count)
	if declared_mips > maximum:
		return _v.fail(t.texture_id,"mip_chain","Declared mip count exceeds the full chain for these dimensions")
	if mips.size() != mini(declared_mips, mips.size()):
		return _v.fail(t.texture_id,"mip_chain","Declared mip count exceeds the authored chain")
	var full_chain = declared_mips == maximum
	var upload = data
	var levels = mips.size()
	var mip_source = "bc-source-chain"
	if not full_chain:
		upload = data.slice(0,int(mips[0].bytes))
		levels = 1
		mip_source = "level0-only-truncated-source"
	var texture: Texture2D
	var rid: RID
	if signed_bc5:
		# Retain the exact source RD audit separately from the portable sampled view.
		rid = SignedNormalTexture.create(_rd,w,h,levels,upload)
		if rid.is_valid():
			_owned_texture_rids.append(rid)
			var preview := SignedNormalTexture.preview_image(w,h,upload,levels)
			if preview == null: return _v.fail(t.texture_id,"preview_normal_decode","signed BC5 preview view could not be decoded")
			texture = ImageTexture.create_from_image(preview)
			_biased_normal_textures[t.texture_id] = true
	else:
		var image := Image.create_from_data(w,h,levels>1,image_format,upload)
		if image==null or image.is_empty() or image.get_format()!=image_format or image.get_width()!=w or image.get_height()!=h or image.get_data()!=upload:
			return _v.fail(t.texture_id,"image_upload","Actual compressed Image bytes/format/dimensions differ")
		if use_alpha:
			image = TextureUpload.prepare(image,true)
			if image == null or image.get_mipmap_count()+1 != levels:
				return _v.fail(t.texture_id,"image_upload","BC1 alpha decode failed or changed mip count")
			image_format = Image.FORMAT_RGBA8
			upload = image.get_data()
			mip_source = "bc1-alpha-rgba8:" + mip_source
		texture = ImageTexture.create_from_image(image)
		if texture==null or not texture.get_rid().is_valid(): return _v.fail(t.texture_id,"image_upload","ImageTexture creation failed")
		rid = RenderingServer.texture_get_rd_texture(texture.get_rid())
	if not rid.is_valid() or not _rd.texture_is_valid(rid): return _v.fail(t.texture_id,"image_upload","No actual RD texture")
	var actual = _rd.texture_get_format(rid)
	if actual.format!=rd_format or actual.width!=w or actual.height!=h or int(actual.mipmaps)!=levels: return _v.fail(t.texture_id,"image_upload","RD format/dimensions/mips differ; no conversion fallback (expect format=%d mips=%s got format=%d width=%d height=%d mips=%s)" % [rd_format,str(levels>1),actual.format,actual.width,actual.height,str(actual.mipmaps)])
	var uploaded_bytes = _rd.call("texture_get_data",rid,0)
	if not uploaded_bytes is PackedByteArray: return _v.fail(t.texture_id,"texture_data_readback","RD readback of a compressed texture is unsupported")
	if uploaded_bytes!=upload: return _v.fail(t.texture_id,"texture_data_readback","RD compressed bytes differ from the authored source slice")
	_textures[t.texture_id] = texture
	_uploaded_mips[t.texture_id] = levels
	_uploads.append({"texture_id":t.texture_id,"file_id":t.file_id,"qualifier":t.qualifier,"image_format_enum":image_format,
		"rd_format_enum":actual.format,"mips":levels,"bytes":upload.size(),"source_format":t.source_format,
		"mip_source":mip_source,"rd_readback_sha256":_v.sha(uploaded_bytes),
		"preview_sampling":"biased-rgba8" if signed_bc5 else "source-rd"})
	if int(_uploads[-1].mips) != (declared_mips if full_chain else 1):
		return _v.fail(t.texture_id,"mip_chain","Uploaded mip levels disagree with the declared chain")
	return true


func _mesh(s: Dictionary) -> ArrayMesh:
	var g = s.geometry
	var vertices: PackedByteArray = _v.buffers[g.vertices.file_id]
	# A native dialect without a frame stream gets flat geometric normals (de-indexed below).
	var frames: PackedByteArray = _v.buffers[g.frames.file_id] if int(g.frames.count)>0 else PackedByteArray()
	var positions = PackedVector3Array(); var normals = PackedVector3Array(); var tangents = PackedFloat32Array()
	var uv1 = PackedVector2Array(); var uv2 = PackedVector2Array(); var colors = PackedColorArray(); var indices = PackedInt32Array()
	for i in range(int(s.vertex_count)):
		positions.append(P*_float3(vertices,i*20))
		if not frames.is_empty():
			normals.append(P*_float3(frames,i*28))
			var t = P*_float3(frames,i*28+12)
			tangents.append_array(PackedFloat32Array([t.x,t.y,t.z,frames.decode_float(i*28+24)]))
		uv1.append(Vector2(vertices.decode_float(i*20+12),vertices.decode_float(i*20+16)))
		if g.uv2.file_id!=null:
			var data: PackedByteArray = _v.buffers[g.uv2.file_id]
			uv2.append(Vector2(data.decode_float(i*8),data.decode_float(i*8+4)))
		if g.rgba8.file_id!=null:
			var data: PackedByteArray = _v.buffers[g.rgba8.file_id]
			colors.append(Color(data[i*4]/255.0,data[i*4+1]/255.0,data[i*4+2]/255.0,data[i*4+3]/255.0))
	var data: PackedByteArray = _v.buffers[g.indices.file_id]
	for i in range(int(s.index_count)): indices.append(data.decode_u32(i*4))
	# Starfield package triangles are counterclockwise as seen from their
	# authored normal. P is a proper rotation: the index order must change
	# for Godot's clockwise front face. Keep the authored tangent frame.
	if bool(_args.get("starfield_resident_winding",false)) and not frames.is_empty():
		for tri in range(0,indices.size(),3):
			var tail: int = indices[tri+1]
			indices[tri+1] = indices[tri+2]
			indices[tri+2] = tail
	var arrays: Array = []; arrays.resize(Mesh.ARRAY_MAX)
	var flat: bool = frames.is_empty()
	if flat:
		var fp_positions = PackedVector3Array(); var fp_normals = PackedVector3Array(); var fp_tangents = PackedFloat32Array()
		var fp_uv1 = PackedVector2Array(); var fp_uv2 = PackedVector2Array(); var fp_colors = PackedColorArray()
		for tri in range(0,indices.size(),3):
			var i0: int = indices[tri]; var i1: int = indices[tri+1]; var i2: int = indices[tri+2]
			var a: Vector3 = positions[i0]
			var face: Vector3 = (positions[i1]-a).cross(positions[i2]-a)
			var normal: Vector3 = face.normalized() if face.length_squared()>0.0 else Vector3.UP
			var edge: Vector3 = positions[i1]-a
			var tangent_raw: Vector3 = edge - normal*normal.dot(edge)
			var tangent: Vector3 = tangent_raw.normalized() if tangent_raw.length_squared()>0.0 else (Vector3.RIGHT if absf(normal.x)<0.9 else Vector3.UP).cross(normal).normalized()
			for index in [i0,i1,i2]:
				fp_positions.append(positions[index]); fp_normals.append(normal)
				fp_tangents.append_array(PackedFloat32Array([tangent.x,tangent.y,tangent.z,1.0]))
				fp_uv1.append(uv1[index])
				if not uv2.is_empty(): fp_uv2.append(uv2[index])
				if not colors.is_empty(): fp_colors.append(colors[index])
		arrays[Mesh.ARRAY_VERTEX]=fp_positions; arrays[Mesh.ARRAY_NORMAL]=fp_normals; arrays[Mesh.ARRAY_TANGENT]=fp_tangents
		arrays[Mesh.ARRAY_TEX_UV]=fp_uv1
		if not fp_uv2.is_empty(): arrays[Mesh.ARRAY_TEX_UV2]=fp_uv2
		if not fp_colors.is_empty(): arrays[Mesh.ARRAY_COLOR]=fp_colors
	else:
		arrays[Mesh.ARRAY_VERTEX]=positions; arrays[Mesh.ARRAY_NORMAL]=normals; arrays[Mesh.ARRAY_TANGENT]=tangents
		arrays[Mesh.ARRAY_TEX_UV]=uv1; arrays[Mesh.ARRAY_INDEX]=indices
		if not uv2.is_empty(): arrays[Mesh.ARRAY_TEX_UV2]=uv2
		if not colors.is_empty(): arrays[Mesh.ARRAY_COLOR]=colors
	var mesh = ArrayMesh.new(); mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
	if flat:
		_normal_sources[s.surface_id] = "flat"
	else:
		_normal_sources[s.surface_id] = "tangent"
	if mesh.get_surface_count()!=1: _v.fail(s.surface_id,"mesh_upload","ArrayMesh differs"); return null
	if flat:
		if mesh.surface_get_array_len(0)!=int(s.index_count) or mesh.surface_get_array_index_len(0)!=0: _v.fail(s.surface_id,"mesh_upload","ArrayMesh differs"); return null
	elif mesh.surface_get_array_len(0)!=int(s.vertex_count) or mesh.surface_get_array_index_len(0)!=int(s.index_count): _v.fail(s.surface_id,"mesh_upload","ArrayMesh differs"); return null
	return mesh


func normal_source() -> Dictionary:
	var kinds: Array = []
	for id in _normal_sources:
		if not _normal_sources[id] in kinds: kinds.append(_normal_sources[id])
	var kind := "mixed"
	if kinds.size()==1: kind = str(kinds[0])
	return {"kind":kind,"surfaces":_normal_sources.duplicate(true)}


func _uv_parameters(uv: Dictionary, legacy: bool) -> Dictionary:
	var wrap_u = uv.wrap_u if legacy else int(uv.address)==0
	var wrap_v = uv.wrap_v if legacy else int(uv.address)==0
	return {"transform":Vector4(uv.scale[0],uv.scale[1],uv.offset[0],uv.offset[1]),"mode":Vector4(int(uv.coordinates),1 if wrap_u else 0,1 if wrap_v else 0,0)}


func _bind_mask(mat: ShaderMaterial, mask: Dictionary, name: String) -> void:
	mat.set_shader_parameter(name+"_is_texture",mask.kind=="texture")
	if mask.kind=="texture":
		mat.set_shader_parameter(name+"_tex",_textures[mask.texture_id])
		mat.set_shader_parameter(name+"_mips",int(_uploaded_mips.get(mask.texture_id,_tables.textures[mask.texture_id].mip_count)))


func _bind_blender(mat: ShaderMaterial, b: Dictionary, stage: int) -> void:
	var prefix := "" if stage==0 else "stage2_"
	var channels := 0
	var order := ["color","roughness","metalness","occlusion","normal"]
	for i in range(5):
		if b.channels[order[i]]: channels |= 1 << i
	for key in ["vertex_channel","normal_mode"]: mat.set_shader_parameter(prefix+key,int(b[key]))
	for key in ["use_vertex_mask","use_detail_mask"]: mat.set_shader_parameter(prefix+key,b[key])
	mat.set_shader_parameter(prefix+"channel_bits",channels)
	var name := "blend_position_contrast_intensity" if stage==0 else "blend2_position_contrast_intensity"
	mat.set_shader_parameter(name,Vector3(b.position,b.effective_contrast_uniform,b.mask_intensity))


# Switches are scoped to the native room renderer. An empty override means
# normal operation. No source-page conversion for float fixtures or exteriors.
static func room_colour_enabled(scene: Dictionary, args: Dictionary, legacy: String) -> bool:
	var game: String = scene.get("game", "")
	if legacy == "all" or legacy.split(",").has(game): return false
	if game == "starfield": return args.get("starfield_resident_winding", false)
	var lighting = scene.get("cell_lighting")
	return lighting is Dictionary and lighting.get("cell",{}).get("interior",false)


static func room_normals_enabled(scene: Dictionary, legacy: String) -> bool:
	# TES5 and FO4 draw native room geometry with culling disabled even for
	# one-sided source panels. Starfield uses its own corrected winding.
	return scene.get("game") != "starfield" and room_colour_enabled(scene, {}, legacy)


static func colour_page_is_srgb(game: String, page: Dictionary) -> bool:
	if page.get("qualifier",{}).get("value") != "color": return false
	if not page.get("source_format") in ["BC1","BC2","BC3","BC7","RGBA8"]: return false
	# Legacy TES5/FO4 colour DDS files very often have no DXGI sRGB tag.
	return game != "starfield" or page.get("srgb_tagged",false)


static func decal_policy(game: String, raster: Dictionary) -> Dictionary:
	# TES5 keeps the source's CCW winding. Starfield resident geometry already
	# swaps indices in _mesh. Retain one-sidedness in either convention.
	var tes := game in ["skyrim-se-classic", "skyrim-ng"]
	var culling := "cull_front" if tes else "cull_back"
	# Native dynamic sheets can span uneven ground; retain a finite 16 BU
	# projection limit. Thin CDB trim must not bleed onto more distant objects.
	var units := 1.0 if game == "starfield" else 70.0
	return {"culling":"cull_disabled" if raster.two_sided else culling,
		"units":units,"reach":16.0 if tes else 0.018 * units}


func _decal_shader(raster: Dictionary) -> Shader:
	# A colour decal uses source-over. A normal-only decal must not contribute
	# its placeholder white albedo. Modulate the receiver instead of replacing it.
	var normal: bool = raster.decal == "normal"
	var key := Vector2i(int(normal), int(raster.two_sided))
	if not _decal_shaders.has(key):
		var mode := "render_mode depth_draw_never, shadows_disabled, "
		mode += decal_policy(_scene.game, raster).culling + ", "
		mode += "blend_mul, unshaded, fog_disabled;" if normal else "blend_mix;"
		var defines := "shader_type spatial;\n#define BGS_ALPHA_BLEND\n#define BGS_DECAL"
		if normal: defines += "\n#define BGS_NORMAL_DECAL"
		var shader := Shader.new()
		var code := _shader.code.replace("render_mode cull_back, depth_draw_opaque;", mode).replace("render_mode cull_disabled, depth_draw_opaque;", mode)
		shader.code = code.replace("shader_type spatial;", defines)
		_decal_shaders[key] = shader
	return _decal_shaders[key]


func _material(s: Dictionary) -> ShaderMaterial:
	var src = s.material
	var two = src.kind=="fixed-opaque-two-layer-v1"
	var three = src.kind=="fixed-opaque-n-layer-v1"
	var use_three: bool = three and _three_layer_shader != null
	var use_blend: bool = two or use_three
	if two: _layered_materials.two_layers += 1
	if use_three: _layered_materials.three_layers += 1
	elif three: _layered_materials.layer0_fallback += 1
	var mat = ShaderMaterial.new(); mat.shader = _three_layer_shader if use_three else _shader
	if src.raster.has("decal"):
		mat.shader = _decal_shader(src.raster)
		# Render colour before normal-only overlays, both over opaque receivers
		# but before other source-over surfaces (e.g. glass).
		mat.render_priority = -1 if src.raster.decal == "normal" else -2
	elif src.raster.get("blend_mode") == "alpha_blend":
		var double_sided: bool = src.raster.two_sided
		if not _blend_shaders.has(double_sided):
			var shader := Shader.new()
			# Only the variant that writes ALPHA enters Godot's transparent pass.
			# Keep the depth test; no depth write, no screen-space refraction.
			var raster := "render_mode blend_mix, depth_draw_never, " + ("cull_disabled;" if double_sided else "cull_back;")
			var code := _shader.code.replace("render_mode cull_back, depth_draw_opaque;",raster).replace("render_mode cull_disabled, depth_draw_opaque;",raster)
			shader.code = code.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_ALPHA_BLEND")
			_blend_shaders[double_sided] = shader
		mat.shader = _blend_shaders[double_sided]
	elif src.raster.alpha_test and (src.get("vertex_alpha_affects_material",false) or not _cutout_source(s).is_empty()):
		if _bc1_cutout_shader == null:
			_bc1_cutout_shader = Shader.new()
			_bc1_cutout_shader.code = _shader.code.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_BC1_CUTOUT")
		mat.shader = _bc1_cutout_shader
	# Keep the ears, eye pages and back of the scalp in the same color space
	# as the face. They are part of FaceGeom but have no auxiliary color map.
	if src.has("facegen") or (_scene.game == "fallout4" and str(s.logical_material).begins_with("materials/actors/character/facegendata/facegeom/")):
		var material_shader: Shader = mat.shader
		if not _facegen_shaders.has(material_shader):
			var variant := Shader.new()
			variant.code = material_shader.code.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_FACEGEN")
			_facegen_shaders[material_shader] = variant
		mat.shader = _facegen_shaders[material_shader]
	if src.has("tes5_environment"):
		var base: Shader = mat.shader
		if not _environment_shaders.has(base):
			var variant := Shader.new()
			variant.code = base.code.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_TES5_ENVIRONMENT")
			_environment_shaders[base] = variant
		mat.shader = _environment_shaders[base]
		var e: Dictionary = src.tes5_environment
		var h: Dictionary = src.tes5_specular
		mat.set_shader_parameter("tes5_cube", _textures[e.faces[0]])
		mat.set_shader_parameter("tes5_env_scale", float(e.scale))
		if e.has("mask"):
			var page: String = e.mask.texture
			mat.set_shader_parameter("tes5_mask",_textures[page])
			mat.set_shader_parameter("tes5_mask_mips",_uploaded_mips[page])
			mat.set_shader_parameter("tes5_mask_alpha",e.mask.channel=="a")
		mat.set_shader_parameter("tes5_gloss", maxf(float(h.glossiness),0.0))
		var spec := _vec(h.specularColor).max(Vector3.ZERO) * maxf(float(h.specularStrength),0.0)
		mat.set_shader_parameter("tes5_specular", spec if e.specular_enabled else Vector3.ZERO)
	# Bind uniforms only after selecting the final shader variant.
	if src.kind == "single-layer-v1" and _scene.game != "starfield":
		mat.set_shader_parameter("use_vertex_rgb",src.vertex_color_affects_material)
		mat.set_shader_parameter("use_vertex_alpha",src.get("vertex_alpha_affects_material",false))
	if src.raster.has("decal"):
		var policy := decal_policy(_scene.game, src.raster)
		mat.set_shader_parameter("decal_units_per_metre", policy.units)
		mat.set_shader_parameter("decal_contact_limit", policy.reach)
		if src.raster.has("decal_opacity"):
			var mask: String = src.raster.decal_opacity
			mat.set_shader_parameter("decal_mask", _textures[mask])
			mat.set_shader_parameter("decal_mask_mips", int(_uploaded_mips.get(mask, _tables.textures[mask].mip_count)))
	if src.raster.get("blend_mode") == "alpha_blend":
		mat.set_shader_parameter("authored_opacity", float(src.raster.opacity))
		mat.set_shader_parameter("two_sided_normals",src.raster.two_sided)
	elif src.raster.has("alpha_test_ref") and (src.get("vertex_alpha_affects_material",false) or not _cutout_source(s).is_empty()):
		mat.set_shader_parameter("alpha_cutoff", float(src.raster.alpha_test_ref) / 255.0)
	if src.has("facegen"):
		var page: String = src.facegen.texture
		mat.set_shader_parameter("facegen_page", _textures[page])
		mat.set_shader_parameter("facegen_levels", int(_uploaded_mips.get(page,_tables.textures[page].mip_count)))
		mat.set_shader_parameter("hair_index", float(src.facegen.get("hair_index", -1.0)))
	if src.has("emissive"):
		var e: Dictionary = src.emissive
		# Same numeric exposure reference as the Starfield placed-light preview;
		# CDB surface emittance and LIGH flux are not physically interchangeable.
		var divisor := 2000.0 if _scene.game == "starfield" else 1.0
		mat.set_shader_parameter("emissive_factor", _vec(e.color) * minf(float(e.multiplier) / divisor, 8.0))
		if e.has("texture"):
			mat.set_shader_parameter("emissive_tex", _textures[e.texture])
			mat.set_shader_parameter("emissive_mips", int(_uploaded_mips.get(e.texture,_tables.textures[e.texture].mip_count)))
			mat.set_shader_parameter("emissive_has_texture", true)
	var slots := 3 if use_three else 2
	var constants = PackedVector4Array(); constants.resize(slots*5)
	var transforms = PackedVector4Array(); transforms.resize(slots*2); transforms.fill(Vector4(1,1,0,0))
	var modes = PackedVector4Array(); modes.resize(slots*2); modes.fill(Vector4(0,1,1,0))
	var tints = PackedVector4Array(); tints.resize(slots); tints.fill(Vector4(1,1,1,0))
	var parameters = PackedVector4Array(); parameters.resize(slots); parameters.fill(Vector4(1,0,0,0))
	var layers = src.layers if use_blend else ([src.layers[0]] if three else [src])
	var bits = 0
	var biased = 0
	var srgb_layers := 0
	var decode := room_colour_enabled(_scene, _args, OS.get_environment("BGS_SCENE_LEGACY_COLOUR"))
	for i in range(layers.size()):
		var layer = layers[i]
		var uv = _uv_parameters(layer.uv,not (two or three))
		var uv_slot := 4 if i==2 else i
		transforms[uv_slot]=uv.transform; modes[uv_slot]=uv.mode
		tints[i]=_vec4(layer.color_transform.linear_tint)
		parameters[i]=Vector4(layer.normal_strength,int(layer.color_transform.operation),0,0)
		for role in range(5):
			var b = layer.bindings[role]
			constants[i*5+role]=_vec4(b.constant)
			if b.kind=="texture":
				bits |= 1 << (i*5+role)
				if decode and role == 0 and colour_page_is_srgb(_scene.game, _tables.textures[b.texture_id]):
					srgb_layers |= 1 << i
				if ROLES[role] == "normal" and _biased_normal_textures.has(b.texture_id): biased |= 1 << i
				var name = "l%d_%s"%[i,ROLES[role]]
				mat.set_shader_parameter(name,_textures[b.texture_id])
				mat.set_shader_parameter(name+"_mips",int(_uploaded_mips.get(b.texture_id,_tables.textures[b.texture_id].mip_count)))
	if use_blend:
		var stage: Dictionary = src.blends[0] if use_three else src
		var masks := [stage.blender_mask,src.detail_mask]
		var names := ["blender","detail"]
		var uv_slots := [2,3]
		if use_three:
			masks.append(src.blends[1].blender_mask); names.append("blender2"); uv_slots.append(5)
			_bind_blender(mat,src.blends[1].blender,1)
			mat.set_shader_parameter("blender2_constant",float(masks[2].linear_r))
		for i in range(masks.size()):
			var uv = _uv_parameters(masks[i].uv,false)
			transforms[uv_slots[i]]=uv.transform; modes[uv_slots[i]]=uv.mode
			_bind_mask(mat,masks[i],names[i])
		_bind_blender(mat,stage.blender,0)
		mat.set_shader_parameter("detail_enabled",src.detail_enabled)
		mat.set_shader_parameter("mask_constants",Vector2(masks[0].linear_r,masks[1].linear_r))
	mat.set_shader_parameter("two_layer",use_blend); mat.set_shader_parameter("constants",constants)
	mat.set_shader_parameter("uv_transform",transforms); mat.set_shader_parameter("uv_modes",modes)
	mat.set_shader_parameter("tints",tints); mat.set_shader_parameter("layer_parameters",parameters)
	mat.set_shader_parameter("texture_bits",bits)
	if _return_grid != null:
		mat.set_shader_parameter("room_return_grid",_return_grid)
		mat.set_shader_parameter("room_return_low",_return_low)
		mat.set_shader_parameter("room_return_span",_return_span)
	mat.set_shader_parameter("colour_srgb_layers",srgb_layers)
	mat.set_shader_parameter("biased_normal_layers",biased)
	return mat


func _preview_settings() -> Dictionary:
	# The preview projection is a viewer preference, not admitted capture state: the worker drops a
	# small side file next to the staged product. Absent means the accepted orthographic camera.
	var path = ProjectSettings.globalize_path("res://preview.json")
	if not FileAccess.file_exists(path): return {}
	var parsed = JSON.parse_string(FileAccess.get_file_as_string(path))
	return parsed if typeof(parsed)==TYPE_DICTIONARY else {}


func _prepare_three_layer(shader_source: String) -> void:
	var method := RenderingServer.get_current_rendering_method()
	# Godot binds a shared nearest/no-repeat sampler state for these texture
	# uniforms. The texture descriptor budget is distinct from sampler states.
	var material_textures := 18 + int(_return_grid != null) # Three sets of five roles, two blenders, detail, optional grid.
	var textures_stage := _rd.limit_get(RenderingDevice.LIMIT_MAX_TEXTURES_PER_SHADER_STAGE)
	var textures_set := _rd.limit_get(RenderingDevice.LIMIT_MAX_TEXTURES_PER_UNIFORM_SET)
	_three_layer_budget = {"rendering_method":method,"required_material_textures":material_textures,
		"texture_stage_limit":textures_stage,"texture_set_limit":textures_set,
		"sampler_stage_limit":_rd.limit_get(RenderingDevice.LIMIT_MAX_SAMPLERS_PER_SHADER_STAGE),
		"sampler_set_limit":_rd.limit_get(RenderingDevice.LIMIT_MAX_SAMPLERS_PER_UNIFORM_SET),
		"state":"unsupported_rendering_method"}
	if method != "forward_plus": return
	# D3D12 reports -1 for an unavailable per-stage limit. Do not treat
	# that sentinel as a finite maximum; the material-set bound and actual
	# variant reflection are still required on that backend.
	if textures_set < material_textures or (textures_stage >= 0 and textures_stage < material_textures):
		_three_layer_budget.state = "material_texture_limit"
		return
	var candidate := Shader.new()
	candidate.code = shader_source.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_THREE_LAYER")
	var uniforms: Array = []
	for row in candidate.get_shader_uniform_list(): uniforms.append(row.name)
	var expected := ["blender_tex","blender2_tex","detail_tex","stage2_channel_bits"]
	for i in range(3):
		for role in ROLES: expected.append("l%d_%s" % [i,role])
	for name in expected:
		if not name in uniforms:
			_three_layer_budget.state = "shader_compile"
			return
	_three_layer_shader = candidate
	_three_layer_budget.state = "active"


# Colours in the native light list are normalised authored 8-bit values.
# Accumulate reflected irradiance in linear space. A directional source only
# contributes to the upper lobe; the floor receives the ambient return.
static func _room_rgb(value: Variant) -> Color:
	if not value is Array or value.size() != 3: return Color.BLACK
	for x in value:
		if not (x is float or x is int) or not is_finite(x) or x < 0.0 or x > 1.0: return Color.BLACK
	return Color(value[0],value[1],value[2]).srgb_to_linear()


static func _room_color_array(c: Color) -> Array:
	var encoded := c.clamp().linear_to_srgb()
	return [encoded.r,encoded.g,encoded.b]


static func room_field(data: Dictionary) -> Dictionary:
	if not data.get("cell",{}).get("interior",false) or not data.has("ambient"): return {}
	var ambient := _room_rgb(data.ambient)
	var bounce: Array = data.get("lamp_return_linear",[])
	if bounce.size() == 3:
		ambient += Color(bounce[0],bounce[1],bounce[2],0.0).clamp()
	var direct: Dictionary = data.get("directional",{})
	var fog: Dictionary = data.get("fog",{})
	var upper := ambient + _room_rgb(direct.get("color")) * (clampf(float(direct.get("fade",0)),0.0,1.0) / PI)
	var wall := ambient
	if float(fog.get("far",0)) > 0.0:
		# Approximate diffuse wall bounce from the authored in-scattering colour.
		wall += _room_rgb(fog.get("color")) / PI
	return {"source":data.get("source","cellLighting.effective"), "ceiling":_room_color_array(upper),
		"wall":_room_color_array(wall),"floor":_room_color_array(ambient)}


# Precompute the return at each lamp's RMS footprint radius (r/sqrt(2)).
# Use the same physical units and falloff as the placed lamp. The inverse range
# is prepared once, never from XRDS in Starfield or from a camera distance.
static func return_sources(rows: Array, native: bool) -> Array:
	var result := []
	for row in rows:
		var pos: Variant = row.get("position")
		var radius := float(row.get("radius", 0.0))
		if not pos is Array or pos.size() != 3 or radius <= 0.0: continue
		if native: radius = _light_preview_range(radius)
		var energy := 7.0 if native else float(row.energy)
		var falloff := 0.6 if native else float(row.falloff)
		var flux := _room_rgb(row.get("color")) * energy / pow(radius / sqrt(2.0), falloff)
		result.append({"pos":P*Vector3(pos[0],pos[1],pos[2]),"inverse_r2":1.0/(radius*radius),
			"rgb":Vector3(flux.r,flux.g,flux.b)})
	return result


static func local_return(point: Vector3, lamps: Array) -> Vector4:
	var sum := Vector3.ZERO
	var coverage := 0.0
	for lamp in lamps:
		var weight: float = 1.0 - point.distance_squared_to(lamp.pos) * lamp.inverse_r2
		if weight <= 0.0: continue
		weight *= weight
		sum += lamp.rgb * weight
		coverage += weight
	if coverage == 0.0: return Vector4.ZERO
	# A tiny, high-intensity fitting must not saturate a whole shared surface.
	# Preserve chromaticity when compressing its linear intensity.
	var tint := sum / (coverage + maxf(sum.x, maxf(sum.y, sum.z)))
	return Vector4(tint.x,tint.y,tint.z,coverage/(1.0+coverage))


func _build_return_grid() -> void:
	if _return_sources.is_empty(): return
	# A 32 x 12 x 32 RGBA8 volume consumes 48 KiB per room. In particular,
	# its size does not grow with the number of placed meshes or draws.
	const DIM := Vector3i(32,12,32)
	var lo: Vector3 = _return_sources[0].pos
	var hi := lo
	for lamp in _return_sources:
		var extent := Vector3.ONE / sqrt(float(lamp.inverse_r2))
		lo = lo.min(lamp.pos - extent)
		hi = hi.max(lamp.pos + extent)
	var step := (hi - lo) / Vector3(DIM - Vector3i.ONE)
	if not step.is_finite() or step.x <= 0.0 or step.y <= 0.0 or step.z <= 0.0: return
	var slices: Array[Image] = []
	for z in DIM.z:
		var img := Image.create(DIM.x,DIM.y,false,Image.FORMAT_RGBA8)
		for y in DIM.y:
			for x in DIM.x:
				var sample := local_return(lo + Vector3(x,y,z)*step, _return_sources)
				img.set_pixel(x,y,Color(sample.x,sample.y,sample.z,sample.w))
		slices.append(img)
	var grid := ImageTexture3D.new()
	if grid.create(Image.FORMAT_RGBA8,DIM.x,DIM.y,DIM.z,false,slices) != OK: return
	_return_grid = grid
	_return_low = lo - step * 0.5
	_return_span = step * Vector3(DIM)


func _set_room_field(env: Environment, field: Dictionary) -> void:
	_room_reflections = field.duplicate(true)
	_room_reflections["local_light_count"] = _return_sources.size()
	_room_reflections["volume"] = _return_grid != null
	var mat := ProceduralSkyMaterial.new()
	# Sky is the RD radiance container only: no sky background, daylight or sun.
	mat.sun_angle_max = 0.0
	mat.sky_top_color = Color(field.ceiling[0],field.ceiling[1],field.ceiling[2])
	mat.sky_horizon_color = Color(field.wall[0],field.wall[1],field.wall[2])
	mat.ground_horizon_color = mat.sky_horizon_color
	mat.ground_bottom_color = Color(field.floor[0],field.floor[1],field.floor[2])
	env.sky = Sky.new()
	env.sky.sky_material = mat
	env.reflected_light_source = Environment.REFLECTION_SOURCE_SKY


func _assemble() -> bool:
	var preview := _preview_settings()
	var native_dialect: bool = str(_scene.get("game","starfield")) != "starfield"
	var legacy_reflections := OS.get_environment("BGS_SCENE_LEGACY_ROOM_REFLECTIONS") == "1"
	if not legacy_reflections:
		if native_dialect and room_normals_enabled(_scene, ""):
			_return_sources = return_sources(_scene.get("lights",[]), true)
		elif not native_dialect and _args.get("starfield_resident_winding",false):
			var sf_input: Variant = preview.get("starfield_lights")
			if sf_input is Dictionary and sf_input.get("schema") == "bgs-scene-starfield-light-preview/v1" and sf_input.get("room") is Dictionary and sf_input.get("lights") is Array:
				_return_sources = return_sources(sf_input.lights,false)
	_shader = Shader.new()
	var shader_source = FileAccess.get_file_as_string(ProjectSettings.globalize_path("res://bgs_preview.gdshader"))
	# A native interior is authored with many one-sided panels whose inward faces the cell depends on;
	# the preview projects both faces so a floor or wall is not invisible from the room side.
	if str(_scene.get("game","starfield")) != "starfield":
		shader_source = shader_source.replace("render_mode cull_back, depth_draw_opaque;", "render_mode cull_disabled, depth_draw_opaque;")
	if room_normals_enabled(_scene, OS.get_environment("BGS_SCENE_LEGACY_NORMALS")):
		shader_source = shader_source.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_NATIVE_ROOM_NORMALS")
	_build_return_grid()
	if _return_grid != null:
		shader_source = shader_source.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_ROOM_RETURN")
	_shader.code = shader_source
	var names: Array = []
	for row in _shader.get_shader_uniform_list(): names.append(row.name)
	for name in ["l0_color","l0_color_mips","blender_mips","detail_mips","diagnostic_normals","two_layer"]:
		if not name in names: return _v.fail("$shader","shader_compile","Shader/uniform reflection failed; retain raw native compiler log")
	for s in _scene.surfaces:
		if s.material.kind=="fixed-opaque-n-layer-v1":
			_prepare_three_layer(shader_source)
			break
	_tree.root.disable_3d = true
	_viewport = SubViewport.new(); _viewport.name="CaptureViewport"; _viewport.size=Vector2i(_args.width,_args.height)
	_viewport.scaling_3d_mode=Viewport.SCALING_3D_MODE_BILINEAR; _viewport.scaling_3d_scale=1.0
	_viewport.use_hdr_2d=false; _viewport.use_taa=false; _viewport.screen_space_aa=Viewport.SCREEN_SPACE_AA_DISABLED
	_viewport.own_world_3d=true; _viewport.render_target_update_mode=SubViewport.UPDATE_ALWAYS; _tree.root.add_child(_viewport)
	RenderingServer.viewport_set_measure_render_time(_viewport.get_viewport_rid(),true)
	if not set_msaa(int(_capture_effective.msaa_samples)): return false
	_world = Node3D.new(); _world.name="Scene"; _viewport.add_child(_world)
	var lighting_start := Time.get_ticks_usec()
	# A camera-side fill keeps native-dialect scenes without authored lights readable.
	var world_env = WorldEnvironment.new(); var env = Environment.new()
	env.background_mode=Environment.BG_COLOR; env.background_color=Color(0,0,0.04)
	env.ambient_light_source=Environment.AMBIENT_SOURCE_COLOR; env.ambient_light_color=Color(0.8,0.85,1)
	env.ambient_light_energy=0.10 if native_dialect else 0.25
	if native_dialect:
		env.tonemap_mode=Environment.TONE_MAPPER_FILMIC; env.tonemap_exposure=0.85
	world_env.environment=env; _world.add_child(world_env)
	var light = DirectionalLight3D.new(); light.rotation_degrees=Vector3(-45,-30,0)
	light.light_energy=0.20 if native_dialect else 1.5
	# Keep the established specular fallback for native packages without an authored interior light set.
	if native_dialect: light.light_specular=0.15
	_world.add_child(light)
	if native_dialect:
		_fill_light = DirectionalLight3D.new(); _fill_light.name="CameraFill"; _fill_light.light_energy=0.06
		if native_dialect: _fill_light.light_specular=0.05
		_world.add_child(_fill_light)
	# Authored cell lighting (XCLL) and the light set travel in optional package tables. A package
	# without them keeps the lighting above byte-identical; one with them is lit by its own cell.
	if not native_dialect and _args.get("starfield_resident_winding",false):
		var sf: Variant = preview.get("starfield_lights")
		if sf is Dictionary and sf.get("schema") == "bgs-scene-starfield-light-preview/v1" and sf.get("lights") is Array:
			_add_starfield_lamps(sf.lights)
			if not _starfield_lamps.is_empty():
				env.ambient_light_energy = 0.14
				light.light_energy = 0.075
				light.light_specular = 0.0
				if legacy_reflections:
					var old_rgb := [env.ambient_light_color.r,env.ambient_light_color.g,env.ambient_light_color.b]
					_set_room_field(env, {"source":"legacy uniform studio", "wall":old_rgb, "floor":old_rgb, "ceiling":old_rgb})
			if not legacy_reflections and sf.get("room") is Dictionary:
				var field := room_field(sf.room)
				if not field.is_empty():
					_set_room_field(env, field)
					env.ambient_light_color = Color(field.wall[0],field.wall[1],field.wall[2])
	_light_entries = _scene.get("lights", []) if _scene.get("lights") is Array else []
	_light_limit = int(preview.get("light_limit", 8))
	_lights_root = Node3D.new(); _lights_root.name = "Lights"; _world.add_child(_lights_root)
	for i in range(mini(_light_limit, _light_entries.size())):
		var omni = OmniLight3D.new()
		omni.name = "CellLight%d" % i
		omni.omni_range = _light_preview_range(float(_light_entries[i].get("radius", 256.0)))
		omni.light_color = Color(float(_light_entries[i]["color"][0]), float(_light_entries[i]["color"][1]),
			float(_light_entries[i]["color"][2]))
		omni.light_energy = 7.0
		omni.light_specular = 0.0
		omni.shadow_enabled = false
		omni.omni_attenuation = 0.6
		_lights_root.add_child(omni)
		_omni_lights.append(omni)
	var cell_light = _scene.get("cell_lighting")
	if cell_light is Dictionary:
		if native_dialect and not legacy_reflections and cell_light.cell.interior:
			_set_room_field(env, room_field(cell_light))
		var roles: Variant = preview.get("native_shadow_roles")
		if native_dialect and cell_light.cell.interior and roles is Dictionary:
			_native_shadow_roles = roles
		var ambient = cell_light.get("ambient")
		if ambient is Array and ambient.size() == 3:
			env.ambient_light_color = Color(float(ambient[0]), float(ambient[1]), float(ambient[2]))
			env.ambient_light_energy = 0.45 if native_dialect else env.ambient_light_energy
		# An interior is lit by its own lights: the preview key/fill only keep the shell readable.
		light.light_energy = 0.08 if native_dialect else light.light_energy
		if _fill_light != null:
			_fill_light.light_energy = 0.0
		# These two directional lights are viewer fill, not the authored light set. Their
		# specular lobe can draw a white streak across otherwise unrelated indoor meshes.
		if native_dialect and not _light_entries.is_empty() and cell_light.cell.interior:
			light.light_specular = 0.0
			_fill_light.light_specular = 0.0
			_preview_synthetic_lights = {"key_specular": light.light_specular,
				"fill_specular": _fill_light.light_specular, "key_energy": light.light_energy,
				"fill_energy": _fill_light.light_energy}
		var directional = cell_light.get("directional")
		if directional is Dictionary and directional.get("color") is Array and directional.color.size() == 3:
			var sun = Color(float(directional.color[0]), float(directional.color[1]), float(directional.color[2]))
			var peak = maxf(sun.r, maxf(sun.g, sun.b))
			if peak > 0.0:
				light.light_color = Color(1.0, 0.94, 0.86).lerp(Color(sun.r / peak, sun.g / peak, sun.b / peak), 0.35)
		var fog = cell_light.get("fog")
		if fog is Dictionary and fog.get("color") is Array and fog.color.size() == 3:
			var far := float(fog.far)
			# A zero XCLL far plane has no distance interval. Keep all other
			# lighting intact; clamping zero to one would create opaque fog.
			env.fog_enabled = far > 0.0
			env.fog_light_color = Color(float(fog.color[0]), float(fog.color[1]), float(fog.color[2]))
			env.fog_density = clampf(0.22 / far, 0.00002, 0.02) if env.fog_enabled else 0.0
			env.fog_sky_affect = 0.0
			var height: Variant = preview.get("height_fog")
			if _scene.game == "fallout4" and height is Dictionary and height.get("mode") == "fo4-height-fog-preview/v1":
				env.fog_height = float(height["height"])
				env.fog_height_density = float(height["density"])
			_preview_fog = {"enabled": env.fog_enabled, "distance_density": env.fog_density,
				"height": env.fog_height, "height_density": env.fog_height_density,
				"mode": "fo4-height-fog-preview/v1" if _scene.game == "fallout4" and height is Dictionary else "distance-preview"}
			if not env.fog_enabled:
				_preview_fog["degraded_reason"] = "zero_far_distance_fog_disabled"
	_camera=Camera3D.new(); _camera.near=0.01; _camera.far=10000; _world.add_child(_camera); _camera.current=true
	# An overview camera sits above the roof and clips it away; that needs a large near plane, which
	# is a viewer preference like the projection, never part of the admitted capture contract.
	if preview.has("near"): _camera.near=max(float(preview["near"]),0.01)
	_camera.projection = (Camera3D.PROJECTION_PERSPECTIVE if str(preview.get("projection","orthogonal"))=="perspective" else Camera3D.PROJECTION_ORTHOGONAL)
	if _camera.projection==Camera3D.PROJECTION_PERSPECTIVE:
		_camera.fov = float(preview.get("fov",75.0))
	_ready_us["lighting"] = Time.get_ticks_usec() - lighting_start
	var mesh_start := Time.get_ticks_usec()
	var bindings_us := 0
	for s in _scene.surfaces:
		var mesh = _mesh(s)
		if mesh==null: return false
		_meshes[s.surface_id]=mesh
		var bind_start := Time.get_ticks_usec()
		_materials[s.surface_id]=_material(s)
		bindings_us += Time.get_ticks_usec() - bind_start
	var node_start := Time.get_ticks_usec()
	_ready_us["mesh_build"] = node_start - mesh_start - bindings_us
	_ready_us["material_descriptor_bindings"] = bindings_us
	var bindings := DrawMap.surfaces(_scene) if _draw_map != null else {}
	for i in range(_scene.draws.size()):
		var d = _scene.draws[i]
		var node = MeshInstance3D.new(); node.name="draw_%06d"%i
		node.mesh=_meshes[d.surface_id]; node.material_override=_materials[d.surface_id]; _world.add_child(node)
		_nodes[d.draw_id]={"node":node,"source":d}
		if _draw_map != null: _draw_map.add(node, d, bindings)
	_ready_us["draw_nodes"] = Time.get_ticks_usec() - node_start
	_v.buffers.clear()  # All once-read geometry has been consumed by shared meshes.
	return true


# Stage an independent, validated one-instance package without another world,
# camera, viewport, lighting rig or capture worker. No visible mutation here.
func prepare_record(validation: RefCounted, owner: RefCounted) -> bool:
	_v = validation
	_scene = validation.scene
	_tables = validation.tables
	_args = owner._args
	_return_grid = owner._return_grid
	_return_low = owner._return_low
	_return_span = owner._return_span
	_shader = owner._shader
	_rd = owner._rd
	if not _upload(): return false
	for s in _scene.surfaces:
		if s.material.kind == "fixed-opaque-n-layer-v1" and _three_layer_shader == null:
			_prepare_three_layer(_shader.code)
		var mesh := _mesh(s)
		if mesh == null: return false
		_meshes[s.surface_id] = mesh
		_materials[s.surface_id] = _material(s)
		if not _v.error.is_empty(): return false
	_v.buffers.clear()
	for d in _scene.draws:
		var product = _v.mul_f32(_tables.instances[d.instance_id].placement_source, _tables.surfaces[d.surface_id].source_world)
		if not _v.matrix(product,"$record/draw"): return false
		_nodes[d.draw_id] = {"source":d,"applied_source_world":product}
	return true


func adopt_records(edits: Array, staged: Dictionary) -> Array:
	var ack := []
	for e in edits:
		if not e.original.is_empty():
			for item in _nodes.values():
				if item.source.instance_id == e.original and item.node.mesh != null:
					_retired_draws += 1
					# Keep the original transform handle for the immutable base
					# projection. It must no longer own any renderable geometry.
					item.node.visible = false
					item.node.mesh = null
					item.node.material_override = null
		if _record_edits.has(e.id):
			_record_edits[e.id].holder.free()
			_record_edits.erase(e.id)
		var result := {"id": e.id, "draws":0, "sha256":""}
		if e.action == "upsert":
			var data = staged[e.id]
			var holder := Node3D.new()
			holder.name = e.id
			_world.add_child(holder)
			for item in data._nodes.values():
				var node := MeshInstance3D.new()
				node.mesh = data._meshes[item.source.surface_id]
				node.material_override = data._materials[item.source.surface_id]
				node.transform = data._convert(item.applied_source_world)
				holder.add_child(node)
				node.force_update_transform()
			_record_edits[e.id] = {"holder":holder,"resources":data}
			result.draws = holder.get_child_count()
			result.sha256 = data._v.scene_pin.sha256
		ack.append(result)
	_placement_epoch += 1
	return ack


func live_record_summary() -> Dictionary:
	var rows: Array = []
	var original := _nodes.size() - _retired_draws
	var visible := original
	for id in _record_edits:
		var entry = _record_edits[id]
		var count = entry.holder.get_child_count() if entry.holder.is_visible_in_tree() else 0
		visible += count
		rows.append([id,entry.resources._v.scene_pin.sha256,count])
	return {"original_draws":original,"active_draws":visible,"live_instances":rows.size(),
		"overlay_sha256":Validation.new().sha(JSON.stringify(rows).to_utf8_buffer())}


func members() -> Dictionary:
	var nodes: Dictionary = {}
	for id in _nodes:
		var d=_nodes[id].source
		nodes[id]={"node":str(_nodes[id].node.get_path()),"model_id":d.model_id,"instance_id":d.instance_id,"surface_id":d.surface_id,
			"applied_source_world":_nodes[id].applied_source_world.duplicate(),"applied_godot_matrix":_transform(_nodes[id].node.transform)}
	var surfaces: Dictionary = {}; var textures: Dictionary = {}
	for id in _meshes: surfaces[id]={"mesh_rid":str(_meshes[id].get_rid()),"material_rid":str(_materials[id].get_rid())}
	for id in _textures: textures[id]=str(_textures[id].get_rid())
	return {"viewport_instance_id":_viewport.get_instance_id(),"viewport_rid":str(_viewport.get_viewport_rid()),"world_rid":str(_viewport.find_world_3d().scenario),
		"camera_observed":{"transform":_transform(_camera.global_transform),"projection_enum":_camera.projection,"size":_camera.size,"near":_camera.near,"far":_camera.far},
		"nodes":nodes,"surface_resources":surfaces,"texture_resources":textures,"scene_pin":_scene_pin.duplicate(true),"dataset_id":_scene.dataset_id,"revision":_scene.revision}


static func _light_preview_range(radius: float) -> float:
	# Authored LIGH radius is the engine's local light sphere (a candle is ~10 BU), which is far
	# smaller than the pool a player perceives. The preview widens it to a readable illumination
	# radius while keeping the authored order of magnitude, and the receipt states the scale.
	return clampf(radius * 10.0, 320.0, 1100.0)

func _add_starfield_lamps(rows: Array) -> void:
	for row in rows:
		if not row is Dictionary or not row.get("kind") in ["omni", "spot"]:
			continue
		var lamp: Light3D
		if row.kind == "spot":
			var spot := SpotLight3D.new()
			spot.spot_range = row.radius
			spot.spot_angle = row.halfAngleDegrees
			spot.spot_attenuation = row.falloff
			lamp = spot
		else:
			var omni := OmniLight3D.new()
			omni.omni_range = row.radius
			omni.omni_attenuation = row.falloff
			lamp = omni
		lamp.name = "StarfieldLight_" + str(row.formId)
		lamp.position = P * _vec(row.position)
		lamp.light_color = Color(row.color[0], row.color[1], row.color[2])
		lamp.light_energy = row.energy
		lamp.light_specular = 0.20
		lamp.shadow_enabled = false
		lamp.set_meta("authored_shadow", row.get("castsShadows",false) == true)
		lamp.set_meta("form_id", str(row.formId))
		_world.add_child(lamp)
		if lamp is SpotLight3D:
			var aim: Vector3 = (P * _vec(row.direction)).normalized()
			lamp.look_at(lamp.position + aim, Vector3.RIGHT if absf(aim.dot(Vector3.UP)) > 0.99 else Vector3.UP)
		_starfield_lamps.append(lamp)


func _place_cell_lights(eye: Vector3) -> void:
	_shadow_casters.clear()
	# Forward+ keeps every SF lamp lit. Only the shadow-map budget follows the camera.
	var eligible: Array = []
	for lamp in _starfield_lamps:
		lamp.shadow_enabled = false
		if lamp.get_meta("authored_shadow", false):
			eligible.append(lamp)
	eligible.sort_custom(func(a: Light3D, b: Light3D):
		var da := eye.distance_squared_to(a.position)
		var db := eye.distance_squared_to(b.position)
		return String(a.name) < String(b.name) if da == db else da < db)
	for i in range(mini(SHADOW_LIGHT_LIMIT, eligible.size())):
		var lamp: Light3D = eligible[i]
		_viewport.positional_shadow_atlas_16_bits = false
		lamp.shadow_bias = 0.20
		lamp.shadow_normal_bias = 2.0
		lamp.shadow_enabled = true
		_shadow_casters[lamp.get_meta("form_id")] = {"authored_role":"spot","node":lamp.get_class()}
	# Preserve the native lighting budget. Grant a shadow map only to a visible
	# authored caster; do not substitute an unflagged nearby fill light.
	if _omni_lights.is_empty():
		return
	var ranked: Array = []
	for row in _light_entries:
		var position = row.get("position")
		if not position is Array or position.size() != 3:
			continue
		var world = P * _vec(position)
		ranked.append([eye.distance_squared_to(world), world, row])
	ranked.sort_custom(func(a, b): return a[0] < b[0])
	for i in range(_omni_lights.size()):
		var omni: OmniLight3D = _omni_lights[i]
		omni.shadow_enabled = false
		if i >= ranked.size():
			omni.visible = false
			continue
		var pick = ranked[i]
		omni.visible = true
		omni.position = pick[1]
		omni.omni_range = _light_preview_range(float(pick[2].get("radius", 256.0)))
		var colour = pick[2].get("color", [1.0, 1.0, 1.0])
		omni.light_color = Color(float(colour[0]), float(colour[1]), float(colour[2]))
		var form := str(pick[2].get("formId", ""))
		var role: String = _native_shadow_roles.get(form, "")
		if not role.is_empty() and _shadow_casters.size() < SHADOW_LIGHT_LIMIT:
			omni.shadow_enabled = true
			_shadow_casters[form] = {"authored_role":role,"node":"OmniLight3D"}

func _vec(a: Array) -> Vector3: return Vector3(_v.fp(a[0]),_v.fp(a[1]),_v.fp(a[2]))
func _vec4(a: Array) -> Vector4: return Vector4(a[0],a[1],a[2],a[3])
func _float3(a: PackedByteArray, i: int) -> Vector3: return Vector3(a.decode_float(i),a.decode_float(i+4),a.decode_float(i+8))
func _convert(a: Array) -> Transform3D:
	var source=Transform3D(Basis(Vector3(_v.fp(a[0]),_v.fp(a[4]),_v.fp(a[8])),Vector3(_v.fp(a[1]),_v.fp(a[5]),_v.fp(a[9])),Vector3(_v.fp(a[2]),_v.fp(a[6]),_v.fp(a[10]))),Vector3(_v.fp(a[3]),_v.fp(a[7]),_v.fp(a[11])))
	var p=Transform3D(P,Vector3.ZERO)
	return p*source*p.affine_inverse()
func _transform(t: Transform3D) -> Dictionary:
	return {"basis_columns":[[t.basis.x.x,t.basis.x.y,t.basis.x.z],[t.basis.y.x,t.basis.y.y,t.basis.y.z],[t.basis.z.x,t.basis.z.y,t.basis.z.z]],"origin":[t.origin.x,t.origin.y,t.origin.z]}
