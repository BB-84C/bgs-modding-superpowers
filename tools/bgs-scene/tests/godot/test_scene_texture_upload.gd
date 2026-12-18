extends SceneTree
const Upload = preload("res://scene_texture_upload.gd")

const FACE_MATERIAL := "materials/actors/character/facegendata/facegeom/skyrim.esm/00013479.nif.mat"
const ROOM_MATERIAL := "materials/architecture/riften/interior/smallroomfirst/rifrmsmsecretcabinetpanel01.nif.mat"


func material(texture_id: String, format: String, raster := {}, kind := "single-layer-v1",
		binding_kind := "texture") -> Dictionary:
	var textures := {}
	if not texture_id.is_empty() and not format.is_empty():
		textures[texture_id] = {"image_format": format}
	return {
		"textures": textures,
		"material": {
			"kind": kind,
			"raster": raster,
			"bindings": [{"kind": binding_kind, "role": "color", "texture_id": texture_id}],
		},
	}


func texture_test_cases() -> Array:
	var tested := raster_flags(true)
	var opaque := raster_flags(false)
	var blended := raster_flags(false, "alpha_blend")
	return [
		# [name, fixture, logical_material, expected id or ""]
		["bc1 cutout, actor path", material("t1", "DXT1", tested), FACE_MATERIAL, "t1"],
		["bc1 cutout stays format-only", material("t1", "DXT1", tested), ROOM_MATERIAL, "t1"],
		# The observed defect: an alpha-tested BC3 skin surface was drawn opaque.
		["bc3 cutout, actor path", material("t2", "DXT5", tested), FACE_MATERIAL, "t2"],
		["bc3 cutout, non-actor", material("t2", "DXT5", tested), ROOM_MATERIAL, "t2"],
		["bc3 no declaration", material("t2", "DXT5", opaque), ROOM_MATERIAL, ""],
		["bc3 blend is not a cutout", material("t2", "DXT5", blended), ROOM_MATERIAL, ""],
		["bc3 without authored test", material("t2", "DXT5", opaque), FACE_MATERIAL, ""],
		["bc1 without authored test", material("t1", "DXT1", opaque), FACE_MATERIAL, ""],
		["bc1 blend is not a cutout", material("t1", "DXT1", blended), ROOM_MATERIAL, ""],
		["two-layer keeps opaque path", material("t1", "DXT1", tested, "fixed-opaque-two-layer-v1"),
			FACE_MATERIAL, ""],
		["constant binding has no cutout", material("t1", "DXT1", tested, "single-layer-v1", "authored_constant"),
			FACE_MATERIAL, ""],
		["unknown texture has no cutout", material("t404", "", tested), FACE_MATERIAL, ""],
	]


func raster_flags(alpha_test: bool, blend_mode := "") -> Dictionary:
	var value := {"alpha": 1, "alpha_blend": not blend_mode.is_empty(), "alpha_test": alpha_test,
		"two_sided": false, "z_test": true, "z_write": true}
	if not blend_mode.is_empty():
		value["blend_mode"] = blend_mode
	return value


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
	var failures: Array = []
	for case in texture_test_cases():
		var fixture: Dictionary = case[1]
		var actual := Upload.cutout_texture(fixture.material, case[2], fixture.textures)
		if actual != case[3]:
			failures.append({"case": case[0], "expected": case[3], "actual": actual})
	# The shared gate is format agnostic; the cutout policy is what scopes BC3.
	var bc3 := material("t2", "DXT5", raster_flags(true))
	if Upload.alpha_test_texture(bc3.material, bc3.textures) != "t2":
		failures.append({"case": "shared gate must see DXT5", "expected": "t2", "actual": "none"})
	if Upload.cutout_texture(material("t1", "DXT1", raster_flags(true)).material, FACE_MATERIAL,
			material("t1", "DXT1", raster_flags(true)).textures) != "t1":
		failures.append({"case": "actor BC1 unchanged"})
	print(JSON.stringify({"ok": failures.is_empty(), "cases": texture_test_cases().size() + 2,
		"scope": "material cutout policy only; no GPU sampling, no draw", "failures": failures}))
	quit(0 if failures.is_empty() else 1)
