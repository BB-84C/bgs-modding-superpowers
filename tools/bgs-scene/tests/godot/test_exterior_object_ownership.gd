extends SceneTree
const ObjectLOD = preload("res://exterior_object_lod.gd")

func _initialize() -> void:
	var mask := ObjectLOD.ownership([-8,-8,7,7],[-2,-2,2,2],[
		{"level":16,"x":-8,"y":-8},{"level":4,"x":-4,"y":-4},{"level":8,"x":0,"y":0}])
	var at := func(x,y): return roundi(mask.get_pixel(x+8,y+8).r*255.0)
	if at.call(0,0) != 0 or at.call(2,2) != 0 or at.call(-4,-4) != 4 or at.call(3,3) != 8 or at.call(-5,-5) != 16:
		printerr("expected near exclusion, finer priority, and coarse sparse fallback")
		quit(1)
		return
	print("PASS: independent object mask excludes near LAND and keeps available coarse BTOs under finer holes")
	quit(0)
