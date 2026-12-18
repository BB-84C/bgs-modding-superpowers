extends SceneTree

const ColorLayer = preload("res://exterior_overview_color.gd")

func _initialize() -> void:
	var finer := Image.create_empty(16,16,false,Image.FORMAT_RGBA8)
	var coarse := Image.create_empty(32,32,false,Image.FORMAT_RGBA8)
	finer.fill(Color.WHITE)
	coarse.fill_rect(Rect2i(0,0,16,32),Color(0.15,0.3,0.5))
	ColorLayer._edge_mask(finer,4,8,8,coarse)
	var ok := finer.get_pixel(0,5).a == 0.0 and finer.get_pixel(7,5).a == 1.0 \
		and finer.get_pixel(15,5).a == 1.0 and finer.get_pixel(2,5).a > 0.3 and finer.get_pixel(2,5).a < 0.7
	coarse.blend_rect(finer,Rect2i(0,0,16,16),Vector2i(8,8))
	ok = ok and coarse.get_pixel(8,13).r < 0.16 and coarse.get_pixel(15,13).r == 1.0 \
		and coarse.get_pixel(23,13).r == 1.0
	if not ok:
		printerr("expected a soft border over a real parent page, without erasing a hole-only fine page")
		quit(1)
		return
	print("PASS: shared map color feathers real overlap and never fades into a missing parent")
	quit(0)
