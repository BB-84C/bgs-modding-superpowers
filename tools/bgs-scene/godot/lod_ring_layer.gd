extends RefCounted
## Fallout 4 exterior LOD stack: authored near LAND + LOD4 ring + LOD16 far field.
##
## Everything the research renderer proved lives here so the scene worker and the tests use
## one implementation:
##   * VHGT height decode from `terrain.land_layers` style input (see docs/fo4-lod-rings.md);
##   * near LAND surfaces with per-quadrant base page + up to eight ATXT layers mixed by
##     per-vertex VTXT weights;
##   * LOD4 ring meshes clipped exactly against the near footprint (Sutherland-Hodgman per
##     rectangle edge), border vertices stitched onto the near heights, near-vertical skirt
##     strips dropped;
##   * the overlapping LOD16 tile cut along the ring rectangle (not hidden), so ground outside
##     the ring still draws.
## Depth testing is never disabled and no layer is "painted over" another.
##
## The caller owns file access, texture decoding and the camera; the fixtures are dictionaries:
##   near3x3  : {cells: {key: {grid, heights: 33x33, surfaces: [{quadrant, page, layer_pages,
##              positions, indices, weights}]}}}
##   lod4     : {tiles: {name: {positions, uvs, indices, diffuse, normal, triangle_count}}}
##   textures : {logical page name -> Texture2D}

const SCHEMA := "bgs-scene-fo4-lod-rings/v3"
const MAX_ALPHA_LAYERS := 8
const NEAR_WEIGHT_SIDE := 17
# LCWDefault01Grass01 and Grass02 refer to the same LandscapeCommonWealthDefault01 TXST.
const FO4_DEFAULT_LAND_LTEX := "000AB07D"
const LOD4_GRID_STEP_BU := 384.0
const SKIRT_NORMAL_Y := 0.25
## The ring boundary is sunk this far below the near heights so the near surface wins the depth
## test at the shared cut line instead of z-fighting with it (visible as dashes under sun light).
const STITCH_SINK_BU := 1.5
const LOD_SKIRT_DEPTH_BU := 1500.0

## Agreed light interface (with starfield-world): sun direction is a world-space unit vector that
## points from the surface toward the sun; sun colour and ambient are linear RGB in 0..1.
static var flat_ring_normals := false
static var scene_sun_direction := Vector3(0.42, 0.79, 0.44).normalized()
static var scene_sun_color := Vector3(1.0, 0.97, 0.90)
static var scene_ambient_light := Vector3(0.34, 0.37, 0.42)
static var _light_materials: Array = []


## Called by the lighting owner; every ring/near material created so far is updated and future
## ones pick the values up from the statics.
static func set_scene_light(direction: Vector3, color: Vector3, ambient: Vector3) -> void:
	scene_sun_direction = direction.normalized() if direction.length() > 0.0 else Vector3.UP
	scene_sun_color = color
	scene_ambient_light = ambient
	var alive: Array = []
	for entry in _light_materials:
		var material = entry.get_ref()
		if material == null:
			continue
		_apply_scene_light(material)
		alive.append(entry)
	_light_materials = alive


static func _apply_scene_light(material) -> void:
	material.set_shader_parameter("scene_sun_direction", scene_sun_direction)
	material.set_shader_parameter("scene_sun_color", scene_sun_color)
	material.set_shader_parameter("scene_ambient_light", scene_ambient_light)

const STITCH_DISTANCE_BU := 2.0

const SKIRT_SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded;
uniform sampler2D base_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform float tiling_bu = 1024.0;
varying vec3 world_pos;
void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
	ALBEDO = texture(base_tex, world_pos.xz / tiling_bu).rgb;
}
"""

const RING_SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded;
uniform sampler2D diffuse_tex : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D page_left : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D page_right : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D page_down : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D page_up : source_color, filter_linear_mipmap, repeat_disable;
uniform vec4 tile_bounds;
uniform vec4 neighbor_left;
uniform vec4 neighbor_right;
uniform vec4 neighbor_down;
uniform vec4 neighbor_up;
uniform float page_fade_bu = 0.0;
uniform sampler2D resident_land : filter_nearest, repeat_disable;
uniform vec3 resident_rect = vec3(0.0);
uniform vec4 debug_color = vec4(0.0);
uniform bool flat_normal = false;
uniform sampler2D normal_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform bool use_normal = false;
uniform vec3 scene_sun_direction = vec3(0.42, 0.79, 0.44);
uniform vec3 scene_sun_color = vec3(1.0, 0.97, 0.90);
uniform vec3 scene_ambient_light = vec3(0.34, 0.37, 0.42);
varying vec3 vertex_normal;
varying vec2 world_xz;
void vertex() {
	world_xz = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xz;
	// Smooth area-weighted vertex normals from the tile loader; the LOD mesh is decimated, so a
	// derivative-based normal would facet the mountains.
	vertex_normal = flat_normal ? vec3(0.0, 1.0, 0.0) \
		: normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}
void fragment() {
	if (resident_rect.z > 0.0) {
		vec2 cell = floor(vec2(world_xz.x, -world_xz.y) / 4096.0) - resident_rect.xy;
		if (all(greaterThanEqual(cell, vec2(0.0))) && all(lessThan(cell, vec2(resident_rect.z)))) {
			if (texture(resident_land, (cell + vec2(0.5)) / resident_rect.z).r > 0.5) {
				discard;
			}
		}
	}
	vec3 albedo = texture(diffuse_tex, UV).rgb;
	// A neighbour's (0,0) is not this tile's (0,0). Project into the sampled page's
	// own origin and span, and clamp to its shared edge rather than wrapping to the far edge.
	if (page_fade_bu > 0.0) {
		vec4 d = max(vec4(world_xz.x - tile_bounds.x, tile_bounds.y - world_xz.x,
			world_xz.y - tile_bounds.z, tile_bounds.w - world_xz.y), vec4(0.0));
		vec4 w = 0.5 * (vec4(1.0) - smoothstep(vec4(0.0), vec4(page_fade_bu), d));
		if (neighbor_left.z > 0.0 && w.x > 0.0) {
			albedo = mix(albedo, texture(page_left, (world_xz - neighbor_left.xy) * neighbor_left.zw).rgb, w.x);
		}
		if (neighbor_right.z > 0.0 && w.y > 0.0) {
			albedo = mix(albedo, texture(page_right, (world_xz - neighbor_right.xy) * neighbor_right.zw).rgb, w.y);
		}
		if (neighbor_down.z > 0.0 && w.z > 0.0) {
			albedo = mix(albedo, texture(page_down, (world_xz - neighbor_down.xy) * neighbor_down.zw).rgb, w.z);
		}
		if (neighbor_up.z > 0.0 && w.w > 0.0) {
			albedo = mix(albedo, texture(page_up, (world_xz - neighbor_up.xy) * neighbor_up.zw).rgb, w.w);
		}
	}
	// The cut mesh supplies smooth, clockwise-facing normals before interpolation.
	vec3 n = normalize(vertex_normal);
	vec3 light = scene_ambient_light + scene_sun_color * max(dot(n,
		normalize(scene_sun_direction)), 0.0);
	if (debug_color.a > 0.5) {
		albedo = debug_color.rgb;
	}
	ALBEDO = albedo * light;
}
"""

const NEAR_SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D base_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D base2_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D base3_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D normal_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform bool use_normal = false;
uniform float normal_strength = 0.75;
uniform sampler2D layer0_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer1_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer2_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer3_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer4_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer5_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer6_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer7_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D weights_0_3 : filter_nearest, repeat_disable;
uniform sampler2D weights_4_7 : filter_nearest, repeat_disable;
uniform bool use_layers = true;
uniform float tiling_bu = 1024.0;
uniform vec4 debug_color = vec4(0.0);
varying vec3 world_pos;
varying vec4 layer_weights_0_3;
varying vec4 layer_weights_4_7;
varying float base2_weight;
varying float base3_weight;
varying vec3 vertex_normal;
void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	// UV2 points at the authored sample's texel center. Fetch at the vertex so the same
	// triangle interpolates both sets, including the shared edge samples at row/col 16.
	layer_weights_0_3 = textureLod(weights_0_3, UV2, 0.0);
	layer_weights_4_7 = textureLod(weights_4_7, UV2, 0.0);
	// UV.x/y carry the two neighbour-quadrant base blends; ground pages are sampled by world
	// position, not by this UV.
	base2_weight = UV.x;
	base3_weight = UV.y;
	vertex_normal = (MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz;
}
void fragment() {
	vec2 uv = world_pos.xz / tiling_bu;
	vec3 base = texture(base_tex, uv).rgb;
	if (base2_weight > 0.001) {
		base = mix(base, texture(base2_tex, uv).rgb, clamp(base2_weight, 0.0, 1.0));
	}
	if (base3_weight > 0.001) {
		base = mix(base, texture(base3_tex, uv).rgb, clamp(base3_weight, 0.0, 1.0));
	}
	vec3 col = base;
	if (use_layers) {
		vec4 low = layer_weights_0_3;
		vec4 high = layer_weights_4_7;
		float total = clamp(dot(low + high, vec4(1.0)), 0.0, 1.0);
		col *= (1.0 - total);
		col += texture(layer0_tex, uv).rgb * low.x;
		col += texture(layer1_tex, uv).rgb * low.y;
		col += texture(layer2_tex, uv).rgb * low.z;
		col += texture(layer3_tex, uv).rgb * low.w;
		col += texture(layer4_tex, uv).rgb * high.x;
		col += texture(layer5_tex, uv).rgb * high.y;
		col += texture(layer6_tex, uv).rgb * high.z;
		col += texture(layer7_tex, uv).rgb * high.w;
	}
	if (debug_color.a > 0.5) {
		col = debug_color.rgb;
	}
	ALBEDO = col;
	// Lit material: DirectionalLight3D supplies diffuse light and the shadow map, so object shadows
	// land on the near ground. Macro relief comes from the heightfield vertex normal; an authored
	// page normal map adds micro detail in the horizontal plane (LAND meshes carry no tangents),
	// and pages without one simply keep the vertex normal.
	vec3 geometric = normalize(vertex_normal);
	float steep = 1.0 - smoothstep(0.0, 0.55, geometric.y);
	vec3 n = normalize(mix(geometric, vec3(0.0, 1.0, 0.0), 0.35 * steep));
	// Neutral diffuse fill keeps shadowed slopes legible; direct light still uses Godot's shadows.
	EMISSION = col * mix(0.06, 0.12, clamp(n.y, 0.0, 1.0));
	if (use_normal) {
		vec3 sampled = texture(normal_tex, uv).rgb * 2.0 - 1.0;
		n = normalize(n + vec3(sampled.x, 0.0, sampled.z) * normal_strength);
	}
	NORMAL = normalize((VIEW_MATRIX * vec4(n, 0.0)).xyz);
}
"""


## FO4/TES5 VHGT decode (verified 2026-12-10 against the LOD4 tiles, mean |d| 14 BU on 81
## interior samples): base = offset*8, row start accumulates across rows, columns accumulate
## inside a row, h = base + acc*8. Rows are Y (south -> north), columns X (west -> east).
static func decode_vhgt(rows: Array, offset: float) -> Array:
	var base := offset * 8.0
	var heights: Array = []
	heights.resize(rows.size())
	var row_start := 0.0
	for r in rows.size():
		var row: Array = rows[r]
		row_start += float(row[0])
		var acc := row_start
		var out_row: Array = []
		out_row.resize(row.size())
		out_row[0] = base + acc * 8.0
		for c in range(1, row.size()):
			acc += float(row[c])
			out_row[c] = base + acc * 8.0
		heights[r] = out_row
	return heights


## Build near-cell dictionaries from a `terrain.land_layers` document.
## `ltex_pages` maps LTEX formId -> resolved diffuse page name. FO4 quadrants without
## BTXT use the Commonwealth default LTEX, never a different quadrant's authored base.
static func near_cells_from_land_layers(doc: Dictionary, ltex_pages: Dictionary,
		ltex_normals: Dictionary = {}, blend_quadrant_bases: bool = false) -> Dictionary:
	var cells: Dictionary = {}
	var world: Dictionary = doc.get("worldspace", {})
	var fo4 := str(world.get("file", "")).to_lower() == "fallout4.esm"
	for cell in doc.get("cells", []):
		var grid: Array = cell.grid
		var gx := int(grid[0])
		var gy := int(grid[1])
		var heights := decode_vhgt(cell.height.rows, float(cell.height.offset))
		var base_by_quadrant: Dictionary = {}
		var alpha_by_quadrant: Dictionary = {}
		var dense: Dictionary = {}
		for layer in cell.get("layers", []):
			var quadrant := int(layer.quadrant)
			if str(layer.kind) == "base":
				base_by_quadrant[quadrant] = layer
			else:
				if not alpha_by_quadrant.has(quadrant):
					alpha_by_quadrant[quadrant] = []
				alpha_by_quadrant[quadrant].append(layer)
		for entry in cell.get("alpha", []):
			var grid_values: Array = []
			grid_values.resize(289)
			grid_values.fill(0.0)
			for item in entry.get("entries", []):
				var position := int(item.position)
				if position >= 0 and position < 289:
					grid_values[position] = float(item.opacity)
			dense[int(entry.layerIndex)] = grid_values
		var fallback_id := FO4_DEFAULT_LAND_LTEX if fo4 else ""
		if not fo4 and not base_by_quadrant.is_empty():
			fallback_id = str(base_by_quadrant[base_by_quadrant.keys()[0]].texture.formId)
		var base_ids: Array[String] = []
		for quadrant in 4:
			var base: Dictionary = base_by_quadrant.get(quadrant, {})
			base_ids.append(str(base.get("texture", {}).get("formId", fallback_id)))
		# A single authored normal source across the cell, or one consistent geometric
		# fallback. Per-quadrant normal on/off (or different maps) causes hard lighting cuts.
		var cell_normal := str(ltex_normals.get(base_ids[0], ""))
		for base_id in base_ids:
			if str(ltex_normals.get(base_id, "")) != cell_normal:
				cell_normal = ""
				break
		var fallback_page := str(ltex_pages.get(fallback_id, "exterior_neutral_ground"))
		var surfaces: Array = []
		for quadrant in 4:
			var base_page := str(ltex_pages.get(base_ids[quadrant], fallback_page))
			var alpha_layers: Array = alpha_by_quadrant.get(quadrant, [])
			var layer_pages: Array = []
			for index in MAX_ALPHA_LAYERS:
				if index < alpha_layers.size():
					layer_pages.append(str(ltex_pages.get(
						str(alpha_layers[index].texture.formId), base_page)))
				else:
					layer_pages.append(base_page)
			var span := _quadrant_span(quadrant)
			var neighbour_pages: Array = []
			if blend_quadrant_bases:
				for other in [quadrant ^ 1, quadrant ^ 2]:
					var other_page := str(ltex_pages.get(base_ids[other], fallback_page))
					if other_page == base_page:
						continue
					neighbour_pages.append({"quadrant": other, "page": other_page})
			surfaces.append(_surface(gx, gy, heights, quadrant, span, base_page, layer_pages,
				alpha_layers, dense, cell_normal, neighbour_pages))
		cells["%d,%d" % [gx, gy]] = {"grid": [gx, gy], "heights": heights, "surfaces": surfaces}
	return cells


static func _quadrant_span(quadrant: int) -> Array:
	match quadrant:
		0: return [0, 16, 0, 16]
		1: return [0, 16, 16, 32]
		2: return [16, 32, 0, 16]
		_: return [16, 32, 16, 32]


static func _surface(gx: int, gy: int, heights: Array, quadrant: int, span: Array,
		base_page: String, layer_pages: Array, alpha_layers: Array, dense: Dictionary,
		normal_page: String = "", neighbour_pages: Array = []) -> Dictionary:
	var r0 := int(span[0]); var r1 := int(span[1])
	var c0 := int(span[2]); var c1 := int(span[3])
	var stride := c1 - c0
	var positions: Array = []
	var weights: Array = []
	var base2_weights: Array = []
	var base3_weights: Array = []
	var blend_page := ""
	var second_page := ""
	if not neighbour_pages.is_empty():
		blend_page = str(neighbour_pages[0].get("page", ""))
	if neighbour_pages.size() > 1:
		second_page = str(neighbour_pages[1].get("page", ""))
	for row in range(r0, r1 + 1):
		for col in range(c0, c1 + 1):
			positions.append([gx * 4096.0 + col * 128.0, float(heights[row][col]),
				-(gy * 4096.0 + row * 128.0)])
			# Ramp toward the boundary shared with each differing neighbour (512 BU fade). The
			# first neighbour differs across the vertical split (col 16), the second across the
			# horizontal split (row 16) - quadrant ^ 1 / quadrant ^ 2.
			var blend := 0.0
			if not blend_page.is_empty():
				var edge_distance := absf(float(col) - 16.0) * 128.0
				blend = clampf(1.0 - edge_distance / 512.0, 0.0, 1.0)
			var blend_second := 0.0
			if not second_page.is_empty():
				var edge_distance_2 := absf(float(row) - 16.0) * 128.0
				blend_second = clampf(1.0 - edge_distance_2 / 512.0, 0.0, 1.0)
			base2_weights.append(blend)
			base3_weights.append(blend_second)
			var sample := (row - r0) * 17 + (col - c0)
			var vector: Array = []
			for index in MAX_ALPHA_LAYERS:
				if index < alpha_layers.size():
					var grid_values: Array = dense.get(int(alpha_layers[index].get("layerIndex", 0)), [])
					vector.append(float(grid_values[sample]) if grid_values.size() > sample else 0.0)
				else:
					vector.append(0.0)
			weights.append(vector)
	var indices: Array = []
	for row in range(r1 - r0):
		for col in stride:
			var a := row * (stride + 1) + col
			indices.append(a)
			indices.append(a + (stride + 1))
			indices.append(a + 1)
			indices.append(a + 1)
			indices.append(a + (stride + 1))
			indices.append(a + (stride + 1) + 1)
	return {"quadrant": quadrant, "page": base_page, "base2_page": blend_page,
		"base3_page": second_page, "base2_weights": base2_weights,
		"base3_weights": base3_weights, "normal_page": normal_page, "layer_pages": layer_pages,
		"positions": positions, "indices": indices, "weights": weights}


## Preserve the authored floats in two linear RGBA maps, laid out like the VTXT index grid.
static func _near_weight_images(weights: Array) -> Array[Image]:
	var low := Image.create_empty(NEAR_WEIGHT_SIDE, NEAR_WEIGHT_SIDE, false, Image.FORMAT_RGBAF)
	var high := Image.create_empty(NEAR_WEIGHT_SIDE, NEAR_WEIGHT_SIDE, false, Image.FORMAT_RGBAF)
	for y in NEAR_WEIGHT_SIDE:
		for x in NEAR_WEIGHT_SIDE:
			var i := y * NEAR_WEIGHT_SIDE + x
			var w: Array = weights[i] if i < weights.size() else []
			low.set_pixel(x, y, Color(w[0] if w.size() > 0 else 0.0, w[1] if w.size() > 1 else 0.0,
				w[2] if w.size() > 2 else 0.0, w[3] if w.size() > 3 else 0.0))
			high.set_pixel(x, y, Color(w[4] if w.size() > 4 else 0.0, w[5] if w.size() > 5 else 0.0,
				w[6] if w.size() > 6 else 0.0, w[7] if w.size() > 7 else 0.0))
	return [low, high]


## Near LAND block: one mesh per cell quadrant, UV2 addresses the weight maps.
static func add_near(parent: Node3D, cells: Dictionary, textures: Dictionary,
		tiling_bu: float = 1024.0, use_layers: bool = true, normals: Dictionary = {},
		block_rect: Array = [], quadrants: Array = []) -> Array:
	var report: Array = []
	for key in cells.keys():
		var cell: Dictionary = cells[key]
		# Compute area-weighted geometric normals on the whole cell, not independently
		# per material draw. Coincident vertices receive both sides' incident faces;
		# positions, UVs, materials and cell-to-cell boundaries stay separate.
		var cell_vertices := PackedVector3Array()
		var cell_indices := PackedInt32Array()
		var draws: Array = []
		for surface in cell.get("surfaces", []):
			var positions: Array = surface.get("positions", [])
			var indices: Array = surface.get("indices", [])
			if positions.is_empty() or indices.is_empty():
				continue
			var start := cell_vertices.size()
			for p in positions:
				cell_vertices.append(Vector3(float(p[0]), float(p[1]), float(p[2])))
			var index_array := PackedInt32Array(indices)
			for index in index_array:
				cell_indices.append(start + index)
			draws.append([surface, start, cell_vertices.size(), index_array])
		var cell_normals := smooth_normals(cell_vertices, cell_indices, true, true)
		for draw in draws:
			var surface: Dictionary = draw[0]
			# Keep whole-cell normals when replacing just a neighbour's edge draws.
			if not quadrants.is_empty() and int(surface.quadrant) not in quadrants:
				continue
			var vertices := cell_vertices.slice(draw[1], draw[2])
			var index_array: PackedInt32Array = draw[3]
			var weights: Array = surface.get("weights", [])
			var weight_uv := PackedVector2Array()
			weight_uv.resize(vertices.size())
			for i in vertices.size():
				@warning_ignore("integer_division")
				var row := i / NEAR_WEIGHT_SIDE
				weight_uv[i] = (Vector2(i % NEAR_WEIGHT_SIDE, row) + Vector2(0.5, 0.5)) / NEAR_WEIGHT_SIDE
			var arrays: Array = []
			arrays.resize(Mesh.ARRAY_MAX)
			var ramp: Array = surface.get("base2_weights", [])
			var ramp_second: Array = surface.get("base3_weights", [])
			var base2_uv := PackedVector2Array()
			base2_uv.resize(vertices.size())
			for i in vertices.size():
				base2_uv[i] = Vector2(float(ramp[i]) if i < ramp.size() else 0.0,
					float(ramp_second[i]) if i < ramp_second.size() else 0.0)
			arrays[Mesh.ARRAY_VERTEX] = vertices
			arrays[Mesh.ARRAY_TEX_UV] = base2_uv
			arrays[Mesh.ARRAY_TEX_UV2] = weight_uv
			var near_normals := cell_normals.slice(draw[1], draw[2])
			if not block_rect.is_empty() and near_normals.size() == vertices.size():
				# The rim of the near block only has triangles on the inside, so its averaged
				# normal tilts away from the slope exactly like the ring rim's did. Pull both rims
				# to the same up-facing normal so the seam shades continuously.
				for i in vertices.size():
					var point := vertices[i]
					var on_rim := absf(point.x - float(block_rect[0])) < 1.5 \
						or absf(point.x - float(block_rect[1])) < 1.5 \
						or absf(point.z - float(block_rect[2])) < 1.5 \
						or absf(point.z - float(block_rect[3])) < 1.5
					if not on_rim:
						continue
					near_normals[i] = Vector3.UP
			if near_normals.size() == vertices.size():
				arrays[Mesh.ARRAY_NORMAL] = near_normals
			arrays[Mesh.ARRAY_INDEX] = index_array
			var mesh := ArrayMesh.new()
			mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
			var node := MeshInstance3D.new()
			node.name = "NEAR_%s_%d" % [str(key), int(surface.get("quadrant", 0))]
			node.mesh = mesh
			var material := _material(NEAR_SHADER)
			var base_page := str(surface.get("page", ""))
			material.set_shader_parameter("base_tex", textures.get(base_page, null))
			var base2_page := str(surface.get("base2_page", ""))
			var base2_texture: Texture2D = textures.get(base2_page, null) \
				if not base2_page.is_empty() else null
			material.set_shader_parameter("base2_tex", base2_texture if base2_texture != null else textures.get(base_page, null))
			var base3_page := str(surface.get("base3_page", ""))
			var base3_texture: Texture2D = textures.get(base3_page, null) \
				if not base3_page.is_empty() else null
			material.set_shader_parameter("base3_tex", base3_texture if base3_texture != null else textures.get(base_page, null))
			var normal_page := str(surface.get("normal_page", ""))
			var normal_texture: Texture2D = textures.get(normal_page, null) \
				if not normal_page.is_empty() else null
			material.set_shader_parameter("normal_tex", normal_texture)
			material.set_shader_parameter("use_normal", normal_texture != null)
			var layer_pages: Array = surface.get("layer_pages", [])
			for slot in MAX_ALPHA_LAYERS:
				var page := str(layer_pages[slot]) if slot < layer_pages.size() else base_page
				material.set_shader_parameter("layer%d_tex" % slot, textures.get(page, null))
			var weight_images := _near_weight_images(weights)
			material.set_shader_parameter("weights_0_3", ImageTexture.create_from_image(weight_images[0]))
			material.set_shader_parameter("weights_4_7", ImageTexture.create_from_image(weight_images[1]))
			material.set_shader_parameter("use_layers", use_layers and not layer_pages.is_empty())
			material.set_shader_parameter("tiling_bu", tiling_bu)
			node.material_override = material
			parent.add_child(node)
		report.append(str(key))
	return report


## Piecewise-linear height profiles of a level's OUTER rectangle, built from the level's own
## surface triangles (skirt triangles are excluded: their vertices hang below the tile edge and
## would drag the next level's boundary into a curtain). Index 0..3 = x_min, x_max, z_min, z_max.
static func edge_profiles(tiles: Dictionary, rect: Array) -> Array:
	var profiles: Array = [[], [], [], []]
	if rect.size() != 4:
		return profiles
	for name in tiles.keys():
		var positions: Array = tiles[name].get("positions", [])
		var indices: Array = tiles[name].get("indices", [])
		for i in range(0, indices.size() - 2, 3):
			var a := Vector3(float(positions[int(indices[i])][0]),
				float(positions[int(indices[i])][1]), float(positions[int(indices[i])][2]))
			var b := Vector3(float(positions[int(indices[i + 1])][0]),
				float(positions[int(indices[i + 1])][1]), float(positions[int(indices[i + 1])][2]))
			var c := Vector3(float(positions[int(indices[i + 2])][0]),
				float(positions[int(indices[i + 2])][1]), float(positions[int(indices[i + 2])][2]))
			var normal := (b - a).cross(c - a)
			if normal.length() <= 0.0 or normal.normalized().y < -SKIRT_NORMAL_Y:
				continue
			for entry in [a, b, c]:
				var point: Vector3 = entry
				for plane in 4:
					if not _on_finite_edge(point, plane, rect, 1.0):
						continue
					# Project along, not across, the edge; include each corner on both sides.
					var param := point.z if plane < 2 else point.x
					profiles[plane].append([param, point.y])
	for plane in 4:
		var rows: Array = profiles[plane]
		rows.sort_custom(func(x, y): return float(x[0]) < float(y[0]))
		var deduped: Array = []
		for row in rows:
			if deduped.is_empty() or absf(float(deduped[-1][0]) - float(row[0])) > 0.5:
				deduped.append(row)
			else:
				deduped[-1] = [float(row[0]), maxf(float(deduped[-1][1]), float(row[1]))]
		profiles[plane] = deduped
	return profiles


static func profile_height(profiles: Array, plane: int, point: Vector3) -> float:
	if plane < 0 or plane >= profiles.size():
		return NAN
	var rows: Array = profiles[plane]
	if rows.is_empty():
		return NAN
	var param := point.z if plane < 2 else point.x
	if param <= float(rows[0][0]):
		return float(rows[0][1])
	if param >= float(rows[-1][0]):
		return float(rows[-1][1])
	var low := 0
	var high := rows.size() - 1
	while high - low > 1:
		var middle := (low + high) / 2
		if float(rows[middle][0]) <= param:
			low = middle
		else:
			high = middle
	var a: Array = rows[low]
	var b: Array = rows[high]
	var span := float(b[0]) - float(a[0])
	if span <= 0.0:
		return float(a[1])
	return lerpf(float(a[1]), float(b[1]), (param - float(a[0])) / span)


## Nearest rect edge (plane index) and the perpendicular distance to it.
static func _nearest_plane(point: Vector3, bounds: Array) -> Array:
	var best := -1
	var best_distance := INF
	for plane in 4:
		if not _within_edge_span(point, plane, bounds, 0.5):
			continue
		var distance := 0.0
		match plane:
			0: distance = absf(point.x - float(bounds[0]))
			1: distance = absf(point.x - float(bounds[1]))
			2: distance = absf(point.z - float(bounds[2]))
			_: distance = absf(point.z - float(bounds[3]))
		if distance < best_distance:
			best_distance = distance
			best = plane
	return [best, best_distance]


## Interpolate the recorded snap delta for a vertex from one plane's sorted (param, delta) table.
static func _delta_at(rows: Array, point: Vector3, plane: int) -> float:
	if rows.is_empty():
		return NAN
	var param := point.z if plane < 2 else point.x
	if param <= float(rows[0][0]):
		return float(rows[0][1])
	if param >= float(rows[-1][0]):
		return float(rows[-1][1])
	var low := 0
	var high := rows.size() - 1
	while high - low > 1:
		var middle := (low + high) / 2
		if float(rows[middle][0]) <= param:
			low = middle
		else:
			high = middle
	var a: Array = rows[low]
	var b: Array = rows[high]
	var span := float(b[0]) - float(a[0])
	if span <= 0.0:
		return float(a[1])
	return lerpf(float(a[1]), float(b[1]), (param - float(a[0])) / span)


## Near LAND normal at a world position from the 33x33 grid (finite differences of the bilinear
## sample). Returns an empty Vector3 when the position is outside the near cells.
static func _near_normal(point: Vector3, near_heights: Dictionary, step_bu: float = 64.0) -> Vector3:
	var left := sample_near_height(point.x - step_bu, point.z, near_heights)
	var right := sample_near_height(point.x + step_bu, point.z, near_heights)
	var back := sample_near_height(point.x, point.z - step_bu, near_heights)
	var front := sample_near_height(point.x, point.z + step_bu, near_heights)
	if is_nan(left) or is_nan(right) or is_nan(back) or is_nan(front):
		return Vector3()
	var tangent_x := Vector3(step_bu * 2.0, right - left, 0.0)
	var tangent_z := Vector3(0.0, front - back, step_bu * 2.0)
	var normal := tangent_z.cross(tangent_x)
	if normal.length() <= 0.0:
		return Vector3()
	normal = normal.normalized()
	if normal.y < 0.0:
		normal = -normal
	return normal


## Split every triangle edge that lies on the clip rectangle into <=128 BU steps. The original
## vertices are copied first so indices stay in one space; inserted points join the same arrays.
static func _densify_boundary(vertices: PackedVector3Array, uvs: PackedVector2Array,
		kept: PackedInt32Array, footprint: Array, height_fn: Callable,
		step_bu: float = 128.0) -> Array:
	var out_vertices := vertices.duplicate()
	var out_uvs := uvs.duplicate()
	var out_kept := PackedInt32Array()
	var bounds := [float(footprint[0]), float(footprint[1]),
		float(footprint[2]), float(footprint[3])]
	for i in range(0, kept.size(), 3):
		var tri := [int(kept[i]), int(kept[i + 1]), int(kept[i + 2])]
		var best_edge := -1
		var best_length := 0.0
		for edge in 3:
			var a: int = int(tri[edge])
			var b: int = int(tri[(edge + 1) % 3])
			var on_join := false
			for plane in 4:
				if _on_finite_edge(out_vertices[a], plane, bounds, 1.0) and _on_finite_edge(out_vertices[b], plane, bounds, 1.0):
					on_join = true
					break
			if not on_join:
				continue
			var length := out_vertices[a].distance_to(out_vertices[b])
			if length > step_bu and length > best_length:
				best_edge = edge
				best_length = length
		if best_edge < 0:
			out_kept.append_array(PackedInt32Array([tri[0], tri[1], tri[2]]))
			continue
		var a_index: int = int(tri[best_edge])
		var b_index: int = int(tri[(best_edge + 1) % 3])
		var c_index: int = int(tri[(best_edge + 2) % 3])
		var a_pos := out_vertices[a_index]
		var b_pos := out_vertices[b_index]
		var a_uv := out_uvs[a_index]
		var b_uv := out_uvs[b_index]
		var count := int(ceilf(best_length / step_bu))
		var chain: Array = [a_index]
		for k in range(1, count):
			var t := float(k) / float(count)
			var point := a_pos.lerp(b_pos, t)
			if height_fn.is_valid():
				var height: float = height_fn.call(point)
				if not is_nan(height):
					point.y = height
			out_vertices.append(point)
			out_uvs.append(a_uv.lerp(b_uv, t))
			chain.append(out_vertices.size() - 1)
		chain.append(b_index)
		for k in chain.size() - 1:
			out_kept.append_array(PackedInt32Array([int(chain[k]), int(chain[k + 1]), c_index]))
	return [out_vertices, out_uvs, out_kept]


static func _within_edge_span(point: Vector3, plane: int, bounds: Array, tolerance: float) -> bool:
	var axis := 2 if plane < 2 else 0
	var t := point[axis]
	return t >= float(bounds[axis]) - tolerance and t <= float(bounds[axis + 1]) + tolerance


static func _on_finite_edge(point: Vector3, plane: int, bounds: Array, tolerance: float) -> bool:
	return _within_edge_span(point, plane, bounds, tolerance) and absf(_plane_value(point, plane, bounds)) <= tolerance


static func _boundary_plane(point: Vector3, bounds: Array, tolerance: float = 1.0) -> int:
	for plane in 4:
		if _on_finite_edge(point, plane, bounds, tolerance):
			return plane
	return -1


static func _emit_triangle(out_vertices: PackedVector3Array, out_uvs: PackedVector2Array,
		out_kept: PackedInt32Array, source_vertices: PackedVector3Array,
		source_uvs: PackedVector2Array, tri: Array) -> void:
	for index in tri:
		out_kept.append(out_vertices.size())
		out_vertices.append(source_vertices[int(index)])
		out_uvs.append(source_uvs[int(index)])


## World xz bounds [min_x, max_x, min_z, max_z] for every tile, cached on the tile dict.
static func _attach_tile_bounds(tiles: Dictionary) -> void:
	for name in tiles.keys():
		var positions: Array = tiles[name].get("positions", [])
		if positions.is_empty():
			continue
		var min_x := INF
		var max_x := -INF
		var min_z := INF
		var max_z := -INF
		for entry in positions:
			min_x = minf(min_x, float(entry[0]))
			max_x = maxf(max_x, float(entry[0]))
			min_z = minf(min_z, float(entry[2]))
			max_z = maxf(max_z, float(entry[2]))
		tiles[name]["bounds"] = [min_x, max_x, min_z, max_z]


## Pages of the directly adjacent tiles, keyed by direction. Only a neighbour with a different
## page is reported, so same-page borders do not fade.
static func _neighbour_pages(tiles: Dictionary, bounds: Array) -> Dictionary:
	if bounds.size() != 4:
		return {}
	var out: Dictionary = {}
	for name in tiles.keys():
		var other: Array = tiles[name].get("bounds", [])
		if other.size() != 4 or other == bounds:
			continue
		var page := str(tiles[name].get("diffuse", ""))
		if page.is_empty():
			continue
		var source := {"page": page, "transform": page_uv_transform(other)}
		if absf(float(other[1]) - float(bounds[0])) < 1.0 and absf(float(other[2]) - float(bounds[2])) < 1.0:
			out["left"] = source
		elif absf(float(other[0]) - float(bounds[1])) < 1.0 and absf(float(other[2]) - float(bounds[2])) < 1.0:
			out["right"] = source
		elif absf(float(other[3]) - float(bounds[2])) < 1.0 and absf(float(other[0]) - float(bounds[0])) < 1.0:
			out["down"] = source
		elif absf(float(other[2]) - float(bounds[3])) < 1.0 and absf(float(other[0]) - float(bounds[0])) < 1.0:
			out["up"] = source
	return out


## Project world X/Z onto the sampled tile. Godot's -native-Y axis supplies the V flip.
static func page_uv_transform(bounds: Array) -> Vector4:
	if bounds.size() != 4 or float(bounds[1]) <= float(bounds[0]) or float(bounds[3]) <= float(bounds[2]):
		return Vector4.ZERO
	return Vector4(float(bounds[0]), float(bounds[2]),
		1.0 / (float(bounds[1]) - float(bounds[0])), 1.0 / (float(bounds[3]) - float(bounds[2])))


# Native BTR skirts are vertical at the tile perimeter, including faces with
# normal.y == 0 that the downward-underside check alone cannot catch.
static func native_tile_skirt(a: Vector3, b: Vector3, c: Vector3, rect: Array) -> bool:
	if rect.size() != 4:
		return false
	for axis in [0, 2]:
		for side in 2:
			var limit := float(rect[axis + side])
			if absf(a[axis] - limit) < 0.01 and absf(b[axis] - limit) < 0.01 and absf(c[axis] - limit) < 0.01:
				return true
	return false


static func tile_rectangles(tiles: Dictionary) -> Array:
	_attach_tile_bounds(tiles)
	var rectangles := []
	for tile in tiles.values():
		var bounds: Array = tile.get("bounds", [])
		if bounds.size() == 4:
			rectangles.append(bounds)
	return rectangles


static func _subtract_rect(poly: Array, rect: Array) -> Array:
	var result := []
	var inside := poly
	for plane in 4:
		var outside := _clip_polygon(inside, plane, rect, true)
		if outside.size() >= 3:
			result.append(outside)
		inside = _clip_polygon(inside, plane, rect, false)
		if inside.size() < 3:
			break
	return result


# A decimated shoreline can fold a genuine triangle below the winding threshold.
# Keep that face only when all three of its edges border existing surface triangles.
# The terrain export expands corners into distinct indices. Rebuild only exact
# positional adjacency; never weld nearby coordinates or change the source mesh.
static func _triangle_edge(a: int, b: int) -> Vector2i:
	return Vector2i(mini(a,b), maxi(a,b))


static func _land_triangles(positions: Array, indices: Array, bounds: Array) -> PackedByteArray:
	var upward_edges := {}
	var position_ids := {}
	var keep := PackedByteArray()
	keep.resize(indices.size()/3)
	var candidates := []
	for i in range(0, indices.size(), 3):
		var ai := int(indices[i])
		var bi := int(indices[i+1])
		var ci := int(indices[i+2])
		var a := Vector3(float(positions[ai][0]), float(positions[ai][1]), float(positions[ai][2]))
		var b := Vector3(float(positions[bi][0]), float(positions[bi][1]), float(positions[bi][2]))
		var c := Vector3(float(positions[ci][0]), float(positions[ci][1]), float(positions[ci][2]))
		if native_tile_skirt(a,b,c,bounds):
			continue
		var normal := (b-a).cross(c-a)
		if normal.length_squared() <= 0.0:
			continue
		for point in [a,b,c]:
			if not position_ids.has(point):
				position_ids[point] = position_ids.size()
		var ia: int = position_ids[a]
		var ib: int = position_ids[b]
		var ic: int = position_ids[c]
		var edges := [_triangle_edge(ia,ib),_triangle_edge(ib,ic),_triangle_edge(ic,ia)]
		if normal.normalized().y < -SKIRT_NORMAL_Y:
			candidates.append([i/3,edges])
			continue
		keep[i/3] = 1
		if normal.y > 0.0:
			for edge in edges:
				upward_edges[edge] = int(upward_edges.get(edge,0))+1
	for candidate in candidates:
		if candidate[1].all(func(edge): return upward_edges.get(edge,0) == 1):
			keep[candidate[0]] = 1
	return keep


## LOD4 ring: exact cut against the near footprint, skirt strips dropped, border stitched onto
## the near heights (bilinear sample of the 33x33 grids).
static func ring_mesh(tile: Dictionary, footprint: Array, near_heights: Dictionary = {},
		stitch_profiles: Array = [], feather_bu: float = 0.0, occupied: Array = []) -> ArrayMesh:
	var positions: Array = tile.get("positions", [])
	var tile_uvs: Array = tile.get("uvs", [])
	var indices: Array = tile.get("indices", [])
	if positions.is_empty() or indices.is_empty() or tile_uvs.size() != positions.size():
		return null
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var kept := PackedInt32Array()
	var admitted := _land_triangles(positions,indices,tile.get("bounds",[]))
	for i in range(0, indices.size(), 3):
		if not admitted[i/3]:
			continue
		var poly: Array = []
		for k in 3:
			var index := int(indices[i + k])
			var p: Array = positions[index]
			var u: Array = tile_uvs[index]
			poly.append({"pos": Vector3(float(p[0]), float(p[1]), float(p[2])),
				"uv": Vector2(float(u[0]), float(u[1]))})
		var parts := [poly]
		# For coarse fallback subtract the actual finer tiles, not their bounding box.
		if not occupied.is_empty():
			for rect in occupied:
				var next := []
				for piece in parts:
					next.append_array(_subtract_rect(piece, rect))
				parts = next
				if parts.is_empty():
					break
		elif not footprint.is_empty():
			parts = _subtract_rect(poly, footprint)
		for piece in parts:
			_fan(piece, vertices, uvs, kept)
	if kept.is_empty():
		return null
	var stitched: bool = not near_heights.is_empty() or not stitch_profiles.is_empty()
	if stitched and not footprint.is_empty():
		var height_fn := func(point: Vector3) -> float:
			if not stitch_profiles.is_empty():
				var plane := _boundary_plane(point, footprint)
				if plane >= 0:
					var height := profile_height(stitch_profiles, plane, point)
					if not is_nan(height):
						return height
			if not near_heights.is_empty():
				return sample_near_height(point.x, point.z, near_heights)
			return NAN
		var densified: Array = _densify_boundary(vertices, uvs, kept, footprint, height_fn)
		vertices = densified[0]
		uvs = densified[1]
		kept = densified[2]
		# Snap the boundary, remembering each snap delta so it can be feathered inwards.
		var deltas: Array = [[], [], [], []]
		for i in vertices.size():
			var vertex := vertices[i]
			var plane := _boundary_plane(vertex, footprint, STITCH_DISTANCE_BU)
			if plane < 0:
				continue
			var height: float = height_fn.call(vertex)
			if is_nan(height):
				continue
			height -= STITCH_SINK_BU
			var delta := height - vertex.y
			var param := vertex.z if plane < 2 else vertex.x
			deltas[plane].append([param, delta])
			vertex.y = height
			vertices[i] = vertex
		if feather_bu > 0.0:
			for plane in 4:
				var rows: Array = deltas[plane]
				rows.sort_custom(func(x, y): return float(x[0]) < float(y[0]))
				deltas[plane] = rows
			for i in vertices.size():
				var vertex := vertices[i]
				var nearest := _nearest_plane(vertex, footprint)
				var plane: int = int(nearest[0])
				var distance: float = float(nearest[1])
				if plane < 0 or distance <= 0.0 or distance >= feather_bu:
					continue
				var delta := _delta_at(deltas[plane], vertex, plane)
				if is_nan(delta):
					continue
				var weight := 1.0 - distance / feather_bu
				vertex.y += delta * weight * weight
				vertices[i] = vertex
	# Clipping emits independent polygon fans. Accumulate at coincident positions so the
	# shader sees the same normal on both faces of an otherwise continuous slope.
	var normals := smooth_normals(vertices, kept, true, true)
	if not near_heights.is_empty() and not footprint.is_empty():
		for i in vertices.size():
			var vertex := vertices[i]
			if _boundary_plane(vertex, footprint, STITCH_DISTANCE_BU * 2.0) < 0:
				continue
			var near_normal := _near_normal(vertex, near_heights)
			if near_normal == Vector3():
				# The rim sits exactly on the near block edge, so the +/-64 BU samples fall
				# outside the grid; fall back to an up-facing normal there.
				near_normal = Vector3.UP
			# The clipped rim only has triangles on one side, so its averaged normal tilts away
			# from the slope and shades a dark rim. Force the rim to the up-facing normal: the
			# discriminator showed a flat rim removes the dashed line entirely.
			normals[i] = Vector3.UP
	return _mesh_from(vertices, kept, uvs, normals)


## Extrude only the finite cut edges. The CPU clip splits by infinite planes, so a
## polygon edge on a cut plane can extend beyond a corner and must be trimmed again.
static func inner_skirt_mesh(mesh: ArrayMesh, rect: Array, depth: float) -> ArrayMesh:
	if mesh == null or rect.size() != 4 or depth <= 0.0:
		return null
	var source := mesh.surface_get_arrays(0)
	var points: PackedVector3Array = source[Mesh.ARRAY_VERTEX]
	var order: PackedInt32Array = source[Mesh.ARRAY_INDEX]
	var tile_uvs: PackedVector2Array = source[Mesh.ARRAY_TEX_UV]
	var tile_normals: PackedVector3Array = source[Mesh.ARRAY_NORMAL]
	var tile_colors: Variant = source[Mesh.ARRAY_COLOR]
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	var seen := {}
	const EPS := 0.01
	for i in range(0, order.size(), 3):
		for edge in 3:
			var ia := order[i + edge]
			var ib := order[i + (edge + 1) % 3]
			var a := points[ia]
			var b := points[ib]
			var c := points[order[i + (edge + 2) % 3]]
			for plane in 4:
				if absf(_plane_value(a, plane, rect)) > EPS or absf(_plane_value(b, plane, rect)) > EPS \
						or _plane_value(c, plane, rect) <= EPS:
					continue
				var axis := 2 if plane < 2 else 0
				var bound := 2 if plane < 2 else 0
				var delta: float = b[axis] - a[axis]
				if absf(delta) <= EPS:
					continue
				var t0 := (float(rect[bound]) - a[axis]) / delta
				var t1 := (float(rect[bound + 1]) - a[axis]) / delta
				var lo := maxf(0.0, minf(t0, t1))
				var hi := minf(1.0, maxf(t0, t1))
				if hi - lo <= 0.0:
					continue
				var p := a.lerp(b, lo)
				var q := a.lerp(b, hi)
				var fixed_axis := 0 if plane < 2 else 2
				p[fixed_axis] = float(rect[plane])
				q[fixed_axis] = float(rect[plane])
				var snap := Vector3.ONE * EPS
				var key := [p.snapped(snap), q.snapped(snap)] if delta > 0.0 \
					else [q.snapped(snap), p.snapped(snap)]
				if seen.has(key):
					continue
				seen[key] = true
				var uv_p := tile_uvs[ia].lerp(tile_uvs[ib], lo)
				var uv_q := tile_uvs[ia].lerp(tile_uvs[ib], hi)
				var n_p := tile_normals[ia].lerp(tile_normals[ib], lo).normalized()
				var n_q := tile_normals[ia].lerp(tile_normals[ib], hi).normalized()
				var base := vertices.size()
				vertices.append_array(PackedVector3Array([p, q, q + Vector3.DOWN * depth, p + Vector3.DOWN * depth]))
				uvs.append_array(PackedVector2Array([uv_p, uv_q, uv_q, uv_p]))
				normals.append_array(PackedVector3Array([n_p, n_q, n_q, n_p]))
				if tile_colors != null:
					var cp: Color = tile_colors[ia].lerp(tile_colors[ib], lo)
					var cq: Color = tile_colors[ia].lerp(tile_colors[ib], hi)
					colors.append_array(PackedColorArray([cp, cq, cq, cp]))
				indices.append_array(PackedInt32Array([base, base + 1, base + 2, base, base + 2, base + 3]))
	return null if indices.is_empty() else _mesh_from(vertices, indices, uvs, normals, colors)


static func add_ring(parent: Node3D, tiles: Dictionary, footprint: Array,
		textures: Dictionary, near_heights: Dictionary = {}, use_normals: bool = true,
		stitch_profiles: Array = [], feather_bu: float = 0.0,
		fade_bu: float = 256.0, skirt_depth: float = 0.0, occupied: Array = []) -> Array:
	var report: Array = []
	_attach_tile_bounds(tiles)
	for name in tiles.keys():
		var tile: Dictionary = tiles[name]
		var bounds: Array = tile.get("bounds", [])
		var neighbour_pages := _neighbour_pages(tiles, bounds) if fade_bu > 0.0 else {}
		var mesh := ring_mesh(tile, footprint, near_heights, stitch_profiles, feather_bu, occupied)
		if mesh == null:
			continue
		var node := MeshInstance3D.new()
		node.name = "LOD4_" + str(name)
		node.mesh = mesh
		var material := _material(RING_SHADER)
		var diffuse: Texture2D = textures.get(str(tile.get("diffuse", "")), null)
		var normal: Texture2D = textures.get(str(tile.get("normal", "")), null)
		material.set_shader_parameter("diffuse_tex", diffuse)
		if bounds.size() == 4:
			material.set_shader_parameter("tile_bounds", Vector4(bounds[0], bounds[1], bounds[2], bounds[3]))
			material.set_shader_parameter("page_fade_bu", fade_bu)
		for direction in neighbour_pages:
			var neighbour: Dictionary = neighbour_pages[direction]
			var page := str(neighbour["page"])
			if page == str(tile.get("diffuse", "")) or not textures.has(page):
				continue
			material.set_shader_parameter("page_" + direction, textures[page])
			material.set_shader_parameter("neighbor_" + direction, neighbour["transform"])
		material.set_shader_parameter("normal_tex", normal if normal != null else diffuse)
		material.set_shader_parameter("use_normal", false)
		node.material_override = material
		parent.add_child(node)
		var skirt := inner_skirt_mesh(mesh, footprint, skirt_depth)
		if skirt != null:
			var wall := MeshInstance3D.new()
			wall.name = "inner_skirt"
			wall.mesh = skirt
			wall.material_override = material
			wall.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			node.add_child(wall)
		var overlap := 0
		for rect in ([footprint] if occupied.is_empty() else occupied):
			overlap += triangles_inside(mesh, rect)
		report.append({"name": str(name), "triangles_in": int(tile.get("triangle_count", 0)),
			"triangles_drawn": triangles(mesh), "triangles_inside": overlap,
			"skirt_triangles": triangles(skirt), "normal": normal != null})
	return report


## Cut a LOD16 tile along the ring rectangle, keeping the part outside it. Hiding the whole
## tile would delete ground that is still visible outside the ring (that was the grey band).
static func cut_mesh_outside(mesh: Mesh, rect: Array) -> ArrayMesh:
	if mesh == null or mesh.get_surface_count() == 0:
		return null
	var arrays := mesh.surface_get_arrays(0)
	var positions: Variant = arrays[Mesh.ARRAY_VERTEX]
	var indices: Variant = arrays[Mesh.ARRAY_INDEX]
	if positions == null or indices == null:
		return null
	var vertices: PackedVector3Array = positions
	var index_array: PackedInt32Array = indices
	var uv_variant: Variant = arrays[Mesh.ARRAY_TEX_UV]
	var uvs: PackedVector2Array = uv_variant if uv_variant != null else PackedVector2Array()
	var out_vertices := PackedVector3Array()
	var out_uvs := PackedVector2Array()
	var out_indices := PackedInt32Array()
	for i in range(0, index_array.size(), 3):
		var poly: Array = []
		for k in 3:
			var index := int(index_array[i + k])
			poly.append({"pos": vertices[index],
				"uv": uvs[index] if uvs.size() > index else Vector2.ZERO})
		for plane in 4:
			var piece: Array = poly
			for earlier in plane:
				piece = _clip_polygon(piece, earlier, rect, false)
				if piece.is_empty():
					break
			if piece.is_empty():
				continue
			piece = _clip_polygon(piece, plane, rect, true)
			_fan(piece, out_vertices, out_uvs, out_indices)
	if out_indices.is_empty():
		return null
	return _mesh_from(out_vertices, out_indices, out_uvs)


static func _height_bounds(near_heights: Dictionary) -> Array:
	# Min/max cell coordinates of the near block, from the dictionary keys ("gx,gy").
	var min_x := 1 << 30
	var max_x := -(1 << 30)
	var min_y := 1 << 30
	var max_y := -(1 << 30)
	for key in near_heights.keys():
		var parts := str(key).split(",")
		if parts.size() != 2 or not parts[0].is_valid_int() or not parts[1].is_valid_int():
			continue
		var gx := int(parts[0])
		var gy := int(parts[1])
		min_x = mini(min_x, gx)
		max_x = maxi(max_x, gx)
		min_y = mini(min_y, gy)
		max_y = maxi(max_y, gy)
	return [min_x, max_x, min_y, max_y]


## Downward wall along the near block's outer boundary. The LOD ring is a coarser heightfield and
## even a stitched edge can leave a sliver where the two polylines disagree; a skirt hides it.
## `depth` is in BU below the near edge height.
static func add_near_skirt(parent: Node3D, near_cells: Dictionary, texture: Texture2D = null,
		depth: float = 160.0, reach: float = 256.0) -> int:
	var vertices := PackedVector3Array()
	var indices := PackedInt32Array()
	for key in near_cells.keys():
		var cell: Dictionary = near_cells[key]
		var grid: Array = cell.get("grid", [])
		if grid.size() != 2:
			continue
		var gx := int(grid[0])
		var gy := int(grid[1])
		var heights: Array = cell.get("heights", [])
		if heights.size() != 33 or heights[0].size() != 33:
			continue
		for side in 4:
			var neighbour := ""
			match side:
				0: neighbour = "%d,%d" % [gx - 1, gy]
				1: neighbour = "%d,%d" % [gx + 1, gy]
				2: neighbour = "%d,%d" % [gx, gy - 1]
				_: neighbour = "%d,%d" % [gx, gy + 1]
			if near_cells.has(neighbour):
				continue
			# Outward direction of this edge, so the bevel leaves the block.
			var outward := Vector3.ZERO
			match side:
				0: outward = Vector3(-1, 0, 0)
				1: outward = Vector3(1, 0, 0)
				2: outward = Vector3(0, 0, 1)
				_: outward = Vector3(0, 0, -1)
			for step in 32:
				var a_pos := _edge_point(gx, gy, heights, side, step)
				var b_pos := _edge_point(gx, gy, heights, side, step + 1)
				var base := vertices.size()
				vertices.append(a_pos)
				vertices.append(b_pos)
				vertices.append(Vector3(b_pos.x, b_pos.y - depth, b_pos.z) + outward * reach)
				vertices.append(Vector3(a_pos.x, a_pos.y - depth, a_pos.z) + outward * reach)
				indices.append_array(PackedInt32Array([base, base + 1, base + 2,
					base, base + 2, base + 3]))
	if indices.is_empty():
		return 0
	var mesh := ArrayMesh.new()
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_INDEX] = indices
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var material := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = SKIRT_SHADER
	material.shader = shader
	if texture != null:
		material.set_shader_parameter("base_tex", texture)
	mesh.surface_set_material(0, material)
	var node := MeshInstance3D.new()
	node.name = "near_skirt"
	node.mesh = mesh
	parent.add_child(node)
	return indices.size() / 3


## One point on a cell edge: `side` 0 west / 1 east / 2 south / 3 north, `step` 0..32.
static func _edge_point(gx: int, gy: int, heights: Array, side: int, step: int) -> Vector3:
	var row := 0
	var col := 0
	match side:
		0: row = step; col = 0
		1: row = step; col = 32
		2: row = 0; col = step
		_: row = 32; col = step
	return Vector3(gx * 4096.0 + col * 128.0, float(heights[row][col]),
		-(gy * 4096.0 + row * 128.0))


## Clipped ring triangles whose centroid is inside the footprint; must stay 0 for a ring that
## is cut around the near block.
static func triangles_inside(mesh: Mesh, rect: Array) -> int:
	if mesh == null or mesh.get_surface_count() == 0 or rect.size() != 4:
		return 0
	var arrays := mesh.surface_get_arrays(0)
	var positions: Variant = arrays[Mesh.ARRAY_VERTEX]
	var indices: Variant = arrays[Mesh.ARRAY_INDEX]
	if positions == null or indices == null:
		return 0
	var vertices: PackedVector3Array = positions
	var order: PackedInt32Array = indices
	var count := 0
	for i in range(0, order.size(), 3):
		var a := vertices[order[i]]
		var b := vertices[order[i + 1]]
		var c := vertices[order[i + 2]]
		var centre := (a + b + c) / 3.0
		if centre.x > float(rect[0]) and centre.x < float(rect[1]) \
				and centre.z > float(rect[2]) and centre.z < float(rect[3]):
			count += 1
	return count


static func sample_near_height(x: float, z: float, near_heights: Dictionary) -> float:
	if near_heights.is_empty():
		return NAN
	var gx := floori(x / 4096.0)
	var gy := floori(-z / 4096.0)
	# Clamp into the cells that exist: a ring vertex on the near block's *outer* edge falls one
	# cell past the block (floor(36864/4096) = 9 for cells 6..8), and the exact-key lookup used
	# to return NAN there, leaving that edge unstitched.
	var bounds := _height_bounds(near_heights)
	gx = clampi(gx, int(bounds[0]), int(bounds[1]))
	gy = clampi(gy, int(bounds[2]), int(bounds[3]))
	var key := "%d,%d" % [gx, gy]
	if not near_heights.has(key):
		return NAN
	var grid: Array = near_heights[key]
	var fx := (x - gx * 4096.0) / 128.0
	var fy := ((-z) - gy * 4096.0) / 128.0
	var x0 := clampi(floori(fx), 0, 31)
	var y0 := clampi(floori(fy), 0, 31)
	var tx := clampf(fx - x0, 0.0, 1.0)
	var ty := clampf(fy - y0, 0.0, 1.0)
	return lerpf(lerpf(float(grid[y0][x0]), float(grid[y0][x0 + 1]), tx),
		lerpf(float(grid[y0 + 1][x0]), float(grid[y0 + 1][x0 + 1]), tx), ty)


static func _material(code: String) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = code
	material.shader = shader
	if code == RING_SHADER:
		material.set_shader_parameter("flat_normal", flat_ring_normals)
	if code == RING_SHADER or code == NEAR_SHADER:
		_apply_scene_light(material)
		_light_materials.append(weakref(material))
	return material


static func _plane_value(point: Vector3, plane: int, rect: Array) -> float:
	match plane:
		0: return float(rect[0]) - point.x
		1: return point.x - float(rect[1])
		2: return float(rect[2]) - point.z
		_: return point.z - float(rect[3])


static func _clip_polygon(poly: Array, plane: int, rect: Array, keep_outside: bool) -> Array:
	var out: Array = []
	if poly.is_empty():
		return out
	for i in poly.size():
		var a: Dictionary = poly[i]
		var b: Dictionary = poly[(i + 1) % poly.size()]
		var da := _plane_value(a.pos, plane, rect)
		var db := _plane_value(b.pos, plane, rect)
		var a_keep := (da > 0.0) if keep_outside else (da <= 0.0)
		var b_keep := (db > 0.0) if keep_outside else (db <= 0.0)
		if a_keep:
			out.append(a)
		if a_keep != b_keep:
			var t := da / (da - db)
			out.append({"pos": (a.pos as Vector3).lerp(b.pos, t),
				"uv": (a.uv as Vector2).lerp(b.uv, t)})
	return out


static func _fan(poly: Array, vertices: PackedVector3Array, uvs: PackedVector2Array,
		indices: PackedInt32Array) -> void:
	if poly.size() < 3:
		return
	var base := vertices.size()
	for item in poly:
		vertices.append(item.pos)
		uvs.append(item.uv)
	for i in range(1, poly.size() - 1):
		indices.append(base)
		indices.append(base + i + 1)
		indices.append(base + i)


## Area-weighted average of the surface triangle normals: one normal per vertex, so the decimated
## LOD surface shades as a smooth heightfield instead of a fan of hard facets.
static func smooth_normals(vertices: PackedVector3Array, indices: PackedInt32Array,
		clockwise: bool = false, coincident: bool = false) -> PackedVector3Array:
	var normals := PackedVector3Array()
	normals.resize(vertices.size())
	var groups := PackedInt32Array()
	if coincident:
		groups.resize(vertices.size())
		var first_by_point := {}
		for i in vertices.size():
			var point := vertices[i].snapped(Vector3.ONE / 64.0)
			if not first_by_point.has(point):
				first_by_point[point] = i
			groups[i] = first_by_point[point]
	for i in range(0, indices.size() - 2, 3):
		var a := int(indices[i])
		var b := int(indices[i + 1])
		var c := int(indices[i + 2])
		var cross := (vertices[b] - vertices[a]).cross(vertices[c] - vertices[a])
		if cross.length() <= 0.0:
			continue
		# LAND indices follow Godot's clockwise front-face convention.
		if clockwise:
			cross = -cross
		normals[groups[a] if coincident else a] += cross
		normals[groups[b] if coincident else b] += cross
		normals[groups[c] if coincident else c] += cross
	var sums := normals.duplicate() if coincident else normals
	for i in normals.size():
		var normal := sums[groups[i] if coincident else i]
		normals[i] = normal.normalized() if normal.length() > 0.0 else Vector3.UP
	return normals


static func _mesh_from(vertices: PackedVector3Array, indices: PackedInt32Array,
		uvs: PackedVector2Array = PackedVector2Array(),
		normals: PackedVector3Array = PackedVector3Array(),
		colors: PackedColorArray = PackedColorArray()) -> ArrayMesh:
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	if uvs.size() == vertices.size():
		arrays[Mesh.ARRAY_TEX_UV] = uvs
	if normals.size() != vertices.size():
		normals = smooth_normals(vertices, indices)
	if normals.size() == vertices.size():
		arrays[Mesh.ARRAY_NORMAL] = normals
	if colors.size() == vertices.size():
		arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


static func triangles(mesh: ArrayMesh) -> int:
	if mesh == null or mesh.get_surface_count() == 0:
		return 0
	var arrays := mesh.surface_get_arrays(0)
	var index: Variant = arrays[Mesh.ARRAY_INDEX]
	return 0 if index == null else (index as PackedInt32Array).size() / 3
