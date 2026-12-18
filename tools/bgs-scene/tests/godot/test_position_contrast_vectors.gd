extends SceneTree
## Run with a real Godot rendering device. Exercise the shipped helper on GPU, not a CPU copy.

func _initialize() -> void:
	call_deferred("_run")

static func _number(value: Variant) -> String:
	return "%.12f" % float(value)

static func _params(values: Array) -> String:
	return "vec3(%s,%s,%s)" % [_number(values[0]),_number(values[1]),_number(values[2])]

func _run() -> void:
	var path := ProjectSettings.globalize_path("res://../docs/position-contrast-v1-vectors.json")
	var v: Variant = JSON.parse_string(FileAccess.get_file_as_string(path))
	if not v is Dictionary or RenderingServer.get_rendering_device() == null:
		printerr("position-contrast: GPU and shared vectors are required")
		quit(1)
		return
	DisplayServer.window_set_flag(DisplayServer.WINDOW_FLAG_NO_FOCUS,true)
	DisplayServer.window_set_position(Vector2i(-12000,-12000))
	var tests: Array[String] = []
	var epsilon := _number(v.absolute_tolerance)
	for row in v.weight_cases:
		var vertex: float = row.vertex_rgba[int(row.vertex_channel)] if row.use_vertex_mask else 1.0
		var detail: float = row.detail_red if row.use_detail_mask and row.detail_enabled else 1.0
		tests.append("abs(bgs_position_contrast_weight(%s,%s,%s,%s)-%s)<=%s" % [
			_number(row.blender_red),_number(vertex),_number(detail),_params(row.parameters),_number(row.weight),epsilon])
	var order: Dictionary = v.ordered_scalar_case
	var blend := "float value = %s;\n" % _number(order.layers[0])
	for i in range(2):
		if order.enabled[i]:
			blend += "value = mix(value,%s,bgs_position_contrast_weight(%s,%s,%s,%s));\n" % [
				_number(order.layers[i+1]),_number(order.blender_red[i]),_number(order.vertex_factor[i]),
				_number(order.detail_factor[i]),_params(order.parameters[i])]
		if i == 0:
			blend += "float intermediate = value;\n"
	tests.append("abs(intermediate-%s)<=%s" % [_number(order.intermediate),epsilon])
	tests.append("abs(value-%s)<=%s" % [_number(order.result),epsilon])
	var shader := Shader.new()
	shader.code = "shader_type canvas_item;\n#include \"res://position_contrast.gdshaderinc\"\nvoid fragment(){\n%s\nCOLOR=(%s)?vec4(0.0,1.0,0.0,1.0):vec4(1.0,0.0,0.0,1.0);\n}\n" % [blend," && ".join(tests)]
	var material := ShaderMaterial.new(); material.shader = shader
	var viewport := SubViewport.new()
	viewport.size = Vector2i(16,16)
	viewport.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(viewport)
	var rect := ColorRect.new()
	rect.size = Vector2(16,16)
	rect.material = material
	viewport.add_child(rect)
	for i in range(3): await RenderingServer.frame_post_draw
	var image := viewport.get_texture().get_image()
	var c := image.get_pixel(8,8)
	viewport.queue_free()
	var ok := c.g > 0.95 and c.r < 0.05 and c.b < 0.05
	print("PASS shared PositionContrast GPU vector checks: %d" % tests.size() if ok else "FAIL PositionContrast GPU vectors: %s" % c)
	quit(0 if ok else 1)
