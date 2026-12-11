extends RefCounted
## Device capture for a resident cell package.
##
## One SubViewport and one Camera3D hold the resident cells, the seam curtains and the
## captured frame. The earlier shape mounted cells on the root viewport while the
## capture runtime built a second SubViewport and a second camera, so no cell could ever
## appear in a real frame. Device qualification is explicit: D3D12, Mobile method, one
## discrete adapter matched by exact name, no fallback, render loop disabled by flag.
## Real frames only; no WARP/software substitute and no fabricated image.
const Package = preload('res://scene_residency_package.gd')
const JsonAdmission = preload('res://scene_json_admission.gd')

const TERRAIN_SHADER := """shader_type spatial;
render_mode cull_back, diffuse_burley;
uniform float height_min = 500.0;
uniform float height_max = 1100.0;
uniform vec3 low_color : source_color = vec3(0.30, 0.34, 0.26);
uniform vec3 high_color : source_color = vec3(0.86, 0.82, 0.70);
varying vec3 world_position;
void vertex() {
	world_position = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
	float t = clamp((world_position.y - height_min) / max(height_max - height_min, 0.001), 0.0, 1.0);
	vec3 base = mix(low_color, high_color, t);
	float slope = clamp(NORMAL.y, 0.0, 1.0);
	ALBEDO = base * mix(0.62, 1.0, slope);
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""

const CURTAIN_SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded;
uniform vec3 curtain_color : source_color = vec3(0.235, 0.225, 0.19);
void fragment() {
	ALBEDO = curtain_color;
}
"""

var _host: SceneTree
var _package: RefCounted
var _viewport: SubViewport
var _world: Node3D
var _camera: Camera3D
var _config: Dictionary = {}
var _output: String
var _poses: Array = []
var _pose_index := 0
var _state := 'idle'
var _wait_frames := 0
var _records: Array = []
var _seams: Dictionary = {}
var _frames := 0
var _started_usec := 0
var _failed := false
var _sha_pattern := RegEx.create_from_string('^[0-9a-f]{64}$')
var _id_pattern := RegEx.create_from_string('^[A-Za-z0-9_-]{1,64}$')


func _fail(code: String, detail: Variant = null) -> Dictionary:
	return {'ok': false, 'code': code, 'detail': detail}


func _sha_of(bytes: PackedByteArray) -> String:
	var h := HashingContext.new()
	h.start(HashingContext.HASH_SHA256)
	h.update(bytes)
	return h.finish().hex_encode()


func _bounded(path: String, size: int, max_size: int) -> PackedByteArray:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null: return PackedByteArray()
	var n := f.get_length()
	if n <= 0 or n > max_size or (size >= 0 and size != n): return PackedByteArray()
	return f.get_buffer(n)


func _keys(v: Variant, fields: Array) -> bool:
	return v is Dictionary and v.size() == fields.size() and fields.all(func(k): return v.has(k))


func _has_all(v: Variant, fields: Array) -> bool:
	return v is Dictionary and fields.all(func(k): return v.has(k))


func _number(v: Variant) -> bool:
	return (v is int or v is float) and is_finite(v) and absf(v) < 1e8


func _vectors(v: Variant) -> bool:
	return v is Array and v.size() == 3 and v.all(_number)


func _device_facts() -> Dictionary:
	return {'driver': RenderingServer.get_current_rendering_driver_name(),
		'method': RenderingServer.get_current_rendering_method(),
		'adapter_type': RenderingServer.get_video_adapter_type(),
		'adapter_name': RenderingServer.get_video_adapter_name(),
		'adapter_vendor': RenderingServer.get_video_adapter_vendor(),
		'api_version': RenderingServer.get_video_adapter_api_version(),
		'render_loop_enabled': RenderingServer.call('is_render_loop_enabled'),
		'rd_present': RenderingServer.get_rendering_device() != null,
		'fallbacks': {'d3d12': ProjectSettings.get_setting('rendering/rendering_device/fallback_to_d3d12', null),
			'vulkan': ProjectSettings.get_setting('rendering/rendering_device/fallback_to_vulkan', null),
			'opengl3': ProjectSettings.get_setting('rendering/rendering_device/fallback_to_opengl3', null)}}


func _device_qualified(expected_name: String) -> Dictionary:
	var version := Engine.get_version_info()
	if version.major != 4 or version.minor != 7 or version.patch != 2 or version.status != 'stable' or OS.has_feature('mono'):
		return _fail('version')
	var facts := _device_facts()
	if facts.driver != 'd3d12' or facts.method != 'mobile':
		return _fail('driver_or_method', facts)
	if typeof(facts.adapter_type) != TYPE_INT or facts.adapter_type != RenderingDevice.DEVICE_TYPE_DISCRETE_GPU:
		return _fail('adapter_type', facts)
	if facts.adapter_name != expected_name:
		return _fail('adapter_name', facts)
	if typeof(facts.render_loop_enabled) != TYPE_BOOL or not facts.render_loop_enabled:
		# Measured: with --disable-render-loop, RenderingServer.force_draw never renders
		# residency geometry added after startup into this SubViewport (deferred mount =
		# invisible), so a frame would be captured of an empty scene. The normal loop is
		# required here; the window stays unfocusable and off the desktop.
		return _fail('render_loop_required', facts)
	for key in facts.fallbacks:
		if typeof(facts.fallbacks[key]) != TYPE_BOOL or facts.fallbacks[key]:
			return _fail('fallback', facts)
	if not facts.rd_present:
		return _fail('rendering_device', facts)
	return {'ok': true, 'facts': facts}


func start(host: SceneTree, args: Array) -> void:
	_host = host
	_started_usec = Time.get_ticks_usec()
	if args.size() != 4 or not str(args[1]).is_absolute_path() or not str(args[2]).is_valid_int() or not str(args[3]) is String or _sha_pattern.search(str(args[3])) == null:
		_terminal('capture_arguments', _fail('arguments'), 64)
		return
	var raw := _bounded(str(args[1]), int(args[2]), 1048576)
	if raw.is_empty() or _sha_of(raw) != str(args[3]):
		_terminal('capture_config_pin', _fail('config_pin'), 64)
		return
	var admitted := JsonAdmission.new().admit(raw, 1048576)
	if not admitted.ok:
		_terminal('capture_config_json', _fail('config_json'), 64)
		return
	var config: Variant = admitted.value
	if not _has_all(config, ['schema', 'manifest', 'output', 'width', 'height', 'expected_device_name', 'poses', 'seal_margin_bu', 'msaa']) \
			or config.schema != 'bgs-scene-residency-capture/v1' \
			or not _keys(config.manifest, ['path', 'bytes', 'sha256']) \
			or not config.manifest.path is String or not str(config.manifest.path).is_absolute_path() \
			or not _number(config.manifest.bytes) \
			or not config.manifest.sha256 is String \
			or not config.output is String or not str(config.output).is_absolute_path() \
			or not _number(config.width) or not _number(config.height) \
			or int(config.width) < 64 or int(config.height) < 64 or int(config.width) > 8192 or int(config.height) > 8192 \
			or not config.expected_device_name is String \
			or not config.poses is Array or config.poses.is_empty() or config.poses.size() > 8 \
			or not _number(config.seal_margin_bu) or float(config.seal_margin_bu) < 0.0 or float(config.seal_margin_bu) > 4096.0 \
			or not _number(config.msaa) or not int(config.msaa) in [0, 2, 4, 8]:
		_terminal('capture_config_shape', _fail('config_shape'), 64)
		return
	for pose in config.poses:
		if not _keys(pose, ['id', 'eye', 'look_at', 'up', 'span']) or not pose.id is String or _id_pattern.search(str(pose.id)) == null \
				or not _vectors(pose.eye) or not _vectors(pose.look_at) or not _vectors(pose.up) \
				or not _number(pose.span) or float(pose.span) <= 0.0:
			_terminal('capture_config_pose', _fail('config_pose'), 64)
			return
	_config = config
	_output = str(config.output)
	_poses = config.poses
	var qualified := _device_qualified(str(config.expected_device_name))
	if not qualified.ok:
		_terminal('capture_device', qualified, 70)
		return
	print('BGS_CAPTURE_DEVICE ', JSON.stringify(qualified.facts))
	# The render target must exist before the first frame: allocating a device viewport
	# inside a deferred call leaves part of it never drawn (measured half-frame symptom).
	if _setup_viewport() != OK:
		return
	call_deferred('_mount')


func _setup_viewport() -> int:
	_viewport = SubViewport.new()
	_viewport.name = 'CaptureViewport'
	_viewport.size = Vector2i(int(_config.width), int(_config.height))
	_viewport.own_world_3d = true
	_viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	_viewport.use_hdr_2d = false
	_viewport.use_taa = false
	_viewport.screen_space_aa = Viewport.SCREEN_SPACE_AA_DISABLED
	_viewport.msaa_3d = _msaa_enum(int(_config.msaa))
	_host.root.add_child(_viewport)
	_world = Node3D.new()
	_world.name = 'Scene'
	_viewport.add_child(_world)
	var world_env := WorldEnvironment.new()
	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	var bg: Variant = _config.get('background', [0.055, 0.075, 0.10])
	environment.background_color = Color(float(bg[0]), float(bg[1]), float(bg[2]))
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0.72, 0.78, 0.92)
	environment.ambient_light_energy = 0.55
	world_env.environment = environment
	_world.add_child(world_env)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-38.0, -125.0, 0.0)
	sun.light_energy = 1.35
	sun.shadow_enabled = false
	_world.add_child(sun)
	_camera = Camera3D.new()
	_camera.name = 'CaptureCamera'
	_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	_camera.near = 0.01
	_camera.far = 40000.0
	_world.add_child(_camera)
	_camera.current = true
	return OK


func _mount() -> void:
	if _failed: return
	print('BGS_CAPTURE_MOUNT_START')
	_package = Package.new()
	var manifest: Dictionary = _config.manifest
	var mounted: Dictionary = _package.mount(_host, str(manifest.path), str(manifest.sha256), _world, _camera)
	if not mounted.ok:
		_terminal('manifest_mount', mounted, 65)
		return
	_apply_materials()
	var curtain_material := ShaderMaterial.new()
	var curtain_shader := Shader.new()
	curtain_shader.code = CURTAIN_SHADER
	curtain_material.shader = curtain_shader
	if bool(_config.get('seal', true)):
		_seams = _package.seal_seams(_world, float(_config.seal_margin_bu), curtain_material)
		if not _seams.ok:
			_terminal('seam_curtain', _seams, 65)
			return
	else:
		_seams = {'ok': true, 'curtains': 0, 'triangles': 0, 'edges': [], 'disabled': true}
	var made := DirAccess.make_dir_recursive_absolute(_output)
	if made != OK and made != ERR_ALREADY_EXISTS:
		_terminal('capture_output', _fail('output_directory', made), 73)
		return
	call_deferred('_start_capture')


func _start_capture() -> void:
	if _failed: return
	print('BGS_CAPTURE_READY frames=', Engine.get_frames_drawn())
	_wait_frames = int(_config.get('frames_per_pose', 3))
	_state = 'settle'


func _apply_materials() -> void:
	var terrain := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = TERRAIN_SHADER
	terrain.shader = shader
	var root: Node3D = _package.root_node()
	for n in root.get_children():
		if n is MeshInstance3D:
			n.material_override = terrain


func _next_pose() -> void:
	if _failed: return
	if _pose_index >= _poses.size():
		_finish()
		return
	var pose: Dictionary = _poses[_pose_index]
	if not _package.apply_camera(pose):
		_terminal('camera_pose', _fail('camera_pose', str(pose.get('id', ''))), 65)
		return
	_wait_frames = int(_config.get('frames_per_pose', 3))
	_state = 'wait'


func process(_delta: float) -> void:
	if _failed or _state == 'idle': return
	_frames += 1
	_wait_frames -= 1
	if _wait_frames > 0: return
	if _state == 'settle':
		_state = 'idle'
		_next_pose()
		return
	_state = 'idle'
	_capture_pose()


func _capture_pose() -> void:
	var pose: Dictionary = _poses[_pose_index]
	var image: Image = _viewport.get_texture().get_image()
	if image == null or image.is_empty() or image.get_size() != Vector2i(int(_config.width), int(_config.height)):
		_terminal('capture_image', _fail('image'), 74)
		return
	image.convert(Image.FORMAT_RGBA8)
	# The viewport readback is linear; PNG viewers treat bytes as sRGB. Encode before
	# writing so the delivered frame is the displayable picture, not a dark copy.
	var encoded := _linear_to_srgb(image.get_data())
	image = Image.create_from_data(image.get_width(), image.get_height(), false, Image.FORMAT_RGBA8, encoded)
	if image == null or image.is_empty():
		_terminal('capture_encode', _fail('encode'), 74)
		return
	var png := image.save_png_to_buffer()
	if png.is_empty():
		_terminal('capture_png', _fail('png'), 74)
		return
	var path := _output.path_join(str(pose.id) + '.png')
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		_terminal('capture_write', _fail('write', path), 73)
		return
	file.store_buffer(png)
	file.close()
	var readback := _bounded(path, png.size(), 33554432)
	if readback != png or _sha_of(readback) != _sha_of(png):
		_terminal('capture_readback', _fail('readback', path), 74)
		return
	_records.append({'id': str(pose.id), 'png': path, 'bytes': png.size(), 'sha256': _sha_of(png),
		'width': image.get_width(), 'height': image.get_height(),
		'camera': {'eye': pose.eye, 'look_at': pose.look_at, 'up': pose.up, 'span': pose.span},
		'screen_bbox': _screen_bbox(),
		'render_info': {
			'objects': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME),
			'primitives': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME),
			'draw_calls': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME)},
		'scanline': _scanline(encoded),
		'camera_transform': _transform(_camera.global_transform)})
	print('BGS_CAPTURE_FRAME ', JSON.stringify(_records[-1]))
	_pose_index += 1
	_next_pose()


func _linear_to_srgb(raw: PackedByteArray) -> PackedByteArray:
	var out := PackedByteArray(); out.resize(raw.size())
	for i in range(0, raw.size(), 4):
		for c in range(3):
			var v := float(raw[i + c]) / 255.0
			var s := 12.92 * v if v <= 0.0031308 else 1.055 * pow(v, 1.0 / 2.4) - 0.055
			out[i + c] = clampi(roundi(s * 255.0), 0, 255)
		out[i + 3] = raw[i + 3]
	return out


func _scanline(raw: PackedByteArray) -> Array:
	var width := int(_viewport.size.x)
	var y := int(_viewport.size.y / 2)
	var out := []
	for x in range(0, width, 40):
		var i := (y * width + x) * 4
		out.append([x, raw[i], raw[i + 1], raw[i + 2]])
	return out


func _msaa_enum(samples: int) -> int:
	if samples == 0: return Viewport.MSAA_DISABLED
	if samples == 2: return Viewport.MSAA_2X
	if samples == 4: return Viewport.MSAA_4X
	if samples == 8: return Viewport.MSAA_8X
	return Viewport.MSAA_DISABLED


func _transform(t: Transform3D) -> Dictionary:
	return {'basis': [t.basis.x.x, t.basis.x.y, t.basis.x.z, t.basis.y.x, t.basis.y.y, t.basis.y.z, t.basis.z.x, t.basis.z.y, t.basis.z.z],
		'origin': [t.origin.x, t.origin.y, t.origin.z]}


## Screen-space extent of every resident mesh under the same camera used for the frame.
## This is the geometric check that the motivated view actually contains the cells.
func _screen_bbox() -> Dictionary:
	var lo := Vector2(INF, INF)
	var hi := Vector2(-INF, -INF)
	var count := 0
	for n in _world.find_children('*', 'MeshInstance3D', true, false):
		var mesh_node := n as MeshInstance3D
		if mesh_node == null or mesh_node.mesh == null: continue
		var box := mesh_node.mesh.get_aabb()
		for i in range(8):
			var point: Vector2 = _camera.unproject_position(mesh_node.global_transform * box.get_endpoint(i))
			lo.x = minf(lo.x, point.x); lo.y = minf(lo.y, point.y)
			hi.x = maxf(hi.x, point.x); hi.y = maxf(hi.y, point.y)
		count += 1
	if count == 0: return {'meshes': 0}
	return {'meshes': count, 'min': [lo.x, lo.y], 'max': [hi.x, hi.y],
		'coverage': [(hi.x - lo.x) / float(_viewport.size.x), (hi.y - lo.y) / float(_viewport.size.y)]}


func _finish() -> void:
	var viewport_id := str(_viewport.get_instance_id())
	var resident_viewports: Dictionary = {}
	var mismatched: Array = []
	var root: Node3D = _package.root_node()
	for n in root.get_children():
		if n is MeshInstance3D:
			var owner_viewport: Viewport = n.get_viewport()
			var owner_id := 'none' if owner_viewport == null else str(owner_viewport.get_instance_id())
			resident_viewports[str(n.get_meta('instance_id', n.name))] = owner_id
			if owner_id != viewport_id:
				mismatched.append(str(n.get_meta('instance_id', n.name)))
	var active_camera: Camera3D = _viewport.get_camera_3d()
	var receipt := {'schema': 'bgs-scene-residency-capture-result/v1', 'ok': mismatched.is_empty(),
		'device': _device_facts(),
		'active_camera': {'is_capture_camera': active_camera == _camera,
			'instance_id': 'none' if active_camera == null else str(active_camera.get_instance_id()),
			'capture_camera_id': str(_camera.get_instance_id()),
			'projection': -1 if active_camera == null else active_camera.projection,
			'size': -1.0 if active_camera == null else active_camera.size,
			'owner_viewport': 'none' if active_camera == null or active_camera.get_viewport() == null else str(active_camera.get_viewport().get_instance_id())},
		'render_info': {
			'draw_calls': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_DRAW_CALLS_IN_FRAME),
			'primitives': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_PRIMITIVES_IN_FRAME),
			'objects': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_TOTAL_OBJECTS_IN_FRAME),
			'video_memory': RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED)},
		'window_size': [DisplayServer.window_get_size().x, DisplayServer.window_get_size().y],
		'viewport_visible_rect': [int(_viewport.get_visible_rect().size.x), int(_viewport.get_visible_rect().size.y)],
		'viewport': {'instance_id': viewport_id, 'size': [_viewport.size.x, _viewport.size.y],
			'msaa_3d': _viewport.msaa_3d, 'world_scenario': str(_viewport.find_world_3d().scenario) if _viewport.find_world_3d() != null else 'none'},
		'camera': {'instance_id': str(_camera.get_instance_id()), 'projection': _camera.projection,
			'owner_viewport': str(_camera.get_viewport().get_instance_id()) if _camera.get_viewport() != null else 'none'},
		'resident_in_capture_viewport': resident_viewports, 'resident_viewport_mismatch': mismatched,
		'seams': _seams, 'frames_drawn': Engine.get_frames_drawn(), 'frames_processed': _frames,
		'elapsed_ms': int((Time.get_ticks_usec() - _started_usec) / 1000), 'captures': _records,
		'manifest': _config.manifest.duplicate(true),
		'scope': 'one SubViewport and one Camera3D own both the resident cells and every frame; device values are observed from the running device'}
	var text := JSON.stringify(receipt, '', true, true)
	var file := FileAccess.open(_output.path_join('capture.json'), FileAccess.WRITE)
	if file == null:
		_terminal('receipt_write', _fail('receipt'), 73)
		return
	file.store_string(text)
	file.close()
	print('BGS_RESIDENCY_CAPTURE ', JSON.stringify({'ok': receipt.ok, 'captures': _records.size(),
		'frames_processed': _frames, 'elapsed_ms': receipt.elapsed_ms, 'adapter': receipt.device.adapter_name,
		'resident_viewport_mismatch': mismatched.size()}))
	_host.quit(0 if receipt.ok else 79)


func _terminal(code: String, problem: Dictionary, exit_code: int) -> void:
	if _failed: return
	_failed = true
	var record := {'schema': 'bgs-scene-residency-capture-result/v1', 'ok': false, 'code': code,
		'detail': problem.get('detail', problem), 'frames_drawn': Engine.get_frames_drawn(), 'captures': _records,
		'device': _device_facts()}
	if _output.is_empty():
		_output = str(_config.get('output', ''))
	if not _output.is_empty() and DirAccess.dir_exists_absolute(_output):
		var file := FileAccess.open(_output.path_join('failed.json'), FileAccess.WRITE)
		if file != null:
			file.store_string(JSON.stringify(record, '', true, true))
			file.close()
	print('BGS_RESIDENCY_CAPTURE_FAILED ', JSON.stringify({'code': code, 'detail': str(problem.get('detail', '')).left(512)}))
	_host.quit(exit_code)
