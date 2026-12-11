extends SceneTree
const Validation = preload("res://scene_package_validation.gd")

func _initialize() -> void:
	var raster := {"alpha":0.2,"alpha_blend":true,"alpha_test":false,"two_sided":true,
		"z_test":true,"z_write":false,"blend_mode":"alpha_blend","opacity":0.2}
	var valid := Validation.new()._raster(raster,"$glass",true)
	valid = not Validation.new()._raster(raster,"$two-layer",false) and valid
	for field in ["blend_mode","opacity"]:
		var bad := raster.duplicate(); bad.erase(field)
		valid = not Validation.new()._raster(bad,"$incomplete",true) and valid
	for value in [true,-0.1,1.1,0.75,NAN]:
		var bad := raster.duplicate(); bad.opacity=value
		valid = not Validation.new()._raster(bad,"$opacity",true) and valid
	for field in ["alpha_blend","alpha_test","z_test","z_write"]:
		var bad := raster.duplicate(); bad[field]=not raster[field]
		valid = not Validation.new()._raster(bad,"$blend_depth_flags",true) and valid
	var legacy := raster.duplicate(); legacy.erase("opacity"); legacy.erase("blend_mode")
	valid = not Validation.new()._raster(legacy,"$legacy_no_depth",true) and valid
	legacy.z_write = true
	valid = Validation.new()._raster(legacy,"$legacy",true) and valid
	print("Transparent raster contract: ", "PASS" if valid else "FAIL")
	quit(0 if valid else 1)
