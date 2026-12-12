extends SceneTree
## Exterior view: near LAND ground plus a scene package of placed objects, one frame per
## pose. Game-agnostic by construction: the terrain comes from a `terrain.land_layers`
## document (any game the xEdit command covers), the objects from a scene package, and the
## only per-game input is the package's own coordinate contract (z-up) which this script
## rotates into the terrain module's y-up frame.
##
## Inputs are pinned by bytes and sha256; the receipt records what was actually drawn.

const ExteriorTwoLayer = preload("res://exterior_two_layer.gd")
const SignedNormalTexture = preload("res://signed_normal_texture.gd")
const JsonAdmission = preload("res://scene_json_admission.gd")
const LodRingLayer = preload("res://lod_ring_layer.gd")
const WaterLayer = preload("res://exterior_water_layer.gd")
const OverviewColor = preload("res://exterior_overview_color.gd")
const ObjectLOD = preload("res://exterior_object_lod.gd")
const TreeLOD=preload("res://exterior_tree_lod.gd")
const TextureUpload = preload("res://scene_texture_upload.gd")

const SCHEMA := "bgs-scene-exterior-view/v1"
const RECEIPT_SCHEMA := "bgs-scene-exterior-view-result/v1"
# Ground contact is a small preview correction, not a replacement for authored Z.
# The observed FO4 LAND vs LOD seam error reaches 68 BU; allow one 8-BU step past it.
const FO4_LAND_CONTACT_TOLERANCE_BU := 72.0
# About one BTD LOD0 sample spacing (0.78125 m); retain larger authored separations.
const STARFIELD_BTD_CONTACT_TOLERANCE_M := 0.75

const OBJECT_SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D diffuse_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D opacity_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D normal_tex : filter_linear_mipmap, repeat_enable;
uniform vec2 uv_scale = vec2(1.0, 1.0);
uniform vec2 uv_offset = vec2(0.0, 0.0);
uniform bool alpha_cut = false;
uniform float alpha_threshold = 0.5;
uniform bool has_opacity = false;
uniform bool has_normal = false;
uniform bool sampled_normal_debug = false;
uniform vec2 normal_uv_scale = vec2(1.0);
uniform vec2 normal_uv_offset = vec2(0.0);
uniform bool normal_uv2 = false;
uniform bool use_clump_tint = false;
uniform vec2 grass_fade = vec2(7000.0,8750.0);
varying vec3 clump_tint;
uniform float normal_strength = 1.0;
uniform vec3 tint = vec3(1.0);
varying vec3 world_pos;
void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	clump_tint = COLOR.rgb;
}
void fragment() {
	if (use_clump_tint) {
		float dist = distance(world_pos.xz, CAMERA_POSITION_WORLD.xz);
		float dither = fract(sin(dot(floor(FRAGCOORD.xy),vec2(12.9898,78.233)))*43758.5453);
		if (dist >= grass_fade.y || (dist>grass_fade.x && dither < smoothstep(grass_fade.x,grass_fade.y,dist))) discard;
	}
	vec2 uv = vec2(UV) * uv_scale + uv_offset;
	vec4 sampled = texture(diffuse_tex, uv);
	if (alpha_cut) {
		// Starfield keeps leaf/branch cut-out in its own `_opacity` page rather than in the
		// colour page's alpha channel, so the cut reads that map when the package provides one.
		// TES5/FO4 foliage has no separate page: the coverage is the colour page's own alpha.
		float coverage = has_opacity ? texture(opacity_tex, uv).r : sampled.a;
		if (coverage < alpha_threshold) {
			discard;
		}
	}
	// Light from the geometric face normal, oriented toward the camera. A package's authored
	// shading frame is not trustworthy -- stale normals black whole surfaces out -- and with
	// culling off a foliage card's back face would otherwise receive no light at all.
	// NORMAL is view space in the fragment stage, so the world-space face is transformed once.
	vec3 face = normalize(cross(dFdx(world_pos), dFdy(world_pos)));
	if (dot(face, normalize(CAMERA_POSITION_WORLD - world_pos)) < 0.0) {
		face = -face;
	}
	NORMAL = normalize((VIEW_MATRIX * vec4(face, 0.0)).xyz);
	vec3 debug_ts = vec3(0.0,0.0,1.0);
	if (has_normal) {
		vec2 normal_uv = (normal_uv2 ? UV2 : UV) * normal_uv_scale + normal_uv_offset;
		vec2 xy = (texture(normal_tex, normal_uv).rg * 2.0 - 1.0) * normal_strength;
		float z = sqrt(max(1.0 - dot(xy, xy), 0.0));
		debug_ts = vec3(xy,z);
		vec3 base_n = normalize(NORMAL);
		vec3 t = TANGENT - base_n * dot(TANGENT, base_n);
		if (dot(t,t) > 0.000001) {
			t = normalize(t);
			vec3 b = cross(base_n,t);
			if (dot(b, BINORMAL) < 0.0) { b = -b; }
			NORMAL = normalize(t * xy.x + b * xy.y + base_n * z);
		}
	}
	ALBEDO = (use_clump_tint ? clump_tint : vec3(1.0)) * sampled.rgb * tint;
	if (sampled_normal_debug) { ALBEDO = vec3(0.0); EMISSION = clamp(debug_ts * 0.5 + 0.5,0.0,1.0); }
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""

var _config: Dictionary = {}
var _poses: Array = []
var _started: int = 0
var _viewport: SubViewport
var _world: Node3D
const CameraClearance = preload("res://exterior_camera_clearance.gd")
var _camera: Camera3D
var _occluder_bounds: Array = []
var _pose_index: int = 0
var _wait: int = 0
var _frames: Array = []
var _pose_started_us: int = 0
var _ready_ms: float = 0.0
var _applied_camera: Dictionary = {}
var _pose_ground: Dictionary = {}
var _ground_meshes: Array[MeshInstance3D] = []
var _stream_object_lod: Dictionary = {}
var _stream_tree_lod: Dictionary = {}
var _stream_grass: Dictionary = {}
var _stream_grass_frame: Dictionary = {}
var _grass_settings: Dictionary = {}
var _stream_directory := ""
var _stream_cell_roots: Dictionary = {}
var _stream_pending: Dictionary = {}
var _stream_ring_materials: Array[ShaderMaterial] = []
var _stream_mask: ImageTexture
var _stream_skirts: Node3D
var _stream_seq := 0
var _terrain: Dictionary = {}
var _terrain_source: String = "land_layers"
var _object_shader: Shader
var _object_blend_shaders: Dictionary = {}
var _two_layer_shader: Shader
var _layered_for_poses: Array[ShaderMaterial] = []
var _debug_normals_for_poses: Array[ShaderMaterial] = []
var _surface_cache: Dictionary = {}
var _material_cache: Dictionary = {}
var _terrain_cells: Dictionary = {}
var _objects: Dictionary = {}
var _textures: Dictionary = {}
var _package_dir: String = ""
var _images: Dictionary = {}
var _package_images: Dictionary = {}
var _package_signed_normals: Dictionary = {}
var _owned_normal_rids: Array[RID] = []
var _enable_starfield_normals := false
var _fail_code: int = 0
var _loaded: bool = false
var _fail_detail: Dictionary = {}
var _page_source: String = ""
var _page_mips: int = 0
var _page_mipmaps: int = 0
var _page_normals: Dictionary = {}
var _normal_pages: int = 0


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
	_stream_directory = str(_config.get("stream_control", ""))
	if _poses.is_empty() and _stream_directory.is_empty():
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
	RenderingServer.viewport_set_measure_render_time(_viewport.get_viewport_rid(), true)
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
	if _config.has("world_overview"):
		env.background_mode = Environment.BG_COLOR
		env.background_color = Color(0.10,0.16,0.24)
	else:
		env.background_mode = Environment.BG_SKY
	var sky := Sky.new()
	var material := ProceduralSkyMaterial.new()
	material.sky_top_color = Color(0.29, 0.47, 0.74)
	material.sky_horizon_color = Color(0.76, 0.82, 0.88)
	material.ground_bottom_color = Color(0.24, 0.22, 0.19)
	material.ground_horizon_color = Color(0.64, 0.65, 0.62)
	if str(_config.get("terrain", {}).get("far_field", "")) == "procedural_backdrop":
		# Colour-only horizon below the finite authored terrain, never presented as stock mesh.
		material.ground_bottom_color = Color(0.59, 0.54, 0.47)
		material.ground_horizon_color = Color(0.76, 0.82, 0.88)
	sky.sky_material = material
	env.sky = sky
	# A pure sky ambient paints every shadowed face blue, which is what the first lit exteriors
	# looked like. Keep most of the sky's colour but blend it toward a neutral daylight grey.
	var ambient_rgb: Array = _config.get("ambient_color", [0.68, 0.71, 0.76])
	var ambient_colour := Color(float(ambient_rgb[0]), float(ambient_rgb[1]),
		float(ambient_rgb[2]))
	var ambient_energy := float(_config.get("ambient_energy", 0.55))
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_sky_contribution = float(_config.get("ambient_sky_contribution", 0.6))
	env.ambient_light_color = ambient_colour
	env.ambient_light_energy = ambient_energy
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
	sun.light_energy = float(sun_cfg.get("energy", _config.get("sun_energy", 1.8)))
	var colour: Array = sun_cfg.get("color", [1.0, 0.96, 0.88])
	sun.light_color = Color(float(colour[0]), float(colour[1]), float(colour[2]))
	# Shadow reach follows the near block: beyond it the cascade would only cost fill rate.
	# TES5/FO4 world units are ~1.4 cm, Starfield's are metres, so one default cannot serve both:
	# 420 BU would be a 6 m shadow box in Skyrim (nothing casts), and 15000 would be 15 km on
	# Eleos (every texel a building). The job can always pin `shadow_distance`.
	var default_shadow_distance := 420.0
	if str(_config.get("terrain", {}).get("source", "land_layers")) != "btd_surface":
		default_shadow_distance = 15000.0
	sun.shadow_enabled = bool(sun_cfg.get("shadows", true))
	sun.directional_shadow_max_distance = float(
		sun_cfg.get("shadow_distance", default_shadow_distance))
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
	sun.directional_shadow_blend_splits = true
	_world.add_child(sun)
	# fo4-world's ring/near shaders are self-lit from one shared tuple; hand them the same sun the
	# objects use so the three layers cannot drift apart. They own those materials, we only set it.
	# Contract (fo4-world, 2026-12-10): world-space y-up unit vector pointing AT the sun, sun
	# colour x energy, and the ambient sky colour -- all three linear RGB, at most ~1.5 each.
	var to_sun := sun.transform.basis.z.normalized()
	var sun_linear := Vector3(sun.light_color.r, sun.light_color.g, sun.light_color.b) \
		* sun.light_energy
	var ambient_linear := Vector3(ambient_colour.r, ambient_colour.g, ambient_colour.b) \
		* ambient_energy
	# Dynamic lookup: the setter lives in fo4-world's branch of lod_ring_layer.gd, so this file
	# must still load against a tree that has not merged it yet.
	var setter := Callable(LodRingLayer, "set_scene_light")
	if setter.is_valid():
		setter.call(to_sun, sun_linear, ambient_linear)


func _load_water() -> void:
	var report := _attach_water(_world, _config.get("water_planes", {}))
	if not report.is_empty() and _fail_code == 0:
		_terrain["water_planes"] = report


func _attach_water(parent: Node3D, spec: Dictionary) -> Dictionary:
	if spec.is_empty():
		return {}
	var raw := _pinned(spec, "water_planes")
	if _fail_code != 0:
		return {}
	var admitted := JsonAdmission.new().admit(raw, 268435456)
	if not admitted.ok:
		_fail("water_planes_json", 65)
		return {}
	var report := WaterLayer.attach(parent, admitted.value)
	if not report.ok:
		_fail_detail = report
		_fail("water_planes_schema", 65)
		return {}
	return report


func _load() -> void:
	if not _stream_directory.is_empty():
		_stream_load()
		return
	var terrain_cfg: Dictionary = _config.get("terrain", {})
	_terrain_source = str(terrain_cfg.get("source", "land_layers"))
	if _terrain_source == "btd_surface":
		_terrain = _load_btd_terrain(terrain_cfg)
		if _fail_code != 0:
			return
		_load_water()
		if _fail_code != 0:
			return
		if _config.has("package_stream"):
			_package_stream = str(_config["package_stream"])
			return
		_objects = _load_object_packages()
		if _fail_code != 0:
			return
		if bool(_config.get("release_packages_on_load", false)):
			var ready := FileAccess.open(str(_config["output"]).path_join("packages-loaded"), FileAccess.WRITE)
			if ready == null:
				_fail("package_release_receipt", 65)
				return
			ready.store_string("loaded\n")
			ready.close()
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
	var pages := _resolved_pages(doc, int(_config.get("terrain_page_size", 128)))
	var blend_quadrant_bases := bool(terrain_cfg.get("blend_quadrant_bases", false))
	var cells := LodRingLayer.near_cells_from_land_layers(doc, pages, _page_normals, blend_quadrant_bases)
	var normal_mapped_cells := 0
	for cell in cells.values():
		if not str(cell.surfaces[0].normal_page).is_empty():
			normal_mapped_cells += 1
		if not _images.has("exterior_neutral_ground") and cell.surfaces.any(
				func(surface): return surface.page == "exterior_neutral_ground"):
			_placeholder_pages({}, int(_config.get("terrain_page_size", 128)))
	if cells.is_empty():
		_fail("land_cells", 65)
		return
	var report := []
	if not bool(_config.get("hide_near_geometry", false)):
		var block_native := _near_block_rect(cells)
		var block_rect: Array = []
		if block_native.size() == 4:
			block_rect = [float(block_native[0]), float(block_native[1]),
				-float(block_native[3]), -float(block_native[2])]
		report = LodRingLayer.add_near(_world, cells, _images, 1024.0, true, {}, block_rect)
	_terrain_cells = cells
	_terrain = {"cells": cells.size(), "surfaces": report.size(),
		"pages": _images.size(), "page_source": _page_source,
		"page_mipmaps": _page_mipmaps, "page_mips": _page_mips,
		"normal_pages": _normal_pages, "normal_mapped_cells": normal_mapped_cells,
		"blend_quadrant_bases": blend_quadrant_bases}
	var ring := _load_lod_ring(cells)
	if not ring.is_empty():
		_terrain["ring"] = ring
	if _config.has("object_lod"):
		var object_lod := _pinned(_config.object_lod,"object_lod")
		if _fail_code != 0:
			return
		_terrain["object_lod"] = ObjectLOD.attach(_world,object_lod,_stream_object_lod,not _stream_directory.is_empty())
		if not _terrain["object_lod"].ok:
			_fail_detail = _terrain["object_lod"]
			_fail("object_lod",65)
			return
	_mount_tree_lod()
	_apply_debug_colors()
	_load_water()
	if _fail_code != 0:
		return

	_objects = _load_object_packages()
	if _fail_code != 0:
		return
	if _config.has("grass") and not bool(_config.get("hide_near_geometry",false)):
		_terrain["grass"] = _load_grass(_config.grass)
		if _fail_code != 0:
			return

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


## Far LOD4 ring: one `inspect-land` envelope per terrain tile, clipped to the outside of the
## near block through LodRingLayer.ring_mesh. Absent `lod_ring` keeps near-only behaviour, so
## jobs that predate the ring are unchanged.
##
## Tile placement facts (measured against the 0.31 LAND rows, median |d| 0 BU): a level-4 tile
## covers 4x4 cells, its logical name carries cell coordinates that are multiples of 4, and the
## tile's source_world matrix scales the 0..4096 local span up by 4. Height comes from local Z;
## the Godot frame is y-up, so world Y = local Z * sz and world Z = -(tile Y + local Y * sy).
## Investigation aid: flat-tint the near ground and/or the ring so a boundary pixel can be
## attributed to a layer. Inert unless the job config sets debug_near_color/debug_ring_color.
func _apply_debug_colors() -> void:
	var near_color = _config.get("debug_near_color")
	var ring_color = _config.get("debug_ring_color")
	if near_color == null and ring_color == null:
		return
	_tint_subtree(_world, near_color, "NEAR_")
	_tint_subtree(_world, ring_color, "LOD")


func _tint_subtree(node: Node, color, prefix: String) -> void:
	for child in node.get_children():
		if color != null and str(child.name).begins_with(prefix) and child is MeshInstance3D:
			var material: Material = (child as MeshInstance3D).get_surface_override_material(0)
			if material == null:
				material = (child as MeshInstance3D).mesh.surface_get_material(0) \
					if (child as MeshInstance3D).mesh != null else null
			if material is ShaderMaterial:
				(material as ShaderMaterial).set_shader_parameter("debug_color",
					Color(float(color[0]), float(color[1]), float(color[2]), 1.0))
		_tint_subtree(child, color, prefix)


## Nested LOD ladder: level i is cut outside its `footprint` (the previous level's world rect or,
## for the finest level, the near block), and its clipped boundary is stitched onto the previous
## level's outer edge profile so the two heightfields meet without a step.
#: Levels that declared pages but resolved none, recorded in the ring receipt as page_gaps.
var _ring_page_gaps: Array = []


func _load_lod_ring_levels(near_cells: Dictionary) -> Dictionary:
	var ring_cfg: Dictionary = _config.get("lod_ring", {})
	var levels: Array = ring_cfg.get("levels", [])
	var loaded_textures := 0
	var pages_seen: Dictionary = {}
	for level_cfg in levels:
		for page in level_cfg.get("textures", []):
			var name := str(page.get("name", page.get("page", "")))
			if pages_seen.has(name):
				continue
			if _load_ring_page(page):
				pages_seen[name] = true
				loaded_textures += 1
	if _images.has("exterior_neutral_ground"):
		pass
	var near_heights: Dictionary = {}
	for key in near_cells.keys():
		near_heights[key] = near_cells[key].get("heights", [])
	var expected := _near_block_rect(near_cells)
	var skipped: Array = []
	var level_reports: Array = []
	var ring_page_gaps: Array = _ring_page_gaps
	var profiles: Array = []
	var previous_rect: Array = []
	var previous_native: Array = []
	var occupied: Array = []
	var color_bands: Array = []
	var drawn := 0
	var triangles_in := 0
	var inside := 0
	var skirt_triangles := 0
	for index in levels.size():
		var level_cfg: Dictionary = levels[index]
		var footprint: Array = level_cfg.get("footprint", [])
		if footprint.size() != 4:
			_fail_detail = {"level": int(level_cfg.get("level", 0)), "footprint": footprint}
			_fail("footprint_degenerate", 65)
			return {}
		var ring_rect := [float(footprint[0]), float(footprint[1]),
			-float(footprint[3]), -float(footprint[2])]
		if float(ring_rect[1]) - float(ring_rect[0]) <= 0.0 \
				or float(ring_rect[3]) - float(ring_rect[2]) <= 0.0:
			_fail_detail = {"level": int(level_cfg.get("level", 0)), "footprint": footprint}
			_fail("footprint_degenerate", 65)
			return {}
		if index == 0:
			if not _stream_directory.is_empty():
				# Fixed fallback terrain must initially cover the entire moving window.
				ring_rect = []
			elif expected.is_empty() or not _rect_matches(ring_rect, expected):
				_fail_detail = {"footprint": footprint, "ring_rect": ring_rect,
					"near_block_rect": expected}
				_fail("footprint_degenerate", 65)
				return {}
			else:
				# Finite LAND occupies Godot XZ; the native expected rectangle has the opposite Z sign.
				occupied.append(ring_rect)
		elif not previous_native.is_empty() and not _rect_matches(ring_rect, previous_native):
			_fail_detail = {"level": int(level_cfg.get("level", 0)), "footprint": footprint,
				"previous_world_rect": previous_native}
			_fail("levels_mismatch", 65)
			return {}
		var tiles := _load_ring_tiles(level_cfg, skipped)
		if tiles.is_empty():
			continue
		var stitch_enabled: bool = bool(ring_cfg.get("stitch_boundary", true))
		var feather_bu: float = float(ring_cfg.get("feather_bu", 1024.0))
		# Never inset this cut: overlapping heightfields can cross even with depth testing.
		# Cover the vertical gap at coarser joins without expanding their horizontal coverage.
		var stitch_near: bool = bool(ring_cfg.get("stitch_near", true))
		var stitch_here: bool = stitch_near if index == 0 else stitch_enabled
		var report: Array = LodRingLayer.add_ring(_world, tiles, ring_rect, _images,
			near_heights if (index == 0 and stitch_here) else {}, false,
			profiles if stitch_here else [], feather_bu if stitch_here else 0.0,
			256.0, LodRingLayer.LOD_SKIRT_DEPTH_BU if index == 0 else 0.0, occupied if index > 0 else [])
		occupied.append_array(LodRingLayer.tile_rectangles(tiles))
		color_bands.append(tiles)
		var level_drawn := 0
		var level_in := 0
		var level_inside := 0
		var level_skirts := 0
		for row in report:
			level_drawn += int(row.get("triangles_drawn", 0))
			level_in += int(row.get("triangles_in", 0))
			level_inside += int(row.get("triangles_inside", 0))
			level_skirts += int(row.get("skirt_triangles", 0))
		skirt_triangles += level_skirts
		drawn += level_drawn
		triangles_in += level_in
		inside += level_inside
		level_reports.append({"level": int(level_cfg.get("level", 0)),
			"tiles": tiles.size(), "triangles_in": level_in,
			"triangles_drawn": level_drawn, "triangles_inside": level_inside,
			"skirt_triangles": level_skirts,
			"pages": level_cfg.get("textures", []).size(),
			"page_gaps": _ring_page_gaps.filter(func(gap): return int(gap.get("level", -1)) == int(level_cfg.get("level", 0))),
			"unified_page": str(level_cfg.get("unified_page", "")),
			"footprint": footprint})
		var world_rect: Array = level_cfg.get("world_rect", [])
		if world_rect.size() == 4:
			previous_native = world_rect
			previous_rect = [float(world_rect[0]), float(world_rect[1]),
				-float(world_rect[3]), -float(world_rect[2])]
			profiles = LodRingLayer.edge_profiles(tiles, previous_rect)
		else:
			previous_native = []
			profiles = []
	if inside != 0:
		_fail_detail = {"triangles_inside": inside}
		_fail("lod_ring_inside_near_block", 65)
		return {}
	if _config.has("world_overview"):
		_terrain["overview_color"] = OverviewColor.attach(_world,color_bands,_images)
		if not _terrain["overview_color"].ok:
			_fail_detail = _terrain["overview_color"]
			_fail("world_overview_color",65)
			return {}
	var first_footprint: Array = levels[0].get("footprint", []) if not levels.is_empty() else []
	return {"levels": level_reports, "page_gaps": _ring_page_gaps,
		"tiles": int(_peek_ring_tile_count(levels)), "tiles_loaded": int(_peek_ring_tile_count(levels)),
		"textures": loaded_textures, "triangles_in": triangles_in, "triangles_drawn": drawn,
		"triangles_inside": inside, "skirt_triangles": skirt_triangles, "footprint": first_footprint,
		"skipped": skipped, "stitch": "exact-cut-with-coarse-fallback"}


func _peek_ring_tile_count(levels: Array) -> int:
	var total := 0
	for level_cfg in levels:
		total += (level_cfg.get("tiles", []) as Array).size()
	return total


func _load_ring_page(page: Dictionary) -> bool:
	var name := str(page.get("name", page.get("page", "")))
	var raw_page := _read(str(page.get("path", "")), int(page.get("bytes", 0)), 33554432)
	if raw_page.is_empty() or _sha(raw_page) != str(page.get("sha256", "")):
		return false
	var image := Image.new()
	var ok := false
	var format := str(page.get("format", "")).to_lower()
	var is_dds := format == "dds" or (format == "" and name.to_lower().ends_with(".dds"))
	if is_dds:
		ok = image.load_dds_from_buffer(raw_page) == OK and image.get_width() > 0
	else:
		ok = image.load_png_from_buffer(raw_page) == OK and image.get_width() > 0
	if not ok:
		return false
	if not image.is_compressed() and not image.has_mipmaps():
		image.generate_mipmaps()
	_images[name] = ImageTexture.create_from_image(image)
	return true


func _load_ring_tiles(level_cfg: Dictionary, skipped: Array) -> Dictionary:
	var fallback_page := "exterior_neutral_ground" if _images.has("exterior_neutral_ground") else ""
	var unified_page := str(level_cfg.get("unified_page", ""))
	if not unified_page.is_empty() and not _images.has(unified_page):
		unified_page = ""
	var tiles: Dictionary = {}
	for entry in level_cfg.get("tiles", []):
		var tile_name := str(entry.get("tile", ""))
		var origin := _tile_origin(str(entry.get("logical_path", "")))
		if origin.is_empty():
			skipped.append("%s:no_origin" % tile_name)
			continue
		var raw_tile := _read(str(entry.get("path", "")), int(entry.get("bytes", 0)), 33554432)
		if raw_tile.is_empty() or _sha(raw_tile) != str(entry.get("sha256", "")):
			skipped.append("%s:pin" % tile_name)
			continue
		var admitted := JsonAdmission.new().admit(raw_tile, 33554432)
		if not admitted.ok:
			skipped.append("%s:json" % tile_name)
			continue
		var data: Dictionary = admitted.value.get("data", {})
		var positions: Array = data.get("positions", [])
		var uvs: Array = data.get("uvs", [])
		var indices: Array = data.get("indices", [])
		if positions.is_empty() or indices.is_empty() or uvs.size() != positions.size():
			skipped.append("%s:geometry" % tile_name)
			continue
		var matrix: Array = data.get("source_world_matrix_row_major", [])
		var sx := 1.0
		var sy := 1.0
		var sz := 1.0
		if matrix.size() == 16:
			sx = float(matrix[0])
			sy = float(matrix[5])
			sz = float(matrix[10])
		var world: Array = []
		world.resize(positions.size())
		for i in positions.size():
			var p: Array = positions[i]
			world[i] = [float(origin[0]) + float(p[0]) * sx, float(p[2]) * sz,
				-(float(origin[1]) + float(p[1]) * sy)]
		var keys: Array = data.get("texture_keys", [])
		var diffuse := ""
		if keys.size() > 0 and keys[0] != null:
			diffuse = str(keys[0])
		if not unified_page.is_empty():
			diffuse = unified_page
		elif diffuse.is_empty() or not _images.has(diffuse):
			diffuse = fallback_page
		var normal := str(entry.get("normal_page", ""))
		if not normal.is_empty() and not _images.has(normal):
			normal = ""
		tiles[tile_name] = {"positions": world, "uvs": uvs, "indices": indices,
			"diffuse": diffuse, "normal": normal}
	# Each tile keeps its own page: TES5/FO4 LOD pages differ a lot per tile (snow / tundra /
	# water), and a per-level "most common page" wipes those materials out. A job may still pin
	# unified_page explicitly; the tile borders are cross-faded in add_ring instead.
	level_cfg["unified_page"] = unified_page
	if tiles.is_empty():
		_fail_detail = {"level": int(level_cfg.get("level", 0)), "skipped": skipped,
			"footprint": level_cfg.get("footprint", [])}
		_fail("lod_ring_no_tiles", 65)
		return {}
	# Per-tile pages are valid without a unified page. If none load, report the degradation
	# and retain the ring geometry and its fallback material.
	var pages_declared: Array = level_cfg.get("textures", [])
	if not pages_declared.is_empty() and not pages_declared.any(func(page):
			return _images.has(str(page.get("name", page.get("page", ""))))):
		_ring_page_gaps.append({"level": int(level_cfg.get("level", 0)),
			"pages_declared": pages_declared.size(), "tiles": tiles.size()})
	return tiles


func _load_lod_ring(near_cells: Dictionary) -> Dictionary:
	var ring_cfg: Dictionary = _config.get("lod_ring", {})
	if ring_cfg.is_empty():
		return {}
	# Discriminator: force the ring's normals to (0,1,0) so a boundary line that disappears is a
	# normal discontinuity and one that stays is geometry.
	LodRingLayer.flat_ring_normals = bool(ring_cfg.get("debug_flat_ring_normals", false))
	if ring_cfg.has("levels"):
		return _load_lod_ring_levels(near_cells)
	return _load_ring_band(ring_cfg, near_cells, _near_block_rect(near_cells), true)


## One clipped LOD band: its own footprint (the rectangle it is cut outside of), its own tiles
## and pages, and its own triangle accounting. `require_near_match` is true only for the band
## that borders the near block.
func _load_ring_band(band: Dictionary, near_cells: Dictionary, expected: Array,
		require_near_match: bool) -> Dictionary:
	var loaded_textures := 0
	for page in band.get("textures", []):
		var name := str(page.get("page", ""))
		var raw_page := _read(str(page.get("path", "")), int(page.get("bytes", 0)), 33554432)
		if raw_page.is_empty() or _sha(raw_page) != str(page.get("sha256", "")):
			continue
		var image := Image.new()
		var ok := false
		var format := str(page.get("format", "")).to_lower()
		var is_dds := format == "dds" or (format == "" and name.to_lower().ends_with(".dds"))
		if is_dds:
			ok = image.load_dds_from_buffer(raw_page) == OK and image.get_width() > 0
		else:
			ok = image.load_png_from_buffer(raw_page) == OK and image.get_width() > 0
		if not ok:
			continue
		image.generate_mipmaps()
		_images[name] = ImageTexture.create_from_image(image)
		loaded_textures += 1
	var fallback_page := ""
	if _images.has("exterior_neutral_ground"):
		fallback_page = "exterior_neutral_ground"
	var footprint: Array = band.get("footprint", [])
	var ring_rect: Array = []
	if footprint.size() == 4:
		ring_rect = [float(footprint[0]), float(footprint[1]),
			-float(footprint[3]), -float(footprint[2])]
	# The footprint must match the near block's own bounding box. A wrong order (e.g.
	# [x0, y0, x1, y1] instead of [x_min, x_max, y_min, y_max]) yields a degenerate rect that
	# silently cuts nothing, so the coarse ring then interleaves with the near ground.
	var degenerate := ring_rect.size() != 4 or float(ring_rect[1]) - float(ring_rect[0]) <= 0.0 \
		or float(ring_rect[3]) - float(ring_rect[2]) <= 0.0
	if degenerate:
		_fail_detail = {"footprint": footprint, "ring_rect": ring_rect, "near_block_rect": expected}
		_fail("footprint_degenerate", 65)
		return {}
	if require_near_match and (expected.is_empty() or not _rect_matches(ring_rect, expected)):
		_fail_detail = {"footprint": footprint, "ring_rect": ring_rect,
			"near_block_rect": expected}
		_fail("footprint_degenerate", 65)
		return {}
	var tiles: Dictionary = {}
	var skipped: Array = []
	for entry in band.get("tiles", []):
		var tile_name := str(entry.get("tile", ""))
		var origin := _tile_origin(str(entry.get("logical_path", "")))
		if origin.is_empty():
			skipped.append("%s:no_origin" % tile_name)
			continue
		var raw_tile := _read(str(entry.get("path", "")), int(entry.get("bytes", 0)), 33554432)
		if raw_tile.is_empty() or _sha(raw_tile) != str(entry.get("sha256", "")):
			skipped.append("%s:pin" % tile_name)
			continue
		var admitted := JsonAdmission.new().admit(raw_tile, 33554432)
		if not admitted.ok:
			skipped.append("%s:json" % tile_name)
			continue
		var data: Dictionary = admitted.value.get("data", {})
		var positions: Array = data.get("positions", [])
		var uvs: Array = data.get("uvs", [])
		var indices: Array = data.get("indices", [])
		if positions.is_empty() or indices.is_empty() or uvs.size() != positions.size():
			skipped.append("%s:geometry" % tile_name)
			continue
		var matrix: Array = data.get("source_world_matrix_row_major", [])
		var sx := 1.0
		var sy := 1.0
		var sz := 1.0
		if matrix.size() == 16:
			sx = float(matrix[0])
			sy = float(matrix[5])
			sz = float(matrix[10])
		var world: Array = []
		world.resize(positions.size())
		for i in positions.size():
			var p: Array = positions[i]
			world[i] = [float(origin[0]) + float(p[0]) * sx, float(p[2]) * sz,
				-(float(origin[1]) + float(p[1]) * sy)]
		var keys: Array = data.get("texture_keys", [])
		var diffuse := ""
		if keys.size() > 0 and keys[0] != null:
			diffuse = str(keys[0])
		if diffuse.is_empty() or not _images.has(diffuse):
			diffuse = fallback_page
		tiles[tile_name] = {"positions": world, "uvs": uvs, "indices": indices,
			"triangle_count": int(data.get("triangle_count", 0)), "diffuse": diffuse, "normal": ""}
	# A band that produced nothing must say so: an empty page table used to load every tile
	# with no material, draw nothing and still report success.
	if tiles.is_empty():
		_fail_detail = {"level": int(band.get("level", 0)), "skipped": skipped,
			"footprint": band.get("footprint", [])}
		_fail("lod_ring_no_tiles", 65)
		return {}
	if loaded_textures == 0 and not (band.get("textures") as Array).is_empty():
		_fail_detail = {"level": int(band.get("level", 0)),
			"pages": (band.get("textures") as Array).size(), "skipped": skipped}
		_fail("lod_ring_no_pages", 65)
		return {}
	# Downward skirt along the near block edge, textured with the near ground page: it fills the
	# gap between the 128 BU near-edge polyline and the 2048 BU ring edge (that gap is what showed
	# the background colour as a line). Hanging below the edge keeps it out of the block interior.
	var skirt_texture: Texture2D = null
	for key in near_cells.keys():
		for surface in near_cells[key].get("surfaces", []):
			skirt_texture = _images.get(str(surface.get("page", "")), null)
			if skirt_texture != null:
				break
		if skirt_texture != null:
			break
	# The skirt (implemented, textured, bevel-shaped) produced no visible change at this camera:
	# the dark line along the near/ring boundary is not a simple vertical gap. Left disabled and
	# recorded as the next thing to attack by densifying the ring's clipped inner edge (128 BU
	# sampling snapped to the near edge polyline).
	var skirt_triangles := 0
	var near_heights: Dictionary = {}
	for key in near_cells.keys():
		near_heights[key] = near_cells[key].get("heights", [])
	var report := LodRingLayer.add_ring(_world, tiles, ring_rect, _images, near_heights, false)
	var drawn := 0
	var triangles_in := 0
	var inside := 0
	for row in report:
		drawn += int(row.get("triangles_drawn", 0))
		triangles_in += int(row.get("triangles_in", 0))
		inside += int(row.get("triangles_inside", 0))
	# The band is cut around its footprint; a surviving triangle means the clip failed.
	if inside != 0:
		_fail_detail = {"triangles_inside": inside, "footprint": footprint}
		_fail("lod_ring_inside_near_block", 65)
		return {}
	return {"tiles": report.size(), "tiles_loaded": tiles.size(), "textures": loaded_textures,
		"triangles_in": triangles_in, "triangles_drawn": drawn, "triangles_inside": inside,
		"skirt_triangles": skirt_triangles, "footprint": footprint, "skipped": skipped}


## "meshes/terrain/tamriel/tamriel.4.8.-12.btr" -> [32768.0, -49152.0], the tile origin in
## native XY BU. The two trailing numbers are cell coordinates for level-4 tiles.
## Native [x_min, x_max, y_min, y_max] of the near block, from its "gx,gy" cell keys.
func _near_block_rect(near_cells: Dictionary) -> Array:
	var min_x := 1 << 30
	var max_x := -(1 << 30)
	var min_y := 1 << 30
	var max_y := -(1 << 30)
	for key in near_cells.keys():
		var parts := str(key).split(",")
		if parts.size() != 2 or not parts[0].is_valid_int() or not parts[1].is_valid_int():
			continue
		min_x = mini(min_x, int(parts[0]))
		max_x = maxi(max_x, int(parts[0]))
		min_y = mini(min_y, int(parts[1]))
		max_y = maxi(max_y, int(parts[1]))
	if min_x > max_x or min_y > max_y:
		return []
	return [min_x * 4096.0, (max_x + 1) * 4096.0, min_y * 4096.0, (max_y + 1) * 4096.0]


## Ring rect is [x_min, x_max, z_min, z_max]; expected is native [x_min, x_max, y_min, y_max].
func _rect_matches(ring_rect: Array, expected: Array) -> bool:
	if ring_rect.size() != 4 or expected.size() != 4:
		return false
	var tolerance := 1.0
	return absf(float(ring_rect[0]) - float(expected[0])) <= tolerance \
		and absf(float(ring_rect[1]) - float(expected[1])) <= tolerance \
		and absf(float(ring_rect[2]) + float(expected[3])) <= tolerance \
		and absf(float(ring_rect[3]) + float(expected[2])) <= tolerance


func _tile_origin(logical: String) -> Array:
	var parts := logical.get_file().get_basename().split(".")
	if parts.size() < 3:
		return []
	var x := parts[parts.size() - 2]
	var y := parts[parts.size() - 1]
	if not x.is_valid_int() or not y.is_valid_int():
		return []
	return [float(int(x)) * 4096.0, float(int(y)) * 4096.0]
func _resolved_pages(doc: Dictionary, size: int) -> Dictionary:
	## The worker's `terrain-pages` step resolves every LAND layer's LTEX -> TXST -> TX00 -> DDS
	## and pins the pages under `terrain_pages` ({ltexFormId: {page, path, bytes, sha256}}).
	## Load each page once and hand its id table to the terrain module; without the pin the
	## single pinned page behaviour is unchanged, so existing jobs are byte-identical.
	var pin: Dictionary = _config.get("terrain_pages", {})
	if pin.is_empty():
		_page_source = "placeholder"
		return _placeholder_pages(doc, size)
	var raw := _read(str(pin.path), int(pin.bytes), 268435456)
	if raw.is_empty() or _sha(raw) != str(pin.sha256):
		_fail("terrain_pages_pin", 65)
		return {}
	var admitted := JsonAdmission.new().admit(raw, 268435456)
	if not admitted.ok:
		_fail("terrain_pages_json", 65)
		return {}
	var table: Dictionary = admitted.value
	if str(table.get("schema", "")) != "bgs-scene-terrain-pages/v1":
		_fail("terrain_pages_schema", 65)
		return {}
	var rows: Dictionary = table.get("pages", {})
	var pages: Dictionary = {}
	for key in rows.keys():
		var row: Dictionary = rows[key]
		if str(row.get("status", "")) != "resolved":
			continue
		var page := str(row.get("page", ""))
		if page.is_empty():
			continue
		if not _images.has(page):
			var page_path := str(row.get("path", ""))
			var bytes := FileAccess.get_file_as_bytes(page_path)
			if page_path.is_empty() or bytes.size() != int(row.get("bytes", 0)):
				continue
			var image := Image.new()
			if image.load_dds_from_buffer(bytes) != OK or image.get_width() <= 0:
				continue
			# A served page already carries the authored chain (the worker raises the header to
			# the full chain); generating again would only rebuild it from level 0 and lose the
			# authored mips that keep distant ground from shimmering.
			if image.get_mipmap_count() == 0:
				image.generate_mipmaps()
			_page_mips += image.get_mipmap_count()
			_page_mipmaps += 1
			_images[page] = ImageTexture.create_from_image(image)
		# The worker resolves the normal map next to the diffuse (TES5 TXST TX01 / FO4 BGSM
		# `_n.dds`); load it as its own page so the near shader can steer the sun term.
		var normal_page := str(row.get("normal_page", ""))
		var normal_path := str(row.get("normal_path", ""))
		if not normal_page.is_empty() and not _images.has(normal_page) and not normal_path.is_empty():
			var normal_bytes := FileAccess.get_file_as_bytes(normal_path)
			if normal_bytes.size() == int(row.get("normal_bytes", 0)):
				var normal_image := Image.new()
				if normal_image.load_dds_from_buffer(normal_bytes) == OK \
						and normal_image.get_width() > 0:
					if normal_image.get_mipmap_count() == 0:
						normal_image.generate_mipmaps()
					_images[normal_page] = ImageTexture.create_from_image(normal_image)
					_normal_pages += 1
		if not normal_page.is_empty() and _images.has(normal_page):
			_page_normals[str(key)] = normal_page
		pages[str(key)] = page
	if pages.is_empty():
		_page_source = "placeholder (no page resolved)"
		return _placeholder_pages(doc, size)
	_page_source = "resolved"
	return pages


# Same monotonically sequenced mailbox as the LAND stream. The BTD world
# already owns terrain; an update attaches exactly one package to that world.
var _package_stream := ""
var _package_stream_seq := 0
var _package_stream_seen: Dictionary = {}
var _package_stream_parts: Array = []
var _package_stream_total := {"instances": 0, "grounded": 0, "alpha_cut": 0,
	"missing": 0, "texture_count": 0, "normal_mapped_draws": 0, "two_layer_draws": 0, "three_layer_draws": 0}

func _package_ack(fields: Dictionary) -> bool:
	var path := _package_stream.path_join("%d.json" % _package_stream_seq)
	var temp := path + ".tmp"
	var file := FileAccess.open(temp, FileAccess.WRITE)
	if file == null:
		_fail("stream_ack_write", 65)
		return false
	fields["ok"] = true
	fields["seq"] = _package_stream_seq
	file.store_string(JSON.stringify(fields))
	file.close()
	if DirAccess.rename_absolute(temp, path) != OK:
		_fail("stream_ack_publish", 65)
		return false
	return true

func _package_stream_process() -> void:
	var request := _package_stream.path_join("request-%d.json" % (_package_stream_seq + 1))
	if not FileAccess.file_exists(request):
		return
	var doc: Variant = JSON.parse_string(FileAccess.get_file_as_string(request))
	if not doc is Dictionary or int(doc.get("seq", -1)) != _package_stream_seq + 1:
		_fail("stream_sequence", 65)
		return
	_package_stream_seq += 1
	if doc.get("op") == "frame":
		if int(doc.get("mounted_packages", -1)) != _package_stream_parts.size():
			_fail("stream_package_count", 65)
			return
		if not _package_ack({}):
			return
		_objects = _package_stream_total
		_objects["parts"] = _package_stream_parts
		_objects["package_count"] = _package_stream_parts.size()
		_objects["unique_placements"] = _package_stream_seen.size()
		_package_stream = ""
		_loaded = true
		_pose_index = 0
		_begin_pose()
		return
	var mount: Variant = doc.get("mount", {})
	if doc.get("op") != "update" or not mount is Dictionary or mount.size() != 1:
		_fail("stream_mount", 65)
		return
	var key: String = str(mount.keys()[0])
	var spec: Variant = mount[key]
	var pins: Variant = spec.get("packages", []) if spec is Dictionary else null
	if not pins is Array or pins.size() != 1 or not pins[0] is Dictionary:
		_fail("stream_package", 65)
		return
	var pin: Dictionary = pins[0]
	var part := _attach_object_package(pin, _package_stream_seen)
	if _fail_code != 0:
		return
	_package_stream_parts.append(part)
	for field in _package_stream_total:
		_package_stream_total[field] += int(part.get(field, 0))
	_package_ack({"mounted": key, "sha256": pin.get("sha256"),
		"placements": part.get("unique_placements", 0)})

func _attach_object_package(pin: Dictionary, seen: Dictionary) -> Dictionary:
	# File, texture and surface IDs belong to one scene.json. Node references
	# retain the resources after these package-local caches are reset.
	_surface_cache.clear()
	_material_cache.clear()
	_package_images.clear()
	return _load_objects(pin, seen)

func _load_object_packages() -> Dictionary:
	var pins: Array = _config.get("packages", [])
	if _config.has("package"):
		pins = [_config["package"]]
	if pins.is_empty():
		return {"instances": 0}
	var seen_instances: Dictionary = {}
	var total := {"instances": 0, "grounded": 0, "alpha_cut": 0, "missing": 0, "texture_count": 0, "normal_mapped_draws": 0, "two_layer_draws": 0, "three_layer_draws": 0}
	var parts: Array = []
	for pin in pins:
		var part := _attach_object_package(pin, seen_instances)
		if _fail_code != 0:
			return {}
		parts.append(part)
		for key in total:
			total[key] += int(part.get(key, 0))
	total["package_count"] = pins.size()
	total["unique_placements"] = seen_instances.size()
	total["parts"] = parts
	return total


func _load_objects(package_cfg: Dictionary, seen_instances: Dictionary, parent: Node3D = null, grass_rows: Dictionary = {}) -> Dictionary:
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
	_enable_starfield_normals = str(scene.get("game", "")) == "starfield" and bool(_config.get("object_normal_maps", true))
	_package_signed_normals.clear()
	var files: Dictionary = {}
	for row in scene.get("files", []):
		files[str(row.file_id)] = {"path": str(row.path), "bytes": int(row.get("bytes", 0))}
	var alpha_images := {}
	for surface in scene.get("surfaces", []):
		var material: Dictionary = surface.get("material", {})
		var raster: Dictionary = material.get("raster", {})
		if not bool(raster.get("alpha_test", false)) and not bool(raster.get("alpha_blend", false)):
			continue
		var color := ""
		var independent_opacity := false
		for binding in material.get("bindings", []):
			if binding.get("texture_id") == null:
				continue
			if binding.get("role") == "color":
				color = str(binding.texture_id)
			elif binding.get("role") == "opacity":
				independent_opacity = true
		if not independent_opacity and not color.is_empty():
			alpha_images[color] = true
	for row in scene.get("textures", []):
		_load_package_texture(row, files, alpha_images.has(str(row.get("texture_id", ""))))
	var local_instances: Dictionary = {}
	for draw in scene.get("draws", []):
		var identity := str(draw.instance_id).to_lower()
		if seen_instances.has(identity):
			_fail_detail = {"instance_id": identity, "package": str(package_cfg.path),
				"first_package": seen_instances[identity]}
			_fail("package_duplicate_instance", 65)
			return {}
		local_instances[identity] = str(package_cfg.path)
	seen_instances.merge(local_instances)
	var surfaces: Dictionary = {}
	for row in scene.get("surfaces", []):
		surfaces[str(row.surface_id)] = row

	if not grass_rows.is_empty():
		return _grass_meshes(scene, surfaces, files, grass_rows, parent)
	var drawn := 0
	var grounded := 0
	var alpha_cut := 0
	var normal_mapped := 0
	var two_layer := 0
	var three_layer := 0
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
			var tolerance := NAN
			if _terrain_source == "btd_surface":
				ground = _btd_ground_height(float(values[1]), -float(values[2]))
				tolerance = STARFIELD_BTD_CONTACT_TOLERANCE_M
			else:
				ground = LodRingLayer.sample_near_height(float(values[1]), -float(values[2]), heights)
			if _terrain_source == "land_layers" and str(scene.get("game", "")) == "fallout4":
				tolerance = FO4_LAND_CONTACT_TOLERANCE_BU
			var offset := float(values[0]) - ground
			if is_finite(tolerance):
				offset = _ground_contact_offset(float(values[0]), ground, tolerance)
				if not is_finite(offset):
					continue
			offsets[instance] = offset
			grounded += 1

	# The package places objects in the game's native frame (z up); the terrain module
	# works in a y-up frame, so one rotated parent converts the whole object tree.
	var frame := Node3D.new()
	frame.name = "objects"
	frame.rotation = Vector3(-PI / 2.0, 0.0, 0.0)
	(parent if parent != null else _world).add_child(frame)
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
		var object_material := _object_material(material_row,
			surface.geometry.get("frames", {}).get("file_id") != null,
			int(surface.geometry.get("uv2", {}).get("count", 0)) > 0)
		node.material_override = object_material
		if object_material.shader == _two_layer_shader:
			if bool(object_material.get_shader_parameter("two_layer")):
				two_layer += 1
			if object_material.get_shader_parameter("three_layer") == true:
				three_layer += 1
			if (int(object_material.get_shader_parameter("texture_bits")) & 66) != 0:
				normal_mapped += 1
		elif bool(object_material.get_shader_parameter("has_normal")):
			normal_mapped += 1
		node.transform = _basis(positioned)
		root.add_child(node)
		if _config.has("overview_clearance"):
			_occluder_bounds.append({"instance": instance, "bounds": node.global_transform * mesh.get_aabb()})
		drawn += 1
		if bool(material_row.raster.get("alpha_test", false)):
			alpha_cut += 1
	return {"instances": drawn, "grounded": grounded, "alpha_cut": alpha_cut,
		"missing": missing, "normal_mapped_draws": normal_mapped, "two_layer_draws": two_layer, "three_layer_draws": three_layer, "texture_count": _package_images.size() + _package_signed_normals.size(),
		"unique_placements": local_instances.size()}


func _load_grass(config: Dictionary, parent: Node3D = null) -> Dictionary:
	var tick := Time.get_ticks_usec()
	var raw := _pinned(config,"grass")
	if _fail_code != 0:
		return {}
	var decoded := JsonAdmission.new().admit(raw,8388608)
	if not decoded.ok or not decoded.value is Dictionary or decoded.value.get("schema") != "bgs-scene-near-grass/v1":
		_fail("grass_manifest",65)
		return {}
	var doc: Dictionary = decoded.value
	var report := {"availability":doc.availability,"planned":doc.planned,"instances":0,"meshes":0,
		"skipped":doc.skipped,"build_ms":doc.build_ms,"attach_ms":0.0,"settings":doc.get("settings",{})}
	if doc.package == null or doc.rows.is_empty():
		return report
	var rows := {}
	var count := 0
	for row in doc.rows:
		count += row.points.size()
		rows[str(row.gras).to_upper()] = row.points
	if count>24300 or rows.size()>48:
		_fail("grass_budget",65)
		return {}
	_surface_cache.clear()
	_material_cache.clear()
	_package_images.clear()
	_grass_settings = doc.get("settings",{})
	report.merge(_load_objects(doc.package,{},parent,rows),true)
	report.attach_ms = (Time.get_ticks_usec()-tick)/1000.0
	return report


func _grass_meshes(scene: Dictionary, surfaces: Dictionary, files: Dictionary, rows: Dictionary, parent: Node3D) -> Dictionary:
	var frame := Node3D.new()
	frame.name = "near_grass"
	frame.rotation.x = -PI / 2.0
	var used := {}
	var meshes := 0
	var triangles := 0
	for draw in scene.get("draws",[]):
		var key := "%08X" % str(draw.instance_id).trim_prefix("refr-").hex_to_int()
		if not rows.has(key) or not surfaces.has(str(draw.surface_id)):
			continue
		var points: Array = rows[key]
		if points.is_empty():
			continue
		var surface: Dictionary = surfaces[str(draw.surface_id)]
		var count := int(surface.geometry.indices.count) / 3
		if triangles + count*points.size() > 500000:
			continue
		var mesh := _surface_mesh(surface,files,surface.material)
		if mesh == null:
			continue
		var grass_material: ShaderMaterial = _object_material(surface.material).duplicate()
		grass_material.set_shader_parameter("use_clump_tint",true)
		var fade := Vector2(float(_grass_settings.get("fade_start",7000)),float(_grass_settings.get("fade_end",8750)))
		grass_material.set_shader_parameter("grass_fade",fade)
		var local := _basis(draw.effective_world_source)
		var chunks := {}
		for point in points:
			if not point is Array or point.size()!=10:
				_fail("grass_point",65)
				return {}
			var key_chunk := Vector2i(floori(float(point[0])/2048.0),floori(float(point[1])/2048.0))
			if not chunks.has(key_chunk): chunks[key_chunk] = []
			chunks[key_chunk].append(point)
		for key_chunk in chunks:
			var clumps: Array = chunks[key_chunk]
			var origin := Vector3((float(key_chunk.x)+0.5)*2048.0,(float(key_chunk.y)+0.5)*2048.0,float(clumps[0][2]))
			var batch := MultiMesh.new()
			batch.transform_format = MultiMesh.TRANSFORM_3D
			batch.use_colors = true
			batch.mesh = mesh
			batch.instance_count = clumps.size()
			for index in clumps.size():
				var p: Array = clumps[index]
				var n := Vector3(float(p[7]),float(p[8]),float(p[9])).normalized()
				var align := Basis(Quaternion(Vector3(0,0,1),n))
				var turn := Basis(Vector3(0,0,1),float(p[3]))
				var scale := Vector3(float(p[4]),float(p[4]),float(p[5]))
				var matrix := Transform3D((align*turn).scaled_local(scale),Vector3(float(p[0]),float(p[1]),float(p[2]))-origin)
				batch.set_instance_transform(index,matrix*local)
				batch.set_instance_color(index, Color(float(p[6]),float(p[6]),float(p[6]),1.0))
			var node := MultiMeshInstance3D.new()
			node.position = origin
			node.multimesh = batch
			node.material_override = grass_material
			node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			# Distance fading is per fragment; the culling range conservatively
			# encloses the whole 2048 BU batch and ignores height via generous slack.
			node.visibility_range_end = fade.y+2100.0
			frame.add_child(node)
			meshes += 1
		triangles += count*points.size()
		used[key] = points.size()
	if meshes>0:
		(parent if parent != null else _world).add_child(frame)
	else:
		frame.free()
	var missing := []
	for key in rows:
		if not used.has(key): missing.append(key)
	return {"meshes":meshes,"instances":used.values().reduce(func(total, n): return total+n,0),
		"triangles":triangles,"missing_models":missing}


## Snap only plausible terrain contacts; hanging meshes and raised structures
## keep their record placement. This offset is added to world translation Z.
static func _ground_contact_offset(lowest_z: float, terrain_z: float, tolerance: float) -> float:
	var delta := terrain_z - lowest_z
	return delta if is_finite(delta) and absf(delta) <= tolerance else NAN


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
	var tangents := PackedFloat32Array()
	var uv2s := PackedVector2Array()
	var uv2_row: Dictionary = geometry.get("uv2", {})
	var uv2_raw := PackedByteArray()
	if int(uv2_row.get("count", 0)) == vertex_count:
		uv2_raw = _read_stream(files, str(uv2_row.file_id), vertex_count * 8)
		if not uv2_raw.is_empty():
			uv2s.resize(vertex_count)
	var uvs := PackedVector2Array()
	positions.resize(vertex_count)
	normals.resize(vertex_count)
	tangents.resize(vertex_count*4)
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
			for lane in 4:
				tangents[index*4 + lane] = frames_raw.decode_float(fbase + 12 + lane*4)
		else:
			normals[index] = Vector3(0.0, 0.0, 1.0)
			tangents[index*4] = 1.0
			tangents[index*4+3] = -1.0
		if not uv2_raw.is_empty():
			uv2s[index] = Vector2(uv2_raw.decode_float(index*8), uv2_raw.decode_float(index*8+4))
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
	arrays[Mesh.ARRAY_TANGENT] = tangents
	arrays[Mesh.ARRAY_TEX_UV] = uvs
	if not uv2s.is_empty():
		arrays[Mesh.ARRAY_TEX_UV2] = uv2s
	var rgba: Dictionary = geometry.get("rgba8", {})
	if material_row.get("kind") in ["fixed-opaque-two-layer-v1","fixed-opaque-n-layer-v1"] and int(rgba.get("count", 0)) == vertex_count and rgba.get("file_id") != null:
		var bytes := _read_stream(files, str(rgba.file_id), vertex_count*4)
		if not bytes.is_empty():
			var colors := PackedColorArray()
			colors.resize(vertex_count)
			for index in vertex_count:
				var b := index*4
				colors[index] = Color(bytes[b]/255.0, bytes[b+1]/255.0, bytes[b+2]/255.0, bytes[b+3]/255.0)
			arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


## One shader and one material per (texture, alpha-cut) pair, shared by every instance: a
## 15k-draw exterior exhausts the renderer's RID pool when each draw owns its own mesh/shader.
func _object_material(material_row: Dictionary, has_frames: bool = false, has_uv2: bool = false) -> ShaderMaterial:
	var kind: String = material_row.get("kind", "")
	if (kind == "fixed-opaque-two-layer-v1" and material_row.get("layers", []).size() == 2) \
			or (kind == "fixed-opaque-n-layer-v1" and material_row.get("layers", []).size() == 3 and material_row.get("blends", []).size() == 2):
		if _two_layer_shader == null:
			_two_layer_shader = ExteriorTwoLayer.shader_variant()
		var enabled := bool(_config.get("object_two_layer", true))
		var normals_ok := _enable_starfield_normals and has_frames
		var layer_key := "two|" + JSON.stringify([material_row, normals_ok, enabled])
		if not _material_cache.has(layer_key):
			_material_cache[layer_key] = ExteriorTwoLayer.bind(_two_layer_shader, material_row, _package_images,
				_package_signed_normals, normals_ok, enabled)
			if _config.get("poses", []).any(func(p):return p.has("object_layer_limit")):
				_layered_for_poses.append(_material_cache[layer_key])
			if _config.get("poses", []).any(func(p):return p.has("sampled_normal_debug")):
				_debug_normals_for_poses.append(_material_cache[layer_key])
		return _material_cache[layer_key]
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
	var normal: Texture2D = null
	var normal_key := "none"
	var pbr_uv: Dictionary = material_row.get("uv", {})
	var second_uv := int(pbr_uv.get("coordinates", 0)) == 1
	var normal_scale: Array = pbr_uv.get("scale", [1.0, 1.0])
	var normal_offset: Array = pbr_uv.get("offset", [0.0, 0.0])
	var normal_strength := float(material_row.get("normal_strength", 1.0))
	if _enable_starfield_normals and has_frames and (not second_uv or has_uv2):
		for binding in material_row.get("bindings", []):
			if str(binding.get("role", "")) == "normal" and binding.get("texture_id") != null:
				normal_key = str(binding.texture_id)
				normal = _package_signed_normals.get(normal_key)
				break
	var threshold := float(material_row.raster.get("alpha_threshold", 0.5))
	var tint := _material_tint(material_row)
	# Debug aid: paint every surface that binds no colour page magenta, so "no colour page here"
	# can be checked against the picture instead of against a draw count.
	if bool(_config.get("debug_untextured", false)) and texture == null:
		tint = Color(1.0, 0.0, 1.0)
	# Every value that reaches a shader uniform belongs in the key: sharing one material
	# between two tints is invisible in code and obvious only in the rendered frame.
	var key := "%s|%s|%.2f|%s|%.3f,%.3f,%.3f" % [texture_key, str(alpha_cut), threshold,
		opacity_key, tint.r, tint.g, tint.b]
	if normal != null:
		key += "|" + JSON.stringify([normal_key, second_uv, normal_scale, normal_offset, normal_strength])
	var blended: bool = material_row.raster.get("blend_mode") == "alpha_blend"
	var two_sided := bool(material_row.raster.get("two_sided", false))
	var authored_opacity := float(material_row.raster.get("opacity", 1.0))
	if blended:
		key += "|blend|" + JSON.stringify([two_sided, authored_opacity])
	if _material_cache.has(key):
		return _material_cache[key]
	if _object_shader == null:
		_object_shader = Shader.new()
		_object_shader.code = OBJECT_SHADER
	var material := ShaderMaterial.new()
	if blended:
		# ALPHA in any branch would put every near object into the transparent pass.
		# Use a separate source-over variant, retaining depth test but not depth writes.
		if not _object_blend_shaders.has(two_sided):
			var shader := Shader.new()
			var raster := "render_mode blend_mix, depth_draw_never, " + ("cull_disabled;" if two_sided else "cull_back;")
			shader.code = OBJECT_SHADER.replace("render_mode cull_disabled;", raster + "\nuniform float authored_opacity = 1.0;") \
				.replace("ALBEDO = sampled.rgb * tint;", "ALBEDO = sampled.rgb * tint;\n\tALPHA = authored_opacity * (has_opacity ? texture(opacity_tex, uv).r : sampled.a);")
			_object_blend_shaders[two_sided] = shader
		material.shader = _object_blend_shaders[two_sided]
		material.set_shader_parameter("authored_opacity", authored_opacity)
	else:
		material.shader = _object_shader
	material.set_shader_parameter("diffuse_tex", texture if texture != null else _neutral_page())
	if opacity != null:
		material.set_shader_parameter("opacity_tex", opacity)
	# Whether a cut-out surface owns a separate opacity page decides where the shader reads
	# coverage from, so it is a shader input and not something the shader can infer.
	material.set_shader_parameter("has_opacity", opacity != null)
	material.set_shader_parameter("tint", tint)
	material.set_shader_parameter("has_normal", normal != null)
	if normal != null:
		material.set_shader_parameter("normal_tex", normal)
		material.set_shader_parameter("normal_uv2", second_uv)
		material.set_shader_parameter("normal_uv_scale", Vector2(normal_scale[0], normal_scale[1]))
		material.set_shader_parameter("normal_uv_offset", Vector2(normal_offset[0], normal_offset[1]))
		material.set_shader_parameter("normal_strength", normal_strength)
	material.set_shader_parameter("alpha_cut", alpha_cut)
	material.set_shader_parameter("alpha_threshold", threshold)
	_material_cache[key] = material
	if _config.get("poses", []).any(func(p):return p.has("sampled_normal_debug")):
		_debug_normals_for_poses.append(material)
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
		if str(binding.get("role", "")) != "color":
			continue
		if binding.get("texture_id") != null:
			return Color(1.0, 1.0, 1.0)
		var constant: Variant = binding.get("constant")
		if str(binding.get("kind", "")) == "authored_constant" and constant is Array \
				and constant.size() >= 3:
			return Color(float(constant[0]), float(constant[1]), float(constant[2]))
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
		return _package_images.get(key)
	return null


func _diffuse_texture(material_row: Dictionary) -> Texture2D:
	for binding in material_row.get("bindings", []):
		if str(binding.get("role", "")) != "color":
			continue
		var texture_id: Variant = binding.get("texture_id")
		if texture_id == null:
			break
		var key := str(texture_id)
		return _package_images.get(key)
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


func _load_package_texture(row: Dictionary, files: Dictionary, needs_alpha: bool) -> void:
	var key := str(row.get("texture_id", ""))
	if key.is_empty() or _package_images.has(key):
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
	if str(row.get("source_format", "")) == "BC5_SNORM" and format == Image.FORMAT_RGTC_RG:
		if _enable_starfield_normals:
			var preview := SignedNormalTexture.preview_image(int(row.width),int(row.height),bytes.slice(0,level_zero))
			if preview != null:
				_package_signed_normals[key] = ImageTexture.create_from_image(preview)
		return
	var image := Image.create_from_data(int(row.width), int(row.height), false, format,
		bytes.slice(0, level_zero))
	if image == null or image.is_empty():
		return
	var uploaded := TextureUpload.create(image, needs_alpha)
	if uploaded != null:
		_package_images[key] = uploaded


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


## Ray test the actual LAND/LOD surface under an authored route point, including clipped or
## stitched triangles. Never treat vertical seam skirts or objects as the walkable ground.
func _route_ground(x: float, z: float) -> Dictionary:
	if _ground_meshes.is_empty():
		for node in _world.get_children():
			if node is MeshInstance3D and (str(node.name).begins_with("NEAR_") or str(node.name).begins_with("LOD")):
				_ground_meshes.append(node)
		for cell in _stream_cell_roots.values():
			for node in cell.get_children():
				if node is MeshInstance3D and str(node.name).begins_with("NEAR_"):
					_ground_meshes.append(node)
	var active_near := _stream_cell_roots.has("%d,%d" % [floori(x / 4096.0), floori(-z / 4096.0)])
	var ground: Dictionary = {}
	var origin := Vector3(x, 100000.0, z)
	for node in _ground_meshes:
		if active_near and str(node.name).begins_with("LOD"):
			continue
		if node.mesh == null or node.mesh.get_surface_count() == 0:
			continue
		var box := node.get_aabb()
		if x < box.position.x or x > box.end.x or z < box.position.z or z > box.end.z:
			continue
		var arrays := node.mesh.surface_get_arrays(0)
		var points: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
		for i in range(0, indices.size(), 3):
			var hit: Variant = Geometry3D.ray_intersects_triangle(origin, Vector3.DOWN,
				points[indices[i]], points[indices[i + 1]], points[indices[i + 2]])
			if hit != null and (ground.is_empty() or hit.y > float(ground.height_bu)):
				ground = {"height_bu": hit.y, "surface": str(node.name)}
	return ground


func _stream_publish(name: String, payload: Dictionary) -> void:
	var path := _stream_directory.path_join(name)
	var staging := path + ".next"
	var output := FileAccess.open(staging, FileAccess.WRITE)
	if output == null:
		_fail("stream_publish", 73)
		return
	output.store_string(JSON.stringify(payload))
	output.close()
	if DirAccess.rename_absolute(staging, path) != OK:
		_fail("stream_publish", 73)


func _mount_tree_lod() -> void:
	if _config.has("tree_lod"):
		var raw := _pinned(_config.tree_lod,"tree_lod")
		if _fail_code == 0:
			_terrain["tree_lod"] = TreeLOD.attach(_world,raw,_pinned,_stream_tree_lod)


func _stream_load() -> void:
	var btd: Dictionary = _config.get("terrain", {})
	if btd.get("source") == "btd_surface":
		_terrain_source = "btd_surface"
		_terrain = _load_btd_terrain(btd)
		if _fail_code != 0:
			return
		_load_water()
		if _fail_code != 0:
			return
		_loaded = true
		_stream_publish("ready.json", {"pid": OS.get_process_id(), "adapter": RenderingServer.get_video_adapter_name(),
			"viewport": _viewport.get_instance_id(), "terrain": _terrain})
		return
	_terrain = {"ring": _load_lod_ring_levels({})}
	if _fail_code != 0:
		return
	for node in _world.get_children():
		if node is MeshInstance3D and str(node.name).begins_with("LOD"):
			_stream_ring_materials.append(node.material_override)
	if _config.has("object_lod"):
		var bytes := _pinned(_config.object_lod,"object_lod")
		if _fail_code != 0:
			return
		_terrain["object_lod"] = ObjectLOD.attach(_world,bytes,_stream_object_lod,true)
		if not _terrain["object_lod"].ok:
			_fail_detail = _terrain["object_lod"]
			_fail("object_lod",65)
			return
	_mount_tree_lod()
	if _fail_code != 0:
		return
	_loaded = true
	_stream_publish("ready.json", {"pid": OS.get_process_id(), "adapter": RenderingServer.get_video_adapter_name(),
		"viewport": _viewport.get_instance_id(), "ring": _terrain.ring,"object_lod":_terrain.get("object_lod",{}),"tree_lod":_terrain.get("tree_lod",{})})


func _stream_mount(key: String, spec: Dictionary) -> void:
	var raw := _pinned(spec.land, "stream_land")
	if _fail_code != 0:
		return
	var admitted := JsonAdmission.new().admit(raw, 67108864)
	if not admitted.ok:
		_fail("stream_land_json", 65)
		return
	var doc := _normalise_land(admitted.value)
	_config["terrain_pages"] = spec.terrain_pages
	var pages := _resolved_pages(doc, 128)
	var cells := LodRingLayer.near_cells_from_land_layers(doc, pages, _page_normals)
	if not cells.has(key):
		_fail("stream_land_cell", 65)
		return
	if not _images.has("exterior_neutral_ground"):
		_placeholder_pages({}, 128)
	var holder := Node3D.new()
	_world.add_child(holder)
	LodRingLayer.add_near(holder, cells, _images)
	_terrain_cells[key] = cells[key]
	var seen: Dictionary = {}
	for pin in spec.get("packages", []):
		_surface_cache.clear()
		_material_cache.clear()
		_package_images.clear()
		_load_objects(pin, seen, holder)
		if _fail_code != 0:
			return
	if spec.has("grass"):
		_stream_grass[key] = _load_grass(spec.grass,holder)
		if _fail_code != 0:
			return
	_stream_cell_roots[key] = holder


var _stream_cell_seen: Dictionary = {}
var _stream_cell_normal_rids: Dictionary = {}
var _stream_mounted_sha := ""

func _stream_mount_btd(key: String, spec: Dictionary) -> void:
	if not _stream_cell_roots.has(key):
		var holder := Node3D.new()
		holder.visible = not bool(spec.get("hidden", false))
		_world.add_child(holder)
		_stream_cell_roots[key] = holder
		_stream_cell_seen[key] = {}
		_stream_cell_normal_rids[key] = []
	if spec.has("water_planes"):
		_attach_water(_stream_cell_roots[key], spec.water_planes)
		if _fail_code != 0:
			return
	for pin in spec.get("packages", []):
		_surface_cache.clear()
		_material_cache.clear()
		_package_images.clear()
		_load_objects(pin, _stream_cell_seen[key], _stream_cell_roots[key])
		if _fail_code != 0:
			return
		_stream_cell_normal_rids[key].append_array(_owned_normal_rids)
		_owned_normal_rids.clear()
		_stream_mounted_sha = str(pin.sha256)

func _stream_free_normals(rids: Array) -> void:
	await process_frame
	var device := RenderingServer.get_rendering_device()
	if device:
		for rid in rids:
			if device.texture_is_valid(rid):
				device.free_rid(rid)

func _stream_apply(message: Dictionary) -> void:
	_stream_mounted_sha = ""
	for key in message.get("drop", []):
		if _stream_cell_roots.has(key):
			var holder: Node3D = _stream_cell_roots[key]
			_world.remove_child(holder)
			holder.queue_free()
			_stream_cell_roots.erase(key)
			_stream_grass.erase(key)
			_terrain_cells.erase(key)
			if _stream_cell_normal_rids.has(key):
				_stream_free_normals(_stream_cell_normal_rids[key])
				_stream_cell_normal_rids.erase(key)
				_stream_cell_seen.erase(key)
	var entries: Dictionary = message.get("mount", {})
	if _terrain_source == "btd_surface":
		for key in entries:
			_stream_mount_btd(str(key), entries[key])
			if _fail_code != 0:
				return
		if message.has("visible_cells"):
			var visible: Array = message["visible_cells"]
			for key in _stream_cell_roots:
				_stream_cell_roots[key].visible = key in visible
		return
	for key in entries:
		if not _stream_cell_roots.has(key):
			_stream_mount(str(key), entries[key])
			if _fail_code != 0:
				return
	if not entries.is_empty() or not message.get("drop", []).is_empty():
		ObjectLOD.update_resident(_stream_object_lod,_stream_cell_roots)
	_ground_meshes.clear()
	if _stream_skirts == null or not entries.is_empty() or not message.get("drop", []).is_empty():
		if _stream_skirts != null:
			_world.remove_child(_stream_skirts)
			_stream_skirts.queue_free()
		_stream_skirts = Node3D.new()
		_world.add_child(_stream_skirts)
		var skirt_page: Texture2D = _images.get("exterior_neutral_ground")
		if not _terrain_cells.is_empty():
			skirt_page = _images.get(_terrain_cells.values()[0].surfaces[0].page, skirt_page)
		LodRingLayer.add_near_skirt(_stream_skirts, _terrain_cells, skirt_page, 1500.0, 0.0)
		for node in _stream_skirts.get_children():
			node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_stream_grass_frame = {}
	var center: Array = message.center
	for key in _stream_grass:
		var parts := str(key).split(",")
		var in_near := absi(int(parts[0])-int(center[0]))<=1 and absi(int(parts[1])-int(center[1]))<=1
		var node := (_stream_cell_roots[key] as Node3D).get_node_or_null("near_grass") as Node3D
		if node != null: node.visible = in_near
		if in_near: _stream_grass_frame[key] = _stream_grass[key]
	var size := int(message.size)
	var radius := size >> 1
	var origin := Vector2i(int(message.center[0]) - radius, int(message.center[1]) - radius)
	var mask := Image.create_empty(size, size, false, Image.FORMAT_R8)
	for key in _stream_cell_roots:
		var grid := str(key).split(",")
		var c := Vector2i(int(grid[0]), int(grid[1])) - origin
		if c.x >= 0 and c.y >= 0 and c.x < size and c.y < size:
			mask.set_pixel(c.x, c.y, Color.WHITE)
	_stream_mask = ImageTexture.create_from_image(mask)
	TreeLOD.update_resident(_stream_tree_lod,_stream_mask,origin)
	for material in _stream_ring_materials:
		material.set_shader_parameter("resident_land", _stream_mask)
		material.set_shader_parameter("resident_rect", Vector3(origin.x, origin.y, size))


func _stream_visible_keys() -> Array:
	var keys: Array = []
	for key in _stream_cell_roots:
		if _stream_cell_roots[key].visible:
			keys.append(key)
	return keys


func _stream_process() -> void:
	if not _loaded:
		return
	if not _stream_pending.is_empty():
		if _wait > 0:
			_wait -= 1
			return
		_shoot()
		if _fail_code == 0:
			_stream_publish("%d.json" % _stream_seq, {"ok": true, "seq": _stream_seq,
				"frame": _frames.pop_back(), "resident_keys": _stream_visible_keys(),
				"grass_cells": _stream_grass_frame})
		_stream_pending = {}
		return
	var request := _stream_directory.path_join("request-%d.json" % (_stream_seq + 1))
	if not FileAccess.file_exists(request):
		return
	var raw := FileAccess.get_file_as_string(request)
	if raw.is_empty():
		return
	var message: Variant = JSON.parse_string(raw)
	DirAccess.remove_absolute(request)
	if not message is Dictionary or int(message.get("seq", -1)) != _stream_seq + 1:
		_fail("stream_sequence", 65)
		return
	_stream_seq += 1
	if message.get("op") == "close":
		_stream_publish("%d.json" % _stream_seq, {"ok": true, "seq": _stream_seq})
		quit(_fail_code)
		return
	if message.get("op") not in ["frame", "update"]:
		_fail("stream_operation", 65)
		return
	_stream_apply(message)
	if _fail_code != 0:
		return
	_poses = [message.pose]
	_pose_index = 0
	_begin_pose()
	if _fail_code != 0:
		return
	if message.op == "frame":
		_stream_pending = message
	else:
		_stream_publish("%d.json" % _stream_seq, {"ok": true, "seq": _stream_seq,
			"camera": _applied_camera, "ground": _pose_ground, "resident_keys": _stream_cell_roots.keys(),
			"mounted_sha256": _stream_mounted_sha, "grass_cells": _stream_grass_frame})


func _begin_pose() -> void:
	if _pose_index >= _poses.size():
		_finish()
		return
	_pose_started_us = Time.get_ticks_usec()
	if _pose_index == 0:
		_ready_ms = (_pose_started_us - _started) / 1000.0
	var pose: Dictionary = _poses[_pose_index]
	for material in _layered_for_poses:
		material.set_shader_parameter("exterior_layer_limit", int(pose.get("object_layer_limit",3)))
	for material in _debug_normals_for_poses:
		material.set_shader_parameter("sampled_normal_debug",pose.get("sampled_normal_debug",false))
	var eye := _vec(pose.camera.eye)
	var look := _vec(pose.camera.look_at)
	var up := _vec(pose.camera.up)
	_pose_ground = {}
	if pose.has("ground_offset_bu"):
		_pose_ground = _route_ground(eye.x, eye.z)
		if _pose_ground.is_empty():
			_fail_detail = {"pose": pose.id, "x": eye.x, "z": eye.z}
			_fail("route_ground_missing", 65)
			return
		var delta_y := float(_pose_ground.height_bu) + float(pose.ground_offset_bu) - eye.y
		eye.y += delta_y
		look.y += delta_y
	_camera.projection = Camera3D.PROJECTION_PERSPECTIVE
	_camera.current = true
	# A terrain-relative route pose already has an authored eye/aim offset. Auto clearance
	# only selects between default overview cameras, not explicit route poses.
	_applied_camera = pose.camera.duplicate(true)
	if pose.has("ground_offset_bu"):
		_applied_camera["eye"] = [eye.x, eye.y, eye.z]
		_applied_camera["look_at"] = [look.x, look.y, look.z]
	elif _config.has("overview_clearance"):
		var aspect := float(_viewport.size.x) / float(_viewport.size.y)
		_applied_camera = CameraClearance.choose(_applied_camera, _config.overview_clearance.get("alternate", {}), _occluder_bounds, aspect)
	if _applied_camera.has("span"):
		_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		_camera.size = float(_applied_camera.span)
	else:
		_camera.fov = float(_applied_camera.fov)
	_camera.look_at_from_position(_vec(_applied_camera.eye), _vec(_applied_camera.look_at), _vec(_applied_camera.up))
	_wait = int(_config.get("frames_per_pose", 4))


func _process(_delta: float) -> bool:
	if not _package_stream.is_empty():
		_package_stream_process()
		return false
	if _fail_code != 0:
		quit(_fail_code)
		return true
	if not _stream_directory.is_empty():
		_stream_process()
		return false
	if _viewport == null or _poses.is_empty() or not _loaded:
		return false
	if _wait > 0:
		_wait -= 1
		return false
	if _pose_index >= _poses.size():
		return false
	_shoot()
	if _fail_code != 0:
		return false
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
	var fast: bool = _stream_pending.get("fast_png",false) == true
	var started := Time.get_ticks_usec()
	var payload := image.get_data() if fast else image.save_png_to_buffer()
	var encode_us := 0 if fast else Time.get_ticks_usec()-started
	var path := str(_config.output).path_join(str(pose.id) + (".rgba8" if fast else ".png"))
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		_fail("write", 73)
		return
	file.store_buffer(payload)
	file.close()
	var digest := _sha(payload)
	_frames.append({"id": str(pose.id), "path": path, "bytes": payload.size(),
		"format": "rgba8" if fast else "png", "encode_us": encode_us,
		"sha256": digest, "width": image.get_width(), "height": image.get_height(),
		"camera": _applied_camera, "ground": _pose_ground,
		"object_layer_limit": int(pose.get("object_layer_limit", 3)),
		"elapsed_ms": (Time.get_ticks_usec() - _pose_started_us) / 1000.0,
		"gpu_viewport_ms": RenderingServer.viewport_get_measured_render_time_gpu(_viewport.get_viewport_rid()),
		"cpu_viewport_ms": RenderingServer.viewport_get_measured_render_time_cpu(_viewport.get_viewport_rid())})


## ---- Starfield BTD terrain source -------------------------------------------
## The second terrain data source behind the same "near terrain" interface: instead of a
## `terrain.land_layers` document this reads the three files the Starfield exterior builder
## emits — a BTD-height mesh, a per-sample material index grid and the base-colour pages —
## and draws them with one two-layer shader. Pins are bytes+sha256 like every other input.

const BTD_TERRAIN_SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D index_tex : filter_nearest, repeat_disable;
uniform sampler2D weight_tex : filter_linear, repeat_disable;
uniform sampler2D tex0 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex1 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex2 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex3 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex4 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex5 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex6 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex7 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec2 grid_size = vec2(640.0);
uniform vec2 world_origin = vec2(-200.0);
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
	if (idx > 6.5) { c = texture(tex7, uv).rgb; }
	return c;
}
void vertex() { wp = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz; }
// One BTD sample's two-layer colour: base material from R, secondary from G, cross-fade by the
// separately filtered weight page. `uv_index` names a sample centre.
vec3 sample_layers(vec2 uv_index, vec2 uv_tile) {
	vec4 layers = texture(index_tex, uv_index);
	float weight = texture(weight_tex, uv_index).r;
	return mix(pick(floor(layers.r * 255.0 + 0.5), uv_tile),
		pick(floor(layers.g * 255.0 + 0.5), uv_tile * 1.7), weight);
}
void fragment() {
	// Godot Z = -native Y, so the native ground plane is (wp.x, -wp.z).
	vec2 native = vec2(wp.x, -wp.z);
	vec2 idx_uv = (native - world_origin) / (sample_step * grid_size);
	vec2 uv_tile = native / tiling;
	// Layer indices are per BTD sample (0.78 m), so nearest sampling paints a staircase wherever
	// the secondary layer changes -- the weight page cannot hide that, it only ramps between the
	// two layers of *one* sample. Read the four neighbouring samples and blend their layer
	// colours bilinearly: a material boundary becomes a one-sample ramp instead of a block edge.
	vec2 size = grid_size;
	vec2 g = idx_uv * size - 0.5;
	vec2 cell = floor(g);
	vec2 f = clamp(g - cell, 0.0, 1.0);
	vec3 north = mix(sample_layers((cell + vec2(0.5, 0.5)) / size, uv_tile),
		sample_layers((cell + vec2(1.5, 0.5)) / size, uv_tile), f.x);
	vec3 south = mix(sample_layers((cell + vec2(0.5, 1.5)) / size, uv_tile),
		sample_layers((cell + vec2(1.5, 1.5)) / size, uv_tile), f.x);
	vec3 albedo = mix(north, south, f.y);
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

# Linear-alpha preview: interpolate per-page contributions, never discrete texture IDs.
const BTD_WEIGHT_SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform vec2 grid_size;
uniform vec2 world_origin;
uniform float sample_step = 0.78125;
uniform float tiling = 10.0;
uniform int page_count;
uniform sampler2D w0 : hint_default_black, filter_linear, repeat_disable;
uniform sampler2D w1 : hint_default_black, filter_linear, repeat_disable;
uniform sampler2D w2 : hint_default_black, filter_linear, repeat_disable;
uniform sampler2D tex0 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex1 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex2 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex3 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex4 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex5 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex6 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex7 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex8 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex9 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex10 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D tex11 : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
varying vec3 wp;
varying vec3 btd_view_normal;
void vertex() {
	wp = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	btd_view_normal = MODELVIEW_NORMAL_MATRIX * NORMAL;
}
void fragment() {
	vec2 native = vec2(wp.x, -wp.z);
	vec2 uv = ( (native - world_origin) / sample_step + vec2(0.5) ) / grid_size;
	vec2 tile = native / tiling;
	vec4 a = texture(w0, uv);
	vec4 b = texture(w1, uv);
	vec4 c = texture(w2, uv);
	vec3 colour = vec3(0.0);
	if (page_count > 0) { colour += texture(tex0, tile).rgb * a.r; }
	if (page_count > 1) { colour += texture(tex1, tile).rgb * a.g; }
	if (page_count > 2) { colour += texture(tex2, tile).rgb * a.b; }
	if (page_count > 3) { colour += texture(tex3, tile).rgb * a.a; }
	if (page_count > 4) { colour += texture(tex4, tile).rgb * b.r; }
	if (page_count > 5) { colour += texture(tex5, tile).rgb * b.g; }
	if (page_count > 6) { colour += texture(tex6, tile).rgb * b.b; }
	if (page_count > 7) { colour += texture(tex7, tile).rgb * b.a; }
	if (page_count > 8) { colour += texture(tex8, tile).rgb * c.r; }
	if (page_count > 9) { colour += texture(tex9, tile).rgb * c.g; }
	if (page_count > 10) { colour += texture(tex10, tile).rgb * c.b; }
	if (page_count > 11) { colour += texture(tex11, tile).rgb * c.a; }
	// Interpolated height-field normals are shared across fine and coarse faces.
	// A screen-space cross product gives every coarse triangle its own flat light band.
	vec3 n = normalize(btd_view_normal);
	NORMAL = dot(n, VIEW) < 0.0 ? -n : n;
	ALBEDO = colour;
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
	var layered := cfg.has("weight_pages")
	var weights: Array = cfg.get("weight_pages", [])
	var index_raw := PackedByteArray()
	var weight_raw := PackedByteArray()
	if not layered:
		index_raw = _pinned(index_pin, "btd_index")
		weight_raw = _pinned(cfg.get("weight", {}), "btd_weight")
	var heights_raw := _pinned(heights_pin, "btd_heights")
	var width := int(grid.get("width", 640))
	var height := int(grid.get("height", 640))
	if width < 1 or height < 1 or heights_raw.size() != width * height * 4 \
			or (not layered and index_raw.size() != width * height * 4):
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
	shader.code = BTD_WEIGHT_SHADER if layered else BTD_TERRAIN_SHADER
	material.shader = shader
	var pages: Array = cfg.get("materials", [])
	if layered:
		if pages.is_empty() or pages.size() > 12 or weights.size() != ceili(pages.size() / 4.0):
			_fail("btd_weight_pages", 65)
			return {}
		material.set_shader_parameter("page_count", pages.size())
		for index in weights.size():
			var raw := _pinned(weights[index], "btd_weights")
			if raw.size() != width * height * 4:
				_fail("btd_weight_size", 65)
				return {}
			var page_image := Image.create_from_data(width, height, false, Image.FORMAT_RGBA8, raw)
			if page_image == null or page_image.is_empty():
				_fail("btd_weight_image", 65)
				return {}
			material.set_shader_parameter("w%d" % index, ImageTexture.create_from_image(page_image))
	else:
		var image := Image.create_from_data(width, height, false, Image.FORMAT_RGBA8, index_raw)
		if image == null or image.is_empty() or weight_raw.size() != width * height:
			_fail("btd_index_or_weight_image", 65)
			return {}
		var weight_image := Image.create_from_data(width, height, false, Image.FORMAT_R8, weight_raw)
		if weight_image == null or weight_image.is_empty():
			_fail("btd_weight_image", 65)
			return {}
		material.set_shader_parameter("index_tex", ImageTexture.create_from_image(image))
		material.set_shader_parameter("weight_tex", ImageTexture.create_from_image(weight_image))
	for slot in mini(pages.size(), 12 if layered else 8):
		var page_raw := _pinned(pages[slot], "btd_material")
		if page_raw.is_empty():
			return {}
		var page := Image.new()
		if page.load_dds_from_buffer(page_raw) != OK:
			_fail("btd_material_dds", 65)
			return {}
		material.set_shader_parameter("tex%d" % slot, ImageTexture.create_from_image(page))
	var old_origin := float(grid.get("worldOrigin", -200.0))
	var origin := Vector2(float(grid.get("originX", old_origin)), float(grid.get("originY", old_origin)))
	material.set_shader_parameter("grid_size", Vector2(width, height))
	material.set_shader_parameter("world_origin", origin)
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
		"origin": origin,
		"sampleStep": float(grid.get("sampleStep", 0.78125))}
	return {"cells": int(grid.get("cells", 25)), "surfaces": 1,
		"ring_triangles": int(cfg.get("ring_triangles", 0)), "far_field": str(cfg.get("far_field", "none"))}


## Ground offset for one instance: the BTD surface is a regular grid of native (x, y) samples
## with the height in native z, sampled bilinearly at the same (x, -y) convention the land path
## uses so the object grounding code stays one branch.
func _btd_ground_height(x: float, y: float) -> float:
	if _btd_heights.is_empty() or _btd_grid.is_empty():
		return NAN
	var width := int(_btd_grid.width)
	var height := int(_btd_grid.height)
	var origin: Vector2 = _btd_grid.origin
	var step := float(_btd_grid.sampleStep)
	var gx := (x - origin.x) / step
	var gy := (-y - origin.y) / step
	if gx < 0.0 or gy < 0.0 or gx > float(width - 1) or gy > float(height - 1):
		return NAN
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
		"worker_pid": OS.get_process_id(), "ready_ms": _ready_ms,
		"viewport": {"width": int(_config.resolution.width), "height": int(_config.resolution.height),
			"instance_id": _viewport.get_instance_id(), "camera_instance_id": _camera.get_instance_id()},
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
