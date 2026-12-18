extends SceneTree
## Authored cutout reference contract: an optional integral 0..255 byte on an
## alpha-tested raster. Absent keeps the legacy 0.5 threshold, so old packages stay valid.
const Validation = preload("res://scene_package_validation.gd")


func base_raster() -> Dictionary:
	return {"alpha": 1.0, "alpha_blend": false, "alpha_test": true, "two_sided": false,
		"z_test": true, "z_write": true}


func accepts(raster: Dictionary) -> bool:
	return Validation.new()._raster(raster, "$alpha_reference", true)


func rejects(raster: Dictionary) -> bool:
	return not accepts(raster)


func _initialize() -> void:
	var failures: Array = []
	var legacy := base_raster()
	if not accepts(legacy):
		failures.append({"case": "legacy raster without reference", "expected": true, "actual": false})
	var authored := base_raster()
	authored["alpha_test_ref"] = 90
	if not accepts(authored):
		failures.append({"case": "authored 90 accepted", "expected": true, "actual": false})
	for value in [0, 255, 128.0]:
		var edge := base_raster()
		edge["alpha_test_ref"] = value
		if not accepts(edge):
			failures.append({"case": "boundary %s accepted" % [value], "expected": true, "actual": false})
	for value in [-1, 256, 90.5, "90", null, true]:
		var bad := base_raster()
		bad["alpha_test_ref"] = value
		if not rejects(bad):
			failures.append({"case": "invalid %s rejected" % [value], "expected": false, "actual": true})
	var untested := base_raster()
	untested["alpha_test"] = false
	untested["alpha_test_ref"] = 90
	if not rejects(untested):
		failures.append({"case": "reference without alpha_test rejected", "expected": false, "actual": true})
	var blended := {"alpha": 0.4, "alpha_blend": true, "alpha_test": false, "two_sided": false,
		"z_test": true, "z_write": false, "blend_mode": "alpha_blend", "opacity": 0.4}
	if not accepts(blended):
		failures.append({"case": "legacy blend raster still accepted", "expected": true, "actual": false})
	print(JSON.stringify({"ok": failures.is_empty(), "scope": "raster admission only; no GPU draw",
		"failures": failures}))
	quit(0 if failures.is_empty() else 1)
