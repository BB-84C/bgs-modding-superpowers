extends RefCounted
## Fallout 4 exterior LOD rings: parameterised layer assembly for the scene worker.
##
## Turns frozen fixture documents into a non-overlapping LOD stack:
##   near cells (authored LAND heights, per-quadrant base page + up to four VTXT alpha layers)
##     -> LOD4 ring (whole BTR tiles, exact Sutherland-Hodgman cut against the near footprint)
##     -> LOD16 far field (tiles intersecting the ring footprint are hidden).
##
## The caller owns file access, texture decoding and the camera; this module only builds
## meshes, shaders and visibility, and reports what it did. Depth testing stays on everywhere:
## overlapping layers are removed geometrically, never painted over.

const SCHEMA := "bgs-scene-fo4-lod-rings/v2"

const RING_SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded;
uniform sampler2D diffuse_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D normal_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform bool use_normal = true;
uniform vec3 sun_direction = vec3(0.42, 0.79, 0.44);
uniform float ambient = 0.55;
void fragment() {
	vec3 albedo = texture(diffuse_tex, UV).rgb;
	float light = 1.0;
	if (use_normal) {
		vec3 sampled = texture(normal_tex, UV).rgb * 2.0 - 1.0;
		vec3 normal = normalize(vec3(sampled.x, sampled.z, sampled.y));
		light = ambient + (1.0 - ambient) * max(dot(normal, normalize(sun_direction)), 0.0);
	}
	ALBEDO = albedo * light;
}
"""

const NEAR_SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded;
uniform sampler2D base_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer0_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer1_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer2_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform sampler2D layer3_tex : source_color, filter_linear_mipmap, repeat_enable;
uniform bool use_layers = true;
uniform float tiling_bu = 1024.0;
varying vec3 world_pos;
varying vec4 layer_weights;
void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	layer_weights = COLOR;
}
void fragment() {
	vec2 uv = world_pos.xz / tiling_bu;
	vec3 col = texture(base_tex, uv).rgb;
	if (use_layers) {
		float total = clamp(layer_weights.x + layer_weights.y + layer_weights.z + layer_weights.w, 0.0, 1.0);
		col *= (1.0 - total);
		col += texture(layer0_tex, uv).rgb * layer_weights.x;
		col += texture(layer1_tex, uv).rgb * layer_weights.y;
		col += texture(layer2_tex, uv).rgb * layer_weights.z;
		col += texture(layer3_tex, uv).rgb * layer_weights.w;
	}
	ALBEDO = col;
}
"""


static func _material(code: String) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = code
	material.shader = shader
	return material


static func _plane_value(point: Vector3, plane: int, rect: Array) -> float:
	match plane:
		0: return float(rect[0]) - point.x
		1: return point.x - float(rect[1])
		2: return float(rect[2]) - point.z
		_: return point.z - float(rect[3])


## One Sutherland-Hodgman pass over a polygon of {pos, uv} against one rectangle edge.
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


## A ring tile cut exactly against the footprint rectangle: crossing triangles are split at the
## border and only the part outside the rectangle is emitted. No gap (the border is shared with
## the finer layer), no overlap, and depth testing stays on.
static func cut_ring_mesh(tile: Dictionary, footprint: Array) -> ArrayMesh:
	var positions: Array = tile.get("positions", [])
	var tile_uvs: Array = tile.get("uvs", [])
	var indices: Array = tile.get("indices", [])
	if positions.is_empty() or indices.is_empty() or tile_uvs.size() != positions.size():
		return null
	var vertices := PackedVector3Array()
	var uvs := PackedVector2Array()
	var kept := PackedInt32Array()
	for i in range(0, indices.size(), 3):
		var poly: Array = []
		for k in 3:
			var index := int(indices[i + k])
			var p: Array = positions[index]
			var u: Array = tile_uvs[index]
			poly.append({"pos": Vector3(float(p[0]), float(p[1]), float(p[2])),
				"uv": Vector2(float(u[0]), float(u[1]))})
		if footprint.is_empty():
			_fan(poly, vertices, uvs, kept)
			continue
		for plane in 4:
			var piece: Array = poly
			for earlier in plane:
				piece = _clip_polygon(piece, earlier, footprint, false)
				if piece.is_empty():
					break
			if piece.is_empty():
				continue
			piece = _clip_polygon(piece, plane, footprint, true)
			_fan(piece, vertices, uvs, kept)
	return _mesh_from(vertices, kept, uvs)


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


static func _mesh_from(vertices: PackedVector3Array, indices: PackedInt32Array,
		uvs: PackedVector2Array = PackedVector2Array()) -> ArrayMesh:
	var arrays: Array = []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	if uvs.size() == vertices.size():
		arrays[Mesh.ARRAY_TEX_UV] = uvs
	arrays[Mesh.ARRAY_INDEX] = indices
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	return mesh


## Add the LOD4 ring, one MeshInstance3D per tile, shaded with the tile diffuse (+ `_msn`).
static func add_ring(parent: Node3D, tiles: Dictionary, footprint: Array,
		textures: Dictionary, use_normals: bool = true) -> Array:
	var report: Array = []
	for name in tiles.keys():
		var tile: Dictionary = tiles[name]
		var mesh := cut_ring_mesh(tile, footprint)
		if mesh == null:
			continue
		var node := MeshInstance3D.new()
		node.name = "LOD4_" + str(name)
		node.mesh = mesh
		var material := _material(RING_SHADER)
		var diffuse: Texture2D = textures.get(str(tile.get("diffuse", "")), null)
		var normal: Texture2D = textures.get(str(tile.get("normal", "")), null)
		material.set_shader_parameter("diffuse_tex", diffuse)
		material.set_shader_parameter("normal_tex", normal if normal != null else diffuse)
		material.set_shader_parameter("use_normal", use_normals and normal != null)
		node.material_override = material
		parent.add_child(node)
		report.append({"name": str(name), "triangles_in": int(tile.get("triangle_count", 0)),
			"triangles_drawn": _triangles(mesh), "normal": normal != null})
	return report


## Add the near LAND block: one surface per cell quadrant, base page plus up to four VTXT
## alpha pages weighted per vertex (fixture v2 supplies `layer_pages` and `weights`).
static func add_near(parent: Node3D, cells: Dictionary, textures: Dictionary,
		tiling_bu: float = 1024.0, use_layers: bool = true) -> Array:
	var report: Array = []
	for key in cells.keys():
		var cell: Dictionary = cells[key]
		for surface in cell.get("surfaces", []):
			var positions: Array = surface.get("positions", [])
			var indices: Array = surface.get("indices", [])
			var weights: Array = surface.get("weights", [])
			if positions.is_empty() or indices.is_empty():
				continue
			var vertices := PackedVector3Array()
			vertices.resize(positions.size())
			for i in positions.size():
				var p: Array = positions[i]
				vertices[i] = Vector3(float(p[0]), float(p[1]), float(p[2]))
			var index_array := PackedInt32Array()
			index_array.resize(indices.size())
			for i in indices.size():
				index_array[i] = int(indices[i])
			var colors := PackedColorArray()
			colors.resize(positions.size())
			for i in positions.size():
				var w: Array = weights[i] if i < weights.size() else [0.0, 0.0, 0.0, 0.0]
				colors[i] = Color(float(w[0]), float(w[1]), float(w[2]), float(w[3]))
			var arrays: Array = []
			arrays.resize(Mesh.ARRAY_MAX)
			arrays[Mesh.ARRAY_VERTEX] = vertices
			arrays[Mesh.ARRAY_COLOR] = colors
			arrays[Mesh.ARRAY_INDEX] = index_array
			var mesh := ArrayMesh.new()
			mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
			var node := MeshInstance3D.new()
			node.name = "NEAR_%s_%d" % [str(key), int(surface.get("quadrant", 0))]
			node.mesh = mesh
			var material := _material(NEAR_SHADER)
			var base_page := str(surface.get("page", ""))
			material.set_shader_parameter("base_tex", textures.get(base_page, null))
			var layer_pages: Array = surface.get("layer_pages", [])
			for slot in 4:
				var page := str(layer_pages[slot]) if slot < layer_pages.size() else base_page
				material.set_shader_parameter("layer%d_tex" % slot, textures.get(page, null))
			material.set_shader_parameter("use_layers", use_layers and not layer_pages.is_empty())
			material.set_shader_parameter("tiling_bu", tiling_bu)
			node.material_override = material
			parent.add_child(node)
		report.append(str(key))
	return report


## Hide the coarse LOD16 tiles that overlap a finer footprint: the two levels must not draw
## the same ground. Returns the hidden node names for the evidence report.
static func hide_overlapping_tiles(mesh_parent: Node, footprint: Array,
		layer_prefix: String = "LAND") -> Array:
	var hidden: Array = []
	for node in mesh_parent.find_children("*", "MeshInstance3D", true, false):
		if not str(node.name).begins_with(layer_prefix):
			continue
		var box: AABB = node.global_transform * node.get_aabb()
		if box.position.x < float(footprint[1]) and box.end.x > float(footprint[0]) \
				and box.position.z < float(footprint[3]) and box.end.z > float(footprint[2]):
			node.visible = false
			hidden.append(str(node.name))
	return hidden


static func _triangles(mesh: ArrayMesh) -> int:
	if mesh == null or mesh.get_surface_count() == 0:
		return 0
	var arrays := mesh.surface_get_arrays(0)
	var index: Variant = arrays[Mesh.ARRAY_INDEX]
	if index == null:
		return 0
	return (index as PackedInt32Array).size() / 3
