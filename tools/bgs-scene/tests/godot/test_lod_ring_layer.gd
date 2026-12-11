extends SceneTree

const Ring = preload("res://lod_ring_layer.gd")


func _initialize() -> void:
	var tile := {"positions": [[-4, 8, -8], [-4, 8, 8], [4, 8, -8], [4, 8, 8]],
		"uvs": [[0, 0], [0, 1], [1, 0], [1, 1]], "indices": [0, 1, 2, 2, 1, 3]}
	var rect := [0.0, 5.0, -2.0, 2.0]
	var surface := Ring.ring_mesh(tile, rect)
	if surface == null or Ring.triangles_inside(surface, rect) != 0:
		_fail("surface must be cut at the exact inner rectangle")
		return
	var skirt := Ring.inner_skirt_mesh(surface, rect, 1500.0)
	if skirt == null or Ring.triangles(skirt) < 6:
		_fail("cut crosses three sides and should have a skirt along each")
		return
	var arrays := skirt.surface_get_arrays(0)
	var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var uvs: PackedVector2Array = arrays[Mesh.ARRAY_TEX_UV]
	var span := 0.0
	for i in range(0, vertices.size(), 4):
		var a := vertices[i]
		var b := vertices[i + 1]
		span += a.distance_to(b)
		if a.x < 0 or a.x > 5 or a.z < -2 or a.z > 2 or b.x < 0 or b.x > 5 or b.z < -2 or b.z > 2:
			_fail("skirt must stop at footprint corners, not follow the whole cut plane")
			return
		if vertices[i + 2] != b + Vector3.DOWN * 1500.0 or vertices[i + 3] != a + Vector3.DOWN * 1500.0:
			_fail("skirt must extrude only downward without changing footprint")
			return
		if uvs[i] != uvs[i + 3] or uvs[i + 1] != uvs[i + 2]:
			_fail("skirt must use the parent tile's edge UVs")
			return
	if not is_equal_approx(span, 12.0):
		_fail("expected 12 BU of unique cut edge, got %f" % span)
		return
	# On a winding-correct sloped tile, both left and lower edges change height with distance.
	tile.positions = [[-4, 0, -8], [-4, 16, 8], [4, 8, -8], [4, 24, 8]]
	var profiles := Ring.edge_profiles({"slope": tile}, [-4.0, 4.0, -8.0, 8.0])
	if Ring.profile_height(profiles, 0, Vector3(-4, 0, 0)) != 8.0 \
			or Ring.profile_height(profiles, 2, Vector3(0, 0, -8)) != 4.0:
		_fail("boundary profile must interpolate along the edge and include both corners")
		return
	if Ring.ring_mesh(tile, [-5.0, 5.0, -9.0, 9.0]) != null:
		_fail("fully clipped tiles should not create an empty surface or skirt")
		return
	# Riverwood L4 and L8 map the same point to different page coordinates.
	var point := Vector2(24576, 53248)
	var fine := Ring.page_uv_transform([16384.0, 32768.0, 49152.0, 65536.0])
	var coarse := Ring.page_uv_transform([0.0, 32768.0, 32768.0, 65536.0])
	if _page_uv(point, fine) != Vector2(0.5, 0.25) or _page_uv(point, coarse) != Vector2(0.75, 0.625):
		_fail("page UV must use the sampled tile's world origin and its own level span")
		return
	var right := Ring.page_uv_transform([32768.0, 49152.0, 49152.0, 65536.0])
	var edge := Vector2(32768, 53248)
	if _page_uv(edge, fine) != Vector2(1.0, 0.25) or _page_uv(edge, right) != Vector2(0.0, 0.25):
		_fail("shared point must use opposite U edges of adjacent tiles")
		return
	if not _check_land_layers():
		return
	if not _check_cell_normals() or not _check_cell_material_fallback():
		return
	print("PASS exact cut, inner skirt, world page UVs, eight LAND layers and shared quadrant normals")
	quit()


func _check_land_layers() -> bool:
	var rows := []
	for r in 33:
		var values := []
		values.resize(33)
		values.fill(0)
		rows.append(values)
	var layers := [
		{"kind": "base", "quadrant": 0, "layerIndex": 0, "texture": {"formId": "rock"}},
		{"kind": "base", "quadrant": 1, "layerIndex": 1, "texture": {"formId": "snow"}}]
	var order := [7, 3, 9, 6, 15, 10, 4, 19]
	var alpha := []
	var pages := {"rock": "rock", "snow": "snow"}
	var expected_pages := []
	var expected_alpha := []
	for slot in order.size():
		var index: int = order[slot]
		var name := "page_%d" % index
		var weight := float(slot + 1) / 64.0
		layers.append({"kind": "alpha", "quadrant": 0, "layerIndex": index,
			"texture": {"formId": name}})
		alpha.push_front({"layerIndex": index, "entries": [{"position": 288, "opacity": weight}]})
		pages[name] = name
		expected_pages.append(name)
		expected_alpha.append(weight)
	var doc := {"cells": [{"grid": [6, -12], "height": {"offset": 0.0, "rows": rows},
		"layers": layers, "alpha": alpha}]}
	var cell: Dictionary = Ring.near_cells_from_land_layers(doc, pages)["6,-12"]
	var q: Dictionary = cell.surfaces[0]
	if q.layer_pages != expected_pages or q.weights[288] != expected_alpha:
		_fail("LAND layers 5–8 at VTXT position 288 must keep producer order and alpha: got %s / %s"
			% [str(q.layer_pages), str(q.weights[288])])
		return false
	if not q.base2_page.is_empty() or not is_zero_approx(q.base2_weights[288]):
		_fail("a different neighbor BTXT must not overwrite the quadrant base by default")
		return false
	var opt_in: Dictionary = Ring.near_cells_from_land_layers(doc, pages, {}, true)["6,-12"].surfaces[0]
	if opt_in.base2_page != "snow" or opt_in.base2_weights[288] != 1.0:
		_fail("explicit opt-in must restore the old quadrant ramp")
		return false
	var maps := Ring._near_weight_images(q.weights)
	if maps[0].get_pixel(16, 16) != Color(1.0/64, 2.0/64, 3.0/64, 4.0/64) \
			or maps[1].get_pixel(16, 16) != Color(5.0/64, 6.0/64, 7.0/64, 8.0/64) \
			or maps[1].get_pixel(15, 16) != Color(0, 0, 0, 0):
		_fail("weight maps must preserve each channel and leave missing samples zero")
		return false
	var parent := Node3D.new()
	Ring.add_near(parent, {"6,-12": cell}, {})
	var node := parent.get_child(0) as MeshInstance3D
	var uv2: PackedVector2Array = node.mesh.surface_get_arrays(0)[Mesh.ARRAY_TEX_UV2]
	var material := node.material_override as ShaderMaterial
	var bound: bool = material.get_shader_parameter("weights_4_7") is ImageTexture
	parent.free()
	if not bound or not uv2[288].is_equal_approx(Vector2(16.5, 16.5) / 17.0) \
			or not uv2[17].is_equal_approx(Vector2(0.5, 1.5) / 17.0):
		_fail("the live material and UV2 must address both weight maps at texel centers")
		return false
	return true


func _check_cell_normals() -> bool:
	# Two separate material draws share a ridge, not vertex indices. The steeper face has
	# the larger (un-normalized) area vector; both draws need the same sum at the ridge.
	var south := {"quadrant": 0, "positions": [[0,0,0], [0,0,1], [1,0,0]], "indices": [0,2,1]}
	var north := {"quadrant": 2, "positions": [[0,0,0], [1,0,0], [0,2,-2]], "indices": [0,2,1]}
	var other := {"quadrant": 0, "positions": [[0,0,0], [0,1,1], [1,0,0]], "indices": [0,2,1]}
	var parent := Node3D.new()
	Ring.add_near(parent, {"0,0": {"surfaces": [south, north]}, "0,1": {"surfaces": [other]}}, {})
	var arrays: Array = []
	for n in parent.get_children():
		arrays.append(n.mesh.surface_get_arrays(0)[Mesh.ARRAY_NORMAL])
	parent.free()
	var expected := Vector3(0, 3, 2).normalized()
	var edge_a: Vector3 = arrays[0][0]
	var edge_b: Vector3 = arrays[1][0]
	# Godot octahedral mesh-normal storage quantizes the recovered components.
	if edge_a.distance_to(expected) > 0.0001 or edge_b != edge_a:
		_fail("LAND quadrant edge normals must use both faces: %s / %s" % [edge_a, edge_b])
		return false
	if (arrays[0][1] as Vector3).distance_to(Vector3.UP) > 0.0001 \
			or (arrays[2][0] as Vector3).distance_to(Vector3(0, 1, -1).normalized()) > 0.0001:
		_fail("interior and other-cell normals must remain independent")
		return false
	return true


func _check_cell_material_fallback() -> bool:
	var rows := []
	var flat := []
	flat.resize(33)
	flat.fill(0)
	for r in 33:
		rows.append(flat)
	var height := {"rows": rows, "offset": 0.0}
	var rock := {"kind": "base", "quadrant": 0, "texture": {"formId": "00021336"}}
	var grass := {"kind": "base", "quadrant": 2, "texture": {"formId": "000BE9B6"}}
	var doc := {"worldspace": {"file": "Fallout4.esm"}, "cells": [
		{"grid": [7,7], "height": height, "layers": [rock, grass]}]}
	var pages := {"00021336": "rock", "000BE9B6": "grass", "000AB07D": "default"}
	var normals := {"000AB07D": "default_n", "000BE9B6": "grass_n"}
	var cells := Ring.near_cells_from_land_layers(doc, pages, normals)
	var mixed: Array = cells["7,7"].surfaces
	if mixed[0].page != "rock" or mixed[1].page != "default" or mixed[2].page != "grass":
		_fail("missing FO4 BTXT must use the independent default LAND page")
		return false
	for draw in mixed:
		if not draw.normal_page.is_empty():
			_fail("mixed normal sources in one LAND cell must consistently use geometry")
			return false
	doc.cells = [{"grid": [7,8], "height": height, "layers": []}]
	for draw in Ring.near_cells_from_land_layers(doc, pages, normals)["7,8"].surfaces:
		if draw.page != "default" or draw.normal_page != "default_n":
			_fail("a whole cell without BTXT can still use its resolved common default normal")
			return false
	return true


func _page_uv(point: Vector2, transform: Vector4) -> Vector2:
	return (point - Vector2(transform.x, transform.y)) * Vector2(transform.z, transform.w)


func _fail(message: String) -> void:
	printerr(message)
	quit(1)
