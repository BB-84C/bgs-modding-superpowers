extends SceneTree
const Exterior = preload("res://exterior_view.gd")

func _initialize() -> void:
	var viewer := Exterior.new()
	var base := {"kind":"single-layer-v1","raster":{"alpha_test":false},"bindings":[]}
	var opaque := viewer._object_material(base)
	var glass := base.duplicate(true)
	glass.raster.merge({"blend_mode":"alpha_blend","opacity":0.35,"two_sided":true})
	var transparent := viewer._object_material(glass)
	glass.raster.opacity = 0.55
	var denser := viewer._object_material(glass)
	glass.raster.two_sided = false
	var front_only := viewer._object_material(glass)
	var ok := transparent != opaque and transparent.shader != opaque.shader \
		and transparent != denser and denser.shader == transparent.shader \
		and denser.shader != front_only.shader and front_only.shader.code.contains("cull_back;") \
		and transparent.shader.code.contains("blend_mix, depth_draw_never, cull_disabled;") \
		and transparent.shader.code.contains("ALPHA =") and not opaque.shader.code.contains("ALPHA =") \
		and is_equal_approx(float(transparent.get_shader_parameter("authored_opacity")),0.35) \
		and is_equal_approx(float(denser.get_shader_parameter("authored_opacity")),0.55)
	# One indexed diffuse can be reused at different rows and also without a lookup.
	var pixel := Image.create_empty(1,1,false,Image.FORMAT_RGBA8)
	viewer._package_images = {"base":ImageTexture.create_from_image(pixel),"lut":ImageTexture.create_from_image(pixel)}
	var wall := base.duplicate(true)
	wall.bindings = [{"role":"color","texture_id":"base"}]
	var unindexed := viewer._object_material(wall)
	wall.fo4_palette = {"texture":"lut","row":0.0,"alpha":false,"bgra":true}
	var first := viewer._object_material(wall)
	wall.fo4_palette.row = 1.0
	var last := viewer._object_material(wall)
	wall.fo4_palette.alpha = true
	wall.raster = glass.raster
	var stain := viewer._object_material(wall)
	ok = ok and first != unindexed and first != last and last != stain \
		and first.get_shader_parameter("palette_row") == 0.0 and last.get_shader_parameter("palette_row") == 1.0 \
		and first.get_shader_parameter("palette_mode") == 1 and first.get_shader_parameter("palette_bgra") == true \
		and stain.get_shader_parameter("palette_mode") == 2 and stain.shader.code.contains("ALPHA =") \
		and stain.get_shader_parameter("palette_tex") == viewer._package_images.lut
	viewer.free()
	if not ok:
		printerr("glass opacity, culling or material cache separated incorrectly")
		quit(1)
		return
	print("PASS opaque and source-over exterior materials remain distinct")
	quit(0)
