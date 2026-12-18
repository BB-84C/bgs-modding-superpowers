extends RefCounted
## Flat water geometry in the same native BU frame as exterior LAND.

const SCHEMA := "bgs-scene-water-planes/v1"
const SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded, blend_mix, depth_draw_never, shadows_disabled;
varying vec3 world_pos;
uniform sampler2D scene_depth : hint_depth_texture, repeat_disable, filter_nearest;
uniform vec4 shallow : source_color = vec4(0.196, 0.375, 0.400, 0.72);
uniform vec4 deep : source_color = vec4(0.196, 0.375, 0.400, 0.91);
uniform vec4 reflection : source_color = vec4(0.635, 0.750, 0.849, 1.0);
uniform float depth_bu = 512.0;
uniform float reflectivity = 0.70;
uniform float fresnel_base = 0.17;
uniform float fog_amount = 1.0;
uniform bool lod_scope = false;
void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
	vec3 v = normalize(CAMERA_POSITION_WORLD - world_pos);
	vec2 p = world_pos.xz;
	vec2 ripple = vec2(sin(dot(p, vec2(0.028, 0.049))), cos(dot(p, vec2(0.043, -0.023))));
	vec3 n = normalize(vec3(0.028 * ripple.x, 1.0, 0.028 * ripple.y));
	float cosine = clamp(abs(dot(n, v)), 0.0, 1.0);
	float reflectance = pow(1.0 - cosine, 3.0);
	float depth = texture(scene_depth, SCREEN_UV).r;
	// Far rectangles are carriers for water; only pixels above opaque terrain are part of the shore.
	if (lod_scope && depth <= 0.0) { discard; }
	vec4 solid = INV_PROJECTION_MATRIX * vec4(SCREEN_UV * 2.0 - 1.0, depth, 1.0);
	float distance_bu = depth <= 0.0 ? depth_bu : max(0.0, -solid.z / solid.w + VERTEX.z);
	// Optical path is a viewport preview approximation, not the game water shader.
	float absorption = 1.0 - exp(-distance_bu * max(0.2, fog_amount) * 4.0 / depth_bu);
	vec4 body = mix(shallow, deep, absorption);
	float mirrored = clamp(reflectivity * mix(fresnel_base, 1.0, reflectance), 0.0, 1.0);
	// WATR alpha is transmission/absorption, not the visibility of the air-water interface.
	// Keep a separate sky sheen even when FO4 authors fully transparent shallows.
	float sky_sheen = 0.15 + 0.23 * reflectance;
	float shimmer = 0.002 * (ripple.x + ripple.y);
	vec3 transmitted = mix(body.rgb, reflection.rgb, mirrored);
	vec3 sky = mix(reflection.rgb, vec3(0.23, 0.34, 0.46), 0.70);
	float volume_alpha = body.a + (1.0 - body.a) * mirrored;
	ALPHA = sky_sheen + (1.0 - sky_sheen) * volume_alpha;
	ALBEDO = (sky * sky_sheen + transmitted * (1.0 - sky_sheen) * volume_alpha) / ALPHA + shimmer;
}
"""


static func _color(rgb: Array, alpha: float) -> Color:
	return Color(float(rgb[0])/255.0, float(rgb[1])/255.0, float(rgb[2])/255.0, alpha)


static func _material(shader: Shader, row: Dictionary, lod_scope: bool) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("lod_scope",lod_scope)
	if not row.is_empty():
		material.set_shader_parameter("shallow", _color(row["shallow_rgb"], float(row.get("shallow_alpha", 0.65))))
		material.set_shader_parameter("deep", _color(row["deep_rgb"], float(row.get("deep_alpha", 0.86))))
		if row.has("reflection_rgb"):
			material.set_shader_parameter("reflection", _color(row["reflection_rgb"], 1.0))
		material.set_shader_parameter("depth_bu", maxf(0.1 if row.get("depth_units") == "starfield-meters" else 128.0, float(row.get("depth_bu", 512.0))))
		material.set_shader_parameter("reflectivity", float(row.get("reflectivity", 0.3)))
		material.set_shader_parameter("fresnel_base", float(row.get("fresnel", 0.02)))
		material.set_shader_parameter("fog_amount", float(row.get("fog_amount", 1.0)))
	return material


static func attach(parent: Node3D, layer: Dictionary) -> Dictionary:
	if layer.get("schema") != SCHEMA or not layer.get("planes") is Array:
		return {"ok": false, "code": "schema"}
	var palette: Variant = layer.get("materials", {})
	if not palette is Dictionary:
		return {"ok": false, "code": "water_materials"}
	for row in palette.values():
		if not row is Dictionary:
			return {"ok": false, "code": "water_material"}
		for field in ["shallow_rgb", "deep_rgb", "reflection_rgb"]:
			if field == "reflection_rgb" and not row.has(field):
				continue
			var color: Variant = row.get(field)
			if not color is Array or color.size() != 3:
				return {"ok": false, "code": "water_rgb"}
			for rgb in color:
				if (typeof(rgb) != TYPE_INT and typeof(rgb) != TYPE_FLOAT) or not is_finite(float(rgb)) or float(rgb) < 0.0 or float(rgb) > 255.0:
					return {"ok": false, "code": "water_rgb"}
		for scalar in ["shallow_alpha", "deep_alpha", "reflectivity", "fresnel", "fog_amount", "depth_bu"]:
			if not row.has(scalar):
				continue
			var v: Variant = row[scalar]
			if (typeof(v) != TYPE_INT and typeof(v) != TYPE_FLOAT) or not is_finite(float(v)) or (scalar != "depth_bu" and (v < 0.0 or v > 1.0)):
				return {"ok": false, "code": "water_material_scalar"}
	var seen := {}
	for plane in layer.planes:
		if not plane is Dictionary or not plane.get("bounds_bu") is Array or plane.bounds_bu.size() != 4:
			return {"ok": false, "code": "bounds"}
		var scalars: Array = plane.bounds_bu + [plane.get("height_bu")]
		for value in scalars:
			if (typeof(value) != TYPE_FLOAT and typeof(value) != TYPE_INT) or not is_finite(float(value)) or absf(float(value)) > 1000000.0:
				return {"ok": false, "code": "scalar"}
		var b: Array = plane.bounds_bu
		if b[0] >= b[1] or b[2] >= b[3] or plane.get("scope") not in ["near", "lod"]:
			return {"ok": false, "code": "plane"}
		var key := str(b)
		if seen.has(key):
			return {"ok": false, "code": "duplicate_plane"}
		seen[key] = true
		if plane.get("material") != null and not palette.has(plane.material):
			return {"ok": false, "code": "water_material_reference"}
	var water_meshes: Variant = layer.get("meshes", [])
	if not water_meshes is Array:
		return {"ok": false, "code": "water_meshes"}
	for part in water_meshes:
		if not part is Dictionary or not part.get("positions") is Array or not part.get("indices") is Array:
			return {"ok": false, "code": "water_mesh_shape"}
		var vertices: Array = part.positions
		var indices: Array = part.indices
		if vertices.size() < 3 or vertices.size() > 65536 or indices.is_empty() or indices.size() % 3 != 0 or not palette.has(part.get("material")):
			return {"ok": false, "code": "water_mesh_shape"}
		for vertex in vertices:
			if not vertex is Array or vertex.size() != 3:
				return {"ok": false, "code": "water_mesh_vertex"}
			for scalar in vertex:
				if typeof(scalar) not in [TYPE_INT,TYPE_FLOAT] or not is_finite(float(scalar)) or absf(float(scalar)) > 1000000.0:
					return {"ok": false, "code": "water_mesh_vertex"}
		for index in indices:
			if typeof(index) not in [TYPE_INT,TYPE_FLOAT] or int(index) != index or index < 0 or index >= vertices.size():
				return {"ok": false, "code": "water_mesh_index"}
	var node := Node3D.new()
	node.name = "water_planes"
	var shader := Shader.new()
	shader.code = SHADER
	var materials := {}
	var counts := {"ok": true, "near": 0, "lod": 0, "heights_bu": [], "authored_planes": 0}
	if layer.has("ocean"):
		counts["ocean"] = layer.ocean
	for plane in layer.planes:
		var b: Array = plane.bounds_bu
		var mesh := PlaneMesh.new()
		mesh.size = Vector2(float(b[1]) - float(b[0]), float(b[3]) - float(b[2]))
		var instance := MeshInstance3D.new()
		instance.name = "Water_%s_%d" % [plane.scope, node.get_child_count()]
		instance.position = Vector3((float(b[0]) + float(b[1])) * 0.5,
			float(plane.height_bu), -(float(b[2]) + float(b[3])) * 0.5)
		instance.mesh = mesh
		var ref: Variant = plane.get("material")
		var key := str(ref)+":"+str(plane.scope)
		if not materials.has(key):
			# In Skyrim an authored wet cell may span a real hole in BTR land (e.g. a lake basin).
			var classic_lake: bool = str(layer.get("game", "")).begins_with("skyrim-")
			materials[key] = _material(shader, palette.get(ref,{}),plane.scope == "lod" and not classic_lake)
		if ref != null:
			counts.authored_planes += 1
		instance.material_override = materials[key]
		instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		node.add_child(instance)
		counts[plane.scope] += 1
		if not counts.heights_bu.has(plane.height_bu):
			counts.heights_bu.append(plane.height_bu)
	if not water_meshes.is_empty():
		counts["meshes"] = water_meshes.size()
		counts["water_projected_approx"] = layer.get("water_projected_approx", [])
	for part in water_meshes:
		var positions := PackedVector3Array()
		for xyz in part.positions:
			positions.append(Vector3(xyz[0], xyz[2], -xyz[1]))
		var arrays := []
		arrays.resize(Mesh.ARRAY_MAX)
		arrays[Mesh.ARRAY_VERTEX] = positions
		arrays[Mesh.ARRAY_INDEX] = PackedInt32Array(part.indices)
		var surface := ArrayMesh.new()
		surface.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
		var mesh_instance := MeshInstance3D.new()
		mesh_instance.mesh = surface
		var key: String = part.material
		if not materials.has(key):
			# An authored mesh is not a far rectangle clipped against opaque terrain.
			materials[key] = _material(shader, palette[key], false)
		mesh_instance.material_override = materials[key]
		mesh_instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		node.add_child(mesh_instance)
	parent.add_child(node)
	return counts
