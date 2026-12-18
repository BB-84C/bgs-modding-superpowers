extends RefCounted
## Optional comparison witness for a finite colour view. The normal renderer
## doesn't request one. Retain the admitted draw and its real bound sources,
## not a projected bounding box. No scene, game or profile edits are made.

var _draws: Array = []
var _nodes: Array[MeshInstance3D] = []
var _finished := false


static func enabled() -> bool:
	return not OS.get_environment("BGS_SCENE_DRAW_MAP").is_empty()


static func _bindings(value: Variant, textures: Dictionary, paths: Dictionary) -> void:
	if value is Array:
		for item in value:
			_bindings(item, textures, paths)
	elif value is Dictionary:
		for key in value:
			if key in ["texture_id", "texture", "decal_opacity"] and textures.has(value[key]):
				paths[textures[value[key]]] = true
			elif value[key] is Dictionary or value[key] is Array:
				_bindings(value[key], textures, paths)


static func surfaces(scene: Dictionary) -> Dictionary:
	var sources := {}
	var meshes := {}
	var textures := {}
	var result := {}
	for src in scene.sources:
		sources[src.source_id] = [src.logical_path, src.sha256]
	for row in scene.assets:
		meshes[row.asset_id] = sources[row.nif_source_id]
	for row in scene.textures:
		textures[row.texture_id] = sources[row.source_id]
	for row in scene.surfaces:
		var paths := {}
		paths[meshes[row.asset_id]] = true
		_bindings(row.material, textures, paths)
		result[row.surface_id] = paths.keys()
	return result


func add(node: MeshInstance3D, draw: Dictionary, bindings: Dictionary) -> void:
	_draws.append([draw.instance_id, bindings[draw.surface_id]])
	_nodes.append(node)


# Keep each original shader's culling, UVs, alpha discard, depth and blending.
# Only the final colour changes. The second map flips the high bit of each
# encoded channel, so untreated terrain/sky and mixed pixels fail validation.
static func _variant(shader: Shader) -> Shader:
	var code := shader.code.strip_edges()
	if not code.ends_with("}") or not code.contains("void fragment()"):
		return null
	var variant := Shader.new()
	code = code.replace("render_mode ", "render_mode unshaded, fog_disabled, ")
	code = code.replace("void fragment()", "instance uniform vec3 bgs_draw_key;\nvoid fragment()")
	variant.code = code.left(-1) + "\n ALBEDO = bgs_draw_key; EMISSION = vec3(0.0);\n}"
	return variant


func capture(viewport: SubViewport) -> bool:
	if _finished:
		return true
	_finished = true
	var path := OS.get_environment("BGS_SCENE_DRAW_MAP")
	if not path.is_absolute_path() or not DirAccess.dir_exists_absolute(path) or _draws.size() > 262143:
		return false
	for name in ["draws.json", "ids.png", "check.png"]:
		if FileAccess.file_exists(path.path_join(name)):
			return false
	var variants := {}
	var originals := {}
	for node in _nodes:
		if node.mesh == null or not node.is_visible_in_tree():
			continue
		var mat := node.material_override as ShaderMaterial
		if mat == null or mat.shader == null:
			return false
		if not variants.has(mat.shader):
			var replacement := _variant(mat.shader)
			if replacement == null:
				return false
			variants[mat.shader] = replacement
		originals[mat] = mat.shader
	# Shared materials keep their original uniform values. A per-node instance
	# uniform avoids creating one shader/material resource for every placement.
	for mat in originals:
		mat.shader = variants[originals[mat]]
	# A numeric ID is not scene radiance: ACES or exposure destroys its
	# channel values. A camera-local environment leaves the world untouched.
	var camera := viewport.get_camera_3d()
	var previous := camera.environment
	var neutral := Environment.new()
	neutral.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	neutral.background_mode = Environment.BG_COLOR
	neutral.background_color = Color.BLACK
	camera.environment = neutral
	var ok := true
	# D3D12 Mobile quantizes the near-black range (10 and 14 can both
	# read back as 13). Use only the well-separated 60..249 range.
	for flip in [0, 32]:
		for i in _nodes.size():
			var node := _nodes[i]
			if node.mesh == null or not node.is_visible_in_tree():
				continue
			var key := i + 1
			var col := Color8(((key & 63) ^ int(flip)) * 3 + 60,
				(((key >> 6) & 63) ^ int(flip)) * 3 + 60,
				(((key >> 12) & 63) ^ int(flip)) * 3 + 60).srgb_to_linear()
			node.set_instance_shader_parameter("bgs_draw_key", Vector3(col.r, col.g, col.b))
		RenderingServer.force_draw(false, 0.0)
		var image := viewport.get_texture().get_image()
		if image == null or image.is_empty() or image.save_png(path.path_join("ids.png" if flip == 0 else "check.png")) != OK:
			ok = false
			break
	camera.environment = previous
	for mat in originals:
		mat.shader = originals[mat]
	for node in _nodes:
		if node.mesh != null and node.is_visible_in_tree():
			node.set_instance_shader_parameter("bgs_draw_key", null)
	if not ok:
		return false
	var file := FileAccess.open(path.path_join("draws.json"), FileAccess.WRITE)
	if file == null:
		return false
	file.store_string(JSON.stringify(_draws))
	file.close()
	return true
