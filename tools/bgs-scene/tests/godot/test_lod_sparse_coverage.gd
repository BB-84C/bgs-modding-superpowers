extends SceneTree

const Ring = preload("res://lod_ring_layer.gd")

func _initialize() -> void:
	var plane := {"positions": [[0,0,0],[8,0,0],[0,0,8],[8,0,8],[0,-4,0],[0,-4,8]],
		"uvs": [[0,0],[1,0],[0,1],[1,1],[0,0],[0,1]],
		"indices": [0,2,1,1,2,3,0,2,4,2,5,4], "bounds":[0,8,0,8]}
	var a := Ring.ring_mesh(plane, [])
	var covered := [[0,4,0,4], [4,8,4,8]]
	var coarse := Ring.ring_mesh(plane, [0,8,0,8], {}, [], 0.0, covered)
	var ok := a != null and Ring.triangles(a) == 2 and coarse != null
	if ok:
		var arrays := coarse.surface_get_arrays(0)
		var vertices: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
		var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
		var area := 0.0
		for i in range(0, indices.size(), 3):
			var p := vertices[indices[i]]
			var q := vertices[indices[i+1]]
			var r := vertices[indices[i+2]]
			var center := (p+q+r)/3.0
			area += (q-p).cross(r-p).length() * 0.5
			if (center.x < 4 and center.z < 4) or (center.x > 4 and center.z > 4):
				ok = false
		ok = ok and is_equal_approx(area, 32.0)
	if not ok:
		printerr("LOD sparse guard: raw wall survives, fine tile overlap, or uncovered coarse ground lost")
		quit(1)
		return
	print("PASS: native perimeter walls removed; separated fine rectangles cut exactly 32 of 64 BU^2")
	quit(0)
