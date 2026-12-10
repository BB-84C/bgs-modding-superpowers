extends RefCounted
## Fallout 4 exterior LOD rings: parameterised layer assembly for the scene worker.
##
## Turns frozen fixture documents into a non-overlapping LOD stack:
##   near cells (authored LAND, per-quadrant base pages, optional VTXT weights)
##     -> LOD4 ring (whole BTR tiles, geometrically cut by the near footprint,
##                   diffuse + optional _msn normal shading)
##     -> LOD16 far field (tiles intersecting the ring footprint are hidden).
##
## The caller owns file access, texture decoding and the camera; this module only builds
## meshes, shaders and visibility so the same policy runs in the worker and in tests.
## Nothing here is engine-final: normals are projected with a world-axis tangent frame and
## the near block is drawn last with depth test disabled so it wins its own footprint.

const SCHEMA := "bgs-scene-fo4-lod-rings/v1"
const LOD4_GRID_STEP_BU := 384.0
const NEAR_ON_TOP_PRIORITY := 10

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
render_mode cull_disabled, unshaded, depth_test_disabled;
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


static func _material(code: String) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	var shader := Shader.new()
	shader.code = code
	material.shader = shader
	return material


## A ring tile mesh with the near footprint removed geometrically.
## Any triangle with a vertex inside `footprint` (x_min, x_max, z_min, z_max) is dropped, so
## the ring can never poke through the finer layer; the caller fills that ground.
static func cut_ring_mesh(tile: Dictionary, footprint: Array) -> ArrayMesh:
	var positions: Array = tile.get("positions", [])
	var uvs: Array = tile.get("uvs", [])
	var indices: Array = tile.get("indices", [])
	if positions.is_empty() or indices.is_empty() or uvs.size() != positions.size():
		return null
	var vertices := PackedVector3Array()
	vertices.resize(positions.size())
	for i in positions.size():
		var p: Array = positions[i]
		vertices[i] = Vector3(float(p[0]), float(p[1]), float(p[2]))
	var uv_array := PackedVector2Array()
	uv_array.resize(uvs.size())
	for i in uvs.size():
		var uv: Array = uvs[i]
		uv_array[i] = Vector2(float(uv[0]), float(uv[1]))
	var inside := func(p: Vector3) -> bool:
		return not footprint.is_empty() and p.x > float(footprint[0]) and p.x < float(footprint[1]) \
			and p.z > float(footprint[2]) and p.z < float(footprint[3])
	var kept := PackedInt32Array()
	for i in range(0, indices.size(), 3):
		var a := vertices[int(indices[i])]
		var b := vertices[int(indices[i + 1])]
		var c := vertices[int(indices[i + 2])]
		if inside.call(a) or inside.call(b) or inside.call(c):
			continue
		kept.append(int(indices[i]))
		kept.append(int(indices[i + 1]))
		kept.append(int(indices[i + 2]))
	return mesh_from(vertices, kept, uv_array)


## One flat-shaded surface (a LAND quadrant or a whole fixture surface).
static func mesh_from(vertices: PackedVector3Array, indices: PackedInt32Array,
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


## Add the LOD4 ring: one MeshInstance3D per tile, cut by the near footprint, shaded with the
## tile's own diffuse and (when supplied) its `_msn` normal page.
## Returns the per-tile report the worker writes into its evidence.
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


## Add the near LAND block drawn last (depth test disabled) so it owns its footprint and the
## ring underneath can never interpenetrate it.
static func add_near(parent: Node3D, cells: Dictionary, textures: Dictionary,
		tiling_bu: float = 1024.0) -> Array:
	var report: Array = []
	for key in cells.keys():
		var cell: Dictionary = cells[key]
		for surface in cell.get("surfaces", []):
			var positions: Array = surface.get("positions", [])
			var indices: Array = surface.get("indices", [])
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
			var node := MeshInstance3D.new()
			node.name = "NEAR_%s_%d" % [str(key), int(surface.get("quadrant", 0))]
			node.mesh = mesh_from(vertices, index_array)
			var material := _material(NEAR_SHADER)
			material.set_shader_parameter("base_tex", textures.get(str(surface.get("page", "")), null))
			material.set_shader_parameter("tiling_bu", tiling_bu)
			material.render_priority = NEAR_ON_TOP_PRIORITY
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


static func footprint_of_rect(near_rect: Array) -> Array:
	return [float(near_rect[0]), float(near_rect[1]), float(near_rect[2]), float(near_rect[3])]


static func _triangles(mesh: ArrayMesh) -> int:
	if mesh == null or mesh.get_surface_count() == 0:
		return 0
	var arrays := mesh.surface_get_arrays(0)
	var index: Variant = arrays[Mesh.ARRAY_INDEX]
	if index == null:
		return 0
	return (index as PackedInt32Array).size() / 3
