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
	# The sky is a deterministic source of diffuse daytime light in TES5.
	# A colour-only background lookup otherwise drops it from shaded actors.
	packet.color = {"Ambient":[64,69,74],"Horizon":[136,164,183],
		"Sky-Lower":[96,149,202],"Sky-Upper":[10,65,139],"Sunlight":[207,189,154]}
	env.ambient_light_sky_contribution = 0.6
	env.ambient_light_energy = 0.55
	light.shadow_enabled = true
	var ambient := Color8(64,69,74)
	for game in ["fallout4", "starfield", ""]:
		packet.game = game
		Weather.apply({},pin,env,sky,light)
		if not env.ambient_light_color.is_equal_approx(ambient):
			printerr("non-TES5 or older packet changed")
			light.free(); quit(1); return
	for game in ["skyrim-ng", "skyrim-se-classic"]:
		packet.game = game
		Weather.apply({},pin,env,sky,light)
		var fill: Color = env.ambient_light_color
		if fill.get_luminance() <= ambient.get_luminance() or not light.shadow_enabled or not is_equal_approx(env.tonemap_exposure,1.0):
			printerr("missing daytime sky return, changed shadows or changed exposure: ",game," ",fill)
			light.free(); quit(1); return
		packet.cloud_time_seconds = 13.0
		Weather.apply({},pin,env,sky,light)
		if not fill.is_equal_approx(env.ambient_light_color):
			printerr("ambient drifted with the cloud offset")
			light.free(); quit(1); return
		packet.erase("cloud_time_seconds")
	env.ambient_light_sky_contribution = 0.0
	var report := Weather.apply({},pin,env,sky,light)
	if not env.ambient_light_color.is_equal_approx(ambient):
		printerr("zero sky contribution must restore authored ambient")
		light.free(); quit(1); return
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
