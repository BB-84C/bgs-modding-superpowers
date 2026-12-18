extends SceneTree
## The exterior thread pool must deliver authored layer masks to the shared shader.
const Fixture = preload("res://package_fixture.gd")

class MemoryView extends "res://exterior_view.gd":
	func _read_stream_at(_dir: String, files: Dictionary, file_id: String, expected: int) -> PackedByteArray:
		var data: PackedByteArray = files[file_id]
		return data if data.size() == expected else PackedByteArray()

func _initialize() -> void:
	var viewer := MemoryView.new()
	var fixture := Fixture.new()
	var bundle := fixture.make(true)
	var surface: Dictionary = bundle.scene.surfaces[1]
	var files := {}
	for item in bundle.scene.files:
		files[item.file_id] = bundle.payloads[item.path]
	files[surface.geometry.rgba8.file_id] = PackedByteArray([255,0,0,17, 0,255,0,64, 0,0,255,240])
	var result := [{}]
	var task := WorkerThreadPool.add_task(func() -> void:
		result[0] = viewer._decode_surface_arrays(surface, files, ""))
	WorkerThreadPool.wait_for_task_completion(task)
	var decoded: Dictionary = result[0]
	var ok: bool = decoded.get("ok", false) and decoded.get("colors", []).size() == 3
	if ok:
		var mesh := viewer._commit_surface_mesh(decoded)
		var arrays := mesh.surface_get_arrays(0)
		var colors: PackedColorArray = arrays[Mesh.ARRAY_COLOR]
		ok = colors.size() == 3 and colors[0].r8 == 255 and colors[1].g8 == 255 \
			and colors[2].b8 == 255 and colors[0].a8 == 17 and colors[2].a8 == 240 \
			and arrays[Mesh.ARRAY_TEX_UV2].size() == 3
		var material := viewer._object_material(surface.material, true, true)
		ok = ok and material.get_shader_parameter("two_layer") == true \
			and material.get_shader_parameter("use_vertex_mask") == true
	# Within one finite job texture IDs are local to each package. Reuse bytes,
	# not an ID; dropping a package must not leave a strong cache reference.
	var texture := Image.create(2, 2, false, Image.FORMAT_RGBA8)
	texture.fill(Color.RED)
	viewer._upload_package_texture({"key":"a", "image":texture, "view_key":"red-2x2"})
	var first: Texture2D = viewer._package_images.a
	viewer._package_images.clear()
	viewer._upload_package_texture({"key":"b", "image":texture, "view_key":"red-2x2"})
	ok = ok and viewer._package_images.b == first
	texture.fill(Color.BLUE)
	viewer._package_images.clear()
	viewer._upload_package_texture({"key":"b", "image":texture, "view_key":"blue-2x2"})
	ok = ok and viewer._package_images.b != first
	viewer.free()
	if not ok:
		printerr("lost layered material, RGBA mask or secondary UV during parallel exterior import")
		quit(1)
		return
	print("PASS: parallel exterior import preserves RGBA mask, UV2 and layered shader")
	quit(0)
