extends SceneTree
const Weather = preload("res://exterior_weather.gd")


func _initialize() -> void:
	var packet := {"schema":"bgs-scene-exterior-weather/v1","availability":"authored",
		"weather":{},"selection":"test","color":{},"clouds":[],"fog":{}}
	var pin := func(_field: Dictionary,_tag: String) -> PackedByteArray:
		return JSON.stringify(packet).to_utf8_buffer()
	var light := DirectionalLight3D.new()
	var sky := Sky.new()
	var env := Environment.new()
	var report := Weather.apply({},pin,env,sky,light)
	var material := sky.sky_material as ShaderMaterial
	if report.get("cloud_time_seconds") != 0.0 or material.shader.code.contains("TIME"):
		printerr("capture clouds must use a fixed default clock, not process uptime")
		quit(1)
		return
	packet.cloud_time_seconds = 123.25
	report = Weather.apply({},pin,env,sky,light)
	material = sky.sky_material as ShaderMaterial
	if report.get("cloud_time_seconds") != 123.25 or material.get_shader_parameter("cloud_time_seconds") != 123.25:
		printerr("the pinned phase did not reach the sky material")
		quit(1)
		return
	report = Weather.apply({},pin,env,sky,light,true)
	material = sky.sky_material as ShaderMaterial
	light.free()
	if not report.animated_clouds or material.shader.code.count("+TIME") != 4:
		printerr("only an explicit live viewer should animate all cloud layers")
		quit(1)
		return
	print("PASS deterministic default and explicitly pinned cloud phase")
	quit(0)
