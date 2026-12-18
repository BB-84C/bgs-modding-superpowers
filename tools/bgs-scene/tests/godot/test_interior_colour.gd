extends SceneTree
const Runtime = preload("res://scene_runtime.gd")

func _initialize() -> void:
	var good := true
	for game in ["skyrim-ng", "skyrim-se-classic", "fallout4", "starfield"]:
		var scene := {"game": game, "cell_lighting": {"cell": {"interior": true}}}
		var preview := {"starfield_resident_winding":game == "starfield"}
		var old := {"game":game}
		var enabled: bool = Runtime.room_colour_enabled(scene,preview,"NOT_THIS_GAME")
		good = enabled and not Runtime.room_colour_enabled(scene,preview,game) and good
		good = not Runtime.room_colour_enabled(old,{},"") and good
		good = not Runtime.room_colour_enabled(scene,preview,"all") and good
	var room := {"game":"fallout4", "cell_lighting":{"cell":{"interior":true}}}
	good = Runtime.room_normals_enabled(room, "starfield") and not Runtime.room_normals_enabled(room,"fallout4") and good
	room.game = "skyrim-se-classic"
	good = Runtime.room_normals_enabled(room, "") and not Runtime.room_normals_enabled(room,"all") and good
	room.game = "starfield"
	good = not Runtime.room_normals_enabled(room, "") and good
	var colour := {"srgb_tagged":true, "source_format":"BC7", "qualifier":{"value":"color"}}
	good = good and Runtime.colour_page_is_srgb("starfield",colour)
	colour.srgb_tagged=false
	good = not Runtime.colour_page_is_srgb("starfield",colour) and good
	good = Runtime.colour_page_is_srgb("fallout4",colour) and good
	colour.qualifier.value="normal"
	good = not Runtime.colour_page_is_srgb("fallout4",colour) and good
	print("Room colour paths: ", "PASS" if good else "FAIL")
	quit(0 if good else 1)
