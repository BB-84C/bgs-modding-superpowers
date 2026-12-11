extends SceneTree
## Finite world-capture job: load a pinned portable GLB world, apply pinned camera poses,
## write PNG frames plus a receipt, exit.
##
## Contract: docs/world-capture.md. The job owns exactly one SubViewport and one Camera3D:
## what the poses move is what the frames capture. Real window with NO_FOCUS (a headless
## tree never draws), hardware D3D12 only, no software fallback, no WARP.
const JsonAdmission = preload("res://scene_json_admission.gd")

const SCHEMA_JOB := "bgs-scene-world-capture/v1"
const SCHEMA_RESULT := "bgs-scene-world-capture-result/v1"
const WATER_MATERIAL := {"color": [0.06, 0.16, 0.21, 0.78], "roughness": 0.12, "metallic": 0.25}
const BTO_TINT := [0.42, 0.43, 0.37]

var _viewport: SubViewport
var _world: Node3D
var _camera: Camera3D
var _config: Dictionary = {}
var _poses: Array = []
var _pose_index := 0
var _state := 'idle'
var _wait := 0
var _frames := 0
var _records: Array = []
var _world_report: Dictionary = {}
var _started := 0
var _failed := false
var _sha_pattern := RegEx.create_from_string('^[0-9a-f]{64}$')
var _id_pattern := RegEx.create_from_string('^[A-Za-z0-9_-]{1,64}$')


func _initialize() -> void:
	root.unfocusable = true
	DisplayServer.window_set_flag(DisplayServer.WINDOW_FLAG_NO_FOCUS, true)
	var args := OS.get_cmdline_user_args()
	if args.is_empty() or args[0] != "--world-capture":
		print('BGS_WORLD_FAILED {"code":"arguments"}')
		quit(64)
		return
	start(args)


func _fail(code: String, detail: Variant = null) -> Dictionary:
	return {'ok': false, 'code': code, 'detail': detail}


func _sha_of(b: PackedByteArray) -> String:
	var h := HashingContext.new()
	h.start(HashingContext.HASH_SHA256)
	h.update(b)
	return h.finish().hex_encode()


func _bounded(path: String, size: int, max_size: int) -> PackedByteArray:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null: return PackedByteArray()
	var n := f.get_length()
	if n <= 0 or n > max_size or (size >= 0 and size != n): return PackedByteArray()
	return f.get_buffer(n)


func _has(v: Variant, fields: Array) -> bool:
	return v is Dictionary and fields.all(func(k): return v.has(k))


func _number(v: Variant) -> bool:
	return (v is int or v is float) and is_finite(v) and absf(v) < 1e9


func _vectors(v: Variant) -> bool:
	return v is Array and v.size() == 3 and v.all(_number)


func _vec(a: Array) -> Vector3:
	return Vector3(float(a[0]), float(a[1]), float(a[2]))


func start(args: Array) -> void:
	_started = Time.get_ticks_usec()
	if args.size() != 4 or not str(args[1]).is_absolute_path() or not str(args[2]).is_valid_int() \
			or _sha_pattern.search(str(args[3])) == null:
		_terminal('arguments', _fail('arguments'), 64)
		return
	var raw := _bounded(str(args[1]), int(args[2]), 1048576)
	if raw.is_empty() or _sha_of(raw) != str(args[3]):
		_terminal('config_pin', _fail('config_pin'), 64)
		return
	var admitted := JsonAdmission.new().admit(raw, 1048576)
	if not admitted.ok:
		_terminal('config_json', _fail('config_json'), 64)
		return
	var cfg: Variant = admitted.value
	if not _validate_job(cfg):
		_terminal('config_shape', _fail('config_shape'), 64)
		return
	_config = cfg
	_poses = cfg.poses
	var qualified := _device_qualified(str(cfg.device_name))
	if not qualified.ok:
		_terminal('device', qualified, 70)
		return
	print('BGS_WORLD_DEVICE ', JSON.stringify(qualified.facts))
	_viewport = SubViewport.new()
	_viewport.name = 'WorldCaptureViewport'
	_viewport.size = Vector2i(int(cfg.resolution.width), int(cfg.resolution.height))
	_viewport.own_world_3d = true
	_viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	_viewport.use_taa = false
	_viewport.screen_space_aa = Viewport.SCREEN_SPACE_AA_DISABLED
	_viewport.msaa_3d = _msaa_enum(int(cfg.antialiasing.msaa_samples))
	root.add_child(_viewport)
	_world = Node3D.new()
	_world.name = 'World'
	_viewport.add_child(_world)
	_build_environment()
	_camera = Camera3D.new()
	_camera.name = 'CaptureCamera'
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.near = float(cfg.camera_limits.near)
	_camera.far = float(cfg.camera_limits.far)
	_world.add_child(_camera)
	_camera.current = true
	call_deferred('_load')


func _validate_job(cfg: Variant) -> bool:
	if not _has(cfg, ['schema', 'world', 'resolution', 'antialiasing', 'device', 'poses', 'camera_limits', 'device_name', 'output']):
		return false
	if cfg.schema != SCHEMA_JOB:
		return false
	if not _has(cfg.world, ['path', 'bytes', 'sha256']) or not cfg.world.path is String \
			or not str(cfg.world.path).is_absolute_path() or not _number(cfg.world.bytes):
		return false
	if _sha_pattern.search(str(cfg.world.sha256)) == null:
		return false
	if not _has(cfg.resolution, ['width', 'height']) or not _number(cfg.resolution.width) \
			or not _number(cfg.resolution.height) or int(cfg.resolution.width) < 64 \
			or int(cfg.resolution.height) < 64 or int(cfg.resolution.width) > 8192 or int(cfg.resolution.height) > 8192:
		return false
	if not _has(cfg.antialiasing, ['msaa_samples']) or not int(cfg.antialiasing.msaa_samples) in [0, 2, 4, 8]:
		return false
	if not _has(cfg.device, ['kind']) or not str(cfg.device.kind) in ['hardware']:
		return false
	if not _has(cfg.camera_limits, ['near', 'far']) or not _number(cfg.camera_limits.near) \
			or not _number(cfg.camera_limits.far) or float(cfg.camera_limits.near) <= 0.0 \
			or float(cfg.camera_limits.far) <= float(cfg.camera_limits.near):
		return false
	if not cfg.device_name is String or str(cfg.device_name).is_empty():
		return false
	if not cfg.output is String or not str(cfg.output).is_absolute_path():
		return false
	if not cfg.poses is Array or cfg.poses.is_empty() or cfg.poses.size() > 16:
		return false
	var ids: Dictionary = {}
	for pose in cfg.poses:
		if not _has(pose, ['id', 'camera']) or not pose.id is String or _id_pattern.search(str(pose.id)) == null:
			return false
		if ids.has(pose.id): return false
		ids[pose.id] = true
		if not _camera_shape(pose.camera): return false
	return true


## A pose camera is either the product's orthographic shape (eye/look_at/up/span) or the
## perspective shape used for exteriors (eye/look_at/up/fov). Exactly one of span|fov.
func _camera_shape(c: Variant) -> bool:
	if not _has(c, ['eye', 'look_at', 'up']) or not _vectors(c.eye) or not _vectors(c.look_at) or not _vectors(c.up):
		return false
	if (_vec(c.look_at) - _vec(c.eye)).cross(_vec(c.up)).length_squared() <= 0.000001:
		return false
	var has_span: bool = c.has('span')
	var has_fov: bool = c.has('fov')
	if has_span == has_fov:
		return false
	if has_span:
		return _number(c.span) and float(c.span) > 0.0
	return _number(c.fov) and float(c.fov) > 1.0 and float(c.fov) < 179.0


func _device_qualified(expected: String) -> Dictionary:
	var version := Engine.get_version_info()
	if version.major != 4 or version.minor != 7 or version.patch != 2 or version.status != 'stable':
		return _fail('version')
	var facts := {'driver': RenderingServer.get_current_rendering_driver_name(),
		'method': RenderingServer.get_current_rendering_method(),
		'adapter_type': RenderingServer.get_video_adapter_type(),
		'adapter_name': RenderingServer.get_video_adapter_name(),
		'adapter_vendor': RenderingServer.get_video_adapter_vendor(),
		'api_version': RenderingServer.get_video_adapter_api_version(),
		'render_loop_enabled': RenderingServer.call('is_render_loop_enabled'),
		'rd_present': RenderingServer.get_rendering_device() != null}
	if facts.driver != 'd3d12' or facts.method != 'mobile':
		return _fail('driver_or_method', facts)
	if facts.adapter_type != RenderingDevice.DEVICE_TYPE_DISCRETE_GPU:
		return _fail('adapter_type', facts)
	if facts.adapter_name != expected:
		return _fail('adapter_name', facts)
	if typeof(facts.render_loop_enabled) != TYPE_BOOL or not facts.render_loop_enabled or not facts.rd_present:
		return _fail('device_state', facts)
	return {'ok': true, 'facts': facts}


func _msaa_enum(samples: int) -> int:
	match samples:
		0: return Viewport.MSAA_DISABLED
		2: return Viewport.MSAA_2X
		4: return Viewport.MSAA_4X
		8: return Viewport.MSAA_8X
	return Viewport.MSAA_DISABLED


func _build_environment() -> void:
	var world_env := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	var sky := Sky.new()
	var sky_material := ProceduralSkyMaterial.new()
	sky_material.sky_top_color = Color(0.28, 0.43, 0.66)
	sky_material.sky_horizon_color = Color(0.72, 0.79, 0.86)
	sky_material.ground_bottom_color = Color(0.22, 0.20, 0.17)
	sky_material.ground_horizon_color = Color(0.62, 0.63, 0.60)
	sky_material.sun_angle_max = 25.0
	sky_material.sun_curve = 0.12
	sky.sky_material = sky_material
	env.sky = sky
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_energy = float(_config.get('ambient_energy', 0.62))
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	env.tonemap_exposure = float(_config.get('exposure', 1.0))
	env.fog_enabled = true
	env.fog_mode = Environment.FOG_MODE_EXPONENTIAL
	env.fog_density = float(_config.get('fog_density', 0.0000002))
	env.fog_light_color = Color(0.66, 0.72, 0.80)
	env.fog_sky_affect = 0.0
	env.fog_aerial_perspective = 0.7
	world_env.environment = env
	_world.add_child(world_env)
	var sun := DirectionalLight3D.new()
	sun.name = 'Sun'
	var rot: Array = _config.get('sun_rotation_degrees', [-32.0, -128.0, 0.0])
	sun.rotation_degrees = _vec(rot)
	sun.light_energy = float(_config.get('sun_energy', 1.5))
	sun.light_color = Color(1.0, 0.96, 0.88)
	sun.shadow_enabled = bool(_config.get('sun_shadow', false))
	_world.add_child(sun)


func _load() -> void:
	if _failed: return
	var world: Dictionary = _config.world
	var raw := _bounded(str(world.path), int(world.bytes), 268435456)
	if raw.is_empty() or _sha_of(raw) != str(world.sha256):
		_terminal('world_pin', _fail('world_pin'), 65)
		return
	var state := GLTFState.new()
	var doc := GLTFDocument.new()
	if doc.append_from_buffer(raw, "", state, 0) != OK:
		_terminal('world_parse', _fail('world_parse'), 65)
		return
	var scene := doc.generate_scene(state)
	if scene == null:
		_terminal('world_scene', _fail('world_scene'), 65)
		return
	_world.add_child(scene)
	var counts: Dictionary = {}
	for n in scene.find_children('*', 'MeshInstance3D', true, false):
		var layer := str(n.name).get_slice("_", 0)
		counts[layer] = int(counts.get(layer, 0)) + 1
	if bool(_config.get('water_material', true)):
		var water := StandardMaterial3D.new()
		water.albedo_color = Color(WATER_MATERIAL.color[0], WATER_MATERIAL.color[1], WATER_MATERIAL.color[2], WATER_MATERIAL.color[3])
		water.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
		water.roughness = WATER_MATERIAL.roughness
		water.metallic = WATER_MATERIAL.metallic
		water.cull_mode = BaseMaterial3D.CULL_DISABLED
		var water_nodes := 0
		for n2 in scene.find_children('*', 'MeshInstance3D', true, false):
			if str(n2.name).get_slice("_", 0) == 'WATER':
				n2.material_override = water
				water_nodes += 1
		counts['water_material_nodes'] = water_nodes
	if bool(_config.get('bto_tint', true)):
		var tinted := 0
		for n3 in scene.find_children('*', 'MeshInstance3D', true, false):
			if str(n3.name).get_slice("_", 0) != 'BTO':
				continue
			var mesh: Mesh = n3.mesh
			if mesh.get_surface_count() == 0:
				continue
			var material = mesh.surface_get_material(0)
			if material is StandardMaterial3D:
				material.albedo_color = Color(BTO_TINT[0], BTO_TINT[1], BTO_TINT[2])
				material.roughness = 1.0
				tinted += 1
		counts['bto_tinted'] = tinted
	_world_report = {'layer_nodes': counts}
	print('BGS_WORLD_READY ', JSON.stringify({'nodes': counts, 'frames': Engine.get_frames_drawn()}))
	var made := DirAccess.make_dir_recursive_absolute(str(_config.output))
	if made != OK and made != ERR_ALREADY_EXISTS:
		_terminal('output', _fail('output_directory', made), 73)
		return
	_wait = int(_config.get('frames_per_pose', 4))
	_state = 'settle'


func _process(_delta: float) -> bool:
	if _failed or _state == 'idle': return false
	_frames += 1
	_wait -= 1
	if _wait > 0: return false
	if _state == 'settle':
		_state = 'idle'
		_pose()
		return false
	_state = 'idle'
	_shoot()
	return false


func _pose() -> void:
	if _failed: return
	if _pose_index >= _poses.size():
		_finish()
		return
	var pose: Dictionary = _poses[_pose_index]
	var camera: Dictionary = pose.camera
	if camera.has('span'):
		_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		_camera.size = float(camera.span)
	else:
		_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
		_camera.fov = float(camera.fov)
	_camera.look_at_from_position(_vec(camera.eye), _vec(camera.look_at), _vec(camera.up))
	_wait = int(_config.get('frames_per_pose', 4))
	_state = 'wait'


func _shoot() -> void:
	var pose: Dictionary = _poses[_pose_index]
	var image: Image = _viewport.get_texture().get_image()
	if image == null or image.is_empty() or image.get_size() != Vector2i(int(_config.resolution.width), int(_config.resolution.height)):
		_terminal('image', _fail('image'), 74)
		return
	image.convert(Image.FORMAT_RGBA8)
	# The viewport readback is linear; PNG viewers treat bytes as sRGB.
	var encoded := _linear_to_srgb(image.get_data())
	image = Image.create_from_data(image.get_width(), image.get_height(), false, Image.FORMAT_RGBA8, encoded)
	var png := image.save_png_to_buffer()
	if png.is_empty():
		_terminal('png', _fail('png'), 74)
		return
	var path := str(_config.output).path_join(str(pose.id) + '.png')
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		_terminal('write', _fail('write', path), 73)
		return
	file.store_buffer(png)
	file.close()
	var back := _bounded(path, png.size(), 33554432)
	if back != png:
		_terminal('readback', _fail('readback', path), 74)
		return
	_records.append({'id': str(pose.id), 'png': {'path': path, 'bytes': png.size(), 'sha256': _sha_of(png)},
		'width': image.get_width(), 'height': image.get_height(),
		'camera': camera_echo(pose.camera),
		'render_info': {
			'objects': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME),
			'primitives': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME),
			'draw_calls': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME)}})
	print('BGS_WORLD_FRAME ', JSON.stringify({'id': pose.id, 'bytes': png.size(), 'sha256': _sha_of(png)}))
	_pose_index += 1
	_pose()


## Normalised echo of the camera actually applied, so a caller can compare what it asked
## for with what rendered (mirrored by scripts/world_capture_contract.py).
static func camera_echo(camera: Dictionary) -> Dictionary:
	var out := {'eye': camera.eye, 'look_at': camera.look_at, 'up': camera.up}
	if camera.has('span'):
		out['projection'] = 'orthogonal'
		out['span'] = camera.span
	else:
		out['projection'] = 'perspective'
		out['fov'] = camera.fov
	return out


func _linear_to_srgb(raw: PackedByteArray) -> PackedByteArray:
	var out := PackedByteArray()
	out.resize(raw.size())
	for i in range(0, raw.size(), 4):
		for c in range(3):
			var v := float(raw[i + c]) / 255.0
			var s := 12.92 * v if v <= 0.0031308 else 1.055 * pow(v, 1.0 / 2.4) - 0.055
			out[i + c] = clampi(roundi(s * 255.0), 0, 255)
		out[i + 3] = raw[i + 3]
	return out


func _device_receipt() -> Dictionary:
	return {'name': RenderingServer.get_video_adapter_name(),
		'driver': RenderingServer.get_current_rendering_driver_name(),
		'method': RenderingServer.get_current_rendering_method(),
		'adapter_type': RenderingServer.get_video_adapter_type(),
		'api_version': RenderingServer.get_video_adapter_api_version(),
		'render_loop_enabled': RenderingServer.call('is_render_loop_enabled'),
		'rd_present': RenderingServer.get_rendering_device() != null}


func _finish() -> void:
	var receipt := {'schema': SCHEMA_RESULT, 'ok': true,
		'device': _device_receipt(),
		'viewport': {'width': int(_viewport.size.x), 'height': int(_viewport.size.y),
			'instance_id': str(_viewport.get_instance_id()), 'msaa_samples': int(_config.antialiasing.msaa_samples)},
		'camera': {'instance_id': str(_camera.get_instance_id()),
			'owner_viewport': 'none' if _camera.get_viewport() == null else str(_camera.get_viewport().get_instance_id()),
			'near': _camera.near, 'far': _camera.far},
		'world': _world_report,
		'frames': _records,
		'frames_per_pose': int(_config.get('frames_per_pose', 4)),
		'frames_processed': _frames,
		'elapsed_ms': int((Time.get_ticks_usec() - _started) / 1000),
		'color_space': 'viewport linear -> sRGB encoded before PNG',
		'scope': 'one SubViewport and one Camera3D own the world and every frame'}
	var file := FileAccess.open(str(_config.output).path_join('capture.json'), FileAccess.WRITE)
	if file == null:
		_terminal('receipt', _fail('receipt'), 73)
		return
	file.store_string(JSON.stringify(receipt, '', true, true))
	file.close()
	print('BGS_WORLD_DONE ', JSON.stringify({'frames': _records.size(), 'frames_processed': _frames,
		'elapsed_ms': receipt.elapsed_ms, 'adapter': RenderingServer.get_video_adapter_name()}))
	quit(0)


func _terminal(code: String, problem: Dictionary, exit_code: int) -> void:
	if _failed: return
	_failed = true
	var out := str(_config.get('output', ''))
	if not out.is_empty() and DirAccess.dir_exists_absolute(out):
		var f := FileAccess.open(out.path_join('failed.json'), FileAccess.WRITE)
		if f != null:
			f.store_string(JSON.stringify({'schema': SCHEMA_RESULT, 'ok': false, 'code': code,
				'detail': problem.get('detail', problem)}, '', true, true))
			f.close()
	print('BGS_WORLD_FAILED ', JSON.stringify({'code': code, 'detail': str(problem.get('detail', '')).left(512)}))
	quit(exit_code)
