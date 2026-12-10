extends SceneTree
## Exterior view: near LAND ground plus a scene package of placed objects, one frame per
## pose. Game-agnostic by construction: the terrain comes from a `terrain.land_layers`
## document (any game the xEdit command covers), the objects from a scene package, and the
## only per-game input is the package's own coordinate contract (z-up) which this script
## rotates into the terrain module's y-up frame.
##
## Inputs are pinned by bytes and sha256; the receipt records what was actually drawn.

const JsonAdmission = preload("res://scene_json_admission.gd")
const LodRingLayer = preload("res://lod_ring_layer.gd")

const SCHEMA := "bgs-scene-exterior-view/v1"
const RECEIPT_SCHEMA := "bgs-scene-exterior-view-result/v1"

const OBJECT_SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D diffuse_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D opacity_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D normal_tex : filter_linear_mipmap, repeat_enable;
uniform vec2 uv_scale = vec2(1.0, 1.0);
uniform vec2 uv_offset = vec2(0.0, 0.0);
uniform bool alpha_cut = false;
uniform float alpha_threshold = 0.5;
uniform bool has_normal = false;
uniform float normal_strength = 1.0;
uniform vec3 tint = vec3(1.0);
void fragment() {
	vec2 uv = vec2(UV) * uv_scale + uv_offset;
	vec4 sampled = texture(diffuse_tex, uv);
	if (alpha_cut) {
		// Starfield keeps leaf/branch cut-out in its own `_opacity` page rather than in the
		// colour page's alpha channel, so the cut reads that map when the package provides one.
		float coverage = texture(opacity_tex, uv).r;
		if (coverage < alpha_threshold) {
			discard;
		}
	}
	// Lit by the scene's sun (DirectionalLight3D). The normal comes from the mesh's authored
	// frame, perturbed by the package's normal page when one is bound.
	vec3 n = normalize(NORMAL);
	vec3 mapped = texture(normal_tex, uv).xyz * 2.0 - 1.0;
	if (has_normal) {
		NORMAL_MAP = mix(vec3(0.5, 0.5, 1.0), mapped * 0.5 + 0.5, normal_strength);
		NORMAL_MAP_DEPTH = 1.0;
	} else {
		NORMAL = n;
	}
	ALBEDO = sampled.rgb * tint;
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""

var _config: Dictionary = {}
var _poses: Array = []
var _started: int = 0
var _viewport: SubViewport
var _world: Node3D
var _camera: Camera3D
var _pose_index: int = 0
var _wait: int = 0
var _frames: Array = []
var _terrain: Dictionary = {}
var _terrain_source: String = "land_layers"
var _object_shader: Shader
var _surface_cache: Dictionary = {}
var _material_cache: Dictionary = {}
var _terrain_cells: Dictionary = {}
var _objects: Dictionary = {}
var _textures: Dictionary = {}
var _package_dir: String = ""
var _images: Dictionary = {}
var _fail_code: int = 0
var _loaded: bool = false
var _fail_detail: Dictionary = {}


func _initialize() -> void:
	root.unfocusable = true
	DisplayServer.window_set_flag(DisplayServer.WINDOW_FLAG_NO_FOCUS, true)
	_started = Time.get_ticks_usec()
	var args := OS.get_cmdline_user_args()
	if args.size() != 4 or args[0] != "--exterior-view" or not str(args[1]).is_absolute_path() \
			or not str(args[2]).is_valid_int():
		_fail("arguments", 64)
		return
	var raw := _read(str(args[1]), int(args[2]), 4194304)
	if raw.is_empty() or _sha(raw) != str(args[3]):
		_fail("config_pin", 64)
		return
	var admitted := JsonAdmission.new().admit(raw, 4194304)
	if not admitted.ok:
		_fail("config_json", 64)
		return
	_config = admitted.value
	if str(_config.get("schema", "")) != SCHEMA:
		_fail("config_schema", 64)
		return
	_poses = _config.get("poses", [])
	if _poses.is_empty():
		_fail("poses", 64)
		return
	print("BGS_EXTERIOR_DEVICE ", JSON.stringify({
		"adapter_name": RenderingServer.get_video_adapter_name(),
		"driver": RenderingServer.get_current_rendering_driver_name(),
		"method": RenderingServer.get_current_rendering_method()}))
	_viewport = SubViewport.new()
	_viewport.size = Vector2i(int(_config.resolution.width), int(_config.resolution.height))
	_viewport.own_world_3d = true
	_viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(_viewport)
	_world = Node3D.new()
	_viewport.add_child(_world)
	_build_environment()
	_camera = Camera3D.new()
	_camera.near = 5.0
	_camera.far = 2000000.0
	_world.add_child(_camera)
	_camera.current = true
	call_deferred("_load")


func _build_environment() -> void:
	var world_env := WorldEnvironment.new()
	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	var sky := Sky.new()
	var material := ProceduralSkyMaterial.new()
	material.sky_top_color = Color(0.29, 0.47, 0.74)
	material.sky_horizon_color = Color(0.76, 0.82, 0.88)
	material.ground_bottom_color = Color(0.24, 0.22, 0.19)
	material.ground_horizon_color = Color(0.64, 0.65, 0.62)
	sky.sky_material = material
	env.sky = sky
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_energy = float(_config.get("ambient_energy", 0.8))
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	env.fog_enabled = true
	env.fog_mode = Environment.FOG_MODE_EXPONENTIAL
	env.fog_density = float(_config.get("fog_density", 0.00000012))
	env.fog_light_color = Color(0.70, 0.76, 0.83)
	env.fog_sky_affect = 0.0
	world_env.environment = env
	_world.add_child(world_env)
	# One afternoon sun for every exterior source: objects, near terrain and the LOD ring all
	# light from this node, so a job cannot drift into a second light rig.
	var sun_cfg: Dictionary = _config.get("sun", {})
	var sun := DirectionalLight3D.new()
	var angles: Array = sun_cfg.get("angles", [-38.0, -128.0, 0.0])
	sun.rotation_degrees = Vector3(float(angles[0]), float(angles[1]), float(angles[2]))
	sun.light_energy = float(sun_cfg.get("energy", _config.get("sun_energy", 1.5)))
	var colour: Array = sun_cfg.get("color", [1.0, 0.96, 0.88])
	sun.light_color = Color(float(colour[0]), float(colour[1]), float(colour[2]))
	# Shadow reach follows the near block: beyond it the cascade would only cost fill rate.
	sun.shadow_enabled = bool(sun_cfg.get("shadows", true))
	sun.directional_shadow_max_distance = float(sun_cfg.get("shadow_distance", 420.0))
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
	_world.add_child(sun)
	# fo4-world's ring/near shaders are self-lit from one shared tuple; hand them the same sun the
	# objects use so the three layers cannot drift apart. They own those materials, we only set it.
	# Dynamic lookup: the setter lives in fo4-world's branch of lod_ring_layer.gd, so this file must
	# still load against a tree that has not merged it yet.
	var setter := Callable(LodRingLayer, "set_scene_light")
	if setter.is_valid():
		setter.call(Vector3(-sin(deg_to_rad(float(angles[1]))), -sin(deg_to_rad(float(angles[0]))), -1.0).normalized() * -1.0,
			sun.light_color * sun.light_energy,
			Color(float(colour[0]), float(colour[1]), float(colour[2])))


func _load() -> void:
	var terrain_cfg: Dictionary = _config.get("terrain", {})
	_terrain_source = str(terrain_cfg.get("source", "land_layers"))
	if _terrain_source == "btd_surface":
		_terrain = _load_btd_terrain(terrain_cfg)
		if _fail_code != 0:
			return
		var btd_package_cfg: Dictionary = _config.get("package", {})
		_objects = _load_objects(btd_package_cfg) if not btd_package_cfg.is_empty() else {"instances": 0}
		_loaded = true
		_pose_index = 0
		_begin_pose()
		return
	var land_cfg: Dictionary = _config.get("land", {})
	var land_raw := _read(str(land_cfg.path), int(land_cfg.bytes), 67108864)
	if land_raw.is_empty() or _sha(land_raw) != str(land_cfg.sha256):
		_fail("land_pin", 65)
		return
	var land_admitted := JsonAdmission.new().admit(land_raw, 67108864)
	if not land_admitted.ok:
		_fail("land_json", 65)
		return
	var doc := _normalise_land(land_admitted.value)
	var pages := _placeholder_pages(doc, int(_config.get("terrain_page_size", 128)))
	var cells := LodRingLayer.near_cells_from_land_layers(doc, pages)
	if cells.is_empty():
		_fail("land_cells", 65)
		return
	var report := LodRingLayer.add_near(_world, cells, _images, 1024.0, true)
	_terrain_cells = cells
	_terrain = {"cells": cells.size(), "surfaces": report.size()}

	var package_cfg: Dictionary = _config.get("package", {})
	if not package_cfg.is_empty():
		_objects = _load_objects(package_cfg)
	else:
		_objects = {"instances": 0}

	_loaded = true
	_pose_index = 0
	_begin_pose()


## The xEdit document carries heights and alpha as authored hex when the producer chose
## that mode; both shapes are normalised here so the terrain module sees one form.
func _normalise_land(doc: Dictionary) -> Dictionary:
	for cell in doc.get("cells", []):
		var height: Dictionary = cell.get("height", {})
		if height.has("rawHex") and not height.has("rows"):
			var bytes := _unhex(str(height.rawHex))
			var offset := bytes.decode_float(0)
			var rows: Array = []
			for row in 33:
				var values: Array = []
				for col in 33:
					var index := 4 + row * 33 + col
					var value := bytes[index]
					values.append(value - 256 if value > 127 else value)
				rows.append(values)
			height["rows"] = rows
			height["offset"] = offset
		var alpha_entries: Array = []
		for entry in cell.get("alpha", []):
			if entry.has("hex") and not entry.has("entries"):
				var raw := _unhex(str(entry.hex))
				var items: Array = []
				var stride := int(entry.get("entryBytes", 8))
				for index in range(0, raw.size() - stride + 1, stride):
					items.append({"position": raw.decode_u16(index),
						"opacity": raw.decode_float(index + 4)})
				entry["entries"] = items
			alpha_entries.append(entry)
		cell["alpha"] = alpha_entries
	return doc


func _placeholder_pages(doc: Dictionary, size: int) -> Dictionary:
	## TES5 layers name an LTEX record; the LTEX -> TXST -> DDS chain is not resolved by this
	## job yet, so every page draws the one ground page the caller pins (or a neutral fill).
	var texture: Texture2D = null
	var page_pin: Dictionary = _config.get("terrain_page", {})
	var page_path := str(page_pin.get("path", ""))
	if page_path.is_empty():
		page_path = str(_config.get("terrain_page_path", ""))
	if not page_path.is_empty():
		var bytes := FileAccess.get_file_as_bytes(page_path)
		if bytes.size() > 8:
			var image := Image.new()
			var loaded := false
			if page_path.to_lower().ends_with(".dds"):
				loaded = image.load_dds_from_buffer(bytes) == OK and image.get_width() > 0
			else:
				loaded = image.load_png_from_buffer(bytes) == OK
			if loaded and image.get_width() > 0:
				image.generate_mipmaps()
				texture = ImageTexture.create_from_image(image)
	if texture == null:
		var image := Image.create(size, size, false, Image.FORMAT_RGBA8)
		image.fill(Color(0.42, 0.40, 0.34))
		texture = ImageTexture.create_from_image(image)
	var page := "exterior_neutral_ground"
	_images[page] = texture
	var pages: Dictionary = {}
	for cell in doc.get("cells", []):
		for layer in cell.get("layers", []):
			var texture_row: Dictionary = layer.get("texture", {})
			if texture_row.has("formId"):
				pages[str(texture_row.formId)] = page
	return pages


func _load_objects(package_cfg: Dictionary) -> Dictionary:
	var raw := _read(str(package_cfg.path), int(package_cfg.bytes), 268435456)
	if raw.is_empty() or _sha(raw) != str(package_cfg.sha256):
		_fail("package_pin", 65)
		return {}
	var admitted := JsonAdmission.new().admit(raw, 268435456)
	if not admitted.ok:
		_fail("package_json", 65)
		return {}
	var scene: Dictionary = admitted.value
	_package_dir = str(package_cfg.path).get_base_dir()
	var files: Dictionary = {}
	for row in scene.get("files", []):
		files[str(row.file_id)] = {"path": str(row.path), "bytes": int(row.get("bytes", 0))}
	for row in scene.get("textures", []):
		_load_package_texture(row, files)
	var source_textures: Dictionary = {}
	for row in scene.get("textures", []):
		source_textures[str(row.texture_id)] = row
	var surfaces: Dictionary = {}
	for row in scene.get("surfaces", []):
		surfaces[str(row.surface_id)] = row

	var drawn := 0
	var grounded := 0
	var alpha_cut := 0
	var missing := 0
	var instance_min: Dictionary = {}
	var draw_rows: Array = []
	for draw in scene.get("draws", []):
		var surface: Dictionary = surfaces.get(str(draw.surface_id), {})
		if surface.is_empty():
			missing += 1
			continue
		draw_rows.append(draw)
		var geometry: Dictionary = surface.geometry
		var vertices: PackedByteArray = _read_stream(files, str(geometry.vertices.file_id),
			int(geometry.vertices.count) * 20)
		if vertices.is_empty():
			missing += 1
			continue
		var world: Array = draw.effective_world_source
		var lowest := INF
		var lowest_x := 0.0
		var lowest_y := 0.0
		for index in int(geometry.vertices.count):
			var point := Vector3(vertices.decode_float(index * 20),
				vertices.decode_float(index * 20 + 4), vertices.decode_float(index * 20 + 8))
			var placed := _transform(world, point)
			# Native z is up; the terrain module samples in a y-up frame where its ground
			# plane is (x, -y).
			if placed.z < lowest:
				lowest = placed.z
				lowest_x = placed.x
				lowest_y = placed.y
		var instance := str(draw.instance_id)
		if not instance_min.has(instance) or lowest < float(instance_min[instance][0]):
			instance_min[instance] = [lowest, lowest_x, lowest_y]
	var offsets: Dictionary = {}
	if bool(_config.get("ground_objects", true)) and not _terrain.is_empty():
		var heights: Dictionary = {}
		for key in _terrain_cells.keys():
			heights[key] = _terrain_cells[key].heights
		for instance in instance_min.keys():
			var values: Array = instance_min[instance]
			# Two terrain sources, one shape: the land document samples its own near cells,
			# the BTD source samples its material/height grid. Neither changes the other.
			var ground := 0.0
			if _terrain_source == "btd_surface":
				ground = _btd_ground_offset(float(values[1]), -float(values[2]))
			else:
				ground = LodRingLayer.sample_near_height(float(values[1]), -float(values[2]), heights)
			offsets[instance] = float(values[0]) - ground
			grounded += 1

	# The package places objects in the game's native frame (z up); the terrain module
	# works in a y-up frame, so one rotated parent converts the whole object tree.
	var frame := Node3D.new()
	frame.name = "objects"
	frame.rotation = Vector3(-PI / 2.0, 0.0, 0.0)
	_world.add_child(frame)
	var root := Node3D.new()
	frame.add_child(root)
	for draw in draw_rows:
		var surface: Dictionary = surfaces[str(draw.surface_id)]
		var material_row: Dictionary = surface.material
		# One mesh and one material per surface, shared by every instance: a 15k-draw exterior
		# exhausts the renderer's RID pool when each draw allocates its own mesh and shader.
		var mesh: ArrayMesh = _surface_cache.get(str(draw.surface_id))
		if mesh == null:
			mesh = _surface_mesh(surface, files, material_row)
			if mesh == null:
				missing += 1
				continue
			_surface_cache[str(draw.surface_id)] = mesh
		var instance := str(draw.instance_id)
		var offset := float(offsets.get(instance, 0.0)) if bool(_config.get("ground_objects", true)) else 0.0
		var positioned := _translate(draw.effective_world_source, 0.0, 0.0, offset)
		var node := MeshInstance3D.new()
		node.mesh = mesh
		node.material_override = _object_material(material_row)
		node.transform = _basis(positioned)
		root.add_child(node)
		drawn += 1
		if bool(material_row.raster.get("alpha_test", false)):
			alpha_cut += 1
	return {"instances": drawn, "grounded": grounded, "alpha_cut": alpha_cut,
		"missing": missing, "texture_count": _images.size()}


func _surface_mesh(surface: Dictionary, files: Dictionary, material_row: Dictionary) -> ArrayMesh:
	var geometry: Dictionary = surface.geometry
	var vertex_count := int(geometry.vertices.count)
	var stride := int(geometry.vertices.stride_bytes)
	var vertices := _read_stream(files, str(geometry.vertices.file_id), vertex_count * stride)
	var indices_raw := _read_stream(files, str(geometry.indices.file_id), int(geometry.indices.count) * 4)
	if vertices.is_empty() or indices_raw.is_empty():
		return null
	var frames_raw := PackedByteArray()
	var frames_row: Dictionary = geometry.get("frames", {})
	if not frames_row.is_empty() and frames_row.get("file_id") != null:
		frames_raw = _read_stream(files, str(frames_row.file_id),
			int(frames_row.count) * int(frames_row.stride_bytes))
	var positions := PackedVector3Array()
	var normals := PackedVector3Array()
	var tangents := PackedVector3Array()
	var uvs := PackedVector2Array()
	positions.resize(vertex_count)
	normals.resize(vertex_count)
	tangents.resize(vertex_count)
	uvs.resize(vertex_count)
	for index in vertex_count:
		var base := index * stride
		positions[index] = Vector3(vertices.decode_float(base), vertices.decode_float(base + 4),
			vertices.decode_float(base + 8))
		uvs[index] = Vector2(vertices.decode_float(base + 12), vertices.decode_float(base + 16))
		if not frames_raw.is_empty():
			var fbase := index * int(frames_row.stride_bytes)
			normals[index] = Vector3(frames_raw.decode_float(fbase), frames_raw.decode_float(fbase + 4),
				frames_raw.decode_float(fbase + 8))
			tangents[index] = Vector3(frames_raw.decode_float(fbase + 12),
				frames_raw.decode_float(fbase + 16), frames_raw.decode_float(fbase + 20))
		else:
			normals[index] = Vector3(0.0, 0.0, 1.0)
			tangents[index] = Vector3(1.0, 0.0, 0.0)
	var indices := PackedInt32Array()
	indices.resize(int(geometry.indices.count))
	for index in int(geometry.indices.count):
		indices[index] = indices_raw.decode_u32(index * 4)
	if indices.size() < 3:
		return null
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = positions
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TANGENT] = _tangent_stream(tangents, normals)
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


## One shader and one material per (texture, alpha-cut) pair, shared by every instance: a
## 15k-draw exterior exhausts the renderer's RID pool when each draw owns its own mesh/shader.
func _object_material(material_row: Dictionary) -> ShaderMaterial:
	var alpha_cut := bool(material_row.raster.get("alpha_test", false))
	var texture := _diffuse_texture(material_row)
	var texture_key := "none"
	for binding in material_row.get("bindings", []):
		if str(binding.get("role", "")) == "color" and binding.get("texture_id") != null:
			texture_key = str(binding.texture_id)
			break
	var opacity := _opacity_texture(material_row)
	var opacity_key := "none"
	for binding in material_row.get("bindings", []):
		if str(binding.get("role", "")) == "opacity" and binding.get("texture_id") != null:
			opacity_key = str(binding.texture_id)
			break
	var threshold := float(material_row.raster.get("alpha_threshold", 0.5))
	var tint := _material_tint(material_row)
	# Every value that reaches a shader uniform belongs in the key: sharing one material
	# between two tints is invisible in code and obvious only in the rendered frame.
	var key := "%s|%s|%.2f|%s|%.3f,%.3f,%.3f" % [texture_key, str(alpha_cut), threshold,
		opacity_key, tint.r, tint.g, tint.b]
	if _material_cache.has(key):
		return _material_cache[key]
	if _object_shader == null:
		_object_shader = Shader.new()
		_object_shader.code = OBJECT_SHADER
	var material := ShaderMaterial.new()
	material.shader = _object_shader
	material.set_shader_parameter("diffuse_tex", texture if texture != null else _neutral_page())
	if opacity != null:
		material.set_shader_parameter("opacity_tex", opacity)
	material.set_shader_parameter("tint", tint)
	material.set_shader_parameter("alpha_cut", alpha_cut)
	material.set_shader_parameter("alpha_threshold", threshold)
	_material_cache[key] = material
	return material


## Tint from the package: a constant-colour surface carries its authored linear colour, and a
## surface with neither a colour page nor a tint keeps the mid-grey fill the viewer always used.
func _material_tint(material_row: Dictionary) -> Color:
	var raw: Variant = material_row.get("tint")
	if raw == null:
		raw = material_row.get("constant_color")
	if raw is Array and (raw as Array).size() >= 3:
		var values: Array = raw
		var alpha := float(values[3]) if values.size() > 3 else 1.0
		return Color(float(values[0]), float(values[1]), float(values[2]), alpha)
	if raw is Color:
		return raw
	for binding in material_row.get("bindings", []):
		if str(binding.get("role", "")) == "color" and binding.get("texture_id") != null:
			return Color(1.0, 1.0, 1.0)
	return Color(0.45, 0.45, 0.45)


func _neutral_page() -> Texture2D:
	if _images.has("object_neutral") and _images["object_neutral"] != null:
		return _images["object_neutral"]
	var image := Image.create(4, 4, false, Image.FORMAT_RGBA8)
	image.fill(Color(1.0, 1.0, 1.0))
	var texture := ImageTexture.create_from_image(image)
	_images["object_neutral"] = texture
	return texture


func _opacity_texture(material_row: Dictionary) -> Texture2D:
	for binding in material_row.get("bindings", []):
		if str(binding.get("role", "")) != "opacity":
			continue
		var texture_id: Variant = binding.get("texture_id")
		if texture_id == null:
			return null
		var key := str(texture_id)
		if _images.has(key):
			return _images[key]
		return null
	return null


func _tangent_stream(tangents: PackedVector3Array, normals: PackedVector3Array) -> PackedFloat32Array:
	var stream := PackedFloat32Array()
	stream.resize(tangents.size() * 4)
	for index in tangents.size():
		stream[index * 4] = tangents[index].x
		stream[index * 4 + 1] = tangents[index].y
		stream[index * 4 + 2] = tangents[index].z
		stream[index * 4 + 3] = -1.0
	return stream


func _diffuse_texture(material_row: Dictionary) -> Texture2D:
	for binding in material_row.get("bindings", []):
		if str(binding.get("role", "")) != "color":
			continue
		var texture_id: Variant = binding.get("texture_id")
		if texture_id == null:
			break
		var key := str(texture_id)
		if _images.has(key):
			return _images[key]
		var row: Dictionary = _config.get("_textures", {}).get(key, {})
		return null
	return null


func _read_stream(files: Dictionary, file_id: String, expected: int) -> PackedByteArray:
	## Geometry streams are exact-size blobs; read the declared byte count and refuse a
	## short read so a mismatched package cannot silently produce shifted geometry.
	var row: Dictionary = files.get(file_id, {})
	var bytes := _read_whole(str(row.get("path", "")))
	if bytes.size() < expected:
		return PackedByteArray()
	return bytes.slice(0, expected)


func _read_whole(relative: String) -> PackedByteArray:
	if relative.is_empty():
		return PackedByteArray()
	var path := _package_dir.path_join(relative)
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return PackedByteArray()
	var bytes := file.get_buffer(file.get_length())
	file.close()
	return bytes


func _load_package_texture(row: Dictionary, files: Dictionary) -> void:
	var key := str(row.get("texture_id", ""))
	if key.is_empty() or _images.has(key):
		return
	var file_row: Dictionary = files.get(str(row.get("file_id", "")), {})
	var bytes := _read_whole(str(file_row.get("path", "")))
	if bytes.is_empty():
		return
	var formats := {"DXT1": Image.FORMAT_DXT1, "DXT3": Image.FORMAT_DXT3,
		"DXT5": Image.FORMAT_DXT5, "RGTC_R": Image.FORMAT_RGTC_R,
		"RGTC_RG": Image.FORMAT_RGTC_RG, "BPTC_RGBA": Image.FORMAT_BPTC_RGBA,
		"RGBA8": Image.FORMAT_RGBA8}
	var format: int = formats.get(str(row.get("image_format", "RGBA8")), Image.FORMAT_RGBA8)
	# The package keeps a truncated mip prefix, so only level 0 is a complete surface.
	var level_zero: int = int((row.get("mips", [{}]) as Array)[0].get("bytes", bytes.size()))
	if level_zero <= 0 or level_zero > bytes.size():
		level_zero = bytes.size()
	var image := Image.create_from_data(int(row.width), int(row.height), false, format,
		bytes.slice(0, level_zero))
	if image == null or image.is_empty():
		return
	_images[key] = ImageTexture.create_from_image(image)


func _transform(matrix: Array, point: Vector3) -> Vector3:
	return Vector3(
		float(matrix[0]) * point.x + float(matrix[1]) * point.y + float(matrix[2]) * point.z + float(matrix[3]),
		float(matrix[4]) * point.x + float(matrix[5]) * point.y + float(matrix[6]) * point.z + float(matrix[7]),
		float(matrix[8]) * point.x + float(matrix[9]) * point.y + float(matrix[10]) * point.z + float(matrix[11]))


func _translate(matrix: Array, dx: float, dy: float, dz: float) -> Array:
	var copy := matrix.duplicate()
	copy[3] = float(copy[3]) + dx
	copy[7] = float(copy[7]) + dy
	copy[11] = float(copy[11]) + dz
	return copy


func _basis(matrix: Array) -> Transform3D:
	var basis := Basis(Vector3(float(matrix[0]), float(matrix[1]), float(matrix[2])),
		Vector3(float(matrix[4]), float(matrix[5]), float(matrix[6])),
		Vector3(float(matrix[8]), float(matrix[9]), float(matrix[10])))
	return Transform3D(basis, Vector3(float(matrix[3]), float(matrix[7]), float(matrix[11])))


func _begin_pose() -> void:
	if _pose_index >= _poses.size():
		_finish()
		return
	var pose: Dictionary = _poses[_pose_index]
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.current = true
	_camera.fov = float(pose.camera.fov)
	_camera.look_at_from_position(_vec(pose.camera.eye), _vec(pose.camera.look_at), _vec(pose.camera.up))
	_wait = int(_config.get("frames_per_pose", 4))


func _process(_delta: float) -> bool:
	if _fail_code != 0:
		quit(_fail_code)
		return true
	if _viewport == null or _poses.is_empty() or not _loaded:
		return false
	if _wait > 0:
		_wait -= 1
		return false
	if _pose_index >= _poses.size():
		return false
	_shoot()
	_pose_index += 1
	_begin_pose()
	return false


func _shoot() -> void:
	var pose: Dictionary = _poses[_pose_index]
	RenderingServer.force_draw()
	var image: Image = _viewport.get_texture().get_image()
	if image == null or image.is_empty():
		_fail("image", 74)
		return
	# The viewport readback is already sRGB-encoded; converting again would wash the
	# frame out (measured on this box 2026-12-10).
	image.convert(Image.FORMAT_RGBA8)
	var png := image.save_png_to_buffer()
	var path := str(_config.output).path_join(str(pose.id) + ".png")
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		_fail("write", 73)
		return
	file.store_buffer(png)
	file.close()
	_frames.append({"id": str(pose.id), "path": path, "bytes": png.size(),
		"sha256": _sha(png), "width": image.get_width(), "height": image.get_height()})


## ---- Starfield BTD terrain source -------------------------------------------
## The second terrain data source behind the same "near terrain" interface: instead of a
## `terrain.land_layers` document this reads the three files the Starfield exterior builder
## emits — a BTD-height mesh, a per-sample material index grid and the base-colour pages —
## and draws them with one two-layer shader. Pins are bytes+sha256 like every other input.

const BTD_TERRAIN_SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D index_tex : filter_nearest;
uniform sampler2D weight_tex : filter_linear;
uniform sampler2D tex0 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex1 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex2 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex3 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex4 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex5 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex6 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float grid_size = 640.0;
uniform float world_origin = -200.0;
uniform float sample_step = 0.78125;
uniform float tiling = 10.0;
varying vec3 wp;
vec3 pick(float idx, vec2 uv) {
	vec3 c = texture(tex0, uv).rgb;
	if (idx > 0.5) { c = texture(tex1, uv).rgb; }
	if (idx > 1.5) { c = texture(tex2, uv).rgb; }
	if (idx > 2.5) { c = texture(tex3, uv).rgb; }
	if (idx > 3.5) { c = texture(tex4, uv).rgb; }
	if (idx > 4.5) { c = texture(tex5, uv).rgb; }
	if (idx > 5.5) { c = texture(tex6, uv).rgb; }
	return c;
}
void vertex() { wp = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
void fragment() {
	// Godot Z = -native Y, so the native ground plane is (wp.x, -wp.z).
	vec2 native = vec2(wp.x, -wp.z);
	vec2 idx_uv = (native - vec2(world_origin)) / (sample_step * grid_size);
	vec4 layers = texture(index_tex, idx_uv);
	// Layer indices stay per-sample, but the blend weight is read from its own linearly filtered
	// page so the two materials cross-fade between samples instead of stepping between squares.
	float weight = texture(weight_tex, idx_uv).r;
	vec2 uv_tile = native / tiling;
	vec3 albedo = mix(pick(floor(layers.r * 255.0 + 0.5), uv_tile),
		pick(floor(layers.g * 255.0 + 0.5), uv_tile * 1.7), weight);
	// Lit by the scene's sun like the objects: the terrain no longer carries its own light
	// direction, so shadows and brightness stay consistent across both inputs.
	vec3 n = normalize(cross(dFdx(wp), dFdy(wp)));
	if (dot(n, CAMERA_POSITION_WORLD - wp) < 0.0) { n = -n; }
	NORMAL = normalize((VIEW_MATRIX * vec4(n, 0.0)).xyz);
	ALBEDO = albedo;
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""

var _btd_heights: PackedFloat32Array = PackedFloat32Array()
var _btd_grid: Dictionary = {}


func _load_btd_terrain(cfg: Dictionary) -> Dictionary:
	var mesh_pin: Dictionary = cfg.get("mesh", {})
	var index_pin: Dictionary = cfg.get("index", {})
	var heights_pin: Dictionary = cfg.get("heights", {})
	var grid: Dictionary = cfg.get("grid", {})
	var mesh_raw := _pinned(mesh_pin, "btd_mesh")
	if mesh_raw.is_empty():
		return {}
	var index_raw := _pinned(index_pin, "btd_index")
	if index_raw.is_empty():
		return {}
	var weight_raw := _pinned(cfg.get("weight", {}), "btd_weight")
	if weight_raw.is_empty():
		return {}
	var heights_raw := _pinned(heights_pin, "btd_heights")
	if heights_raw.is_empty():
		return {}
	var width := int(grid.get("width", 640))
	var height := int(grid.get("height", 640))
	if index_raw.size() != width * height * 4 or heights_raw.size() != width * height * 4:
		_fail("btd_grid_size", 65)
		return {}
	# Vertex stream: <u32 vcount><u32 tcount><f32 xyz...><f32 uv...><u32 idx...>, already in
	# the y-up frame this script works in (the builder emits Godot axes).
	if mesh_raw.size() < 8:
		_fail("btd_mesh_size", 65)
		return {}
	var vertex_count := mesh_raw.decode_u32(0)
	# The stream header counts triangles, like the builder's mesh bins; the index array is
	# three u32 per triangle.
	var index_count := mesh_raw.decode_u32(4) * 3
	# The stream is block-oriented, not interleaved: 3 floats of position per vertex, then
	# 2 floats of UV per vertex, then one u32 per index.
	var uv_base := 8 + vertex_count * 12
	var index_base := uv_base + vertex_count * 8
	var stride := index_base + index_count * 4
	if vertex_count < 3 or index_count < 3 or mesh_raw.size() < stride:
		_fail("btd_mesh_size", 65)
		return {}
	var positions := PackedVector3Array()
	var uvs := PackedVector2Array()
	positions.resize(vertex_count)
	uvs.resize(vertex_count)
	for index in vertex_count:
		var base := 8 + index * 12
		positions[index] = Vector3(mesh_raw.decode_float(base), mesh_raw.decode_float(base + 4),
			mesh_raw.decode_float(base + 8))
		uvs[index] = Vector2(mesh_raw.decode_float(uv_base + index * 8),
			mesh_raw.decode_float(uv_base + index * 8 + 4))
	var indices := PackedInt32Array()
	indices.resize(index_count)
	for index in index_count:
		indices[index] = mesh_raw.decode_u32(index_base + index * 4)
	# Smooth normals by face accumulation: the BTD mesh carries no normal stream.
	var normals := PackedVector3Array()
	normals.resize(vertex_count)
	normals.fill(Vector3.ZERO)
	for triangle in range(0, index_count - 2, 3):
		var a := indices[triangle]
		var b := indices[triangle + 1]
		var c := indices[triangle + 2]
		if a >= vertex_count or b >= vertex_count or c >= vertex_count:
			continue
		var face := (positions[b] - positions[a]).cross(positions[c] - positions[a])
		normals[a] += face
		normals[b] += face
		normals[c] += face
	for index in vertex_count:
		var n := normals[index]
		normals[index] = n.normalized() if n.length_squared() > 1e-12 else Vector3.UP
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = positions
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var material := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = BTD_TERRAIN_SHADER
	material.shader = shader
	var image := Image.create_from_data(width, height, false, Image.FORMAT_RGBA8, index_raw)
	if image == null or image.is_empty():
		_fail("btd_index_image", 65)
		return {}
	material.set_shader_parameter("index_tex", ImageTexture.create_from_image(image))
	if weight_raw.size() != width * height:
		_fail("btd_weight_size", 65)
		return {}
	var weight_image := Image.create_from_data(width, height, false, Image.FORMAT_R8, weight_raw)
	if weight_image == null or weight_image.is_empty():
		_fail("btd_weight_image", 65)
		return {}
	material.set_shader_parameter("weight_tex",
		ImageTexture.create_from_image(weight_image))
	var pages: Array = cfg.get("materials", [])
	for slot in mini(pages.size(), 7):
		var page_raw := _pinned(pages[slot], "btd_material")
		if page_raw.is_empty():
			return {}
		var page := Image.new()
		if page.load_dds_from_buffer(page_raw) != OK:
			_fail("btd_material_dds", 65)
			return {}
		material.set_shader_parameter("tex%d" % slot, ImageTexture.create_from_image(page))
	material.set_shader_parameter("grid_size", float(width))
	material.set_shader_parameter("world_origin", float(grid.get("worldOrigin", -200.0)))
	material.set_shader_parameter("sample_step", float(grid.get("sampleStep", 0.78125)))
	material.set_shader_parameter("tiling", float(grid.get("tiling", 10.0)))
	material.set_shader_parameter("ambient", float(grid.get("ambient", 0.45)))
	var node := MeshInstance3D.new()
	node.name = "btd_terrain"
	node.mesh = mesh
	node.material_override = material
	_world.add_child(node)
	_btd_heights.resize(width * height)
	for index in width * height:
		_btd_heights[index] = heights_raw.decode_float(index * 4)
	_btd_grid = {"width": width, "height": height,
		"worldOrigin": float(grid.get("worldOrigin", -200.0)),
		"sampleStep": float(grid.get("sampleStep", 0.78125))}
	return {"cells": int(grid.get("cells", 25)), "surfaces": 1}


## Ground offset for one instance: the BTD surface is a regular grid of native (x, y) samples
## with the height in native z, sampled bilinearly at the same (x, -y) convention the land path
## uses so the object grounding code stays one branch.
func _btd_ground_offset(x: float, y: float) -> float:
	if _btd_heights.is_empty() or _btd_grid.is_empty():
		return 0.0
	var width := int(_btd_grid.width)
	var height := int(_btd_grid.height)
	var origin := float(_btd_grid.worldOrigin)
	var step := float(_btd_grid.sampleStep)
	var gx := (x - origin) / step
	var gy := (-y - origin) / step
	if gx < 0.0 or gy < 0.0 or gx > float(width - 1) or gy > float(height - 1):
		return 0.0
	var x0 := int(floor(gx))
	var y0 := int(floor(gy))
	var x1 := mini(x0 + 1, width - 1)
	var y1 := mini(y0 + 1, height - 1)
	var fx := gx - float(x0)
	var fy := gy - float(y0)
	var h00 := _btd_heights[y0 * width + x0]
	var h10 := _btd_heights[y0 * width + x1]
	var h01 := _btd_heights[y1 * width + x0]
	var h11 := _btd_heights[y1 * width + x1]
	return lerp(lerp(h00, h10, fx), lerp(h01, h11, fx), fy)


func _pinned(pin: Dictionary, code: String) -> PackedByteArray:
	var path := str(pin.get("path", ""))
	var expected := int(pin.get("bytes", -1))
	if path.is_empty() or expected < 0:
		_fail(code + "_pin", 65)
		return PackedByteArray()
	var raw := _read(path, expected, 268435456)
	if raw.is_empty() or _sha(raw) != str(pin.get("sha256", "")):
		_fail(code + "_pin", 65)
		return PackedByteArray()
	return raw


func _finish() -> void:
	var receipt := {"schema": RECEIPT_SCHEMA, "ok": true,
		"device": {"name": RenderingServer.get_video_adapter_name(),
			"driver": RenderingServer.get_current_rendering_driver_name(),
			"method": RenderingServer.get_current_rendering_method()},
		"viewport": {"width": int(_config.resolution.width), "height": int(_config.resolution.height)},
		"terrain": _terrain, "objects": _objects, "frames": _frames,
		"color_space": "sRGB as read back; no second encoding",
		"scope": "near terrain from the configured source (terrain.land_layers or the Starfield BTD grid) plus scene-package objects, one frame per pose"}
	var file := FileAccess.open(str(_config.output).path_join("capture.json"), FileAccess.WRITE)
	file.store_string(JSON.stringify(receipt, " ", false))
	file.close()
	quit(0)


func _fail(code: String, exit_code: int) -> void:
	_fail_code = exit_code
	var detail := {"schema": RECEIPT_SCHEMA, "ok": false, "code": code, "detail": _fail_detail}
	var output := str(_config.get("output", ""))
	if not output.is_empty() and DirAccess.dir_exists_absolute(output):
		var file := FileAccess.open(output.path_join("failed.json"), FileAccess.WRITE)
		if file != null:
			file.store_string(JSON.stringify(detail, " ", false))
			file.close()
	push_error("exterior view failed: " + code)
	quit(exit_code)


func _vec(a: Array) -> Vector3:
	return Vector3(float(a[0]), float(a[1]), float(a[2]))


func _read(path: String, expected: int, limit: int) -> PackedByteArray:
	if expected < 0 or expected > limit:
		return PackedByteArray()
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return PackedByteArray()
	var bytes := file.get_buffer(expected)
	file.close()
	if bytes.size() != expected:
		return PackedByteArray()
	return bytes


func _sha(bytes: PackedByteArray) -> String:
	var context := HashingContext.new()
	context.start(HashingContext.HASH_SHA256)
	context.update(bytes)
	return context.finish().hex_encode()


func _unhex(text: String) -> PackedByteArray:
	return text.hex_decode() if text.length() % 2 == 0 else PackedByteArray()

