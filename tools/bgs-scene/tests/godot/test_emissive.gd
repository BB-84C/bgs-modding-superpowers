extends SceneTree
const V = preload("res://scene_package_validation.gd")

func _initialize() -> void:
	var v = V.new()
	v.tables = {"textures":{"glow":{"qualifier":{"kind":"lit-role","value":"color"},"domain":"linear-rgba"}}}
	var valid: bool = v._emissive({"color":[0.2,1.2,0.7],"multiplier":200,"texture":"glow"},"$test")
	valid = v._emissive({"color":[1,0,0],"multiplier":0},"$test") and valid
	for wrong in [{"color":[-1,0,1],"multiplier":1},{"color":[1,1,1],"multiplier":NAN},
		{"color":[1,1,1],"multiplier":true},{"color":[1,1,1],"multiplier":1,"texture":null}]:
		valid = not V.new()._emissive(wrong,"$test") and valid
	# A GDScript exception in a bool function also yields false. Only an
	# explicit validation failure with the expected error is a valid rejection.
	for tables in [{}, {"textures":{}}, {"textures":null}]:
		var missing = V.new()
		missing.tables = tables
		var accepted = missing._emissive({"color":[1,1,1],"multiplier":1,"texture":"missing"},"$test")
		valid = not accepted and missing.error.get("code") == "emissive_texture" and valid
	v.tables.textures.glow.qualifier.value = "normal"
	valid = not v._emissive({"color":[1,1,1],"multiplier":1,"texture":"glow"},"$test") and valid
	print("Emissive admission: ", "PASS" if valid else "FAIL")
	quit(0 if valid else 1)
