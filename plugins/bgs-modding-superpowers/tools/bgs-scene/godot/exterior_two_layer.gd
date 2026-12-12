extends RefCounted
## Exterior binding of the same fixed two-layer expression used by the room preview.
const PREVIEW := preload("res://bgs_preview.gdshader")
const ROLES := ["color", "normal", "roughness", "metalness", "occlusion"]
const CHANNELS := ["color", "roughness", "metalness", "occlusion", "normal"]

static func shader_variant() -> Shader:
	var result := Shader.new()
	# Use the exterior path's two-sided geometry and colour-texture views while sharing
	# the room shader's typed blend/mask/UV expression (scalars remain linear).
	result.code = PREVIEW.code.replace("shader_type spatial;", "shader_type spatial;\n#define BGS_EXTERIOR_THREE_LAYER 1") \
		.replace("render_mode cull_back,", "render_mode cull_disabled,") \
		.replace("l0_color : filter_nearest", "l0_color : source_color, filter_nearest") \
		.replace("l1_color : filter_nearest", "l1_color : source_color, filter_nearest") \
		.replace("l2_color : filter_nearest", "l2_color : source_color, filter_nearest")
	return result

static func _uv(uv: Dictionary, transforms: PackedVector4Array, modes: PackedVector4Array, i: int) -> void:
	var wrap: float = 1.0 if int(uv.address) == 0 else 0.0
	transforms[i] = Vector4(uv.scale[0], uv.scale[1], uv.offset[0], uv.offset[1])
	modes[i] = Vector4(int(uv.coordinates), wrap, wrap, 0.0)

static func _vec4(values: Array) -> Vector4:
	return Vector4(values[0], values[1], values[2], values[3])

static func bind(shader: Shader, row: Dictionary, textures: Dictionary, normals: Dictionary,
		normals_enabled: bool, blend_enabled: bool) -> ShaderMaterial:
	var material := ShaderMaterial.new()
	material.shader = shader
	material.set_shader_parameter("exterior_geometry", true)
	material.set_shader_parameter("two_layer", blend_enabled)
	var constants := PackedVector4Array(); constants.resize(10)
	var transforms := PackedVector4Array(); transforms.resize(4)
	var modes := PackedVector4Array(); modes.resize(4)
	var tints := PackedVector4Array(); tints.resize(2)
	var parameters := PackedVector4Array(); parameters.resize(2)
	var bits := 0
	var biased := 0
	for i in range(2):
		var layer: Dictionary = row.layers[i]
		_uv(layer.uv, transforms, modes, i)
		tints[i] = _vec4(layer.color_transform.linear_tint)
		parameters[i] = Vector4(layer.normal_strength, int(layer.color_transform.operation), 0, 0)
		for binding in layer.bindings:
			var role := ROLES.find(binding.role)
			if role < 0:
				continue
			var index := i*5+role
			constants[index] = _vec4(binding.constant)
			var key := str(binding.get("texture_id"))
			var tex: Texture2D = (normals.get(key) if normals_enabled else null) if role == 1 else textures.get(key)
			if binding.kind == "texture" and tex != null:
				bits |= 1 << index
				if role == 1: biased |= 1 << i
				material.set_shader_parameter("l%d_%s" % [i, ROLES[role]], tex)
	var scalar_values := Vector2.ZERO
	for i in range(2):
		var first_mask: Dictionary = row.blends[0].blender_mask if row.get("kind") == "fixed-opaque-n-layer-v1" else row.blender_mask
		var mask: Dictionary = first_mask if i == 0 else row.detail_mask
		var name := "blender" if i == 0 else "detail"
		_uv(mask.uv, transforms, modes, i+2)
		scalar_values[i] = float(mask.linear_r)
		var tex: Texture2D = textures.get(str(mask.get("texture_id"))) if mask.kind == "texture" else null
		material.set_shader_parameter(name + "_is_texture", tex != null)
		if tex != null:
			material.set_shader_parameter(name + "_tex", tex)
	var b: Dictionary = row.blends[0].blender if row.get("kind") == "fixed-opaque-n-layer-v1" else row.blender
	var channel_bits := 0
	for i in range(CHANNELS.size()):
		if b.channels[CHANNELS[i]]:
			channel_bits |= 1 << i
	for key in ["vertex_channel", "normal_mode"]: material.set_shader_parameter(key, int(b[key]))
	for key in ["use_vertex_mask", "use_detail_mask"]: material.set_shader_parameter(key, b[key])
	material.set_shader_parameter("detail_enabled", row.detail_enabled)
	material.set_shader_parameter("channel_bits", channel_bits)
	material.set_shader_parameter("mask_constants", scalar_values)
	material.set_shader_parameter("blend_position_contrast_intensity", Vector3(b.position,b.effective_contrast_uniform,b.mask_intensity))
	material.set_shader_parameter("constants", constants)
	material.set_shader_parameter("uv_transform", transforms)
	material.set_shader_parameter("uv_modes", modes)
	material.set_shader_parameter("tints", tints)
	material.set_shader_parameter("layer_parameters", parameters)
	material.set_shader_parameter("texture_bits", bits)
	if row.get("kind") == "fixed-opaque-n-layer-v1":
		_bind_third(material,row.layers[2],row.blends[1],textures,normals,normals_enabled)
		if (int(material.get_shader_parameter("layer2_texture_bits")) & 2) != 0: biased |= 4
	material.set_shader_parameter("biased_normal_layers",biased)
	return material

static func _bind_third(material: ShaderMaterial, layer: Dictionary, stage: Dictionary,
		textures: Dictionary, normals: Dictionary, normals_enabled: bool) -> void:
	material.set_shader_parameter("three_layer", true)
	var constants := PackedVector4Array(); constants.resize(5)
	var bits := 0
	for binding in layer.bindings:
		var i := ROLES.find(binding.role)
		if i < 0:
			continue
		constants[i] = _vec4(binding.constant)
		var key := str(binding.get("texture_id"))
		var tex: Texture2D = (normals.get(key) if normals_enabled else null) if i == 1 else textures.get(key)
		if binding.kind == "texture" and tex != null:
			bits |= 1 << i
			material.set_shader_parameter("l2_" + ROLES[i], tex)
	material.set_shader_parameter("layer2_constants",constants)
	material.set_shader_parameter("layer2_texture_bits",bits)
	material.set_shader_parameter("layer2_tint",_vec4(layer.color_transform.linear_tint))
	material.set_shader_parameter("layer2_color_op",int(layer.color_transform.operation))
	material.set_shader_parameter("layer2_normal_strength",float(layer.normal_strength))
	var mask: Dictionary = stage.blender_mask
	var xf := PackedVector4Array([Vector4.ZERO,Vector4.ZERO])
	var modes := PackedVector4Array([Vector4.ZERO,Vector4.ZERO])
	_uv(layer.uv,xf,modes,0); _uv(mask.uv,xf,modes,1)
	material.set_shader_parameter("layer2_uv",xf[0]); material.set_shader_parameter("layer2_uv_modes",modes[0])
	material.set_shader_parameter("blender2_uv",xf[1]); material.set_shader_parameter("blender2_uv_modes",modes[1])
	var tex: Texture2D = textures.get(str(mask.get("texture_id"))) if mask.kind == "texture" else null
	material.set_shader_parameter("blender2_constant",float(mask.linear_r))
	material.set_shader_parameter("blender2_is_texture",tex != null)
	if tex != null:
		material.set_shader_parameter("blender2_tex",tex)
	var b: Dictionary = stage.blender
	var channels := 0
	for i in range(CHANNELS.size()):
		if b.channels[CHANNELS[i]]: channels |= 1 << i
	material.set_shader_parameter("blender2_channel_bits",channels)
	material.set_shader_parameter("blender2_parameters",Vector3(b.position,b.effective_contrast_uniform,b.mask_intensity))
	for key in ["vertex_channel", "normal_mode"]: material.set_shader_parameter("blender2_" + key,int(b[key]))
	for key in ["use_vertex_mask", "use_detail_mask"]: material.set_shader_parameter("blender2_" + key,b[key])
