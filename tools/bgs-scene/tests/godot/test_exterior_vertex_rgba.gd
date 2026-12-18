extends SceneTree
## Exercise the same package decode, ArrayMesh upload, and cached material path as near REFRs.
class MemoryView extends "res://exterior_view.gd":
	func _read_stream_at(_dir: String, files: Dictionary, id: String, size: int) -> PackedByteArray:
		var data: PackedByteArray = files[id]
		return data if data.size() == size else PackedByteArray()

func _initialize() -> void:
	var v := MemoryView.new()
	var files := {"p":PackedFloat32Array([0,0,0,0,0, 1,0,0,1,0, 0,1,0,0,1]).to_byte_array(),
		"i":PackedInt32Array([0,1,2]).to_byte_array(),
		"c":PackedByteArray([89,45,12,0, 30,15,4,64, 12,6,2,255])}
	var mat := {"kind":"single-layer-v1","raster":{"alpha_test":true},"bindings":[]}
	var surface := {"material":mat,"geometry":{"vertices":{"file_id":"p","stride_bytes":20,"count":3},
		"indices":{"file_id":"i","count":3},"rgba8":{"file_id":"c","count":3}}}
	var plain := v._object_material(mat)
	var ok: bool = v._decode_surface_arrays(surface,files,"").colors.is_empty()
	mat.vertex_alpha_affects_material = true
	var alpha := v._object_material(mat)
	var decoded := v._decode_surface_arrays(surface,files,"")
	ok = ok and decoded.colors.size() == 3 and plain != alpha
	if ok:
		var rgba: PackedColorArray = v._commit_surface_mesh(decoded).surface_get_arrays(0)[Mesh.ARRAY_COLOR]
		ok = rgba[0].r8 == 89 and rgba[0].b8 == 12 and rgba[0].a8 == 0 and rgba[1].a8 == 64 and rgba[2].a8 == 255
	mat.vertex_alpha_affects_material = false
	mat.vertex_color_affects_material = true
	var rgb := v._object_material(mat)
	ok = ok and rgb != plain and rgb != alpha and rgb.get_shader_parameter("vertex_rgb") == true \
		and rgb.get_shader_parameter("vertex_opacity") == false and alpha.get_shader_parameter("vertex_rgb") == false \
		and alpha.get_shader_parameter("vertex_opacity") == true
	mat.vertex_alpha_affects_material = true
	mat.raster = {"blend_mode":"alpha_blend","opacity":0.7}
	var blended := v._object_material(mat)
	ok = ok and blended.get_shader_parameter("vertex_opacity") == true \
		and blended.shader.code.contains("ALPHA = authored_opacity * coverage;") \
		and not rgb.shader.code.contains("ALPHA =")
	v._terrain_source = "btd_surface"
	ok = ok and v._decode_surface_arrays(surface,files,"").colors.is_empty()
	v.free()
	if not ok:
		printerr("Single-layer RGBA8 stream, alpha-only coverage or RGB material identity lost")
		quit(1)
		return
	print("PASS: exterior single-layer RGBA8 preserves independent RGB and coverage flags")
	quit(0)
