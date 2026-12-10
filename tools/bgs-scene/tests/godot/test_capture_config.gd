extends SceneTree
## Parent-run memory-only tests. No renderer, device probe, files, or native child.
const Capture = preload("res://scene_capture_config.gd")
const Admission = preload("res://scene_json_admission.gd")
const RESOLVE_KEYS = ["ok", "effective", "origins", "error"]
const PREFLIGHT_KEYS = ["ok", "planned_images", "pixels", "raw_bytes", "png_reserve_bytes",
	"receipt_reserve_bytes", "planned_output_bytes", "capture_estimated_bytes", "error"]
const EFFECTIVE_KEYS = ["device_kind", "width", "height", "msaa_samples", "eye", "look_at", "up",
	"span", "changed_eye", "max_pixels", "max_output_bytes", "max_estimated_bytes", "headroom_bytes",
	"receipt_reserve_bytes", "aa_compare", "render_scale", "use_hdr_2d", "fxaa", "taa"]
# Independent test mapping: a production mapping typo must not rewrite fixtures.
const FILE_FIELDS = {
	"device": {"kind": "device_kind"}, "resolution": {"width": "width", "height": "height"},
	"antialiasing": {"msaa_samples": "msaa_samples"},
	"camera": {"eye": "eye", "look_at": "look_at", "up": "up", "span": "span", "changed_eye": "changed_eye"},
	"limits": {"max_pixels": "max_pixels", "max_output_bytes": "max_output_bytes",
		"max_estimated_bytes": "max_estimated_bytes", "headroom_bytes": "headroom_bytes",
		"receipt_reserve_bytes": "receipt_reserve_bytes"},
}
var results: Array = []
var failures: Array = []


func check(condition: bool, name: String) -> void:
	results.append({"name": name, "ok": condition})
	if not condition:
		failures.append(name)
		push_error("CAPTURE TEST: " + name)


func exact_keys(value: Dictionary, expected: Array) -> bool:
	if value.size() != expected.size(): return false
	for key in expected:
		if not value.has(key): return false
	return true


func exact_float_vector(actual: Variant, expected: Variant) -> bool:
	# Compare the resolved representation, not mixed int/float Array equality.
	# Expected values are independently authored float literals, never coerced
	# through the resolver. Reject wrong component types before exact equality.
	if not actual is Array or not expected is Array: return false
	if actual.size() != 3 or expected.size() != 3: return false
	for i in range(3):
		if typeof(actual[i]) != TYPE_FLOAT or typeof(expected[i]) != TYPE_FLOAT: return false
		if not is_finite(actual[i]) or not is_finite(expected[i]): return false
		if actual[i] != expected[i]: return false
	return true


func rejected(result: Dictionary, name: String) -> void:
	check(exact_keys(result, RESOLVE_KEYS) and not result.ok and result.effective == {}
		and result.origins == {} and exact_keys(result.error, ["path", "code", "message"]), name)


func budget_rejected(result: Dictionary, code: String, name: String) -> void:
	var closed = exact_keys(result, PREFLIGHT_KEYS) and not result.ok
	closed = closed and exact_keys(result.error, ["path", "code", "message"])
	closed = closed and result.error.get("code") == code
	for key in PREFLIGHT_KEYS:
		if key not in ["ok", "error"]: closed = closed and result[key] == 0
	check(closed, name)


func hardware_default(value: Dictionary) -> bool:
	return value.get("device_kind") == "hardware" and value.get("width") == 2560 \
		and value.get("height") == 1440 and value.get("msaa_samples") == 4


func _initialize() -> void:
	_test_defaults()
	_test_exact_float_vector()
	_test_precedence()
	_test_invalid_layers()
	_test_camera()
	_test_admission_boundary()
	_test_preflight()
	print(JSON.stringify({"suite": "capture_config", "checks": results.size(),
		"results": results, "failures": failures, "ok": failures.is_empty()}))
	quit(0 if failures.is_empty() else 1)


func _test_defaults() -> void:
	var r = Capture.resolve({})
	check(exact_keys(r, RESOLVE_KEYS) and r.ok and r.error == {}, "resolve success closed envelope")
	check(exact_keys(r.effective, EFFECTIVE_KEYS) and exact_keys(r.origins, EFFECTIVE_KEYS), "complete effective and origin closed fields")
	check(hardware_default(r.effective), "default is native 1440p hardware MSAA4")
	# Focused pre-change counterfactual: the old consumer's CPU/640/360/no-AA
	# defaults must fail the SAME acceptance predicate. Parent executes this test.
	check(not hardware_default({"device_kind": "software-regression", "width": 640,
		"height": 360, "msaa_samples": 0}), "counterfactual old 640 default cannot satisfy hardware predicate")
	check(r.effective.eye == [5.0, -7.0, 4.0] and r.effective.look_at == [0.0, 0.0, 0.0]
		and r.effective.up == [0.0, 0.0, 1.0] and r.effective.span == 8.0
		and r.effective.changed_eye == [7.0, -5.0, 6.0], "existing camera defaults retained")
	check(r.effective.max_pixels == 16777216 and r.effective.max_output_bytes == 536870912
		and r.effective.max_estimated_bytes == 1073741824 and r.effective.headroom_bytes == 268435456
		and r.effective.receipt_reserve_bytes == 1048576, "all five independent capture defaults")
	check(r.effective.aa_compare == false and r.origins.aa_compare == "default", "comparison defaults off")
	for key in r.effective:
		check(r.origins[key] == ("fixed" if Capture.FIXED_QUALITY.has(key) else "default"), "default origin " + key)
	check(r.effective.render_scale == 1.0 and r.effective.use_hdr_2d == false
		and r.effective.fxaa == "disabled" and r.effective.taa == false, "fixed quality values")
	for layer in ["cli", "file", "profile"]:
		var sw = Capture.resolve({"device_kind": "software-regression"})
		if layer == "file": sw = Capture.resolve({}, {"schema": Capture.SCHEMA, "device": {"kind": "software-regression"}})
		if layer == "profile": sw = Capture.resolve({}, null, {"device_kind": "software-regression"})
		check(sw.ok and sw.effective.width == 640 and sw.effective.height == 360
			and sw.effective.msaa_samples == 0 and sw.origins.device_kind == layer
			and sw.origins.width == "default", "explicit software kind from " + layer)
	var hd = Capture.resolve({"width": 1920.0, "height": 1080, "msaa_samples": 0})
	check(hd.ok and hd.effective.width == 1920 and typeof(hd.effective.width) == TYPE_INT
		and hd.effective.height == 1080 and hd.effective.msaa_samples == 0, "explicit 1080p accepts integral JSON float")
	check(Capture.resolve({}, {"schema": Capture.SCHEMA, "camera": {}, "limits": {}}).ok, "empty optional groups")
	check(Capture.resolve({"width": 1, "height": 1}).ok, "no inherited minimum16 or 720p business ceiling")


func _test_exact_float_vector() -> void:
	var expected = [6.0, -8.0, 5.0]
	check(exact_float_vector([6.0, -8.0, 5.0], expected), "vector comparator accepts exact float components")
	check(not ([6, -8, 5] == expected), "counterfactual raw integer-array equality rejects normalized floats")
	for i in range(3):
		var changed = expected.duplicate()
		changed[i] += 0.25
		check(not exact_float_vector(changed, expected), "vector comparator rejects changed component " + str(i))
		changed = expected.duplicate()
		changed[i] += 1e-12
		check(not exact_float_vector(changed, expected), "vector comparator rejects tiny nonzero difference " + str(i))
		for value in [6, true, "6.0", null, NAN, INF, -INF]:
			var wrong_type = expected.duplicate()
			wrong_type[i] = value
			check(not exact_float_vector(wrong_type, expected), "vector comparator rejects component type/nonfinite " + str(i) + " " + str(value))
	for invalid in [null, true, "6,-8,5", [], [6.0, -8.0], [6.0, -8.0, 5.0, 1.0],
		[5.0, -8.0, 6.0], [8.0, -6.0, 7.0], [6, -8, 5], PackedFloat64Array([6.0, -8.0, 5.0])]:
		check(not exact_float_vector(invalid, expected), "vector comparator rejects shape/order/other vector " + str(invalid))
		check(not exact_float_vector(expected, invalid), "vector comparator rejects invalid expected fixture " + str(invalid))
	check(expected == [6.0, -8.0, 5.0], "vector comparator leaves fixture unchanged")


func _test_precedence() -> void:
	var profile = {"device_kind": "software-regression", "width": 800, "height": 450,
		"msaa_samples": 2, "eye": [6, -8, 5], "look_at": [1, 0, 0], "up": [0, 1, 1],
		"span": 9, "changed_eye": [8, -6, 7], "max_pixels": 8000000,
		"max_output_bytes": 400000000, "max_estimated_bytes": 800000000,
		"headroom_bytes": 100000000, "receipt_reserve_bytes": 2000000}
	var file_flat = profile.duplicate(true)
	file_flat.merge({"device_kind": "hardware", "width": 1600, "height": 900,
		"msaa_samples": 4, "span": 14, "eye": [9, -8, 5], "look_at": [2, 0, 0],
		"up": [0, 2, 1], "changed_eye": [10, -6, 7]}, true)
	var cli = file_flat.duplicate(true)
	cli.merge({"width": 1920, "height": 1080, "msaa_samples": 8, "span": 16,
		"eye": [12, -8, 5], "look_at": [3, 0, 0], "up": [0, 3, 1], "changed_eye": [13, -6, 7]}, true)
	# Integer inputs deliberately stay integers. These separate expected outputs
	# specify the float representation and distinguish every layer's vectors.
	var expected_vectors = {
		"profile": {"eye": [6.0, -8.0, 5.0], "look_at": [1.0, 0.0, 0.0],
			"up": [0.0, 1.0, 1.0], "changed_eye": [8.0, -6.0, 7.0]},
		"file": {"eye": [9.0, -8.0, 5.0], "look_at": [2.0, 0.0, 0.0],
			"up": [0.0, 2.0, 1.0], "changed_eye": [10.0, -6.0, 7.0]},
		"cli": {"eye": [12.0, -8.0, 5.0], "look_at": [3.0, 0.0, 0.0],
			"up": [0.0, 3.0, 1.0], "changed_eye": [13.0, -6.0, 7.0]},
	}
	var file = _file_from_flat(file_flat)
	for pair in [[{}, null, "profile", profile], [{}, file, "file", file_flat], [cli, file, "cli", cli]]:
		var r = Capture.resolve(pair[0], pair[1], profile)
		check(r.ok, "precedence valid " + pair[2])
		for key in profile:
			if expected_vectors[pair[2]].has(key):
				check(exact_float_vector(r.effective.get(key), expected_vectors[pair[2]][key]), "every mapped vector value/type " + pair[2] + "/" + key)
				check(typeof(r.origins.get(key)) == TYPE_STRING and r.origins.get(key) == pair[2], "every mapped vector origin " + pair[2] + "/" + key)
			else:
				check(r.effective.get(key) == pair[3][key] and r.origins.get(key) == pair[2], "every mapped field " + pair[2] + "/" + key)
	var mixed = Capture.resolve({"width": 1920}, {"schema": Capture.SCHEMA, "resolution": {"height": 1080}}, {"span": 14})
	check(mixed.ok and mixed.origins.width == "cli" and mixed.origins.height == "file"
		and mixed.origins.span == "profile" and mixed.origins.msaa_samples == "default", "mixed per-field origins")
	var switched = Capture.resolve({"device_kind": "hardware"}, null, {"device_kind": "software-regression", "width": 800})
	check(switched.ok and switched.effective.width == 800 and switched.effective.height == 1440
		and switched.effective.msaa_samples == 4, "winning kind chooses defaults without erasing explicit profile width")
	var original = profile.duplicate(true)
	var resolved = Capture.resolve({}, null, profile)
	resolved.effective.eye[0] = 99
	check(profile == original and Capture.resolve({}, null, profile).effective.eye[0] == 6, "no input alias or retained resolver state")


func _file_from_flat(flat: Dictionary) -> Dictionary:
	var file = {"schema": Capture.SCHEMA}
	for group in FILE_FIELDS:
		file[group] = {}
		for key in FILE_FIELDS[group]:
			var mapped = FILE_FIELDS[group][key]
			if flat.has(mapped): file[group][key] = flat[mapped]
	return file


func _test_invalid_layers() -> void:
	for key in ["width", "height", "max_pixels", "max_output_bytes", "max_estimated_bytes", "headroom_bytes", "receipt_reserve_bytes"]:
		for value in [null, true, false, "4", 0, -1, 1.5, NAN, INF, -INF, 9007199254740992]:
			var bad = {key: value}
			var good = {key: 1000000}
			rejected(Capture.resolve(bad), "invalid CLI " + key + " " + str(value))
			rejected(Capture.resolve(good, _file_from_flat(bad)), "overridden invalid file " + key + " " + str(value))
			rejected(Capture.resolve(good, _file_from_flat(good), bad), "overridden invalid profile " + key + " " + str(value))
	for value in [null, true, false, "4", 1, 3, 16, 4.5, NAN, INF]:
		for layer in ["cli", "file", "profile"]:
			var r = Capture.resolve({"msaa_samples": value})
			if layer == "file": r = Capture.resolve({"msaa_samples": 4}, _file_from_flat({"msaa_samples": value}))
			if layer == "profile": r = Capture.resolve({"msaa_samples": 4}, null, {"msaa_samples": value})
			rejected(r, "invalid samples " + layer + " " + str(value))
	for samples in [0, 2, 4, 8, 4.0]: check(Capture.resolve({"msaa_samples": samples}).ok, "supported samples " + str(samples))
	for value in [null, true, 2, "cpu", "Hardware", ""]:
		rejected(Capture.resolve({"device_kind": value}), "invalid kind " + str(value))
		rejected(Capture.resolve({"device_kind": "hardware"}, _file_from_flat({"device_kind": value})), "overridden invalid file kind " + str(value))
		rejected(Capture.resolve({"device_kind": "hardware"}, null, {"device_kind": value}), "overridden invalid kind " + str(value))
	for key in ["unknown", "--width", "max_capture_pixels", "target", "schema", "output_bytes", "fxaa", "taa", "render_scale", "use_hdr_2d"]:
		rejected(Capture.resolve({key: 1}), "unknown or fixed CLI key " + key)
		rejected(Capture.resolve({}, null, {key: 1}), "unknown or fixed profile key " + key)
	for file in [{}, {"schema": null}, {"schema": "other"}, [], true, "{}", 1,
		{"schema": Capture.SCHEMA, "width": 4}, {"schema": Capture.SCHEMA, "aa_compare": true}]:
		rejected(Capture.resolve({}, file), "invalid file root " + str(file))
	for group in FILE_FIELDS:
		for value in [null, [], true, 1, "{}", {"unknown": 1}]:
			rejected(Capture.resolve({}, {"schema": Capture.SCHEMA, group: value}), "invalid group " + group + " " + str(value))
	for value in [null, 0, 1, "true", "false", [], NAN]:
		rejected(Capture.resolve({"aa_compare": value}), "comparison requires actual CLI bool " + str(value))
	for samples in [0, 2, 8]:
		rejected(Capture.resolve({"aa_compare": true, "msaa_samples": samples}), "comparison rejects samples " + str(samples))
	rejected(Capture.resolve({}, null, {"aa_compare": false}), "comparison forbidden in profile even false")
	check(Capture.resolve({"aa_compare": true}).ok, "comparison allowed at MSAA4")


func _test_camera() -> void:
	for key in ["eye", "look_at", "up", "changed_eye"]:
		for value in [null, true, "0,0,1", [0, 1], [0, 1, 2, 3], [false, 1, 2], [0, NAN, 1], [0, INF, 1], [0, 1e39, 1]]:
			rejected(Capture.resolve({key: value}), "bad camera vector " + key + " " + str(value))
			rejected(Capture.resolve({key: [2, 3, 4]}, _file_from_flat({key: value})), "overridden bad camera " + key + " " + str(value))
			rejected(Capture.resolve({key: [2, 3, 4]}, null, {key: value}), "overridden bad profile camera " + key + " " + str(value))
	for value in [null, true, "8", 0, -1, NAN, INF, 1e39, 1e-50]:
		rejected(Capture.resolve({"span": value}), "bad or f32-underflow span " + str(value))
		rejected(Capture.resolve({"span": 8}, _file_from_flat({"span": value})), "overridden bad file span " + str(value))
		rejected(Capture.resolve({"span": 8}, null, {"span": value}), "overridden bad profile span " + str(value))
	for bad in [{"eye": [0, 0, 0]}, {"changed_eye": [0, 0, 0]}, {"up": [0, 0, 0]},
		{"up": [5, -7, 4]}, {"up": [7, -5, 6]}, {"changed_eye": [5, -7, 4]},
		{"changed_eye": [5.000000001, -7, 4]}, {"eye": [1e-50, 0, 0]}]:
		rejected(Capture.resolve(bad), "degenerate camera " + str(bad))
		rejected(Capture.resolve({"eye": [5, -7, 4], "changed_eye": [7, -5, 6], "up": [0, 0, 1]},
			_file_from_flat(bad)), "overridden degenerate file camera " + str(bad))
		rejected(Capture.resolve({"eye": [5, -7, 4], "changed_eye": [7, -5, 6], "up": [0, 0, 1]},
			null, bad), "overridden degenerate profile camera " + str(bad))
	var r = Capture.resolve({"eye": [0.1, -7, 4], "span": 0.1})
	check(r.ok and r.effective.span != 0.1 and r.effective.eye[0] == r.effective.span, "camera receipt uses actual f32-rounded values")
	rejected(Capture.resolve({"eye": [3e38, 0, 0], "look_at": [-3e38, 0, 0]}), "f32 eye-target subtraction overflow")
	check(Capture.resolve({"eye": [0.1, -7, 4], "up": [0, 0, 2], "changed_eye": [7, -5, 6], "span": 0.5}).ok,
		"fractional f32 camera and nonunit up allowed")


func _test_admission_boundary() -> void:
	# Dictionaries cannot retain duplicate keys. Test the real byte admission
	# boundary; do not pretend resolve() can recover discarded JSON syntax.
	for text in ['{"schema":"bgs-scene-capture-settings/v1","resolution":{"width":1,"width":2}}',
		'{"schema":"bgs-scene-capture-settings/v1","resolution":{"width":1,"\\u0077idth":2}}',
		'{"schema":"bgs-scene-capture-settings/v1","camera":{"span":NaN}}',
		'{"schema":"bgs-scene-capture-settings/v1","camera":{"span":1e309}}']:
		check(not Admission.new().admit(text.to_utf8_buffer(), 65536).ok, "strict admission rejects " + text)
	var parsed = Admission.new().admit('{"schema":"bgs-scene-capture-settings/v1","resolution":{"width":1920,"height":1080}}'.to_utf8_buffer(), 65536)
	check(parsed.ok and Capture.resolve({}, parsed.value).effective.width == 1920, "strict JSON to resolver memory integration")
	var explicit_null = Admission.new().admit("null".to_utf8_buffer(), 65536)
	check(explicit_null.ok and explicit_null.value == null, "admission accepts JSON null; B must reject it for an explicitly supplied file")


func _test_preflight() -> void:
	var e = Capture.resolve({}).effective
	var p = Capture.preflight(e)
	check(exact_keys(p, PREFLIGHT_KEYS) and p.ok and p.error == {}, "preflight success closed envelope")
	check(p.planned_images == 4 and p.pixels == 3686400 and p.raw_bytes == 58982400
		and p.png_reserve_bytes == 59268324 and p.receipt_reserve_bytes == 1048576
		and p.planned_output_bytes == 119299300 and p.capture_estimated_bytes == 622329856,
		"1440p independent hand-calculated four-image budget")
	var compare = e.duplicate(true); compare.aa_compare = true
	var nine = Capture.preflight(compare)
	check(nine.ok and nine.planned_images == 9 and nine.raw_bytes == 132710400
		and nine.png_reserve_bytes == 133353729 and nine.planned_output_bytes == 267112705
		and nine.capture_estimated_bytes == p.capture_estimated_bytes, "nine images include PNG raw and receipt but not nine simultaneous viewports")
	var sw = Capture.preflight(Capture.resolve({"device_kind": "software-regression"}).effective)
	check(sw.ok and sw.raw_bytes == 3686400 and sw.png_reserve_bytes == 3951124
		and sw.planned_output_bytes == 8686100 and sw.capture_estimated_bytes == 279494656, "software AA0 still allocates single sample")
	var hd = Capture.preflight(Capture.resolve({"width": 1920, "height": 1080, "msaa_samples": 0}).effective)
	check(hd.ok and hd.planned_output_bytes == 67680380 and hd.capture_estimated_bytes == 367968256, "1080p separate capture estimates")
	for pair in [["max_pixels", p.pixels], ["max_output_bytes", p.planned_output_bytes], ["max_estimated_bytes", p.capture_estimated_bytes]]:
		var exact = e.duplicate(true); exact[pair[0]] = pair[1]
		check(Capture.preflight(exact).ok, "equal budget accepted " + pair[0])
		exact[pair[0]] -= 1
		budget_rejected(Capture.preflight(exact), pair[0], "budget minus one " + pair[0])
	compare.max_output_bytes = p.planned_output_bytes
	budget_rejected(Capture.preflight(compare), "max_output_bytes", "four-image cap cannot admit nine images")
	compare.max_output_bytes = nine.planned_output_bytes
	check(Capture.preflight(compare).ok, "nine-image exact output cap accepted")
	compare.max_output_bytes -= 1
	budget_rejected(Capture.preflight(compare), "max_output_bytes", "nine-image cap minus one")
	var small = Capture.resolve({"width": 1, "height": 1, "msaa_samples": 0,
		"receipt_reserve_bytes": 1, "headroom_bytes": 1, "max_output_bytes": 262201, "max_estimated_bytes": 49}).effective
	check(Capture.preflight(small).ok, "1x1 ceil and fixed PNG overhead exact boundary")
	var block_exact = Capture.preflight(Capture.resolve({"width": 1365, "height": 3,
		"msaa_samples": 0, "headroom_bytes": 1, "receipt_reserve_bytes": 1}).effective)
	check(block_exact.ok and block_exact.png_reserve_bytes == 327696
		and block_exact.planned_output_bytes == 393217, "PNG ceil exact 16383-byte block does not add another block")
	var block_next = Capture.preflight(Capture.resolve({"width": 1366, "height": 3,
		"msaa_samples": 0, "headroom_bytes": 1, "receipt_reserve_bytes": 1}).effective)
	check(block_next.ok and block_next.png_reserve_bytes == 327764
		and block_next.planned_output_bytes == 393333, "PNG ceil next block adds overhead")
	small.receipt_reserve_bytes = 2
	budget_rejected(Capture.preflight(small), "max_output_bytes", "receipt reserve participates in output cap")
	small.receipt_reserve_bytes = 1; small.headroom_bytes = 2
	budget_rejected(Capture.preflight(small), "max_estimated_bytes", "headroom participates in estimate cap")
	for patch in [{"width": Capture.MAX_U, "height": 2}, {"width": Capture.MAX_U, "height": 1},
		{"width": 1000000000000000, "height": 1},
		{"width": 100000000000000, "height": 1},
		{"width": 500000000000000, "height": 1},
		{"width": 250199979298360, "height": 1, "aa_compare": true},
		{"width": 1, "height": 1, "receipt_reserve_bytes": Capture.MAX_U},
		{"width": 1, "height": 1, "headroom_bytes": Capture.MAX_U}]:
		var huge = e.duplicate(true)
		for key in ["max_pixels", "max_output_bytes", "max_estimated_bytes"]: huge[key] = Capture.MAX_U
		huge.merge(patch, true)
		budget_rejected(Capture.preflight(huge), "size_overflow", "checked arithmetic " + str(patch))
	for bad in [{}, {"width": true}, {"width": NAN}, {"unknown": 1}, {"render_scale": 0.5},
		{"fxaa": true}, {"aa_compare": "true"}, {"aa_compare": true, "msaa_samples": 0}]:
		var malformed = e.duplicate(true); malformed.merge(bad, true)
		if bad.is_empty(): malformed.erase("height")
		check(not Capture.preflight(malformed).ok, "preflight validates effective rather than trusting caller " + str(bad))
	check(not p.has("device_limit") and not p.has("package_estimated_bytes"), "pure preflight does not fabricate device or package evidence")
	var saved = e.duplicate(true)
	Capture.preflight(e)
	check(e == saved, "preflight does not mutate effective")
