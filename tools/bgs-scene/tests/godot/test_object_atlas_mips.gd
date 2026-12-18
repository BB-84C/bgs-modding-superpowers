extends SceneTree
## Device-free regression for a 2D DX10 BC7 atlas that stops at the 8x8 level.
const Layer = preload("res://exterior_object_lod.gd")

func _initialize() -> void:
	var bytes := PackedByteArray()
	bytes.resize(148 + 16 * 16 + 64)
	var fields := {0:0x20534444, 4:124, 12:16, 16:16, 28:2, 76:32, 80:4, 84:0x30315844, 128:98, 132:3, 140:1}
	for key in fields:
		bytes.encode_u32(key, fields[key])
	for i in range(148, bytes.size()): bytes[i] = i & 255
	var image: Image = Layer._short_bc7(bytes)
	if image == null or image.is_empty() or image.get_mipmap_count() != 4 or image.get_format() != Image.FORMAT_BPTC_RGBA:
		printerr("short BC7 chain rejected"); quit(1); return
	var expected := bytes.slice(148)
	for _i in 3: expected.append_array(bytes.slice(bytes.size()-16))
	if image.get_data() != expected:
		printerr("authored bytes changed"); quit(1); return
	for rejected in [[28,3],[128,71],[132,4],[136,4],[140,2],[112,512],[16,16384]]:
		var bad := bytes.duplicate()
		bad.encode_u32(rejected[0],rejected[1])
		if Layer._short_bc7(bad) != null:
			printerr("accepted invalid header ",rejected); quit(1); return
	if Layer._short_bc7(bytes.slice(0,bytes.size()-1)) != null:
		printerr("accepted a truncated declared level"); quit(1); return
	print("BC7 ATLAS MIPS PASS")
	quit(0)
