extends SceneTree
const Layered = preload("res://exterior_two_layer.gd")

func _initialize() -> void:
	var uv0 := {"coordinates":0,"address":0,"scale":[2,3],"offset":[0,1]}
	var uv1 := {"coordinates":1,"address":1,"scale":[4,5],"offset":[1,2]}
	var color := {"role":"color","kind":"texture","texture_id":"a","constant":[1,1,1,1]}
	var layer := {"uv":uv0,"bindings":[color],"normal_strength":1.0,"color_transform":{"linear_tint":[1,1,1,0],"operation":0}}
	var other := layer.duplicate(true)
	other.uv = uv1
	var b := {"position":0.5,"effective_contrast_uniform":1.0,"mask_intensity":0.8,"vertex_channel":3,
		"normal_mode":1,"use_vertex_mask":true,"use_detail_mask":true,
		"channels":{"color":true,"normal":true,"roughness":false,"metalness":false,"occlusion":false}}
	var row := {"layers":[layer,other],"blender":b,"blender_mask":{"uv":uv1,"kind":"texture","texture_id":"b","linear_r":0.2},
		"detail_mask":{"uv":uv0,"kind":"authored_constant","linear_r":0.7},"detail_enabled":true}
	var tex := ImageTexture.create_from_image(Image.create_empty(1,1,false,Image.FORMAT_RGBA8))
	var shader := Layered.shader_variant()
	var mat := Layered.bind(shader,row,{"a":tex,"b":tex},{},false,true)
	var modes: PackedVector4Array = mat.get_shader_parameter("uv_modes")
	var xf: PackedVector4Array = mat.get_shader_parameter("uv_transform")
	var ok := bool(mat.get_shader_parameter("two_layer")) and bool(mat.get_shader_parameter("use_vertex_mask")) \
		and int(mat.get_shader_parameter("vertex_channel")) == 3 and int(mat.get_shader_parameter("channel_bits")) == 17 \
		and int(mat.get_shader_parameter("texture_bits")) == 33 and bool(mat.get_shader_parameter("blender_is_texture")) \
		and not bool(mat.get_shader_parameter("detail_is_texture")) and modes[2] == Vector4(1,0,0,0) \
		and xf[1] == Vector4(4,5,1,2)
	var n_layer := row.duplicate(true)
	n_layer.kind = "fixed-opaque-n-layer-v1"
	n_layer.layers.append(other)
	var stage2 := b.duplicate(true)
	stage2.vertex_channel = 1
	stage2.normal_mode = 0
	stage2.channels.color = false
	n_layer.blends = [{"blender":b,"blender_mask":row.blender_mask},
		{"blender":stage2,"blender_mask":{"uv":uv0,"kind":"authored_constant","linear_r":0.4}}]
	n_layer.erase("blender")
	n_layer.erase("blender_mask")
	var n_mat := Layered.bind(shader,n_layer,{"a":tex,"b":tex},{},false,true)
	ok = ok and bool(n_mat.get_shader_parameter("three_layer")) \
		and int(n_mat.get_shader_parameter("layer2_texture_bits")) == 1 \
		and int(n_mat.get_shader_parameter("blender2_vertex_channel")) == 1 \
		and int(n_mat.get_shader_parameter("blender2_normal_mode")) == 0 \
		and int(n_mat.get_shader_parameter("blender2_channel_bits")) == 16 \
		and n_mat.get_shader_parameter("blender2_uv") == Vector4(2,3,0,1) \
		and is_equal_approx(float(n_mat.get_shader_parameter("blender2_constant")), 0.4)
	if not ok:
		printerr("ordered layer/mask parameter binding lost UV or vertex semantics")
		quit(1)
		return
	print("PASS exterior layered UV ownership, opaque channel selection, vertex alpha and independent mask bindings")
	quit(0)
