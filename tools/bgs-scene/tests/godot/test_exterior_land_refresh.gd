extends SceneTree
## Exercise live mesh replacement, re-grounding, and paint decode without a game or GPU.
class MemoryView extends "res://exterior_view.gd":
	var files := {}
	func _read(path: String, expected: int, _limit: int) -> PackedByteArray:
		var raw: PackedByteArray = files[path]
		return raw if raw.size() == expected else PackedByteArray()
	func pin(name: String, data: Dictionary) -> Dictionary:
		var raw := JSON.stringify(data).to_utf8_buffer()
		files[name] = raw
		return {"path":name,"bytes":raw.size(),"sha256":_sha(raw)}
	func tile(x: int, raise: int, paint: float, east: int = 0) -> Dictionary:
		var rows := []
		for y in 33:
			var row := []
			row.resize(33)
			row.fill(0)
			if y == 16:
				row[16] = raise
				row[17] = -raise
				row[32] = east
			rows.append(row)
		var cell := {"grid":[x,0],"height":{"rows":rows,"offset":100},
			"layers":[{"kind":"base","quadrant":0,"layerIndex":0,"texture":{"formId":"1"}},
				{"kind":"alpha","quadrant":1,"layerIndex":1,"texture":{"formId":"2"}}],
			"alpha":[{"layerIndex":1,"entries":[{"position":144,"opacity":paint}]}]}
		var pages := {"schema":"bgs-scene-terrain-pages/v1","pages":{
			"1":{"status":"resolved","page":"dirt"},"2":{"status":"resolved","page":"road"}}}
		return {"land":pin("land-%d" % x,{"cells":[cell]}),"terrain_pages":pin("pages",pages)}

func _initialize() -> void:
	var v := MemoryView.new()
	if not v.has_method("_stream_refresh_land"):
		printerr("No resident LAND refresh operation")
		v.free()
		quit(1)
		return
	v._world = Node3D.new()
	v._placeholder_pages({}, 4)
	v._images.dirt = v._images.exterior_neutral_ground
	v._images.road = v._images.exterior_neutral_ground
	v._stream_mount("0,0",v.tile(0,0,0.0))
	v._stream_mount("1,0",v.tile(1,0,0.0))
	var center: Node3D = v._stream_cell_roots["0,0"]
	var neighbor: Node3D = v._stream_cell_roots["1,0"]
	var mesh0 := center.get_node("NEAR_0,0_1").get_instance_id()
	var west := neighbor.get_node("NEAR_1,0_0").get_instance_id()
	var east := neighbor.get_node("NEAR_1,0_1").get_instance_id()
	var prop := Node3D.new()
	prop.position.z = 808.0
	prop.set_meta("land_contact", [2048.,2048.,800.,808.,false])
	center.add_child(prop)
	var companion := Node3D.new()
	companion.position.z = 650.0
	companion.set_meta("land_contact", [2048.,2048.,650.,650.,true])
	center.add_child(companion)
	v._stream_base_draws["0,0"] = {"refr-1":[prop],"refr-2":[companion]}
	var original := v._route_ground(2048.,-2048.)
	var ack: Dictionary = v.call("_stream_refresh_land", {"0,0":v.tile(0,5,1.0)})
	var edited := v._route_ground(2048.,-2048.)
	var ok: bool = original.height_bu == 800.0 and edited.height_bu == 840.0 and prop.position.z == 848.0 \
		and companion.position.z == 650.0 and ack.land.applied == ["0,0"] and ack.land.moved == 1 \
		and center.get_node("NEAR_0,0_1").get_instance_id() != mesh0 and ack.land.edges.is_empty() \
		and neighbor.get_node("NEAR_1,0_0").get_instance_id() == west
	var surface: Dictionary = v._terrain_cells["0,0"].surfaces[1]
	ok = ok and surface.layer_pages[0] == "road" and surface.weights[144][0] == 1.0
	ack = v.call("_stream_refresh_land", {"0,0":v.tile(0,5,0.0)})
	ok = ok and ack.land.regrounded == 0 and ack.land.edges.is_empty() \
		and v._terrain_cells["0,0"].surfaces[1].weights[144][0] == 0.0 and prop.position.z == 848.0
	ack = v.call("_stream_refresh_land", {"0,0":v.tile(0,5,0.0,1)})
	ok = ok and prop.position.z == 848.0 and ack.land.moved == 0 and ack.land.edges["1,0"] == [0,2] \
		and neighbor.get_node("NEAR_1,0_0").get_instance_id() != west \
		and neighbor.get_node("NEAR_1,0_1").get_instance_id() == east
	v.call("_stream_refresh_land", {"0,0":v.tile(0,-2,0.0)})
	ok = ok and prop.position.z == 808.0 and companion.position.z == 650.0
	prop.set_meta("land_contact", [2048.,2048.,800.,808.,true])
	v.call("_stream_refresh_land", {"0,0":v.tile(0,-1,1.0)})
	ok = ok and prop.position.z == 800.0
	# A real 400 BU hill exceeds the contact tolerance: eligible objects must
	# follow the deformation; originally buried or hanging parts stay put.
	var hanging := Node3D.new()
	hanging.position.z = 1200.0
	hanging.set_meta("land_contact", [2048.,2048.,1192.,1200.,true])
	center.add_child(hanging)
	v._stream_base_draws["0,0"]["refr-3"] = [hanging]
	for fo4 in [true,false]:
		prop.set_meta("land_contact", [2048.,2048.,800.,808.,fo4])
		ack = v.call("_stream_refresh_land", {"0,0":v.tile(0,50,0.0)})
		if prop.position.z != 1208.0 or companion.position.z != 650.0 or hanging.position.z != 1200.0:
			printerr("400 BU hill: contact, foundation, hanging = ", [prop.position.z,companion.position.z,hanging.position.z])
			ok = false
		v.call("_stream_refresh_land", {"0,0":v.tile(0,55,0.0)})
		ok = ok and prop.position.z == 1248.0
		v.call("_stream_refresh_land", {"0,0":v.tile(0,0,0.0)})
		ok = ok and prop.position.z == 808.0 and companion.position.z == 650.0
	v._world.free()
	v.free()
	if not ok:
		printerr("LAND replacement lost paint, changed an unrelated draw, or accumulated lift")
		quit(1)
		return
	print("PASS: resident LAND refresh changes only the selected meshes, edge quadrants and eligible contacts")
	quit(0)
