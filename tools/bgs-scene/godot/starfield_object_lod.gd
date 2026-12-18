extends RefCounted
## The city composites are already in the same world as BTD. No origin rebasing.
const Admit = preload("res://scene_json_admission.gd")
const Objects = preload("res://exterior_object_lod.gd")
const SCHEMA := "bgs-scene-starfield-composites/v1"
const LOD_SHADER := """shader_type spatial;
render_mode cull_disabled;
uniform sampler2D atlas : source_color, filter_linear_mipmap, repeat_disable;
uniform bool has_page;
uniform vec3 proxy_colour = vec3(0.42,0.44,0.46);
void fragment() {
	vec3 n = normalize(cross(dFdx(VERTEX),dFdy(VERTEX)));
	NORMAL = dot(n, VIEW) < 0.0 ? -n : n;
	ALBEDO = has_page ? texture(atlas,UV).rgb : proxy_colour;
	ROUGHNESS = 1.0;
	SPECULAR = 0.0;
}
"""

# Both sides of the transition use the same screen-door threshold and the
# main camera, including the directional shadow pass. A 3x3 window guarantees
# a 100 m half-span in both horizontal axes, even on a CELL boundary.
const HANDOFF := """
	vec3 sf_world = (INV_VIEW_MATRIX * vec4(VERTEX, 1.0)).xyz;
	vec2 sf_range = abs(sf_world.xz - MAIN_CAM_INV_VIEW_MATRIX[3].xz);
	float sf_dist = max(sf_range.x, sf_range.y);
	float sf_noise = fract(52.982 * fract(dot(floor(FRAGCOORD.xy), vec2(0.06711056, 0.00583715))));
	float sf_mix = smoothstep(SF_RADIUS - 32.0, SF_RADIUS, sf_dist);
"""
const DISTANT := """
	vec2 sf_cell = floor(vec2(sf_world.x, -sf_world.z) / 100.0) - sf_origin;
	vec2 sf_size = vec2(textureSize(sf_mounted, 0));
	if (all(greaterThanEqual(sf_cell, vec2(0.0))) && all(lessThan(sf_cell, sf_size)) &&
		textureLod(sf_mounted, (sf_cell + vec2(0.5)) / sf_size, 0.0).r > 0.5 && sf_noise >= sf_mix) discard;
"""

static func handoff(source: String, size: int, distant: bool) -> String:
	if size < 3:
		return source
	var vars := "uniform sampler2D sf_mounted : filter_nearest, repeat_disable;\nuniform vec2 sf_origin;\n" if distant else ""
	var test := DISTANT if distant else "\n\tif (sf_noise < sf_mix) discard;\n"
	var body := HANDOFF.replace("SF_RADIUS", "%.1f" % (100.0 * (size >> 1))) + test
	return source.replace("void fragment() {", vars + "void fragment() {" + body)


static func attach(root: Node3D, bytes: PackedByteArray, state: Dictionary, size: int = 0) -> Dictionary:
	var parsed := Admit.new().admit(bytes,2097152)
	if not parsed.ok or not parsed.value is Dictionary or parsed.value.get("schema") != SCHEMA:
		return {"ok":false,"code":"starfield_composite_manifest"}
	var layer: Dictionary = parsed.value
	if not layer.get("rows") is Array or layer.rows.size() > 160 or not layer.get("pages") is Dictionary or layer.pages.size() > 160:
		return {"ok":false,"code":"starfield_composite_budget"}
	var blob := PackedByteArray()
	if not layer.rows.is_empty():
		blob = Objects._pin(layer.geometry,12582912)
		if blob.is_empty(): return {"ok":false,"code":"starfield_composite_geometry_pin"}
	var shader := Shader.new()
	shader.code = handoff(LOD_SHADER, size, true)
	if size >= 3:
		state["window_size"] = size
		state["mask"] = ImageTexture.create_from_image(Image.create_empty(size,size,false,Image.FORMAT_R8))
	var textures := {}
	var page_budget := 0
	for name in layer.pages:
		var data := Objects._pin(layer.pages[name],8388608)
		if data.size() < 148 or data.slice(0,4).get_string_from_ascii() != "DDS ":
			return {"ok":false,"code":"starfield_composite_page_pin"}
		var width := data.decode_u32(16)
		var height := data.decode_u32(12)
		if width < 1 or height < 1 or width > 2048 or height > 2048:
			return {"ok":false,"code":"starfield_composite_page_size"}
		page_budget += width*height*6
		if page_budget > 67108864: return {"ok":false,"code":"starfield_composite_page_budget"}
		var image := Image.new()
		if image.load_dds_from_buffer(data) == OK:
			textures[name] = ImageTexture.create_from_image(image)
	var pending := Node3D.new()
	pending.name = "StarfieldCompositeLOD"
	var nodes := []
	var triangles := 0
	var colors := 0
	var levels := {}
	for row in layer.rows:
		var offset := int(row.offset)
		var count := int(row.vertices)
		var faces := int(row.triangles)
		if count < 3 or count > 65536 or faces < 1 or faces+triangles > 180000 or offset < 0 or offset+20*count+12*faces > blob.size():
			pending.free()
			return {"ok":false,"code":"starfield_composite_stream_budget"}
		var positions := PackedVector3Array(); positions.resize(count)
		var uv := PackedVector2Array(); uv.resize(count)
		for i in count:
			positions[i] = Vector3(blob.decode_float(offset),blob.decode_float(offset+4),blob.decode_float(offset+8))
			uv[i] = Vector2(blob.decode_float(offset+12),blob.decode_float(offset+16))
			offset += 20
			if not positions[i].is_finite() or not uv[i].is_finite():
				pending.free()
				return {"ok":false,"code":"starfield_composite_nonfinite"}
		var indices := PackedInt32Array(); indices.resize(faces*3)
		for i in faces*3:
			indices[i] = blob.decode_u32(offset+i*4)
			if indices[i] < 0 or indices[i] >= count:
				pending.free()
				return {"ok":false,"code":"starfield_composite_index"}
		var arrays := []; arrays.resize(Mesh.ARRAY_MAX)
		arrays[Mesh.ARRAY_VERTEX] = positions
		arrays[Mesh.ARRAY_TEX_UV] = uv
		arrays[Mesh.ARRAY_INDEX] = indices
		var mesh := ArrayMesh.new()
		mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES,arrays)
		var material := ShaderMaterial.new()
		material.shader = shader
		material.set_shader_parameter("has_page",textures.has(row.color))
		if textures.has(row.color):
			material.set_shader_parameter("atlas",textures[row.color]); colors += 1
		var node := MeshInstance3D.new()
		node.mesh = mesh
		node.material_override = material
		node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		pending.add_child(node)
		nodes.append(node)
		triangles += faces
		var level := str(int(row.level))
		levels[level] = int(levels.get(level,0))+1
	root.add_child(pending)
	state["nodes"] = nodes
	var report: Dictionary = layer.stats.duplicate(true)
	report.merge({"ok":true,"surfaces":nodes.size(),"triangles":triangles,"textured":colors,
		"levelCounts":levels,"fallbackColors":nodes.size()-colors,"visible":nodes.size()})
	return report


## Map-only NIF proxy pool. The native renderer already owns the textured
## placements in `seen`; don't draw the same REFR a second time as a proxy.
static func attach_map(root: Node3D, bytes: PackedByteArray, seen: Dictionary) -> Dictionary:
	var parsed := Admit.new().admit(bytes, 16777216)
	if not parsed.ok or not parsed.value is Dictionary or parsed.value.get("schema") != "bgs-scene-map-models/v1":
		return {"ok":false, "code":"map_models_schema"}
	var doc: Dictionary = parsed.value
	if not doc.get("rows") is Array or doc.rows.size()>16384 or not doc.get("models") is Dictionary:
		return {"ok":false, "code":"map_models_budget"}
	var raw := PackedByteArray()
	if not doc.models.is_empty():
		raw = Objects._pin(doc.geometry,67108864)
		if raw.is_empty(): return {"ok":false,"code":"map_models_geometry_pin"}
	var meshes := {}
	var used := {}
	var missing := []
	var represented := 0
	var native_drawn := 0
	var coarse_drawn := 0
	var bounds_drawn := 0
	var triangles := 0
	var shader := Shader.new()
	shader.code = LOD_SHADER
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("has_page", false)
	# Modest linear diffuse fallback; these slots have no material atlas.
	material.set_shader_parameter("proxy_colour", Vector3(0.13,0.14,0.15))
	var holder := Node3D.new()
	holder.name = "MapDistantReferences"
	holder.rotation.x = -PI/2.0
	root.add_child(holder)
	for row in doc.rows:
		if not row is Dictionary or not row.get("matrix") is Array or row.matrix.size()!=16:
			return {"ok":false, "code":"map_models_row"}
		var id := str(row.get("id", "")).to_lower()
		if not id.begins_with("refr-") or used.has(id): return {"ok":false,"code":"map_models_identity"}
		used[id] = true
		if seen.has(id):
			native_drawn += 1
			continue
		var model := str(row.get("model", ""))
		if not doc.models.has(model):
			missing.append(id)
			continue
		var source: Dictionary = doc.models[model]
		var faces := int(source.faces)
		if not meshes.has(model):
			var count := int(source.vertices)
			var start := int(source.offset)
			if count<3 or count>65535 or faces<1 or faces>8192 or start<0 or start+12*(count+faces)>raw.size():
				return {"ok":false, "code":"map_models_stream"}
			var points := raw.slice(start,start+12*count).to_vector3_array()
			var indices := raw.slice(start+12*count,start+12*(count+faces)).to_int32_array()
			for point in points:
				if not point.is_finite(): return {"ok":false,"code":"map_models_position"}
			for index in indices:
				if index<0 or index>=count: return {"ok":false,"code":"map_models_index"}
			var arrays := []
			arrays.resize(Mesh.ARRAY_MAX)
			arrays[Mesh.ARRAY_VERTEX] = points
			arrays[Mesh.ARRAY_INDEX] = indices
			var model_mesh := ArrayMesh.new()
			model_mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
			meshes[model] = model_mesh
		var m: Array = row.matrix
		var transform := Transform3D(Vector3(m[0],m[4],m[8]),Vector3(m[1],m[5],m[9]),
			Vector3(m[2],m[6],m[10]),Vector3(m[3],m[7],m[11]))
		if not transform.is_finite() or transform.basis.determinant()<=0.0:
			return {"ok":false,"code":"map_models_transform"}
		var node := MeshInstance3D.new()
		node.mesh = meshes[model]
		node.transform = transform
		node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		node.material_override = material
		holder.add_child(node)
		triangles += faces
		represented += 1
		if int(source.lod_faces)>0: coarse_drawn += 1
		else: bounds_drawn += 1
	var report: Dictionary = doc.stats.duplicate(true)
	report.merge({"ok":true,"proxy_placements":represented,"native_placements":native_drawn,
		"covered_placements":represented+native_drawn,"lod_placements":coarse_drawn,
		"bounds_placements":bounds_drawn,"triangles":triangles,"missing":missing})
	return report


static func update_resident(state: Dictionary, visible_cells: Array) -> int:
	var size := int(state.get("window_size", 0))
	if size >= 3:
		# Mask only fully mounted cells. A pending neighbor keeps its composite,
		# including the portion of a single triangle crossing the cell edge.
		var mask := Image.create_empty(size, size, false, Image.FORMAT_R8)
		var origin := Vector2i(2147483647, 2147483647)
		var coords: Array[Vector2i] = []
		for key in visible_cells:
			var pair := str(key).split(",")
			var cell := Vector2i(int(pair[0]), int(pair[1]))
			origin = origin.min(cell)
			coords.append(cell)
		if coords.is_empty(): origin = Vector2i.ZERO
		for cell in coords:
			var local := cell - origin
			if local.x < size and local.y < size:
				mask.set_pixel(local.x, local.y, Color.WHITE)
		if state.has("mask"):
			state.mask.update(mask)
		else:
			state.mask = ImageTexture.create_from_image(mask)
		for node in state.nodes:
			node.material_override.set_shader_parameter("sf_mounted", state.mask)
			node.material_override.set_shader_parameter("sf_origin", Vector2(origin))
		return state.nodes.size()
	var visible := 0
	for node in state.get("nodes",[]):
		var bounds: AABB = node.get_aabb()
		node.visible = true
		for key in visible_cells:
			var pair := str(key).split(",")
			var x := int(pair[0])*100
			var y := int(pair[1])*100
			if bounds.position.x < x+100 and bounds.end.x > x and -bounds.end.z < y+100 and -bounds.position.z > y:
				node.visible = false
				break
		if node.visible: visible += 1
	return visible
