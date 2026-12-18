extends SceneTree
const Runtime = preload("res://scene_runtime.gd")

func _initialize() -> void:
	var lighting := {"cell":{"interior":true}, "ambient":[0.18,0.13,0.10],
		"directional":{"color":[0.4,0.45,0.5],"fade":0.25},
		"fog":{"color":[0.12,0.19,0.24],"far":5000.0}}
	var first := Runtime.room_field(lighting)
	var ok: bool = first.source == "cellLighting.effective" and first.floor[0] > first.floor[2]
	ok = ok and first.ceiling[2] > first.floor[2] and first.wall[1] > first.floor[1]
	var other := lighting.duplicate(true)
	other.directional.fade = 0.0
	other.fog.far = 0.0
	var plain := Runtime.room_field(other)
	ok = ok and plain.ceiling == plain.floor and plain.wall == plain.floor
	other.cell.interior = false
	ok = ok and Runtime.room_field(other).is_empty() and Runtime.room_field({}).is_empty()
	var muted := lighting.duplicate(true)
	muted.ambient = [0.0,0.0,0.0]; muted.directional.fade = 0.0; muted.fog.far = 0.0
	ok = ok and Runtime.room_field(muted).ceiling == [0.0,0.0,0.0]
	var red := {"position":[1,2,3], "radius":2.0, "color":[1,0,0], "energy":0.5, "falloff":2.0}
	var blue := {"position":[5,2,3], "radius":2.0, "color":[0,0,1], "energy":0.5, "falloff":2.0}
	var lights := Runtime.return_sources([red,blue], false)
	# Coordinates in the source list are +Z up; centres are in Godot +Y up.
	var a := Runtime.local_return(Vector3(1,3,-2), lights)
	var b := Runtime.local_return(Vector3(5,3,-2), lights)
	ok = ok and a.x > 0 and a.z == 0 and b.z > 0 and b.x == 0
	ok = ok and Runtime.local_return(Vector3(3,3,-2), lights) == Vector4.ZERO
	ok = ok and Runtime.local_return(Vector3(2,3,-2), lights).w < a.w
	red.energy *= 2.0
	ok = ok and Runtime.local_return(Vector3(1,3,-2), Runtime.return_sources([red],false)).x > a.x
	var native := Runtime.return_sources([{"position":[10,0,5], "radius":15.0,"color":[0,1,0]}], true)
	ok = ok and Runtime.local_return(Vector3(10,5,0),native).y > 0.0
	ok = ok and Runtime.local_return(Vector3(10,5,0),[]).w == 0.0
	print(JSON.stringify({"suite":"room_reflections","ok":ok,"failures":[] if ok else ["local and template return"]}))
	quit(0 if ok else 1)
