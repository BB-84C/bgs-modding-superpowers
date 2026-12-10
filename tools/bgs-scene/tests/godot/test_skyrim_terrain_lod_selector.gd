extends SceneTree

const SELECTOR := "res://skyrim_terrain_lod_selector.gd"
const ENTER := 32768
const EXIT := 65536
var failures: Array[String] = []
var assertions := 0

func expect(name: String, truth: bool) -> void:
	assertions += 1
	if not truth:
		failures.append(name)

func fixture(path: String, pin: String) -> Dictionary:
	var raw := FileAccess.get_file_as_bytes(path)
	var context := HashingContext.new()
	context.start(HashingContext.HASH_SHA256)
	context.update(raw)
	if context.finish().hex_encode() != pin:
		return {}
	var doc: Variant = JSON.parse_string(raw.get_string_from_utf8())
	return doc if doc is Dictionary else {}

func _initialize() -> void:
	var no_device := RenderingServer.get_rendering_device() == null
	if not ResourceLoader.exists(SELECTOR):
		printerr("missing product selector: " + SELECTOR)
		quit(1)
		return
	var s: Variant = load(SELECTOR)
	if not s is GDScript or not s.can_instantiate():
		printerr("invalid product selector API")
		quit(1)
		return
	expect("real headless rendering device absent", no_device)
	var p := [-32, 32, 32]
	var children := [[-16, 48, 16], [-32, 48, 16], [-16, 32, 16], [-32, 32, 16]]
	var sorted := [[-32, 32, 16], [-32, 48, 16], [-16, 32, 16], [-16, 48, 16]]
	var c := [0, 131072]
	var near: Dictionary = s.select_tiles(p, children, c, ENTER, EXIT, "coarse")
	expect("closed rectangle upper X boundary is zero and complete enters", near.ok and near.distance == 0.0 and near.state == "fine" and near.selected == sorted)
	expect("selected coordinates are canonical ints", near.selected.size() == 4 and typeof(near.selected[0][0]) == TYPE_INT)
	var thresholds := [
		[ENTER - 1, "coarse", "fine"], [ENTER, "coarse", "fine"],
		[ENTER + 1, "coarse", "coarse"], [ENTER + 1, "fine", "fine"],
		[EXIT - 1, "fine", "fine"], [EXIT, "fine", "coarse"],
		[EXIT + 1, "coarse", "coarse"],
	]
	for row in thresholds:
		var a: Dictionary = s.select_tiles(p, children, [row[0], c[1]], ENTER, EXIT, row[1])
		expect("threshold " + str(row), a.ok and a.distance == row[0] and a.state == row[2])
		expect("fixed point repeat " + str(row), a == s.select_tiles(p, children, [row[0], c[1]], ENTER, EXIT, a.state))
	var diag: Dictionary = s.select_tiles(p, children, [30000, 262144 + 40000], ENTER, EXIT, "coarse")
	expect("actual corner distance, not Manhattan or center distance", diag.ok and diag.distance == 50000.0 and diag.state == "coarse")
	var band := [50000, c[1]]
	var state := "coarse"
	var route := [[EXIT+100,c[1]],band,[ENTER,c[1]],band,[EXIT,c[1]],band,[0,c[1]]]
	var states: Array[String] = []
	for xy in route:
		var r: Dictionary = s.select_tiles(p, children, xy, ENTER, EXIT, state)
		state = r.state
		states.append(state)
	expect("round trip same middle point preserves direction history", states == ["coarse","coarse","fine","fine","coarse","coarse","fine"])
	var missing: Dictionary = s.select_tiles(p, [children[0],children[1]], c, ENTER, EXIT, "fine")
	expect("missing children forces entire valid parent, with sorted missing reason", missing.ok and missing.reason == "incomplete_children" and missing.state == "coarse" and missing.selected == [p] and missing.missing_children == [sorted[0],sorted[2]])
	expect("zero children leaves all four missing", s.select_tiles(p, [], c, ENTER, EXIT, "coarse").missing_children == sorted)
	var refused := [
		[children + [children[0]],c,ENTER,EXIT,"fine","duplicate_child"],
		[children + [[500,500,16]],c,ENTER,EXIT,"fine","unexpected_child"],
		[[[-32,32,8]],c,ENTER,EXIT,"fine","unexpected_child"],
		[[[-32.5,32,16]],c,ENTER,EXIT,"fine","invalid_child"],
		[[null],c,ENTER,EXIT,"fine","invalid_child"],
		[null,c,ENTER,EXIT,"fine","invalid_children"],
		[children,[NAN,0],ENTER,EXIT,"fine","invalid_camera"],
		[children,[5,INF],ENTER,EXIT,"fine","invalid_camera"],
		[children,c,ENTER,ENTER,"fine","invalid_thresholds"],
		[children,c,-1,EXIT,"fine","invalid_thresholds"],
		[children,c,ENTER,INF,"fine","invalid_thresholds"],
		[children,c,ENTER,EXIT,"parent","invalid_previous_state"],
	]
	for row in refused:
		var r: Dictionary = s.select_tiles(p, row[0], row[1], row[2], row[3],row[4])
		expect("fail closed: " + row[5], not r.ok and r.error.code == row[5] and r.state == "coarse" and r.selected == [p])
	for invalid in [null,[1,2,1],[1,2,12],[1e18,2,32],[1.2,2,32],[true,2,32],[-2,8,1025]]:
		var r: Dictionary = s.select_tiles(invalid,children,c,ENTER,EXIT,"fine")
		expect("invalid parent has no trusted geometry", not r.ok and r.selected.is_empty() and r.error.code == "invalid_parent")
	var input_before := var_to_str([p, children, c])
	var output: Dictionary = s.select_tiles(p, children, c, ENTER, EXIT, "coarse")
	output.selected[0][0] = 113
	expect("caller input does not alias result", var_to_str([p,children,c]) == input_before)
	expect("selection does not depend on ready input order", near == s.select_tiles(p, sorted, c, ENTER, EXIT, "coarse"))
	var shifted := [-101,-113,8]
	var shifted_kids := [[-101,-113,4],[-101,-109,4],[-97,-113,4],[-97,-109,4]]
	var other: Dictionary = s.select_tiles(shifted,shifted_kids,[-101*4096,-113*4096],0,1,"coarse")
	expect("generic negative phase relative to caller declared SW, no named slots", other.ok and other.state == "fine" and other.selected == shifted_kids)
	var args := OS.get_cmdline_user_args()
	expect("two sealed fixtures supplied", args.size() == 2)
	var manifest_count := 0
	if args.size() == 2:
		var parents := fixture(args[0], "ebd3bb7b2dde2d80d9723918ab57ebcba72199cc3c7df1621af0646a584ab905")
		var fine := fixture(args[1], "3e042ff58acdee16d90b4b015e169c332cf5ecc53c9c5619f46c326459fb5eac")
		expect("actual archive manifests pinned and typed", parents.get("admitted_count") == 36 and fine.get("admitted_count") == 32)
		for owner in fine.get("parent_origins", []):
			var parent_row: Dictionary = {}
			for row in parents.get("tiles", []):
				if row.x == owner[0] and row.y == owner[1] and row.status == "admitted":
					parent_row = row
			var group: Array = []
			for row in fine.get("tiles", []):
				if row.parent_xy == owner and row.status == "admitted" and row.placement_evidence.qualified:
					group.push_front([row.x,row.y,row.lod])
			if parent_row.is_empty() or group.size() != 4:
				expect("complete actual child group", false)
				continue
			var tile := [int(parent_row.x),int(parent_row.y),int(parent_row.lod)]
			var xy := [owner[0]*4096,owner[1]*4096]
			var all_kids: Dictionary = s.select_tiles(tile,group,xy,ENTER,EXIT,"coarse")
			expect("real parent " + str(owner), all_kids.ok and all_kids.state == "fine" and all_kids.selected.size() == 4)
			group.pop_back()
			var one_missing: Dictionary = s.select_tiles(tile,group,xy,ENTER,EXIT,"fine")
			expect("real parent missing-child fallback " + str(owner), one_missing.ok and one_missing.state == "coarse" and one_missing.selected == [tile] and one_missing.missing_children.size() == 1)
			manifest_count += 1
	expect("all eight real groups exercised", manifest_count == 8)
	print(JSON.stringify({"ok":failures.is_empty(),"assertions":assertions,"failures":failures,"no_device":no_device,"real_parent_groups":manifest_count,"route_states":states}))
	quit(0 if failures.is_empty() else 1)
