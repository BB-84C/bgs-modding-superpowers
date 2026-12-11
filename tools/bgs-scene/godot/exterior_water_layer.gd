extends RefCounted
## Flat water geometry in the same native BU frame as exterior LAND.

const SCHEMA := "bgs-scene-water-planes/v1"
const SHADER := """shader_type spatial;
render_mode cull_disabled, unshaded, blend_mix, depth_draw_never, shadows_disabled;
varying vec3 world_pos;
void vertex() {
	world_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}
void fragment() {
	vec3 v = normalize(CAMERA_POSITION_WORLD - world_pos);
	vec2 p = world_pos.xz;
	vec2 ripple = vec2(sin(dot(p, vec2(0.028, 0.049))), cos(dot(p, vec2(0.043, -0.023))));
	vec3 n = normalize(vec3(0.028 * ripple.x, 1.0, 0.028 * ripple.y));
	float reflectance = pow(1.0 - clamp(abs(dot(n, v)), 0.0, 1.0), 3.0);
	vec3 body = vec3(0.032, 0.116, 0.133);
	vec3 sky = vec3(0.36, 0.54, 0.69);
	float shimmer = 0.011 * (ripple.x + ripple.y);
	ALBEDO = mix(body + shimmer, sky + shimmer, 0.17 + 0.59 * reflectance);
	ALPHA = mix(0.72, 0.91, reflectance);
}
"""


static func attach(parent: Node3D, layer: Dictionary) -> Dictionary:
	if layer.get("schema") != SCHEMA or not layer.get("planes") is Array:
		return {"ok": false, "code": "schema"}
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
	var node := Node3D.new()
	node.name = "water_planes"
	var shader := Shader.new()
	shader.code = SHADER
	var material := ShaderMaterial.new()
	material.shader = shader
	var counts := {"ok": true, "near": 0, "lod": 0, "heights_bu": []}
	for plane in layer.planes:
		var b: Array = plane.bounds_bu
		var mesh := PlaneMesh.new()
		mesh.size = Vector2(float(b[1]) - float(b[0]), float(b[3]) - float(b[2]))
		var instance := MeshInstance3D.new()
		instance.name = "Water_%s_%d" % [plane.scope, node.get_child_count()]
		instance.position = Vector3((float(b[0]) + float(b[1])) * 0.5,
			float(plane.height_bu), -(float(b[2]) + float(b[3])) * 0.5)
		instance.mesh = mesh
		instance.material_override = material
		instance.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		node.add_child(instance)
		counts[plane.scope] += 1
		if not counts.heights_bu.has(plane.height_bu):
			counts.heights_bu.append(plane.height_bu)
	parent.add_child(node)
	return counts
