extends SceneTree
const Signed = preload("res://signed_normal_texture.gd")

func _initialize() -> void:
	# Endpoint zero is chosen at pixel zero; separate signed X/Y magnitudes.
	var raw := PackedByteArray([192,0,0,0,0,0,0,0, 64,0,0,0,0,0,0,0])
	var image := Signed.preview_image(4,4,raw)
	if image == null:
		printerr("Godot BC5 decode rejected the portable signed preview path")
		quit(1)
		return
	var pixel := image.get_pixel(0,0)
	var ok := image.get_format() == Image.FORMAT_RGBA8 \
		and absf(pixel.r*2.0-1.0+64.0/127.0) <= 2.0/255.0 \
		and absf(pixel.g*2.0-1.0-64.0/127.0) <= 2.0/255.0 \
		and Signed.preview_image(4,4,raw.slice(0,15)) == null
	if not ok:
		printerr("signed preview endpoint/format or byte-length guard differs: ", pixel)
	print("PASS signed BC5 portable preview endpoints and byte admission" if ok else "FAIL")
	quit(0 if ok else 1)
