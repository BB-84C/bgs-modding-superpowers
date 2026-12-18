extends SceneTree
const Validation = preload("res://scene_package_validation.gd")
const Runtime = preload("res://scene_runtime.gd")

func admits(raster: Dictionary, single := true, purpose := "decal_opacity") -> bool:
	var v = Validation.new()
	v.tables = {"textures":{"t4":{"qualifier":{"kind":"scalar-mask","value":purpose},
		"domain":"linear-r", "source_id":"page"}},"sources":{"page":{"logical_path":"textures/test.dds"}}}
	return v._raster(raster, "$decal", single)

func _initialize() -> void:
	var metal := {"alpha":1.0, "alpha_blend":true, "alpha_test":false, "two_sided":false,
		"z_test":true, "z_write":false, "blend_mode":"alpha_blend", "opacity":1.0,
		"decal":"normal", "decal_write_mask":48, "decal_opacity":"t4"}
	var valid := admits(metal) and not admits(metal, false) and not admits(metal, true, "blender")
	var trim := metal.duplicate()
	trim.decal_write_mask = 304 # 0x130 keeps the normal pair, no RGB bit.
	valid = admits(trim) and valid
	var floor_tile := metal.duplicate()
	floor_tile.merge({"decal":"color", "decal_write_mask":519, "alpha":0.15, "opacity":0.15}, true)
	valid = admits(floor_tile) and valid
	var stain := metal.duplicate()
	stain.erase("decal_opacity"); stain.erase("decal_write_mask"); stain.decal = "color"
	valid = admits(stain) and valid
	# The TES5 sheet is CCW with no resident index flip. Its receiver is
	# uneven: the central point is 2.45 BU above dirt, and a rim ray 12.3 BU.
	for game in ["skyrim-se-classic", "skyrim-ng"]:
		var policy := Runtime.decal_policy(game, stain)
		valid = policy.culling == "cull_front" and policy.reach >= 12.31 and policy.reach <= 17.5 and valid
		var both := stain.duplicate(); both.two_sided = true
		valid = Runtime.decal_policy(game, both).culling == "cull_disabled" and valid
	var panel := Runtime.decal_policy("starfield", metal)
	valid = panel.culling == "cull_back" and is_equal_approx(panel.reach, 0.018) and valid
	for bad in [{"decal_opacity":"missing"},{"decal_opacity":false},{"decal":"any"},{"decal_write_mask":-1},
			{"decal_write_mask":true},{"decal_write_mask":4294967296},{"alpha_test":true},{"z_test":false},{"z_write":true}]:
		var test := metal.duplicate(); test.merge(bad,true)
		valid = not admits(test) and valid
	for key in ["blend_mode", "opacity", "decal"]:
		var test := metal.duplicate(); test.erase(key)
		valid = not admits(test) and valid
	var part: Dictionary = Validation.new()._set_namespace({"raster":metal},"p3/")
	valid = part.raster.decal_opacity == "p3/t4" and part.raster.decal == "normal" and valid
	print(JSON.stringify({"ok":valid,"suite":"decal_raster","failures":[] if valid else ["decal admission"]}))
	quit(0 if valid else 1)
