extends SceneTree
const Upload = preload("res://scene_texture_upload.gd")

func _initialize() -> void:
	# BC1 mode c0 <= c1: index 3 is transparent black, index 1 opaque white.
	var block := PackedByteArray([0,0,255,255,0x57,0x55,0x55,0x55])
	var bytes := PackedByteArray()
	for level in 3:
		bytes.append_array(block)
	var bc1 := Image.create_from_data(4,4,true,Image.FORMAT_DXT1,bytes)
	var rgba := Upload.prepare(bc1,true)
	if rgba == null or rgba.get_format()!=Image.FORMAT_RGBA8 or rgba.get_mipmap_count()!=2 \
			or rgba.get_pixel(0,0).a8!=0 or rgba.get_pixel(1,0).a8!=255 \
			or Upload.prepare(bc1,false)!=bc1 or bc1.get_format()!=Image.FORMAT_DXT1 \
			or Upload.prepare(rgba,true)!=rgba:
		printerr("alpha consumers must get original BC1 coverage and mipmaps; opaque upload stays compressed")
		quit(1)
		return
	print("PASS: BC1 punch-through, opaque contrast, source immutability and mip retention")
	quit(0)
