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
const TreeLOD = preload("res://exterior_tree_lod.gd")
const CompositeLOD = preload("res://starfield_object_lod.gd")
const TextureUpload = preload("res://scene_texture_upload.gd")
const Weather = preload("res://exterior_weather.gd")

const SCHEMA := "bgs-scene-exterior-view/v1"
const RECEIPT_SCHEMA := "bgs-scene-exterior-view-result/v1"
# Ground contact is a small preview correction, not a replacement for authored Z.
# The observed FO4 LAND vs LOD seam error reaches 68 BU; allow one 8-BU step past it.
const FO4_LAND_CONTACT_TOLERANCE_BU := 72.0
# About one BTD LOD0 sample spacing (0.78125 m); retain larger authored separations.
const STARFIELD_BTD_CONTACT_TOLERANCE_M := 0.75

const OBJECT_SHADER := """shader_type spatial;
render_mode cull_disabled;
#ifdef BGS_FACEGEN
uniform sampler2D diffuse_tex : filter_linear_mipmap, repeat_enable;
uniform sampler2D facegen_tex : filter_linear_mipmap, repeat_disable;
uniform float hair_index = -1.0;
#else
uniform sampler2D diffuse_tex : source_color, filter_linear_mipmap, repeat_enable;
// The diffuse page is an index for a flagged FO4 BGSM, not sRGB albedo.
uniform sampler2D palette_index : filter_linear_mipmap, repeat_enable;
uniform sampler2D palette_tex : source_color, filter_linear, repeat_disable;
uniform bool palette_bgra = false;
uniform int palette_mode = 0;
uniform float palette_row = 0.0;
#endif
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
uniform bool vertex_rgb = false;
uniform bool vertex_opacity = false;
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
#ifdef BGS_FACEGEN
	// Both pages are authored in sRGB. Keep intensity indices in UNORM
	// until after the lookup or complexion detail transfer, as indoors.
	if (hair_index >= 0.0) {
		sampled.rgb = textureLod(facegen_tex, vec2(sampled.r, hair_index), 0.0).rgb;
	} else {
		vec3 base = texture(facegen_tex, uv).rgb;
		vec3 low = textureLod(facegen_tex, uv, 4.0).rgb;
		sampled.rgb *= clamp((base + vec3(0.01)) / (low + vec3(0.01)), vec3(0.5), vec3(1.5));
	}
	sampled.rgb = mix(sampled.rgb / 12.92, pow((sampled.rgb + 0.055) / 1.055, vec3(2.4)), greaterThan(sampled.rgb, vec3(0.04045)));
#else
	if (palette_mode == 1) {
		float index_value = texture(palette_index, uv).r;
		vec3 mapped = textureLod(palette_tex, vec2(index_value, palette_row), 0.0).rgb;
		sampled.rgb = palette_bgra ? mapped.bgr : mapped;
	} else if (palette_mode == 2) {
		sampled.a = textureLod(palette_tex, vec2(sampled.a, palette_row), 0.0).a;
	}
#endif
	// NIF tint bytes are UNORM factors, not a second sRGB colour page.
	// Grass's COLOR already contains the MultiMesh clump tint.
	if (vertex_rgb && !use_clump_tint) sampled.rgb *= COLOR.rgb;
	float coverage = has_opacity ? texture(opacity_tex, uv).r : sampled.a;
	if (vertex_opacity && !use_clump_tint) coverage *= COLOR.a;
	if (alpha_cut && coverage < alpha_threshold) discard;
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
	// SOURCE_OVER_COVERAGE
	if (sampled_normal_debug) { ALBEDO = vec3(0.0); EMISSION = clamp(debug_ts * 0.5 + 0.5,0.0,1.0); }
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""

const DrawMap = preload("res://scene_draw_map.gd")
var _draw_map: RefCounted = DrawMap.new() if DrawMap.enabled() else null
## Track GPU readiness across pose requests, not PNG files. A hot capture still
## reads back a fresh image, but does not poll an already stable scene.
class FrameStability:
	const LIMIT := 12
	const MATCHES := 3
	var dirty := true
	var readbacks := 0
	var unstable := false
	var _last_sha := ""
	var _view := []
	var matches := 0
	var errors := 0
	var warmup := false
	var warmup_readbacks := 0

	func retry_empty() -> bool:
		errors += 1
		_last_sha = ""
		matches = 0
		return errors < 3 and readbacks + errors < LIMIT

	func begin(camera: Dictionary, layers: int, normals: bool) -> void:
		var view := [camera, layers, normals]
		if _view != view:
			dirty = true
			_view = view.duplicate(true)
		warmup = dirty
		warmup_readbacks = 0
		errors = 0
		_reset_samples()

	func _reset_samples() -> void:
		readbacks = 0
		unstable = false
		_last_sha = ""
		matches = 0

	func discard_warmup() -> void:
		warmup_readbacks = readbacks
		warmup = false
		dirty = true
		_reset_samples()

	func accept(sha: String) -> bool:
		readbacks += 1
		if not dirty:
			return true
		matches = matches + 1 if _last_sha == sha else 1
		_last_sha = sha
		if matches >= MATCHES:
			dirty = false
			return true
		unstable = readbacks + errors >= LIMIT
		return unstable


var _stability := FrameStability.new()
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
# Opt-in consumer stage clocks (BGS_EXTERIOR_PROFILE=1). Product receipts stay unchanged;
# the split exists to name the actual cost before anything is rewritten.
var _profile_on := false
var _prof: Dictionary = {}
var _prof_packages: Array = []
var _prof_poses: Array = []
var _prof_package_open_us: int = 0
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
# Some FO4 cells are floored by placed meshes only. They still own their
# object package and their share of the LOD footprint, but not a heightfield.
var _mesh_only_cells: Dictionary = {}
var _facegen_shaders: Dictionary = {}
# Base draw membership belongs to a mounted/prefetched cell; record edits
# remain session-local and take precedence over stale package completion.
var _stream_base_draws: Dictionary = {}
var _stream_edits: Dictionary = {}
var _stream_edit_revision := 0
var _stream_pending: Dictionary = {}
var _stream_ring_materials: Array[ShaderMaterial] = []
var _stream_mask: ImageTexture
var _stream_skirts: Node3D
var _stream_seq := 0
var _terrain: Dictionary = {}
var _terrain_source: String = "land_layers"
# Authored weather needs the same two nodes every exterior already builds.
var _world_env: Environment
var _sun: DirectionalLight3D
var _weather: Dictionary = {}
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
# A finite city job can refer to the same mip across many disjoint packages.
# Only nodes hold the textures alive. IDs remain local to the current package.
var _finite_texture_views: Dictionary = {}
var _reused_texture_views := 0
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
	_profile_on = OS.get_environment("BGS_EXTERIOR_PROFILE") == "1"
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
	# Starfield exterior coordinates are metres. The LAND camera's 5 BU
	# near plane would clip a whole person at conversational distance.
	_camera.near = 0.08 if _config.get("terrain", {}).get("source") == "btd_surface" else 5.0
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
	_world_env = env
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
	_sun = sun
	_world.add_child(sun)
	if _config.has("lighting"):
		_apply_exterior_lighting(_config.lighting, env, sun)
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


func _apply_exterior_lighting(cfg: Dictionary, env: Environment, sun: DirectionalLight3D) -> void:
	var btd := str(_config.get("terrain", {}).get("source", "")) == "btd_surface"
	sun.shadow_enabled = cfg.shadows
	if sun.shadow_enabled:
		RenderingServer.directional_shadow_atlas_set_size(int(cfg.shadow_size), false)
		sun.directional_shadow_max_distance = float(cfg.shadow_distance)
		sun.directional_shadow_split_1 = 0.055
		sun.directional_shadow_split_2 = 0.17
		sun.directional_shadow_split_3 = 0.43
		sun.directional_shadow_fade_start = 0.88
		sun.shadow_bias = float(cfg.shadow_bias)
		sun.shadow_normal_bias = float(cfg.normal_bias)
	env.tonemap_mode = {"aces": Environment.TONE_MAPPER_ACES, "filmic": Environment.TONE_MAPPER_FILMIC,
		"linear": Environment.TONE_MAPPER_LINEAR}[cfg.tonemap]
	env.tonemap_exposure = float(cfg.exposure)
	env.ssao_enabled = cfg.ssao
	if env.ssao_enabled:
		# Both the kernel and the global distance fade use world-space units.
		var scale := 1.0 if btd else 70.0
		RenderingServer.environment_set_ssao_quality(RenderingServer.ENV_SSAO_QUALITY_HIGH,
			false, 0.5, 2, 45.0 * scale, 95.0 * scale)
		env.ssao_radius = float(cfg.ao_radius)
		env.ssao_intensity = float(cfg.ao_intensity)
		env.ssao_detail = 0.65
		env.ssao_light_affect = 0.32


func _load_composite_lod() -> void:
	if not _config.has("object_lod"):
		return
	var data := _pinned(_config.object_lod,"object_lod")
	if _fail_code != 0:
		return
	var size := int(_config.get("near_window_size", 0)) if not _stream_directory.is_empty() else 0
	var report := CompositeLOD.attach(_world, data, _stream_object_lod, size)
	if int(report.get("surfaces", 0)) > 0 and size >= 3:
		report["handoff"] = {"mode":"camera-fragment", "outer_m":100*(size >> 1), "blend_m":32}
	if not report.ok:
		_fail_detail = report
		_fail("starfield_object_lod",65)
		return
	_terrain["object_lod"] = report


func _load_map_models(seen: Dictionary) -> void:
	if not _config.has("map_models") or _fail_code != 0:
		return
	var data := _pinned(_config.map_models,"map_models")
	if _fail_code != 0:
		return
	var report := CompositeLOD.attach_map(_world,data,seen)
	if not report.ok:
		_fail_detail = report
		_fail("starfield_map_models",65)
		return
	_terrain["map_models"] = report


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


## Authored sky, sun and fog from the job. An unavailable packet is returned as-is and
## leaves the deterministic environment above untouched.
func _apply_weather() -> void:
	if not _config.has("weather"):
		return
	_pinned(_config.weather, "weather")
	if _fail_code != 0:
		return
	_weather = Weather.apply(_config.weather, _pinned, _world_env, _world_env.sky, _sun)
	_terrain["weather"] = _weather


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
		_load_composite_lod()
		if _fail_code != 0:
			return
		_load_water()
		if _fail_code != 0:
			return
		_apply_weather()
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
	if cells.is_empty() and _mesh_only_cells.is_empty():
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
	_apply_weather()
	if _fail_code != 0:
		return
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
	var physical := []
	for cell in doc.get("cells", []):
		if cell.has("height") and cell.height.is_empty() and cell.get("flags", {}).get("hasNormals") == false and cell.get("layers", []).is_empty():
			_mesh_only_cells["%d,%d" % [cell.grid[0], cell.grid[1]]] = true
		else:
			physical.append(cell)
	doc["cells"] = physical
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
	var coverage := near_cells.duplicate()
	coverage.merge(_mesh_only_cells)
	var expected := _near_block_rect(coverage)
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
		_load_map_models(_package_stream_seen)
		if _fail_code != 0:
			return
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
		_load_map_models({})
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
	_load_map_models(seen_instances)
	total["parts"] = parts
	return total


func _load_objects(package_cfg: Dictionary, seen_instances: Dictionary, parent: Node3D = null,
		cell_key: String = "", explicit_edit: bool = false, grass_rows: Dictionary = {}) -> Dictionary:
	var pkg_t0 := Time.get_ticks_usec()
	var pkg_entry_us := pkg_t0
	if _profile_on:
		_prof_package_open_us = pkg_t0
	var raw := _read(str(package_cfg.path), int(package_cfg.bytes), 268435456)
	if raw.is_empty() or _sha(raw) != str(package_cfg.sha256):
		_fail("package_pin", 65)
		return {}
	_tick("pkg_read", pkg_t0)
	pkg_t0 = Time.get_ticks_usec()
	# The strict scan is the same one admit() runs, but here it sits beside the geometry
	# decode instead of in front of it. It is still the gate: a package that fails it is
	# never published and no frame is written.
	var strict: Array = [null]
	var admit_task := WorkerThreadPool.add_task(func() -> void:
		strict[0] = JsonAdmission.new().validate(raw, 268435456), false, "exterior admission")
	var decoder := JSON.new()
	var parsed_ok := decoder.parse(raw.get_string_from_utf8()) == OK
	var scene: Dictionary = decoder.data if parsed_ok else {}
	_tick("pkg_admit", pkg_t0)
	if not parsed_ok:
		WorkerThreadPool.wait_for_task_completion(admit_task)
		_fail("package_json", 65)
		return {}
	if _profile_on:
		_prof["json_bytes"] = int(_prof.get("json_bytes", 0)) + raw.size()
	pkg_t0 = Time.get_ticks_usec()
	_package_dir = str(package_cfg.path).get_base_dir()
	_enable_starfield_normals = str(scene.get("game", "")) == "starfield" and bool(_config.get("object_normal_maps", true))
	_package_signed_normals.clear()
	var files: Dictionary = {}
	for row in scene.get("files", []):
		files[str(row.file_id)] = {"path": str(row.path), "bytes": int(row.get("bytes", 0))}
	_tick("pkg_files", pkg_t0)
	pkg_t0 = Time.get_ticks_usec()
	var package_dir := _package_dir
	var alpha_images := {}
	var face_bases := {}
	for surface in scene.get("surfaces", []):
		var material: Dictionary = surface.get("material", {})
		var face: Dictionary = material.get("facegen", {})
		if face.has("texture") and not face.has("hair_index"):
			face_bases[face.texture] = true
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
	var fo4: bool = scene.get("game") == "fallout4"
	# Texture file reads and Image decoding are CPU-only, so they run beside the
	# geometry decode; only the GPU upload stays on the main thread.
	var texture_rows: Array = scene.get("textures", [])
	var prepared: Array = []
	prepared.resize(texture_rows.size())
	var texture_tasks: Array = []
	for i in texture_rows.size():
		var row: Dictionary = texture_rows[i]
		var slot := i
		var texture_id := str(row.get("texture_id", ""))
		var needs_alpha := alpha_images.has(texture_id)
		var face_base := face_bases.has(texture_id)
		texture_tasks.append(WorkerThreadPool.add_task(func() -> void:
			prepared[slot] = _prepare_package_texture(row, files, package_dir, needs_alpha, fo4, face_base),
			false, "exterior texture"))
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
	_tick("pkg_draw_index", pkg_t0)
	pkg_t0 = Time.get_ticks_usec()

	var drawn := 0
	var grounded := 0
	var alpha_cut := 0
	var normal_mapped := 0
	var two_layer := 0
	var three_layer := 0
	var missing := 0
	var instance_min: Dictionary = {}
	var draw_rows: Array = []
	var order: Array = []
	var index_of: Dictionary = {}
	for draw in scene.get("draws", []):
		var surface_id := str(draw.surface_id)
		if not surfaces.has(surface_id):
			missing += 1
			continue
		draw_rows.append(draw)
		if not index_of.has(surface_id):
			index_of[surface_id] = order.size()
			order.append(surface_id)
	# One parallel decode per distinct surface, in first-appearance order: the same
	# arrays and the same authored first-lowest vertex, none of it serial.
	var decoded: Array = []
	decoded.resize(order.size())
	var decode_tasks: Array = []
	var grass_batch := not grass_rows.is_empty()
	for i in order.size():
		var surface_row: Dictionary = surfaces[order[i]]
		var slot := i
		decode_tasks.append(WorkerThreadPool.add_task(func() -> void:
			decoded[slot] = _decode_surface_arrays(surface_row, files, package_dir, grass_batch),
			false, "exterior surface"))
	for task in decode_tasks:
		WorkerThreadPool.wait_for_task_completion(task)
	_tick("pkg_decode", pkg_t0)
	pkg_t0 = Time.get_ticks_usec()
	for draw in draw_rows:
		var decode: Dictionary = decoded[index_of[str(draw.surface_id)]]
		if not bool(decode.get("ok", false)):
			missing += 1
			continue
		var world: Array = draw.effective_world_source
		var lowest := INF
		var lowest_x := 0.0
		var lowest_y := 0.0
		var placed := Vector3.ZERO
		# A placement keeps the native z axis when the third matrix row is a pure
		# z scale, so the authored first-lowest vertex decides z for every instance
		# of this surface: the exact vertex the full scan would pick.
		if float(world[8]) == 0.0 and float(world[9]) == 0.0 and float(world[10]) > 0.0:
			var first: Array = decode.first_lowest
			placed = _transform(world, Vector3(float(first[1]), float(first[2]), float(first[0])))
			lowest = placed.z
			lowest_x = placed.x
			lowest_y = placed.y
		else:
			var positions: PackedVector3Array = decode.positions
			for index in positions.size():
				placed = _transform(world, positions[index])
				# Native z is up; the terrain module samples in a y-up frame where its
				# ground plane is (x, -y).
				if placed.z < lowest:
					lowest = placed.z
					lowest_x = placed.x
					lowest_y = placed.y
		var instance := str(draw.instance_id)
		if not instance_min.has(instance) or lowest < float(instance_min[instance][0]):
			instance_min[instance] = [lowest, lowest_x, lowest_y]
	_tick("pkg_lowest_z", pkg_t0)
	pkg_t0 = Time.get_ticks_usec()
	var offsets: Dictionary = {}
	# A live xEdit position is authoritative, including deliberately raised Z.
	if not explicit_edit and bool(_config.get("ground_objects", true)) and not _terrain.is_empty():
		var heights: Dictionary = {}
		for key in _terrain_cells.keys():
			heights[key] = _terrain_cells[key].heights
		for instance in instance_min.keys():
			if str(instance).begins_with("actor-"):
				# One ACHR origin for all parts; don't ground a head or hands independently.
				continue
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
			var offset := _ground_contact_offset(float(values[0]), ground, tolerance) if is_finite(tolerance) else _skyrim_ground_lift(float(values[0]), ground)
			if not is_finite(offset):
				continue
			offsets[instance] = offset
			grounded += 1
	_tick("pkg_ground", pkg_t0)
	pkg_t0 = Time.get_ticks_usec()
	for task in texture_tasks:
		WorkerThreadPool.wait_for_task_completion(task)
	for slot in prepared.size():
		var item: Variant = prepared[slot]
		if item is Dictionary and not item.is_empty():
			_upload_package_texture(item)
		prepared[slot] = null  # drop CPU image after upload, before committing the mesh batch
	_tick("pkg_textures", pkg_t0)
	# Both ordinary draws and authored grass require completed texture uploads,
	# decoded surfaces and a successful strict scan before attaching any meshes.
	WorkerThreadPool.wait_for_task_completion(admit_task)
	var strict_result: Dictionary = strict[0] if strict[0] is Dictionary else {}
	if not bool(strict_result.get("ok", false)):
		_fail_detail = {"strict_json": strict_result.get("error", {})}
		_fail("package_json", 65)
		return {}
	if not grass_rows.is_empty():
		return _grass_meshes(draw_rows, surfaces, decoded, index_of, grass_rows, parent)
	pkg_t0 = Time.get_ticks_usec()

	# The package places objects in the game's native frame (z up); the terrain module
	# works in a y-up frame, so one rotated parent converts the whole object tree.
	var frame := Node3D.new()
	frame.name = "objects"
	frame.rotation = Vector3(-PI / 2.0, 0.0, 0.0)
	(parent if parent != null else _world).add_child(frame)
	var root := Node3D.new()
	frame.add_child(root)
	var bindings := DrawMap.surfaces(scene) if _draw_map != null else {}
	for draw in draw_rows:
		var surface_id := str(draw.surface_id)
		var surface: Dictionary = surfaces[surface_id]
		var material_row: Dictionary = surface.material
		# One mesh and one material per surface, shared by every instance: a 15k-draw exterior
		# exhausts the renderer's RID pool when each draw allocates its own mesh and shader.
		var mesh: ArrayMesh = _surface_cache.get(surface_id)
		if mesh == null:
			var decode: Dictionary = decoded[index_of[surface_id]]
			if not bool(decode.get("ok", false)):
				continue
			var mesh_t0 := Time.get_ticks_usec()
			mesh = _commit_surface_mesh(decode)
			_tick("build_mesh", mesh_t0)
			if mesh == null:
				missing += 1
				continue
			_surface_cache[surface_id] = mesh
		var instance := str(draw.instance_id)
		var offset := float(offsets.get(instance, 0.0)) if bool(_config.get("ground_objects", true)) else 0.0
		var positioned := _translate(draw.effective_world_source, 0.0, 0.0, offset)
		var material_t0 := Time.get_ticks_usec()
		var node := MeshInstance3D.new()
		node.mesh = mesh
		var object_material := _object_material(material_row,
			surface.geometry.get("frames", {}).get("file_id") != null,
			int(surface.geometry.get("uv2", {}).get("count", 0)) > 0)
		_tick("build_material", material_t0)
		node.material_override = object_material
		if _draw_map != null:
			_draw_map.add(node, draw, bindings)
		if object_material.shader == _two_layer_shader:
			if bool(object_material.get_shader_parameter("two_layer")):
				two_layer += 1
			if object_material.get_shader_parameter("three_layer") == true:
				three_layer += 1
			if (int(object_material.get_shader_parameter("texture_bits")) & 66) != 0:
				normal_mapped += 1
		elif bool(object_material.get_shader_parameter("has_normal")):
			normal_mapped += 1
		var node_t0 := Time.get_ticks_usec()
		node.transform = _basis(positioned, instance.begins_with("actor-"))
		if not cell_key.is_empty():
			var id := instance.to_lower()
			if not _stream_base_draws.has(cell_key): _stream_base_draws[cell_key] = {}
			var by_record: Dictionary = _stream_base_draws[cell_key]
			if not by_record.has(id): by_record[id] = []
			by_record[id].append(node)
			if _terrain_source == "land_layers" and not instance.begins_with("actor-") \
					and bool(_config.get("ground_objects", true)):
				# Keep the unadjusted world contact and this draw's authored Z.
				# Replaying a paint or height edit must never accumulate offsets.
				var anchor: Array = instance_min[instance]
				node.set_meta("land_contact", [anchor[1],anchor[2],anchor[0],draw.effective_world_source[11],
					str(scene.get("game", "")) == "fallout4"])
			node.visible = not _stream_edits.has(id)
		root.add_child(node)
		# Track only opaque REFRs. The group follows normal mount, replacement
		# and drop lifetimes; foliage cards, glass, actors and LOD are not walls.
		if not _stream_directory.is_empty() and _terrain_source == "land_layers" \
				and instance.to_lower().begins_with("refr-") and not material_row.raster.get("alpha_test", false) \
				and not material_row.raster.get("alpha_blend", false):
			node.set_meta("clearance_ref", instance)
			node.add_to_group(CameraClearance.SOLID_GROUP)
		_tick("build_node", node_t0)
		if _config.has("overview_clearance"):
			_occluder_bounds.append({"instance": instance, "bounds": node.global_transform * mesh.get_aabb()})
		drawn += 1
		if bool(material_row.raster.get("alpha_test", false)):
			alpha_cut += 1
	_tick("pkg_build", pkg_t0)
	if _profile_on:
		_prof_packages.append({"package": str(package_cfg.get("path", "")).get_file(),
			"instances": drawn, "surfaces": _surface_cache.size(),
			"textures": _package_images.size() + _package_signed_normals.size(),
			"mount_us": Time.get_ticks_usec() - _prof_package_open_us,
			"total_us": Time.get_ticks_usec() - pkg_entry_us})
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
	report.merge(_load_objects(doc.package,{},parent,"",false,rows),true)
	report.attach_ms = (Time.get_ticks_usec()-tick)/1000.0
	return report


func _grass_meshes(draws: Array, surfaces: Dictionary, decoded: Array, index_of: Dictionary, rows: Dictionary, parent: Node3D) -> Dictionary:
	var frame := Node3D.new()
	frame.name = "near_grass"
	frame.rotation.x = -PI / 2.0
	var used := {}
	var meshes := 0
	var triangles := 0
	for draw in draws:
		var key := "%08X" % str(draw.instance_id).trim_prefix("refr-").hex_to_int()
		if not rows.has(key):
			continue
		var points: Array = rows[key]
		if points.is_empty():
			continue
		var surface: Dictionary = surfaces[str(draw.surface_id)]
		var count := int(surface.geometry.indices.count) / 3
		if triangles + count*points.size() > 500000:
			continue
		var surface_id := str(draw.surface_id)
		var mesh: ArrayMesh = _surface_cache.get(surface_id)
		if mesh == null:
			var decode: Dictionary = decoded[index_of[surface_id]]
			if not bool(decode.get("ok", false)):
				continue
			mesh = _commit_surface_mesh(decode)
			_surface_cache[surface_id] = mesh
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


## TES5 shares the FO4 LAND quantization tolerance, but only corrects slight
## burial. Preserve raised props and intentionally embedded piers and cliffs.
static func _skyrim_ground_lift(lowest_z: float, terrain_z: float) -> float:
	var lift := _ground_contact_offset(lowest_z, terrain_z, FO4_LAND_CONTACT_TOLERANCE_BU)
	return lift if lift > 0.0 else NAN


## Snap only plausible terrain contacts; hanging meshes and raised structures
## keep their record placement. This offset is added to world translation Z.
static func _ground_contact_offset(lowest_z: float, terrain_z: float, tolerance: float) -> float:
	var delta := terrain_z - lowest_z
	return delta if is_finite(delta) and absf(delta) <= tolerance else NAN


## Per-surface stream decode, pure CPU so a worker thread may run it: reads the four
## declared streams and decodes the arrays exactly as the serial loader did. Also
## records the authored first-lowest vertex, which is the vertex a full z scan picks.
func _decode_surface_arrays(surface: Dictionary, files: Dictionary, package_dir: String, grass_batch: bool = false) -> Dictionary:
	var geometry: Dictionary = surface.geometry
	var vertex_count := int(geometry.vertices.count)
	var stride := int(geometry.vertices.stride_bytes)
	var vertices := _read_stream_at(package_dir, files, str(geometry.vertices.file_id), vertex_count * stride)
	var indices_raw := _read_stream_at(package_dir, files, str(geometry.indices.file_id),
		int(geometry.indices.count) * 4)
	if vertices.is_empty() or indices_raw.is_empty():
		return {"ok": false}
	var frames_raw := PackedByteArray()
	var frames_row: Dictionary = geometry.get("frames", {})
	var frame_stride := int(frames_row.get("stride_bytes", 28))
	if not frames_row.is_empty() and frames_row.get("file_id") != null:
		frames_raw = _read_stream_at(package_dir, files, str(frames_row.file_id),
			int(frames_row.count) * frame_stride)
	var positions := PackedVector3Array()
	var normals := PackedVector3Array()
	var tangents := PackedFloat32Array()
	var uv2s := PackedVector2Array()
	var uv2_row: Dictionary = geometry.get("uv2", {})
	var uv2_raw := PackedByteArray()
	if int(uv2_row.get("count", 0)) == vertex_count:
		uv2_raw = _read_stream_at(package_dir, files, str(uv2_row.file_id), vertex_count * 8)
		if not uv2_raw.is_empty():
			uv2s.resize(vertex_count)
	var uvs := PackedVector2Array()
	positions.resize(vertex_count)
	normals.resize(vertex_count)
	tangents.resize(vertex_count*4)
	uvs.resize(vertex_count)
	var lowest := INF
	var lowest_x := 0.0
	var lowest_y := 0.0
	for index in vertex_count:
		var base := index * stride
		var point := Vector3(vertices.decode_float(base), vertices.decode_float(base + 4),
			vertices.decode_float(base + 8))
		positions[index] = point
		if point.z < lowest:
			lowest = point.z
			lowest_x = point.x
			lowest_y = point.y
		uvs[index] = Vector2(vertices.decode_float(base + 12), vertices.decode_float(base + 16))
		if not frames_raw.is_empty():
			var fbase := index * frame_stride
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
		return {"ok": false}
	# Layer masks can select any vertex colour channel, including alpha. Preserve
	# the complete stream through the worker/main-thread handoff.
	var colors := PackedColorArray()
	var rgba: Dictionary = geometry.get("rgba8", {})
	var layered: bool = surface.material.get("kind") in ["fixed-opaque-two-layer-v1", "fixed-opaque-n-layer-v1"]
	var modulated: bool = not grass_batch and _terrain_source == "land_layers" and surface.material.get("kind") == "single-layer-v1" \
		and (surface.material.get("vertex_color_affects_material", false) or surface.material.get("vertex_alpha_affects_material", false))
	if (layered or modulated) and int(rgba.get("count", 0)) == vertex_count and rgba.get("file_id") != null:
		var bytes := _read_stream_at(package_dir, files, str(rgba.file_id), vertex_count * 4)
		if not bytes.is_empty():
			colors.resize(vertex_count)
			for index in vertex_count:
				var b := index * 4
				colors[index] = Color(bytes[b]/255.0, bytes[b+1]/255.0, bytes[b+2]/255.0, bytes[b+3]/255.0)
	return {"ok": true, "positions": positions, "normals": normals, "tangents": tangents,
		"uvs": uvs, "uv2s": uv2s, "colors": colors, "indices": indices, "first_lowest": [lowest, lowest_x, lowest_y]}


## Main-thread commit: the decoded arrays become the shared ArrayMesh for this surface.
func _commit_surface_mesh(decode: Dictionary) -> ArrayMesh:
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = decode.positions
	arrays[Mesh.ARRAY_NORMAL] = decode.normals
	arrays[Mesh.ARRAY_TANGENT] = decode.tangents
	arrays[Mesh.ARRAY_TEX_UV] = decode.uvs
	var uv2s: PackedVector2Array = decode.uv2s
	if not uv2s.is_empty():
		arrays[Mesh.ARRAY_TEX_UV2] = uv2s
	if not decode.colors.is_empty():
		arrays[Mesh.ARRAY_COLOR] = decode.colors
	arrays[Mesh.ARRAY_INDEX] = decode.indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


## One shader and one material per (texture, alpha-cut) pair, shared by every instance: a
## 15k-draw exterior exhausts the renderer's RID pool when each draw owns its own mesh/shader.
func _near_handoff(code: String) -> String:
	if _terrain_source == "btd_surface" and not _stream_object_lod.get("nodes", []).is_empty():
		return CompositeLOD.handoff(code, int(_stream_object_lod.get("window_size", 0)), false)
	return code


func _object_material(material_row: Dictionary, has_frames: bool = false, has_uv2: bool = false) -> ShaderMaterial:
	var kind: String = material_row.get("kind", "")
	if (kind == "fixed-opaque-two-layer-v1" and material_row.get("layers", []).size() == 2) \
			or (kind == "fixed-opaque-n-layer-v1" and material_row.get("layers", []).size() == 3 and material_row.get("blends", []).size() == 2):
		if _two_layer_shader == null:
			_two_layer_shader = ExteriorTwoLayer.shader_variant()
			_two_layer_shader.code = _near_handoff(_two_layer_shader.code)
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
	if material_row.raster.has("alpha_test_ref"):
		threshold = float(material_row.raster.alpha_test_ref) / 255.0
	var face: Dictionary = material_row.get("facegen", {})
	var face_texture: Texture2D = _package_images.get(str(face.get("texture", "")))
	var tint := _material_tint(material_row)
	# Debug aid: paint every surface that binds no colour page magenta, so "no colour page here"
	# can be checked against the picture instead of against a draw count.
	if bool(_config.get("debug_untextured", false)) and texture == null:
		tint = Color(1.0, 0.0, 1.0)
	# Every value that reaches a shader uniform belongs in the key: sharing one material
	# between two tints is invisible in code and obvious only in the rendered frame.
	var key := "%s|%s|%.6f|%s|%.3f,%.3f,%.3f" % [texture_key, str(alpha_cut), threshold,
		opacity_key, tint.r, tint.g, tint.b]
	var palette: Dictionary = material_row.get("fo4_palette", {})
	var lut: Texture2D = _package_images.get(str(palette.get("texture", "")))
	if lut != null and texture != null:
		key += "|palette|" + JSON.stringify([palette.texture,palette.row,palette.alpha,palette.bgra])
	if face_texture != null:
		key += "|face|" + JSON.stringify(face)
	if normal != null:
		key += "|" + JSON.stringify([normal_key, second_uv, normal_scale, normal_offset, normal_strength])
	var blended: bool = material_row.raster.get("blend_mode") == "alpha_blend"
	var classic := kind == "single-layer-v1" and _terrain_source == "land_layers"
	var vertex_rgb := classic and bool(material_row.get("vertex_color_affects_material", false))
	var vertex_opacity := classic and (alpha_cut or blended) and bool(material_row.get("vertex_alpha_affects_material", false))
	key += "|rgba|%s|%s" % [vertex_rgb, vertex_opacity]
	var two_sided := bool(material_row.raster.get("two_sided", false))
	var authored_opacity := float(material_row.raster.get("opacity", 1.0))
	if blended:
		key += "|blend|" + JSON.stringify([two_sided, authored_opacity])
	if _material_cache.has(key):
		return _material_cache[key]
	if _object_shader == null:
		_object_shader = Shader.new()
		_object_shader.code = _near_handoff(OBJECT_SHADER)
	var material := ShaderMaterial.new()
	if blended:
		# ALPHA in any branch would put every near object into the transparent pass.
		# Use a separate source-over variant, retaining depth test but not depth writes.
		if not _object_blend_shaders.has(two_sided):
			var shader := Shader.new()
			var raster := "render_mode blend_mix, depth_draw_never, " + ("cull_disabled;" if two_sided else "cull_back;")
			shader.code = _near_handoff(OBJECT_SHADER).replace("render_mode cull_disabled;", raster + "\nuniform float authored_opacity = 1.0;") \
				.replace("// SOURCE_OVER_COVERAGE", "ALPHA = authored_opacity * coverage;")
			_object_blend_shaders[two_sided] = shader
		material.shader = _object_blend_shaders[two_sided]
	else:
		material.shader = _object_shader
	if face_texture != null:
		var base_shader := material.shader
		if not _facegen_shaders.has(base_shader):
			var variant := Shader.new()
			variant.code = base_shader.code.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_FACEGEN")
			_facegen_shaders[base_shader] = variant
		material.shader = _facegen_shaders[base_shader]
		material.set_shader_parameter("facegen_tex", face_texture)
		material.set_shader_parameter("hair_index", float(face.get("hair_index", -1.0)))
	if blended:
		material.set_shader_parameter("authored_opacity", authored_opacity)
	material.set_shader_parameter("diffuse_tex", texture if texture != null else _neutral_page())
	if lut != null and texture != null:
		material.set_shader_parameter("palette_index", texture)
		material.set_shader_parameter("palette_tex", lut)
		material.set_shader_parameter("palette_row", float(palette.row))
		material.set_shader_parameter("palette_bgra", bool(palette.bgra))
		material.set_shader_parameter("palette_mode", 2 if palette.alpha else 1)
	if opacity != null:
		material.set_shader_parameter("opacity_tex", opacity)
	# Whether a cut-out surface owns a separate opacity page decides where the shader reads
	# coverage from, so it is a shader input and not something the shader can infer.
	material.set_shader_parameter("has_opacity", opacity != null)
	material.set_shader_parameter("vertex_rgb", vertex_rgb)
	material.set_shader_parameter("vertex_opacity", vertex_opacity)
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


## Worker-thread form of _read_stream: the package directory is passed in, never read
## from member state, so a task can run while the main thread keeps mounting.
func _read_stream_at(package_dir: String, files: Dictionary, file_id: String,
		expected: int) -> PackedByteArray:
	var row: Dictionary = files.get(file_id, {})
	var relative := str(row.get("path", ""))
	if relative.is_empty():
		return PackedByteArray()
	var file := FileAccess.open(package_dir.path_join(relative), FileAccess.READ)
	if file == null:
		return PackedByteArray()
	var bytes := file.get_buffer(file.get_length())
	file.close()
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


## Texture file read plus Image decode, pure CPU so a worker thread may run it. The
## GPU upload is a separate main-thread step because that is what a texture needs.
func _prepare_package_texture(row: Dictionary, files: Dictionary, package_dir: String,
		needs_alpha: bool, fo4: bool = false, face_base: bool = false) -> Dictionary:
	var key := str(row.get("texture_id", ""))
	if key.is_empty():
		return {}
	var file_row: Dictionary = files.get(str(row.get("file_id", "")), {})
	var relative := str(file_row.get("path", ""))
	if relative.is_empty():
		return {}
	var file := FileAccess.open(package_dir.path_join(relative), FileAccess.READ)
	if file == null:
		return {}
	var bytes := file.get_buffer(file.get_length())
	file.close()
	if bytes.is_empty():
		return {}
	var formats := {"DXT1": Image.FORMAT_DXT1, "DXT3": Image.FORMAT_DXT3,
		"DXT5": Image.FORMAT_DXT5, "RGTC_R": Image.FORMAT_RGTC_R,
		"RGTC_RG": Image.FORMAT_RGTC_RG, "BPTC_RGBA": Image.FORMAT_BPTC_RGBA,
		"RGBA8": Image.FORMAT_RGBA8}
	var format: int = formats.get(str(row.get("image_format", "RGBA8")), Image.FORMAT_RGBA8)
	# A truncated package prefix is legal. FO4's complete color chains must
	# retain their authored filtering, especially for distant indexed surfaces.
	var level_zero: int = int((row.get("mips", [{}]) as Array)[0].get("bytes", bytes.size()))
	if level_zero <= 0 or level_zero > bytes.size():
		level_zero = bytes.size()
	var payload := bytes if level_zero == bytes.size() else bytes.slice(0, level_zero)
	var view_key := ""
	if _terrain_source == "btd_surface":
		# Hash the actual bytes, not untrusted metadata. Identical bytes can still
		# require a different upload (e.g. punch-through vs opaque BC1).
		view_key = JSON.stringify([_sha(payload), int(row.width), int(row.height), format,
			str(row.get("source_format", "")), needs_alpha, face_base])
	if str(row.get("source_format", "")) == "BC5_SNORM" and format == Image.FORMAT_RGTC_RG:
		var preview := SignedNormalTexture.preview_image(int(row.width), int(row.height), payload)
		return {"key": key, "normal": true, "image": preview, "view_key": view_key} if preview != null else {}
	var mips: Array = row.get("mips", [])
	var full_chain: bool = fo4 and row.get("domain") == "linear-rgba" and mips.size() > 1 \
		and mips.size() == int(row.mip_count) and int(mips.back().width) == 1 and int(mips.back().height) == 1 \
		and int(mips.back().offset_bytes) + int(mips.back().bytes) == bytes.size()
	var image := Image.create_from_data(int(row.width), int(row.height), full_chain, format,
		bytes if full_chain else payload)
	if image == null or image.is_empty():
		return {}
	# FaceGen needs a low-frequency sample even with a truncated source chain.
	if face_base and not image.has_mipmaps() and (not image.is_compressed() or image.decompress() == OK):
		image.generate_mipmaps()
	return {"key": key, "image": image, "needs_alpha": needs_alpha, "view_key": view_key}


func _upload_package_texture(item: Dictionary) -> void:
	var key := str(item.get("key", ""))
	var normal := bool(item.get("normal", false))
	if key.is_empty() or _package_images.has(key) or (normal and not _enable_starfield_normals):
		return
	var view_key := str(item.get("view_key", ""))
	var prior: WeakRef = _finite_texture_views.get(view_key)
	var uploaded: Texture2D = prior.get_ref() if prior != null else null
	if uploaded != null:
		_reused_texture_views += 1
	else:
		uploaded = ImageTexture.create_from_image(item.image) if normal else \
			TextureUpload.create(item.image, bool(item.get("needs_alpha", false)))
		if uploaded == null:
			return
		if not view_key.is_empty():
			_finite_texture_views[view_key] = weakref(uploaded)
	if normal:
		_package_signed_normals[key] = uploaded
	else:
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


static func _basis(matrix: Array, actor: bool = false) -> Transform3D:
	var basis := Basis(Vector3(float(matrix[0]), float(matrix[1]), float(matrix[2])),
		Vector3(float(matrix[4]), float(matrix[5]), float(matrix[6])),
		Vector3(float(matrix[8]), float(matrix[9]), float(matrix[10])))
	# ActorGraph already changes the sign of the engine heading. For its
	# row-major placement use actual columns as in the interior consumer.
	if actor:
		basis = basis.transposed()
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
		_load_composite_lod()
		if _fail_code != 0:
			return
		_load_water()
		if _fail_code != 0:
			return
		_apply_weather()
		if _fail_code != 0:
			return
		_loaded = true
		_stream_publish("ready.json", {"pid": OS.get_process_id(), "adapter": RenderingServer.get_video_adapter_name(),
			"viewport": _viewport.get_instance_id(), "terrain": _terrain, "weather": _weather,
			"object_lod": _terrain.get("object_lod",{})})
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
	# Sky, sun and fog belong to the worldspace, not to individual cells.
	_apply_weather()
	if _fail_code != 0:
		return
	_loaded = true
	_stream_publish("ready.json", {"pid": OS.get_process_id(), "adapter": RenderingServer.get_video_adapter_name(),
		"viewport": _viewport.get_instance_id(), "ring": _terrain.ring,"object_lod":_terrain.get("object_lod",{}),"tree_lod":_terrain.get("tree_lod",{}),
		"weather":_terrain.get("weather",{})})


func _stream_decode_land(key: String, spec: Dictionary) -> Dictionary:
	var raw := _pinned(spec.land, "stream_land")
	if _fail_code != 0:
		return {}
	var admitted := JsonAdmission.new().admit(raw, 67108864)
	if not admitted.ok:
		_fail("stream_land_json", 65)
		return {}
	var doc := _normalise_land(admitted.value)
	_config["terrain_pages"] = spec.terrain_pages
	var pages := _resolved_pages(doc, 128)
	var cells := LodRingLayer.near_cells_from_land_layers(doc, pages, _page_normals)
	if not cells.has(key) and not _mesh_only_cells.has(key):
		_fail("stream_land_cell", 65)
		return {}
	if not _images.has("exterior_neutral_ground"):
		_placeholder_pages({}, 128)
	return cells


func _stream_mount(key: String, spec: Dictionary) -> void:
	var cells := _stream_decode_land(key, spec)
	if _fail_code != 0:
		return
	var holder := Node3D.new()
	_world.add_child(holder)
	if cells.has(key):
		LodRingLayer.add_near(holder, cells, _images)
		_terrain_cells[key] = cells[key]
	var seen: Dictionary = {}
	for pin in spec.get("packages", []):
		_surface_cache.clear()
		_material_cache.clear()
		_package_images.clear()
		_load_objects(pin, seen, holder, key)
		if _fail_code != 0:
			return
	if spec.has("grass"):
		_stream_grass[key] = _load_grass(spec.grass,holder)
		if _fail_code != 0:
			return
	# Only count identities in the packages actually admitted by this worker.
	holder.set_meta("actor_parts", seen.keys().filter(func(id): return str(id).begins_with("actor-")))
	_stream_cell_roots[key] = holder


func _resident_actor_parts() -> Dictionary:
	var result := {}
	for key in _stream_visible_keys():
		var holder: Node3D = _stream_cell_roots[key]
		if holder.has_meta("actor_parts"):
			result[key] = holder.get_meta("actor_parts")
	return result


var _stream_cell_seen: Dictionary = {}
var _stream_cell_normal_rids: Dictionary = {}
var _stream_mounted_sha := ""
var _stream_cost := {}
var _stream_reused: Array = []


## A second covering cell needs independent lifetime/visibility, not a second
## upload. Only reuse a complete, resident, unedited base REFR. The producer
## exports any instance not explicitly acknowledged here in the usual way.
func _stream_reuse_btd(key: String, requests: Dictionary) -> void:
	var frame: Node3D
	for id in requests:
		if not str(id).begins_with("refr-") or _stream_edits.has(id) or _stream_cell_seen[key].has(id):
			continue
		var source := str(requests[id])
		var draws: Array = _stream_base_draws.get(source, {}).get(id, [])
		if draws.is_empty() or not _stream_cell_normal_rids.get(source, []).is_empty():
			continue
		if frame == null:
			frame = Node3D.new()
			frame.rotation.x = -PI / 2.0
			_stream_cell_roots[key].add_child(frame)
		if not _stream_base_draws.has(key):
			_stream_base_draws[key] = {}
		var copies: Array = []
		for draw in draws:
			var node := MeshInstance3D.new()
			node.mesh = draw.mesh
			node.material_override = draw.material_override
			node.transform = draw.transform
			frame.add_child(node)
			copies.append(node)
		_stream_base_draws[key][id] = copies
		_stream_cell_seen[key][id] = "resident:" + source
		_stream_reused.append(id)


func _stream_mount_btd(key: String, spec: Dictionary) -> void:
	if not _stream_cell_roots.has(key):
		var holder := Node3D.new()
		holder.visible = not bool(spec.get("hidden", false))
		_world.add_child(holder)
		_stream_cell_roots[key] = holder
		_stream_cell_seen[key] = {}
		_stream_cell_normal_rids[key] = []
	if spec.has("reuse_references"):
		_stream_reuse_btd(key, spec.reuse_references)
	if spec.has("water_planes"):
		_attach_water(_stream_cell_roots[key], spec.water_planes)
		if _fail_code != 0:
			return
	for pin in spec.get("packages", []):
		_surface_cache.clear()
		_material_cache.clear()
		_package_images.clear()
		var before := _reused_texture_views
		var total_us := Time.get_ticks_usec()
		_stream_cost = {"decode":0, "upload":0, "mount":0}
		_load_objects(pin, _stream_cell_seen[key], _stream_cell_roots[key], key)
		_stream_cost["total"] = Time.get_ticks_usec() - total_us
		_stream_cost["reused_textures"] = _reused_texture_views - before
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

var _stream_suppressed_duplicates := 0


## One winning REFR may cover multiple ready cells. Elect the first visible
## cell, never a hidden prefetch, and transfer every surface together on drop.
## Explicit live edits always take precedence over the frozen base packages.
func _stream_visible_btd(visible: Array) -> void:
	var claimed := {}
	_stream_suppressed_duplicates = 0
	for key in _stream_cell_roots:
		_stream_cell_roots[key].visible = key in visible
	for key in visible:
		var by_id: Dictionary = _stream_base_draws.get(key, {})
		for id in by_id:
			var duplicate := claimed.has(id)
			if duplicate:
				_stream_suppressed_duplicates += 1
			claimed[id] = true
			var show_draw := not duplicate and not _stream_edits.has(id)
			for draw in by_id[id]:
				if draw.visible != show_draw:
					draw.visible = show_draw


func _stream_apply(message: Dictionary) -> void:
	if message.has("btd_update"):
		_stability.dirty = true
	_stream_mounted_sha = ""
	_stream_cost = {}
	_stream_reused = []
	for key in message.get("drop", []):
		if _stream_cell_roots.has(key):
			var holder: Node3D = _stream_cell_roots[key]
			if holder.visible:
				_stability.dirty = true
			_world.remove_child(holder)
			holder.queue_free()
			_stream_cell_roots.erase(key)
			_stream_grass.erase(key)
			_stream_base_draws.erase(key)
			_terrain_cells.erase(key)
			_mesh_only_cells.erase(key)
			if _stream_cell_normal_rids.has(key):
				_stream_free_normals(_stream_cell_normal_rids[key])
				_stream_cell_normal_rids.erase(key)
				_stream_cell_seen.erase(key)
	var entries: Dictionary = message.get("mount", {})
	if _terrain_source == "btd_surface":
		if message.has("btd_update"):
			# Weak texture views live only while a mounted cell still owns them.
			for view_key in _finite_texture_views.keys():
				if _finite_texture_views[view_key].get_ref() == null:
					_finite_texture_views.erase(view_key)
			var update: Dictionary = message.btd_update
			if _btd_node == null or update.get("center", []) != message.center:
				_fail("btd_center", 65)
				return
			var payload := _pinned(update.mesh, "btd_mesh")
			if _fail_code != 0:
				return
			var replacement := _btd_mesh(payload)
			if replacement == null:
				return
			_btd_node.mesh = replacement
			_btd_center = update.center
			_btd_sha = str(update.mesh.sha256)
		for key in entries:
			_stream_mount_btd(str(key), entries[key])
			if _fail_code != 0:
				return
			if _stream_cell_roots[key].visible:
				_stability.dirty = true
		if message.has("visible_cells"):
			var visible: Array = message["visible_cells"]
			for key in _stream_cell_roots:
				if _stream_cell_roots[key].visible != (key in visible):
					_stability.dirty = true
					break
			if not _stream_object_lod.is_empty():
				_terrain["object_lod"]["visible"] = CompositeLOD.update_resident(_stream_object_lod, visible)
			_stream_visible_btd(visible)
		return
	for key in entries:
		if not _stream_cell_roots.has(key):
			_stability.dirty = true
			_stream_mount(str(key), entries[key])
			if _fail_code != 0:
				return
	if not entries.is_empty() or not message.get("drop", []).is_empty():
		ObjectLOD.update_resident(_stream_object_lod,_stream_cell_roots)
	_ground_meshes.clear()
	if _stream_skirts == null or not entries.is_empty() or not message.get("drop", []).is_empty():
		_stream_rebuild_skirts()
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


func _stream_rebuild_skirts() -> void:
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


## Re-evaluate contacts using the sampled cell, not the anchor CELL of the REFR.
## Edited REFR overlays and actor parts retain their explicit world transforms.
func _stream_reground(heights: Dictionary) -> Dictionary:
	if heights.is_empty():
		return {"regrounded":0, "moved":0}
	var sampled := 0
	var moved := 0
	for draws in _stream_base_draws.values():
		for id in draws:
			var nodes: Array = draws[id]
			if _stream_edits.has(id) or nodes.is_empty() or not nodes[0].has_meta("land_contact"):
				continue
			var contact: Array = nodes[0].get_meta("land_contact")
			var x := float(contact[0])
			var y := float(contact[1])
			if not heights.has("%d,%d" % [floori(x / 4096.),floori(y / 4096.)]):
				continue
			sampled += 1
			var ground := LodRingLayer.sample_near_height(x,-y,heights)
			var lift := _ground_contact_offset(contact[2],ground,FO4_LAND_CONTACT_TOLERANCE_BU) \
				if contact[4] else _skyrim_ground_lift(contact[2],ground)
			if not is_finite(lift): lift = 0.0
			var changed_z := false
			for node in nodes:
				var authored := float(node.get_meta("land_contact")[3])
				if not is_equal_approx(node.position.z, authored + lift):
					node.position.z = authored + lift
					changed_z = true
			if changed_z: moved += 1
	return {"regrounded":sampled, "moved":moved}


func _stream_refresh_land(terrain: Dictionary) -> Dictionary:
	var changed := {}
	var changed_heights := {}
	var pins := {}
	var edges := {}
	var rim_changed := false
	for key in terrain:
		if not _stream_cell_roots.has(key) or not _terrain_cells.has(key):
			return {"ok":false,"error":"LAND not mounted: " + str(key)}
		var spec: Dictionary = terrain[key]
		var cells := _stream_decode_land(key, spec)
		if _fail_code != 0 or not cells.has(key):
			return {"ok":false,"error":"Invalid LAND update: " + str(key)}
		changed[key] = cells[key]
		pins[key] = [spec.land.sha256, spec.terrain_pages.sha256]
		var grid: Array = cells[key].grid
		var before: Array = _terrain_cells[key].heights
		var after: Array = cells[key].heights
		if before == after: continue  # Pure paint: no geometry contacts to re-evaluate.
		changed_heights[key] = after
		# Only changed shared edges need their two facing quadrants refreshed.
		# Read neighbour heights from their own LAND: never overwrite a seam.
		for side in 4:
			var delta: Vector2i = [Vector2i.LEFT,Vector2i.RIGHT,Vector2i.UP,Vector2i.DOWN][side]
			var adjacent := "%d,%d" % [int(grid[0])+delta.x,int(grid[1])+delta.y]
			if terrain.has(adjacent): continue
			for i in 33:
				var row := i if delta.y == 0 else (32 if delta.y > 0 else 0)
				var col := i if delta.x == 0 else (32 if delta.x > 0 else 0)
				if before[row][col] == after[row][col]: continue
				if _terrain_cells.has(adjacent):
					if not edges.has(adjacent): edges[adjacent] = []
					for q in [[1,3],[0,2],[2,3],[0,1]][side]:
						if q not in edges[adjacent]: edges[adjacent].append(q)
				else:
					rim_changed = true
				break
	# Build all resources off-tree before changing any visible mesh. Names stay
	# stable for ground queries; object roots and unrelated surfaces stay alive.
	var stage := Node3D.new()
	LodRingLayer.add_near(stage, changed, _images)
	for key in edges:
		var neighbor := {}
		neighbor[key] = _terrain_cells[key]
		LodRingLayer.add_near(stage,neighbor,_images,1024.,true,{},[],edges[key])
	for key in changed.keys() + edges.keys():
		var holder: Node3D = _stream_cell_roots[key]
		for q in 4:
			var name := "NEAR_%s_%d" % [key,q]
			var replacement := stage.get_node_or_null(name)
			if replacement == null: continue
			var old := holder.get_node(name)
			holder.remove_child(old)
			old.queue_free()
			stage.remove_child(replacement)
			holder.add_child(replacement)
	stage.free()
	_terrain_cells.merge(changed, true)
	_ground_meshes.clear()
	if rim_changed: _stream_rebuild_skirts()
	var result := _stream_reground(changed_heights)
	result.merge({"applied":changed.keys(),"edges":edges,"rim_changed":rim_changed})
	_stream_edit_revision += 1
	return {"ok":true,"land":result,"land_pins":pins,"records":_stream_edit_state()}


func _stream_edit_state() -> Dictionary:
	var applied: Array = []
	var pending: Array = []
	var removed: Array = []
	for edit in _stream_edits.values():
		if edit.action != "upsert":
			removed.append(edit.instance_id)
			continue
		# A prefetched BTD root is not a visible cell. Never draw its overlay early.
		var mount: Node3D = _stream_cell_roots.get(edit.cell)
		var active := mount != null and mount.visible
		edit.root.visible = active
		if active: applied.append(edit.instance_id)
		else: pending.append(edit.instance_id)
	return {"revision":_stream_edit_revision,"applied":applied,"pending":pending,"removed":removed}


func _stream_apply_records(message: Dictionary) -> void:
	var staged: Dictionary = {}
	var accepted: Array = []
	var packages: Array = []
	var updates: Array = []
	for edit in message.edits:
		var id := str(edit.instance_id).to_lower()
		var row := {"instance_id":edit.instance_id,"action":edit.action,
			"source_file":edit.source_file,"parent_cell":edit.parent_cell,"draws":0}
		var entry := {"action":edit.action,"instance_id":edit.instance_id,"root":null,"rids":[]}
		if edit.action == "upsert":
			var holder := Node3D.new()
			holder.visible = false
			_world.add_child(holder)
			_surface_cache.clear()
			_material_cache.clear()
			_package_images.clear()
			var seen: Dictionary = {}
			var stats := _load_objects(edit.package,seen,holder,"",true)
			if _fail_code != 0: return
			if seen.size()!=1 or not seen.has(id) or int(stats.instances)==0:
				_fail("stream_edit_membership",65)
				return
			entry.root = holder
			entry.rids = _owned_normal_rids.duplicate()
			_owned_normal_rids.clear()
			entry["cell"] = edit.cell
			packages.append(edit.package.sha256)
			row["cell"] = edit.cell
			row["translation"] = edit.translation
			row["draws"] = stats.instances
		staged[id] = entry
		accepted.append(edit.instance_id)
		updates.append(row)
	# No visible state changes until every replacement resource has loaded.
	for id in staged:
		for cell in _stream_base_draws.values():
			for draw in cell.get(id,[]): draw.visible=false
		if _stream_edits.has(id):
			var previous: Dictionary = _stream_edits[id]
			if previous.root != null:
				previous.root.visible = false
				previous.root.queue_free()
				_stream_free_normals(previous.rids)
		_stream_edits[id]=staged[id]
	_stream_edit_revision += 1
	_stability.dirty = true
	_stream_publish("%d.json"%_stream_seq,{"ok":true,"seq":_stream_seq,"pid":OS.get_process_id(),
		"accepted":accepted,"package_sha256":packages,"updates":updates,"records":_stream_edit_state()})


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
		if not _shoot():
			return
		if _fail_code == 0 and _frames.is_empty():
			# The worker remains available for retry/close after a transient GPU
			# allocation failure. Never substitute an old frame or a black PNG.
			_stream_publish("%d.json" % _stream_seq, {"ok": false, "seq": _stream_seq,
				"code": "viewport_readback_empty", "retryable": true,
				"readback_errors": _stability.errors})
		elif _fail_code == 0:
			_stream_publish("%d.json" % _stream_seq, {"ok": true, "seq": _stream_seq,
				"frame": _frames.pop_back(), "resident_keys": _stream_visible_keys(),
				"btd_sha256": _btd_sha, "btd_center": _btd_center,
				"duplicate_placements_hidden": _stream_suppressed_duplicates,
				"object_lod_visible": _terrain.get("object_lod", {}).get("visible"),
				"records": _stream_edit_state(), "actor_parts_by_cell": _resident_actor_parts(),
				"grass_cells": _stream_grass_frame,
				"sky_material_id": str(_world_env.sky.sky_material.get_instance_id())})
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
	if message.get("op") == "apply-land":
		var ack := _stream_refresh_land(message.terrain)
		ack.merge({"seq":_stream_seq,"pid":OS.get_process_id()})
		_stream_publish("%d.json" % _stream_seq, ack)
		return
	if message.get("op") == "apply-records":
		_stream_apply_records(message)
		return
	if message.get("op") not in ["frame", "update"]:
		_fail("stream_operation", 65)
		return
	_stream_apply(message)
	if _fail_code != 0:
		return
	if not _stream_edits.is_empty(): _stream_edit_state()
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
			"btd_sha256": _btd_sha, "btd_center": _btd_center,
			"reused_references": _stream_reused,
			"mounted_sha256": _stream_mounted_sha, "package_us": _stream_cost, "grass_cells": _stream_grass_frame})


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
	var eye_cell := "%d,%d" % [floori(eye.x / 4096.0), floori(-eye.z / 4096.0)]
	if pose.has("ground_offset_bu") and not _mesh_only_cells.has(eye_cell):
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
	# A classic live stream uses a ground-relative camera. Never change the
	# direction of an explicit camera or override the height of a finite shot.
	_applied_camera = pose.camera.duplicate(true)
	if pose.has("ground_offset_bu"):
		_applied_camera["eye"] = [eye.x, eye.y, eye.z]
		_applied_camera["look_at"] = [look.x, look.y, look.z]
		if not _stream_directory.is_empty() and _terrain_source == "land_layers" and not _terrain_cells.is_empty():
			var heights := {}
			for key in _terrain_cells:
				heights[key] = _terrain_cells[key].heights
			var sample := func(x: float, z: float) -> float:
				# The ring stitch helper clamps to available border cells. For
				# clearance a pending neighbour must not become a fictitious wall.
				var key := "%d,%d" % [floori(x / 4096.0), floori(-z / 4096.0)]
				if not heights.has(key) or heights[key].size() != 33:
					return NAN
				return LodRingLayer.sample_near_height(x, z, heights)
			_applied_camera = CameraClearance.over_terrain(_applied_camera, sample)
			_applied_camera = CameraClearance.over_objects(_applied_camera,
				get_nodes_in_group(CameraClearance.SOLID_GROUP), float(_viewport.size.x) / float(_viewport.size.y))
	elif _config.has("overview_clearance"):
		var aspect := float(_viewport.size.x) / float(_viewport.size.y)
		_applied_camera = CameraClearance.choose(_applied_camera, _config.overview_clearance.get("alternate", {}), _occluder_bounds, aspect)
	if _applied_camera.has("span"):
		_camera.projection = Camera3D.PROJECTION_ORTHOGONAL
		_camera.size = float(_applied_camera.span)
	else:
		_camera.fov = float(_applied_camera.fov)
	_camera.look_at_from_position(_vec(_applied_camera.eye), _vec(_applied_camera.look_at), _vec(_applied_camera.up))
	_stability.begin(_applied_camera, int(pose.get("object_layer_limit", 3)), bool(pose.get("sampled_normal_debug", false)))
	_wait = int(_config.get("frames_per_pose", 4)) if _stability.dirty else 0


var _next_memory_sample_ms := 0


func _process(_delta: float) -> bool:
	# A native device exit bypasses _fail(). Publish renderer-owned samples while
	# the finite job is alive, so the parent can report a peak without guessing
	# the physical GPU index or charging another process's resources to this one.
	if _stream_directory.is_empty() and Time.get_ticks_msec() >= _next_memory_sample_ms:
		_next_memory_sample_ms = Time.get_ticks_msec() + 1000
		print("BGS_EXTERIOR_MEMORY ", RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED))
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
	if not _shoot() or _fail_code != 0:
		return false
	_pose_index += 1
	_begin_pose()
	return false


## False means keep this pose pending, giving the normal render loop a frame
## before the next comparison. Encode only the selected readback, even at cap.
func _shoot() -> bool:
	var pose: Dictionary = _poses[_pose_index]
	var pose_t0 := Time.get_ticks_usec()
	RenderingServer.force_draw()
	# Both the Image and its optional RGBA buffer are local: only the digest
	# survives a pending return to the normal render loop.
	var image: Image = _viewport.get_texture().get_image()
	_tick("frame_readback", pose_t0)
	if image == null or image.is_empty():
		if _stability.retry_empty():
			return false
		if _stream_directory.is_empty():
			_fail("viewport_readback_empty", 74)
		return true
	# The viewport is already sRGB. Compare its normalized bytes, not the PNG.
	image.convert(Image.FORMAT_RGBA8)
	var fast: bool = _stream_pending.get("fast_png",false) == true
	var rgba := image.get_data() if fast or _stability.dirty else PackedByteArray()
	var raw_sha := _sha(rgba) if _stability.dirty else ""
	if not _stability.accept(raw_sha):
		# The compilation counters measure submitted work, not completion.
		# Keep drawing between probes with the job's normal pose cadence.
		_wait = int(_config.get("frames_per_pose", 4))
		return false
	if _stability.warmup:
		# A newly specialized shader may replace the generic pipeline just
		# after the first matching shot. Finish one real PNG in memory, but
		# publish neither it nor its digest. Start the final probe from scratch.
		var warm_png := image.save_png_to_buffer()
		if warm_png.is_empty():
			_fail("png", 74)
			return true
		_stability.discard_warmup()
		_wait = int(_config.get("frames_per_pose", 4))
		return false
	if _draw_map != null and _stream_directory.is_empty() and not _draw_map.capture(_viewport):
		_fail("draw_map", 74)
		return true
	pose_t0 = Time.get_ticks_usec()
	var started := Time.get_ticks_usec()
	var payload := rgba if fast else image.save_png_to_buffer()
	var encode_us := 0 if fast else Time.get_ticks_usec()-started
	_tick("frame_encode", pose_t0)
	pose_t0 = Time.get_ticks_usec()
	var path := str(_config.output).path_join(str(pose.id) + (".rgba8" if fast else ".png"))
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		_fail("write", 73)
		return true
	file.store_buffer(payload)
	file.close()
	_tick("frame_write", pose_t0)
	pose_t0 = Time.get_ticks_usec()
	var digest := raw_sha if fast and not raw_sha.is_empty() else _sha(payload)
	_tick("frame_sha", pose_t0)
	if _profile_on:
		_prof_poses.append({"pose": _pose_index, "us": Time.get_ticks_usec() - _pose_started_us})
	_frames.append({"id": str(pose.id), "path": path, "bytes": payload.size(),
		"format": "rgba8" if fast else "png", "encode_us": encode_us,
		"sha256": digest, "width": image.get_width(), "height": image.get_height(),
		"camera": _applied_camera, "ground": _pose_ground,
		"frame_readbacks": _stability.readbacks, "unstable_frames": _stability.unstable,
		"warmup_shot": _stability.warmup_readbacks > 0, "warmup_readbacks": _stability.warmup_readbacks,
		"matching_readbacks": _stability.matches, "readback_errors": _stability.errors,
		"object_layer_limit": int(pose.get("object_layer_limit", 3)),
		"elapsed_ms": (Time.get_ticks_usec() - _pose_started_us) / 1000.0,
		"lighting": _config.get("lighting", {"preset":"legacy"}),
		"renderer": RenderingServer.get_current_rendering_method(),
		"video_memory_bytes": RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_VIDEO_MEM_USED),
		"gpu_viewport_ms": RenderingServer.viewport_get_measured_render_time_gpu(_viewport.get_viewport_rid()),
		"cpu_viewport_ms": RenderingServer.viewport_get_measured_render_time_cpu(_viewport.get_viewport_rid())})
	return true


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
uniform vec4 edge0 = vec4(1.0,0.0,0.0,0.0);
uniform vec4 edge1 = vec4(0.0);
uniform vec4 edge2 = vec4(0.0);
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
float perimeter_noise(vec2 p) {
	vec2 corner = floor(p);
	vec2 f = smoothstep(vec2(0.0),vec2(1.0),fract(p));
	vec4 cell = vec4(0.0,1.0,79.0,80.0) + dot(corner,vec2(1.0,79.0));
	vec4 h = fract(sin(cell * 0.71531) * 14857.79);
	return mix(mix(h.x,h.y,f.x),mix(h.z,h.w,f.x),f.y);
}
// Sample the same authored LTEX page at two broader, non-aligned scales.
// Only the albedo frequency changes; the authored layer weights stay in place.
vec3 distant_page(sampler2D page, vec2 tile, float fade) {
	vec3 detail = texture(page, tile).rgb;
	if (fade <= 0.0) { return detail; }
	float coarse = max(0.0, log2(float(textureSize(page,0).x)) - 4.0);
	vec2 axis0 = vec2(dot(tile,vec2(0.8,0.6)),dot(tile,vec2(-0.6,0.8)));
	vec2 axis1 = vec2(dot(tile,vec2(-0.45,0.893)),dot(tile,vec2(-0.893,-0.45)));
	vec3 broad = mix(textureLod(page,axis0/14.3,coarse).rgb,
		textureLod(page,axis1/23.7,coarse).rgb,0.45);
	return mix(detail,broad,fade);
}
void vertex() {
	wp = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	btd_view_normal = MODELVIEW_NORMAL_MATRIX * NORMAL;
}
void fragment() {
	vec2 native = vec2(wp.x, -wp.z);
	vec2 lattice = (native - world_origin) / sample_step;
	vec2 last = grid_size - vec2(1.0);
	vec2 overflow = lattice - clamp(lattice, vec2(0.0), last);
	// No reflected cells: retain the boundary texel at the seam and then
	// blend to the whole perimeter's LTEX distribution in the preview apron.
	vec2 tile = native / tiling;
	float beyond = length(overflow) * sample_step;
	vec2 domain = mat2(vec2(0.8,0.6),vec2(-0.6,0.8))*native;
	float patches = perimeter_noise(domain / 123.0) * 0.60 + perimeter_noise(domain / 64.0) * 0.25
		+ perimeter_noise(domain / 28.0) * 0.15;
	float low = perimeter_noise(domain / 370.0);
	float grains = perimeter_noise(domain/21.7)*0.52 + perimeter_noise(domain/9.6)*0.30
		+ perimeter_noise(domain/4.7)*0.18;
	// The contact strip follows a varying tangent along the perimeter, never
	// the strip of interior cells. Break up long streaks from clamped texels.
	vec2 tangent = vec2(abs(overflow.y),abs(overflow.x)) * (vec2(1.0)-step(vec2(0.0001),abs(overflow)));
	vec2 point = lattice + tangent * (2.6*(grains-0.5) + 1.3*(patches-0.5));
	vec2 uv = (clamp(point,vec2(0.0),last) + vec2(0.5)) / grid_size;
	float apron = smoothstep(0.0, 170.0, beyond*(0.45+1.2*patches));
	float fade = mix(0.94 * smoothstep(180.0, 900.0, length(VERTEX)),1.0,apron);
	// Vary the *amount* of locally common materials, not the pattern of their
	// paint. The only positional input in the distance is the new landscape.
	vec4 factors = vec4(patches,1.0-patches,low,1.0-low);
	factors = 0.01 + 5.0 * pow(factors,vec4(3.0));
	vec4 ma = edge0*factors;
	vec4 mb = edge1*factors.yzwx;
	vec4 mc = edge2*factors.wxyz;
	float inv = 1.0/max(dot(ma+mb+mc, vec4(1.0)), 0.001);
	vec4 a = mix(texture(w0, uv),ma*inv,apron);
	vec4 b = mix(texture(w1, uv),mb*inv,apron);
	vec4 c = mix(texture(w2, uv),mc*inv,apron);
	vec3 colour = vec3(0.0);
	if (page_count > 0) { colour += distant_page(tex0, tile, fade) * a.r; }
	if (page_count > 1) { colour += distant_page(tex1, tile, fade) * a.g; }
	if (page_count > 2) { colour += distant_page(tex2, tile, fade) * a.b; }
	if (page_count > 3) { colour += distant_page(tex3, tile, fade) * a.a; }
	if (page_count > 4) { colour += distant_page(tex4, tile, fade) * b.r; }
	if (page_count > 5) { colour += distant_page(tex5, tile, fade) * b.g; }
	if (page_count > 6) { colour += distant_page(tex6, tile, fade) * b.b; }
	if (page_count > 7) { colour += distant_page(tex7, tile, fade) * b.a; }
	if (page_count > 8) { colour += distant_page(tex8, tile, fade) * c.r; }
	if (page_count > 9) { colour += distant_page(tex9, tile, fade) * c.g; }
	if (page_count > 10) { colour += distant_page(tex10, tile, fade) * c.b; }
	if (page_count > 11) { colour += distant_page(tex11, tile, fade) * c.a; }
	float distant = smoothstep(0.0,120.0,beyond);
	colour *= mix(1.0,0.42 + 0.60*patches + 0.56*grains,distant);
	// Interpolated height-field normals are shared across fine and coarse faces.
	// A screen-space cross product gives every coarse triangle its own flat light band.
	vec3 n = normalize(btd_view_normal);
	NORMAL = dot(n, VIEW) < 0.0 ? -n : n;
	float haze = 0.9 * smoothstep(0.0, 4600.0, length(overflow) * sample_step);
	ALBEDO = colour * (1.0 - haze);
	EMISSION = vec3(0.51, 0.61, 0.72) * haze;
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
	var mesh := _btd_mesh(mesh_raw)
	if mesh == null:
		return {}
	return _install_btd(cfg, mesh, heights_raw, index_raw, weight_raw)


func _btd_mesh(mesh_raw: PackedByteArray) -> ArrayMesh:
	# Vertex stream: <u32 vcount><u32 tcount><f32 xyz...><f32 uv...><u32 idx...>, already in
	# the y-up frame this script works in (the builder emits Godot axes).
	if mesh_raw.size() < 8:
		_fail("btd_mesh_size", 65)
		return null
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
		return null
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
	return mesh


var _btd_node: MeshInstance3D
var _btd_center: Array = []
var _btd_sha := ""


func _install_btd(cfg: Dictionary, mesh: ArrayMesh, heights_raw: PackedByteArray,
		index_raw: PackedByteArray, weight_raw: PackedByteArray) -> Dictionary:
	var grid: Dictionary = cfg.get("grid", {})
	var width := int(grid.get("width", 640))
	var height := int(grid.get("height", 640))
	var weights: Array = cfg.get("weight_pages", [])
	var layered := cfg.has("weight_pages")
	_btd_center = cfg.get("center", [])
	_btd_sha = str(cfg.mesh.sha256)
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
		var perimeter: Array = cfg.get("perimeter_weights", [])
		for index in weights.size():
			if index < perimeter.size():
				var mean: Array = perimeter[index]
				if mean.size() != 4:
					_fail("btd_perimeter_weights", 65)
					return {}
				material.set_shader_parameter("edge%d" % index, Vector4(mean[0],mean[1],mean[2],mean[3]))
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
	_btd_node = node
	node.mesh = mesh
	node.material_override = material
	_world.add_child(node)
	_btd_heights.resize(width * height)
	for index in width * height:
		_btd_heights[index] = heights_raw.decode_float(index * 4)
	_btd_grid = {"width": width, "height": height,
		"origin": origin,
		"sampleStep": float(grid.get("sampleStep", 0.78125))}
	return {"cells": int(grid.get("cells", 25)), "surfaces": 1, "btd_ring": cfg.get("btd_ring", {}),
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


func _tick(stage: String, started_us: int) -> void:
	# Wall time on the consumer's critical path. Independent worker tasks
	# overlap; never sum their CPU times or double-count pkg_build children.
	if not _stream_cost.is_empty() and stage.begins_with("pkg_"):
		var phase := "upload" if stage == "pkg_textures" else ("mount" if stage == "pkg_build" else "decode")
		_stream_cost[phase] += Time.get_ticks_usec() - started_us
	if not _profile_on:
		return
	_prof[stage] = int(_prof.get(stage, 0)) + (Time.get_ticks_usec() - started_us)


## Opt-in only: names the consumer cost split without changing any product receipt.
## The pose output directory is temporary (the session work root is deleted), so an
## absolute BGS_EXTERIOR_PROFILE_OUT wins when the caller wants to keep the split.
func _write_profile() -> void:
	if not _profile_on:
		return
	var path := OS.get_environment("BGS_EXTERIOR_PROFILE_OUT")
	if path.is_empty():
		var output := str(_config.get("output", ""))
		if output.is_empty() or not DirAccess.dir_exists_absolute(output):
			return
		path = output.path_join("consumer-profile.json")
	var doc := {"schema": "bgs-scene-exterior-consumer-profile/v1",
		"ready_ms": _ready_ms, "profile_us": _prof, "packages": _prof_packages,
		"poses": _prof_poses, "frames_per_pose": int(_config.get("frames_per_pose", 4)),
		"resolution": [int(_config.resolution.width), int(_config.resolution.height)]}
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		return
	file.store_string(JSON.stringify(doc, " ", false))
	file.close()


func _finish() -> void:
	if _terrain_source == "btd_surface":
		_objects["reused_texture_views"] = _reused_texture_views
	_write_profile()
	var receipt := {"schema": RECEIPT_SCHEMA, "ok": true,
		"device": {"name": RenderingServer.get_video_adapter_name(),
			"driver": RenderingServer.get_current_rendering_driver_name(),
			"method": RenderingServer.get_current_rendering_method()},
		"worker_pid": OS.get_process_id(), "ready_ms": _ready_ms,
		"viewport": {"width": int(_config.resolution.width), "height": int(_config.resolution.height),
			"instance_id": _viewport.get_instance_id(), "camera_instance_id": _camera.get_instance_id()},
		"terrain": _terrain, "objects": _objects, "frames": _frames, "weather": _weather,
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
