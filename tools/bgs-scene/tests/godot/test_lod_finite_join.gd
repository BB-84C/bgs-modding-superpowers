extends SceneTree

const Ring = preload("res://lod_ring_layer.gd")

func _initialize() -> void:
	# The apparent west cut line is the same X, but the actual near block is far away in Z.
	var rect := [0.0,4096.0,4096.0,8192.0]
	var tile := {"positions":[[0,2000,0],[400,2010,0],[0,2030,400]],
		"uvs":[[0,0],[1,0],[0,1]],"indices":[0,2,1]}
	var heights := []
	for r in 33:
		var line := []
		line.resize(33)
		line.fill(1000.0)
		heights.append(line)
	var mesh := Ring.ring_mesh(tile,rect,{"0,-2":heights},[],1024.0)
	var arrays := mesh.surface_get_arrays(0)
	var positions: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	for p in positions:
		if p.y < 1999.0:
			printerr("finite join changed an unrelated distant triangle at %s" % p)
			quit(1)
			return
	var profile := Ring.edge_profiles({"tile":tile},rect)
	if not profile[0].is_empty() or Ring._boundary_plane(Vector3(0,0,5000),rect) != 0:
		printerr("edge profile must contain only the actual footprint interval")
		quit(1)
		return
	# This is a terrain fold whose projected normal briefly runs backward. Each
	# raw export corner has a distinct index, including the three real neighbors.
	var a := [42496,-600,40192]
	var b := [41088,-656,40960]
	var c := [37664,467,42448]
	var outside := [[0,0,0],[100,0,0],[50,0,50]]
	var fold := [a,b,c, [39040,-360,40320],c,b, [43264,-560,40960],a,c, b,a,[39040,-360,40320]] + outside
	var indices := range(fold.size())
	if Ring._land_triangles(fold,indices,[]) != PackedByteArray([1,1,1,1,0]):
		printerr("exact positional adjacency should retain an enclosed fold, never a detached underside")
		quit(1)
		return
	print("PASS: finite LAND join and exact indexed terrain-fold adjacency")
	quit(0)
