extends SceneTree
## Parent-run, memory-only protocol tests. No files, renderer or child processes.
const SceneControl = preload("res://scene_control.gd")
const Validation = preload("res://scene_package_validation.gd")
# Only the pure response formatting/sizing methods are used; never SessionIO.new().
const SessionIO = preload("res://scene_session_io.gd")
const PREPARE_KEYS = ["ok", "error", "action", "sequence", "request_id",
	"request_sha256", "before_state_revision", "candidate_state", "compact", "fast", "poses", "records"]
const COMMIT_KEYS = ["ok", "status", "error", "sequence", "request_id",
	"request_sha256", "state_revision", "next_sequence"]
# Frozen standard SHA-256 known-answer value, independent of Validation.sha.
# Retire only if the protocol's hash algorithm changes, not to match a result.
const SHA256_EMPTY = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
var results: Array = []
var failures: Array = []


func expect(actual: Variant, expected: Variant, name: String) -> void:
	var passed = typeof(actual) == typeof(expected) and actual == expected
	results.append({"name": name, "ok": passed, "expected": expected, "actual": actual})
	if not passed:
		failures.append(name)
		push_error("CONTROL TEST: " + name + " expected=" + str(expected) + " actual=" + str(actual))


func shape(value: Dictionary, keys: Array) -> bool:
	if value.size() != keys.size(): return false
	for key in keys:
		if not value.has(key): return false
	return true


func matrix(tx: float = 0.0, sx: float = 1.0) -> Array:
	return [sx, 0.0, 0.0, tx, 0.0, 1.0, 0.0, 0.0,
		0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


func camera() -> Dictionary:
	return {"eye": [5.0, -7.0, 4.0], "look_at": [0.0, 0.0, 0.0],
		"up": [0.0, 0.0, 1.0], "span": 8.0}


func identity() -> Dictionary:
	return {"dataset_id": "memory-package", "revision": 3, "entry_sha256": "a".repeat(64)}


func initial() -> Dictionary:
	return {"camera": camera(), "placements": {"target": matrix(3.0), "anchor": matrix(-2.0)}}


func draws() -> Array:
	return [{"draw_id": "d0", "instance_id": "target", "surface_id": "s0", "source_world": matrix(4.0, 2.0)},
		{"draw_id": "d1", "instance_id": "anchor", "surface_id": "s0", "source_world": matrix(4.0, 2.0)},
		{"draw_id": "d2", "instance_id": "target", "surface_id": "s1", "source_world": matrix(1.0)}]


func model(limits: Dictionary = {}) -> RefCounted:
	var c = SceneControl.new()
	expect(c.configure("session", identity(), initial(), draws(), limits).ok, true, "fixture configure")
	return c


func request(op: String = "state.get", sequence: int = 1, id: String = "r1", payload: Dictionary = {}) -> Dictionary:
	return {"schema": "bgs-scene-godot-control/v1", "session_id": "session", "scene": identity(),
		"sequence": sequence, "request_id": id, "op": op, "payload": payload}


func prepare(c: RefCounted, value: Dictionary, ordinal: int = 1) -> Dictionary:
	return c.prepare(JSON.stringify(value).to_utf8_buffer(), ordinal)


func outcome(status: String, error: Dictionary = {}) -> Dictionary:
	return {"status": status, "error": error}


func rejected_bytes(raw: PackedByteArray, code: String, name: String) -> void:
	var c = model()
	var before = c.snapshot()
	var p = c.prepare(raw, 1)
	expect(shape(p, PREPARE_KEYS), true, name + " prepare envelope")
	expect(p.ok, false, name + " rejected")
	expect(p.error.get("code"), code, name + " error")
	expect(p.sequence, 1, name + " authoritative ordinal")
	expect(p.candidate_state, initial(), name + " complete unchanged candidate")
	expect(c.snapshot(), before, name + " prepare is pure")
	var r = c.commit(p, outcome("rejected", p.error))
	expect(shape(r, COMMIT_KEYS), true, name + " commit envelope")
	expect(r.status, "rejected", name + " consumed rejection")
	expect(r.next_sequence, 2, name + " consumes exactly one")
	expect(r.state_revision, 0, name + " no revision change")
	var next = prepare(c, request("state.get", 2, "next"), 2)
	expect(next.ok, true, name + " next request remains valid")


func rejected_request(value: Dictionary, code: String, name: String) -> void:
	rejected_bytes(JSON.stringify(value).to_utf8_buffer(), code, name)


func _initialize() -> void:
	_test_sha_vectors()
	_test_configure()
	_test_json_and_envelope()
	_test_payloads()
	_test_capture_poses()
	_test_progression()
	_test_commit_guards()
	_test_io_admission_digest()
	_test_bounded_rejection_diagnostics()
	_test_copies()
	_test_limits()
	print(JSON.stringify({"suite": "scene_control", "checks": results.size(),
		"results": results, "failures": failures, "ok": failures.is_empty()}))
	quit(0 if failures.is_empty() else 1)


func _test_capture_poses() -> void:
	var c = model()
	var a := {"eye":[5,-7,4], "look_at":[0,0,0], "fov":65}
	var b := {"eye":[-5,-7,4], "look_at":[0,0,0]}
	var payload := {"expected_state_revision":0,"compact":true,"fast":true,"poses":[a,b]}
	var p = prepare(c,request("capture",1,"pose-batch",payload))
	expect(p.ok,true,"two ordered capture poses admitted")
	if p.ok:
		expect(p.poses.size(),2,"pose count")
		expect(p.poses[0].camera.eye,[5.0,-7.0,4.0],"first eye preserved")
		expect(p.poses[0].fov,65.0,"FOV preserved")
		expect(p.poses[1].camera.up,[0.0,0.0,1.0],"up carried from session")
		expect(c.commit(p,outcome("completed")).state_revision,0,"shots do not advance state revision")
		expect(c.snapshot().camera,camera(),"batch leaves adopted camera unchanged")
	for bad in [[],[a,a,a,a,a,a,a,a,a],[a,{"eye":[0,0,0],"look_at":[0,0,0]}],[a,{"eye":b.eye,"look_at":b.look_at,"fov":180}]]:
		payload.poses=bad
		var fail = prepare(model(),request("capture",1,"bad",payload))
		expect(fail.ok,false,"invalid whole batch refused")


func _test_sha_vectors() -> void:
	# Standard known-answer vectors; the 56-byte case exercises SHA-256 padding
	# across a block boundary. Expected values never come from the tested API.
	var v = Validation.new()
	for vector in [["", SHA256_EMPTY],
		["abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"],
		["abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"]]:
		var raw = vector[0].to_utf8_buffer()
		var before = raw.duplicate()
		expect(v.sha(raw), vector[1], "standard SHA-256 known answer for " + str(raw.size()) + " bytes")
		expect(raw, before, "hash input bytes unchanged for " + str(raw.size()) + " bytes")
	expect(v.sha(PackedByteArray()), SHA256_EMPTY, "empty hash remains standard after nonempty hashes")


func _test_configure() -> void:
	var c = model()
	var s = c.snapshot()
	expect(shape(s, ["configured", "session_id", "scene", "state_revision", "next_sequence", "camera",
		"placements", "draw_worlds", "closed", "limits", "limit_origins", "consumed_requests",
		"last_request", "request_limit_reached"]), true, "snapshot stable closed fields")
	expect(s.configured, true, "configured state")
	expect(s.state_revision, 0, "initial revision")
	expect(s.next_sequence, 1, "initial sequence")
	expect(s.closed, false, "initial open")
	expect(s.camera, camera(), "full initial camera")
	expect(s.placements, initial().placements, "all initial placements")
	# Independent, hand-authored expected product: T(3) * [S(2), T(4)]
	# has translation 7. Reverse order gives 10; root-twice gives 15.
	expect(s.draw_worlds.d0, matrix(7.0, 2.0), "noncommuting placement times root exactly once")
	expect(s.draw_worlds.d1, matrix(2.0, 2.0), "shared surface has independent anchor placement")
	expect(s.draw_worlds.d2, matrix(4.0), "second surface world")
	expect(s.draw_worlds.d0 == matrix(10.0, 2.0), false, "counterfactual reversed product differs")
	expect(s.draw_worlds.d0 == matrix(15.0, 4.0), false, "counterfactual root twice differs")
	var before = c.snapshot()
	expect(c.configure("different", identity(), initial(), draws(), {}).ok, false, "cannot reconfigure identity")
	expect(c.snapshot(), before, "reconfigure failure does not reset session")
	var bad_states: Array = []
	var b = initial(); b.extra = 1; bad_states.append(b)
	b = initial(); b.erase("camera"); bad_states.append(b)
	b = initial(); b.placements = {}; bad_states.append(b)
	b = initial(); b.placements.erase("anchor"); bad_states.append(b)
	b = initial(); b.placements.orphan = matrix(); bad_states.append(b)
	b = initial(); b.placements.target[0] = -1.0; bad_states.append(b)
	b = initial(); b.camera.span = NAN; bad_states.append(b)
	for i in range(bad_states.size()):
		var invalid = SceneControl.new()
		var virgin = invalid.snapshot()
		expect(invalid.configure("session", identity(), bad_states[i], draws(), {}).ok, false, "invalid initial state " + str(i))
		expect(invalid.snapshot(), virgin, "failed configure is atomic " + str(i))
		expect(invalid.configure("session", identity(), initial(), draws(), {}).ok, true, "failed configure does not poison next attempt " + str(i))
	var bad_graphs: Array = [[], {}]
	var g = draws(); g.append(g[0].duplicate(true)); bad_graphs.append(g)
	g = draws(); g[0].instance_id = "missing"; bad_graphs.append(g)
	g = draws(); g[0].extra = true; bad_graphs.append(g)
	g = draws(); g[1].source_world = matrix(9.0); bad_graphs.append(g)
	g = draws(); g[0].source_world[15] = 0.0; bad_graphs.append(g)
	g = draws(); g.append({"draw_id": "other", "instance_id": "target", "surface_id": "s0", "source_world": matrix(4.0, 2.0)}); bad_graphs.append(g)
	for i in range(bad_graphs.size()):
		expect(SceneControl.new().configure("session", identity(), initial(), bad_graphs[i], {}).ok, false, "inconsistent graph " + str(i))
	for field in ["dataset_id", "revision", "entry_sha256"]:
		var pin = identity(); pin.erase(field)
		expect(SceneControl.new().configure("session", pin, initial(), draws(), {}).ok, false, "identity requires " + field)
	for pin in [{"dataset_id": "x", "revision": true, "entry_sha256": "a".repeat(64)},
		{"dataset_id": "x", "revision": 0, "entry_sha256": "a".repeat(64)},
		{"dataset_id": "x", "revision": 1, "entry_sha256": "A".repeat(64)}]:
		expect(SceneControl.new().configure("session", pin, initial(), draws(), {}).ok, false, "invalid identity domain " + str(pin))
	# Each matrix is valid alone, but float32 multiplication overflows.
	g = draws(); g[0].source_world = matrix(0.0, 2.0); g[1].source_world = matrix(0.0, 2.0)
	b = initial(); b.placements.target = matrix(0.0, 3e38)
	expect(Validation.new().matrix(b.placements.target, "$test"), true, "overflow fixture placement standalone valid")
	expect(Validation.new().matrix(g[0].source_world, "$test"), true, "overflow fixture root standalone valid")
	expect(SceneControl.new().configure("session", identity(), b, g, {}).ok, false, "configure checks product not just operands")
	# A larger legal initial root isolates overflow to an update.
	g = draws(); g[0].source_world = matrix(0.0, 2.0); g[1].source_world = matrix(0.0, 2.0)
	var huge = SceneControl.new()
	expect(huge.configure("session", identity(), initial(), g, {}).ok, true, "overflow-update fixture configure")
	var p = prepare(huge, request("state.apply", 1, "overflow", {"expected_state_revision": 0, "placements": {"target": matrix(0.0, 3e38)}}))
	expect(p.ok, false, "update checks all effective world products")
	expect(p.candidate_state, initial(), "overflow update exposes unchanged candidate")


func _test_json_and_envelope() -> void:
	for pair in [["{", "json_string"], ["null", "record_keys"], ["[]", "record_keys"],
		['{"op":"state.get","op":"capture"}', "json_duplicate_key"],
		['{"op":1,"\\u006fp":2}', "json_duplicate_key"],
		['{"n":NaN}', "json_value"], ['{"n":1e309}', "json_number_overflow"],
		['{"a":1,}', "json_string"], ['{} trailing', "json_trailing"],
		['{"a":01}', "json_number"], ['{"a":"\\ud800"}', "json_surrogate"]]:
		rejected_bytes(pair[0].to_utf8_buffer(), pair[1], "strict " + pair[0])
	rejected_bytes(PackedByteArray([255]), "utf8", "illegal UTF8")
	for field in ["schema", "session_id", "sequence", "request_id", "scene", "op", "payload"]:
		var r = request(); r.erase(field)
		rejected_request(r, "record_keys", "missing envelope " + field)
	var r = request(); r.extra = 1; rejected_request(r, "record_keys", "unknown envelope key")
	r = request(); r.schema = "other"; rejected_request(r, "schema", "wrong schema")
	r = request(); r.session_id = "old"; rejected_request(r, "session_identity", "old session")
	for field in ["dataset_id", "revision", "entry_sha256"]:
		r = request(); r.scene[field] = 4 if field == "revision" else "b".repeat(64)
		rejected_request(r, "scene_identity", "old scene " + field)
	r = request(); r.scene.extra = true; rejected_request(r, "record_keys", "unknown scene key")
	for value in [true, 0, -1, 1.5, 9007199254740992, "1"]:
		r = request(); r.sequence = value
		rejected_request(r, "sequence", "invalid sequence " + str(value))
	r = request(); r.sequence = 8; rejected_request(r, "sequence", "payload sequence is not authoritative")
	for value in [null, "", 1, true, "z".repeat(257), "é".repeat(129)]:
		r = request(); r.request_id = value
		rejected_request(r, "request_id", "invalid request ID " + str(value))
	var c = model()
	r = request(); r.request_id = "é".repeat(128)
	expect(prepare(c, r).ok, true, "256 UTF8 bytes request ID accepted")
	r.request_id = "\npath/../not-a-file"
	expect(prepare(c, r).ok, true, "request IDs are opaque strings not path or package IDs")
	r = request(); r.op = "cancel"; rejected_request(r, "operation", "cancel unsupported")
	r = request(); r.op = true; rejected_request(r, "operation", "operation requires string")
	r = request(); r.payload = null; rejected_request(r, "record_keys", "payload must be object")
	var raw = JSON.stringify(request()).to_utf8_buffer()
	var p = c.prepare(raw, 1)
	expect(p.request_sha256, Validation.new().sha(raw), "digest is exact admitted raw bytes")
	expect(c.prepare(raw, 2).ok, false, "future file ordinal not current")
	expect(c.snapshot().next_sequence, 1, "future ordinal does not advance")


func _test_payloads() -> void:
	for op in ["state.get", "session.close"]:
		rejected_request(request(op, 1, "r", {"unknown": 1}), "record_keys", op + " payload must be empty")
	for op in ["state.apply", "capture"]:
		rejected_request(request(op), "record_keys", op + " requires revision")
		for value in [true, -1, 0.5, "0", null]:
			var payload = {"expected_state_revision": value}
			if op == "state.apply": payload.camera = camera()
			rejected_request(request(op, 1, "r", payload), "state_revision", op + " invalid revision " + str(value))
		var stale = {"expected_state_revision": 1}
		if op == "state.apply": stale.camera = camera()
		rejected_request(request(op, 1, "r", stale), "state_revision", op + " stale revision")
	rejected_request(request("capture", 1, "r", {"expected_state_revision": 0, "camera": camera()}), "record_keys", "capture cannot change camera")
	rejected_request(request("state.apply", 1, "r", {"expected_state_revision": 0}), "record_keys", "apply needs camera or placements")
	rejected_request(request("state.apply", 1, "r", {"expected_state_revision": 0, "delta": matrix()}), "record_keys", "no delta operation")
	for placements in [{}, {"unknown": matrix()}, {"target": []}, {"target": matrix(0.0, -1.0)}, {"target": matrix(0.0, 0.0)}, {"target": null}]:
		var p = prepare(model(), request("state.apply", 1, "r", {"expected_state_revision": 0, "placements": placements}))
		expect(p.ok, false, "invalid placement " + str(placements))
		expect(p.candidate_state, initial(), "invalid placement atomic " + str(placements))
	var multi = prepare(model(), request("state.apply", 1, "multi-invalid", {"expected_state_revision": 0,
		"camera": camera(), "placements": {"target": matrix(99.0), "anchor": matrix(0.0, -1.0)}}))
	expect(multi.ok, false, "one bad instance rejects whole request")
	expect(multi.candidate_state, initial(), "multi-instance partial application impossible")
	var invalid_matrix = matrix(); invalid_matrix[3] = NAN
	var nan_state = initial(); nan_state.placements.target = invalid_matrix
	expect(SceneControl.new().configure("session", identity(), nan_state, draws(), {}).ok, false, "in-memory NaN matrix rejected before products")
	var malformed = camera(); malformed.extra = 1
	var missing = camera(); missing.erase("up")
	var cameras: Array = [malformed, missing, null, [], {"eye": [0, 0, 0], "look_at": [0, 0, 0], "up": [0, 0, 1], "span": 1}]
	for patch in [{"up": [0, 0, 0]}, {"up": [5, -7, 4]}, {"eye": [5, 7]},
		{"span": 0}, {"span": 1e-50}, {"span": true}, {"eye": [3e38, 0, 0], "look_at": [-3e38, 0, 0]},
		{"eye": [0, 0, 1e-50]}, {"eye": [0, 0, 1e39]}]:
		var bad = camera(); bad.merge(patch, true); cameras.append(bad)
	for i in range(cameras.size()):
		var c = model()
		var p = prepare(c, request("state.apply", 1, "bad", {"expected_state_revision": 0, "camera": cameras[i], "placements": {"target": matrix(99.0)}}))
		expect(p.ok, false, "invalid camera " + str(i))
		expect(p.candidate_state, initial(), "invalid camera also discards valid placement " + str(i))
		c.commit(p, outcome("rejected", p.error))
		expect(prepare(c, request("state.apply", 2, "good", {"expected_state_revision": 0, "camera": camera()}), 2).ok, true, "fresh validation after camera error " + str(i))
	var rounded_model = model()
	var cam = camera(); cam.eye[0] = 0.1; cam.span = 0.1
	var p = prepare(rounded_model, request("state.apply", 1, "rounded", {"expected_state_revision": 0, "camera": cam}))
	expect(p.ok, true, "fractional camera valid")
	expect(p.candidate_state.camera.eye[0], 0.10000000149011612, "camera f32 eye value")
	expect(p.candidate_state.camera.span, 0.10000000149011612, "camera f32 span value")
	expect(p.candidate_state.placements, initial().placements, "camera only merges all placements")
	var both = model()
	var before_both = both.snapshot()
	p = prepare(both, request("state.apply", 1, "both", {"expected_state_revision": 0,
		"camera": cam, "placements": {"target": matrix(0.1), "anchor": matrix(11.0)}}))
	expect(p.ok, true, "camera and multiple placements admitted together")
	expect(p.candidate_state.placements.target[3], 0.10000000149011612, "placement translation normalized f32")
	expect(both.snapshot(), before_both, "combined preparation is pure")
	both.commit(p, outcome("applied"))
	expect(both.snapshot().state_revision, 1, "combined application increments once not per field")
	expect(both.snapshot().camera.span, 0.10000000149011612, "combined camera adopted")
	expect(both.snapshot().placements.anchor, matrix(11.0), "combined anchor adopted")


func _test_progression() -> void:
	var c = model()
	var records := [{"id":"refr-05000800","action":"deleted","original":""}]
	var overlay := prepare(c,request("state.apply",1,"records",{"compact":true,"expected_state_revision":0,"records":records}))
	expect(overlay.ok,true,"a record batch uses the same optimistic revision")
	expect(overlay.records,records,"worker receives the exact edit order")
	expect(overlay.candidate_state,initial(),"edits never rewrite the immutable input projection")
	for bad in [{"records": []},{"records":records,"camera":camera()},{"records":records,"placements":{"anchor":matrix()}}]:
		bad.merge({"compact":true,"expected_state_revision":0})
		expect(prepare(c,request("state.apply",1,"mixed",bad)).ok,false,"no mixed or empty record batches")
	var rejected = prepare(c, request("state.apply", 1, "invalid-first", {"expected_state_revision": 4, "camera": camera()}))
	c.commit(rejected, outcome("rejected", rejected.error))
	var p = prepare(c, request("state.apply", 2, "move", {"expected_state_revision": 0, "placements": {"target": matrix(9.0)}}), 2)
	expect(p.ok, true, "valid apply after rejection")
	expect(p.candidate_state.camera, camera(), "apply omission retains full camera")
	expect(p.candidate_state.placements.anchor, matrix(-2.0), "apply omission retains anchor")
	expect(c.snapshot().placements.target, matrix(3.0), "prepare is not runtime success")
	var applied = c.commit(p, outcome("applied"))
	expect(applied.ok, true, "runtime confirms apply")
	expect(applied.state_revision, 1, "successful apply increments once")
	expect(applied.next_sequence, 3, "rejected plus applied sequence")
	expect(c.snapshot().draw_worlds.d0, matrix(13.0, 2.0), "absolute update root once")
	var same = prepare(c, request("state.apply", 3, "same", {"expected_state_revision": 1, "placements": {"target": matrix(9.0)}}), 3)
	expect(same.ok, true, "same-state absolute apply valid")
	expect(c.commit(same, outcome("applied")).state_revision, 2, "same-state apply still increments revision")
	var get_prepared = prepare(c, request("state.get", 4, "get"), 4)
	expect(get_prepared.candidate_state.placements.target, matrix(9.0), "get observes adopted not expected state")
	expect(c.commit(get_prepared, outcome("completed")).state_revision, 2, "get completion does not revise")
	var bad_compact = prepare(c, request("capture", 5, "bad-compact", {"expected_state_revision": 2, "compact": "yes"}), 5)
	expect(bad_compact.ok, false, "capture rejects non-boolean receipt preference")
	var cap = prepare(c, request("capture", 5, "capture", {"expected_state_revision": 2, "compact": true}), 5)
	expect(cap.ok, true, "capture current revision accepted")
	expect(cap.compact, true, "compact preference is carried through admission")
	expect(c.commit(cap, outcome("completed")).state_revision, 2, "capture completion does not revise")
	var close = prepare(c, request("session.close", 6, "close"), 6)
	expect(c.snapshot().closed, false, "close prepare is pure")
	expect(c.commit(close, outcome("completed")).next_sequence, 7, "close consumes request")
	expect(c.snapshot().closed, true, "only completed close closes model")
	var closed_state = c.snapshot()
	expect(prepare(c, request("state.get", 7, "late"), 7).error.code, "closed", "closed prepare rejected")
	expect(c.commit(close, outcome("completed")).status, "error", "closed double commit rejected")
	expect(c.snapshot(), closed_state, "closed remains unchanged")


func _test_commit_guards() -> void:
	var c = model()
	var p = prepare(c, request("state.apply", 1, "budget-denied", {"expected_state_revision": 0, "placements": {"target": matrix(9.0)}}))
	var denied = c.commit(p, outcome("rejected", {"code": "session_output_budget", "path": "$io", "message": "Insufficient reserved bytes"}))
	expect(denied.status, "rejected", "external IO admission rejection consumed")
	expect(denied.error.code, "session_output_budget", "external error retained")
	expect(denied.state_revision, 0, "IO rejection does not adopt candidate")
	expect(c.snapshot().placements.target, matrix(3.0), "IO rejection preserves actual placement")
	var reused = prepare(c, request("state.get", 2, "budget-denied"), 2)
	expect(reused.error.code, "request_id_reused", "IO rejected ID registered")
	c.commit(reused, outcome("rejected", reused.error))
	var good = prepare(c, request("state.apply", 3, "good", {"expected_state_revision": 0, "camera": camera()}), 3)
	expect(good.ok, true, "reused-ID rejection does not poison following request")
	var before = c.snapshot()
	for invalid in [outcome("completed"), outcome("applied", {"code": "contradiction"}),
		outcome("rejected"), {"status": "applied"}, {"status": "applied", "error": {}, "extra": 1}, outcome("unknown")]:
		expect(c.commit(good, invalid).status, "error", "invalid apply outcome " + str(invalid))
		expect(c.snapshot(), before, "bad outcome no mutation " + str(invalid))
	var stale = good.duplicate(true); stale.before_state_revision = 1
	expect(c.commit(stale, outcome("applied")).status, "error", "stale prepared revision rejected")
	stale = good.duplicate(true); stale.sequence = 4
	expect(c.commit(stale, outcome("applied")).status, "error", "stale prepared sequence rejected")
	var corrupt = good.duplicate(true); corrupt.candidate_state.placements.erase("anchor")
	expect(c.commit(corrupt, outcome("applied")).status, "error", "incomplete candidate cannot be adopted")
	expect(c.snapshot(), before, "all invalid commits pure")
	c.commit(good, outcome("applied"))
	var after = c.snapshot()
	expect(c.commit(good, outcome("applied")).status, "error", "double apply commit rejected")
	expect(c.snapshot(), after, "double commit no revision or sequence increment")
	var bad = prepare(c, request("capture", 4, "bad", {"expected_state_revision": 0}), 4)
	for status in ["applied", "completed"]:
		expect(c.commit(bad, outcome(status)).status, "error", "rejected prepare cannot claim " + status)
		expect(c.snapshot(), after, "false success no mutation " + status)
	c.commit(bad, outcome("rejected", bad.error))
	var get_prepared = prepare(c, request("state.get", 5, "get"), 5)
	before = c.snapshot()
	expect(c.commit(get_prepared, outcome("applied")).status, "error", "get cannot claim apply")
	corrupt = get_prepared.duplicate(true); corrupt.candidate_state.camera.span = 9.0
	expect(c.commit(corrupt, outcome("completed")).status, "error", "get cannot smuggle candidate changes")
	expect(c.snapshot(), before, "invalid get commit no mutation")
	# A valid recoverable ID from a malformed envelope is still consumed.
	var wrong = request("state.get", 5, "recoverable"); wrong.extra = 1
	var denied_prepare = prepare(c, wrong, 5)
	expect(denied_prepare.request_id, "recoverable", "recover valid ID before envelope rejection")
	c.commit(denied_prepare, outcome("rejected", denied_prepare.error))
	expect(prepare(c, request("state.get", 6, "recoverable"), 6).error.code, "request_id_reused", "rejected envelope ID registered")
	var unconfigured = SceneControl.new()
	expect(prepare(unconfigured, request()).error.code, "not_configured", "unconfigured prepare")
	expect(unconfigured.commit(p, outcome("applied")).status, "error", "unconfigured commit")


func _io_rejected(c: RefCounted) -> Dictionary:
	# Trusted worker convention for unavailable bytes, NOT a JSON parser path.
	var p = c.prepare(PackedByteArray(), c.snapshot().next_sequence)
	p.request_sha256 = null
	p.action = "reject"
	p.request_id = null
	p.error = {"code": "request_io_admission", "path": "$requests",
		"message": "Request bytes unavailable", "detail": {
			"code": "request_bytes", "message": "Request exceeds the configured byte cap"}}
	return p


func _test_io_admission_digest() -> void:
	var c = model()
	var moved = prepare(c, request("state.apply", 1, "move-before-io", {
		"expected_state_revision": 0, "placements": {"target": matrix(9.0)}}))
	c.commit(moved, outcome("applied"))
	var before = c.snapshot()
	var p = _io_rejected(c)
	expect(c.snapshot(), before, "synthesized IO rejection does not prepare-adopt state")
	var original = p.duplicate(true)
	var supplied_outcome = outcome("rejected", p.error)
	var outcome_copy = supplied_outcome.duplicate(true)
	var r = c.commit(p, supplied_outcome)
	expect(shape(r, COMMIT_KEYS), true, "IO unavailable digest response shape unchanged")
	expect(r.status, "rejected", "IO unavailable digest is recoverable rejection")
	expect(r.ok, false, "consumed IO rejection does not report successful action")
	expect(r.request_sha256, null, "IO response does not fabricate an unavailable digest")
	expect(r.request_id, null, "unreadable IO has no recovered ID")
	expect(r.sequence, 2, "IO rejection consumes authoritative ordinal")
	expect(r.next_sequence, 3, "IO rejection advances once")
	expect(r.state_revision, 1, "IO rejection preserves noninitial actual revision")
	expect(r.error, p.error, "IO wrapper and nested detail retained")
	var expected = before.duplicate(true)
	expected.next_sequence = 3; expected.consumed_requests = 2
	expect(c.snapshot(), expected, "IO rejection changes sequence only, not camera placements worlds or revision")
	expect(p, original, "IO commit does not mutate prepared input")
	expect(supplied_outcome, outcome_copy, "IO commit does not mutate outcome input")
	var after = c.snapshot()
	expect(c.commit(p, supplied_outcome).status, "error", "unavailable-digest IO double commit refused")
	expect(c.snapshot(), after, "IO double commit cannot consume another file")
	r.error.detail.message = "changed returned detail"
	expect(p.error.detail.message, "Request exceeds the configured byte cap", "IO response error is deep copied")
	p.candidate_state.placements.target[3] = 100.0
	expect(c.snapshot(), after, "IO rejected candidate remains independent after commit")
	var next = prepare(c, request("state.get", 3, "get-after-io"), 3)
	expect(next.ok, true, "next valid get after unavailable IO digest")
	expect(next.candidate_state.placements.target, matrix(9.0), "next get sees actual adopted placement, not reset initial state")
	expect(c.commit(next, outcome("completed")).state_revision, 1, "next get preserves actual revision")

	var malformed_model = model()
	var raw = "{".to_utf8_buffer()
	var malformed = malformed_model.prepare(raw, 1)
	expect(malformed.request_sha256, Validation.new().sha(raw), "fully read malformed JSON retains actual raw digest")
	var malformed_result = malformed_model.commit(malformed, outcome("rejected", malformed.error))
	expect(malformed_result.status, "rejected", "fully read malformed JSON remains recoverable")
	expect(malformed_result.request_sha256, Validation.new().sha(raw), "fully read malformed response retains actual digest")
	var empty = model().prepare(PackedByteArray(), 1)
	expect(empty.request_sha256, SHA256_EMPTY, "prepare of actual empty bytes has standard independently known SHA-256")

	# Null is not an escape from ordinary admission or action/outcome checks.
	for op in ["state.get", "state.apply", "capture", "session.close"]:
		var normal_model = model()
		var payload: Dictionary = {}
		if op in ["state.apply", "capture"]: payload.expected_state_revision = 0
		if op == "state.apply": payload.placements = {"target": matrix(9.0)}
		var normal = prepare(normal_model, request(op, 1, "normal", payload))
		expect(normal.ok, true, "null-success negative fixture admitted " + op)
		normal.request_sha256 = null
		var stable = normal_model.snapshot()
		for status in ["rejected", "applied", "completed"]:
			var e = {"code": "request_io_admission", "detail": {"code": "request_bytes", "message": "not an IO admission"}} if status == "rejected" else {}
			expect(normal_model.commit(normal, outcome(status, e)).status, "error", "null cannot commit valid request " + op + "/" + status)
			expect(normal_model.snapshot(), stable, "null valid-request outcome does not advance " + op + "/" + status)
	for variation in ["ordinary_model_error", "wrong_action", "recovered_id", "error_mismatch", "empty_string", "changed_candidate", "applied", "completed"]:
		var guarded = model()
		var denied = _io_rejected(guarded)
		if variation == "ordinary_model_error": denied.error.code = "json_bytes"
		elif variation == "wrong_action": denied.action = "state.get"
		elif variation == "recovered_id": denied.request_id = "cannot-recover-unread-bytes"
		elif variation == "empty_string": denied.request_sha256 = ""
		elif variation == "changed_candidate": denied.candidate_state.placements.target = matrix(99.0)
		var terminal_outcome = outcome("rejected", denied.error.duplicate(true))
		if variation == "error_mismatch": terminal_outcome.error.detail.code = "another_reason"
		elif variation in ["applied", "completed"]: terminal_outcome = outcome(variation)
		var stable = guarded.snapshot()
		expect(guarded.commit(denied, terminal_outcome).status, "error", "unavailable hash guard " + variation)
		expect(guarded.snapshot(), stable, "unavailable hash guard no mutation " + variation)
	var ordinary = model()
	var ordinary_bad = ordinary.prepare("{".to_utf8_buffer(), 1)
	ordinary_bad.request_sha256 = null
	var stable = ordinary.snapshot()
	expect(ordinary.commit(ordinary_bad, outcome("rejected", ordinary_bad.error)).status, "error", "fully read malformed cannot discard digest")
	expect(ordinary.snapshot(), stable, "null malformed rejection does not advance")


func _current_request(c: RefCounted, op: String, id: String, payload: Dictionary = {}) -> Dictionary:
	var state = c.snapshot()
	var value = request(op, state.next_sequence, id, payload)
	value.session_id = state.session_id
	value.scene = state.scene
	return value


func _bounded_rejection_case(c: RefCounted, raw: PackedByteArray, code: String, label: String) -> void:
	var before = c.snapshot()
	expect(raw.size() <= 65536, true, label + " fixture fits legal request cap")
	var p = c.prepare(raw, before.next_sequence)
	expect(p.ok, false, label + " rejected before runtime")
	expect(p.error.code, code, label + " original rejection code retained")
	expect(p.request_sha256, Validation.new().sha(raw), label + " actual request digest retained")
	expect(p.before_state_revision, before.state_revision, label + " actual revision retained")
	expect(p.candidate_state, {"camera": before.camera, "placements": before.placements}, label + " rejected candidate is complete unchanged state")
	expect(c.snapshot(), before, label + " prepare pure")
	for field in ["path", "message"]:
		var encoded_bytes = JSON.stringify(p.error[field]).to_utf8_buffer().size()
		expect(encoded_bytes <= 256, true, label + " " + field + " bounded including JSON escaping and quotes")
	var result = c.commit(p, outcome("rejected", p.error))
	expect(result.status, "rejected", label + " recoverable rejection consumed")
	expect(result.next_sequence, before.next_sequence + 1, label + " one consumed sequence")
	expect(result.state_revision, before.state_revision, label + " commit preserves revision")
	expect(result.request_sha256, Validation.new().sha(raw), label + " response actual digest retained")
	var after = before.duplicate(true)
	after.next_sequence += 1; after.consumed_requests += 1
	expect(c.snapshot(), after, label + " only sequence and request counter changed")
	# These are C's actual pure formatter/serializer, not a guessed response shape.
	var response = SessionIO.response_record(result, before.session_id, before.scene, {}, 0)
	for cap in [49152, 4096]:
		var measured = SessionIO.measure_response(response, cap, cap)
		expect(measured.ok, true, label + " complete actual rejection fits " + str(cap))
		expect(measured.response_bytes <= cap, true, label + " serialized response within " + str(cap))
		expect(measured.response_bytes, JSON.stringify(response, "", true, true).to_utf8_buffer().size(), label + " exact serializer byte count " + str(cap))
	var next = prepare(c, _current_request(c, "state.get", "after-rejection-" + str(after.next_sequence)), after.next_sequence)
	expect(next.ok, true, label + " next valid get remains accepted")
	expect(next.candidate_state, {"camera": before.camera, "placements": before.placements}, label + " next get sees same actual state")
	expect(c.commit(next, outcome("completed")).next_sequence, before.next_sequence + 2, label + " get consumes following sequence")
	after.next_sequence += 1; after.consumed_requests += 1
	expect(c.snapshot(), after, label + " next get preserves all actual state")


func _test_bounded_rejection_diagnostics() -> void:
	var c = model({"max_response_bytes": 49152})
	# Qualified stringify leaves U+0001 raw: Admission._string rejects cp < 32
	# before envelope/ID/duplicate-key checks. Keep that profile distinct from
	# the supported quote/backslash and Latin Unicode escapes exercised below.
	var raw_control = ('{"key":"' + String.chr(1) + '"}').to_utf8_buffer()
	var early = c.prepare(raw_control, 1)
	expect(early.error.code, "json_string", "literal U+0001 rejected by strict string admission")
	expect(early.error.message, "Unescaped control character", "literal U+0001 rejection is before model validation")
	expect(c.snapshot().next_sequence, 1, "raw-control profile check does not consume sequence")
	var move = prepare(c, _current_request(c, "state.apply", "before-large-rejections", {
		"expected_state_revision": 0, "placements": {"target": matrix(9.0)}}))
	c.commit(move, outcome("applied"))
	for sample in [["x".repeat(50000), "50000 ASCII placement key"],
		["é".repeat(12000), "UTF8 placement key"],
		[String.chr(0xff).repeat(10000), "high Latin placement key"],
		["\"\\".repeat(4000), "escaped quote-backslash placement key"],
		["\"".repeat(256), "valid-length quote-heavy unknown placement ID"]]:
		var value = _current_request(c, "state.apply", "bad-placement-" + str(c.snapshot().next_sequence), {
			"expected_state_revision": 1, "placements": {sample[0]: matrix()}})
		_bounded_rejection_case(c, JSON.stringify(value).to_utf8_buffer(), "instance", sample[1])
	for location in ["root", "payload", "camera"]:
		var value = _current_request(c, "state.apply", "unknown-field-" + location, {
			"expected_state_revision": 1, "camera": camera()})
		if location == "root": value["r".repeat(50000)] = 1
		elif location == "payload": value.payload["p".repeat(50000)] = 1
		else: value.payload.camera["c".repeat(50000)] = 1
		_bounded_rejection_case(c, JSON.stringify(value).to_utf8_buffer(), "record_keys", "huge unknown " + location + " field")
	# Admission's duplicate-key message echoes a user key. Exercise that other
	# diagnostic producer through prepare(), not by calling private model helpers.
	for sample in [["d".repeat(30000), "ASCII duplicate key"],
		["é".repeat(10000), "UTF8 duplicate key"],
		[String.chr(0x10348).repeat(4000), "supplementary Unicode duplicate key"],
		[String.chr(0x80).repeat(1000), "high control-range duplicate key"],
		["é\"\\".repeat(4000), "Latin UTF8 quote-backslash duplicate key"],
		["\"\\".repeat(5000), "JSON quote-backslash duplicate key"]]:
		var key = JSON.stringify(sample[0])
		var raw = ("{" + key + ":0," + key + ":1}").to_utf8_buffer()
		_bounded_rejection_case(c, raw, "json_duplicate_key", sample[1])
	# Short Unicode/escaped diagnostics should stay exact, not be sanitized.
	for key in ["é".repeat(20), "\"\\\n".repeat(10)]:
		var quoted = JSON.stringify(key)
		var p = c.prepare(("{" + quoted + ":0," + quoted + ":1}").to_utf8_buffer(), c.snapshot().next_sequence)
		expect(p.error.message, "Duplicate decoded object member: " + key, "short encoded diagnostic preserved exactly")
	# Every known instance ID passed Validation.id at configure. Verify the new
	# guard still accepts long/UTF8/quote-heavy legal IDs and the same absolute math.
	for key in ["k".repeat(256), "é".repeat(128), String.chr(0x10348).repeat(64), "\"\\".repeat(128)]:
		var known = SceneControl.new()
		var state = {"camera": camera(), "placements": {key: matrix(3.0)}}
		var graph = [{"draw_id": "draw", "instance_id": key, "surface_id": "surface", "source_world": matrix(4.0, 2.0)}]
		expect(known.configure("session", identity(), state, graph, {}).ok, true, "legal boundary instance ID configured")
		var p = prepare(known, request("state.apply", 1, "known-id", {"expected_state_revision": 0, "placements": {key: matrix(9.0)}}))
		expect(p.ok, true, "legal known instance ID still accepted")
		expect(known.commit(p, outcome("applied")).state_revision, 1, "legal known instance ID apply increments once")
		expect(known.snapshot().draw_worlds.draw, matrix(13.0, 2.0), "legal known ID absolute product unchanged")
	# Exercise minimum legal response budget with worst-case legal identity/ID
	# escaping; no renderer or real-file SessionIO instance is involved.
	var escaped = SceneControl.new()
	var pin = identity(); pin.dataset_id = "\\".repeat(256)
	expect(escaped.configure("\"".repeat(256), pin, initial(), draws(), {"max_response_bytes": 4096}).ok, true, "escaped identity fixture configured at legal response minimum")
	var value = _current_request(escaped, "state.apply", "\"\\".repeat(128), {
		"expected_state_revision": 0, "placements": {"\"".repeat(256): matrix()}})
	_bounded_rejection_case(escaped, JSON.stringify(value).to_utf8_buffer(), "instance", "maximum escaped identity and recovered ID")


func _test_copies() -> void:
	var state = initial(); var graph = draws(); var pin = identity(); var limits = {"max_requests": 20}
	var original_state = state.duplicate(true); var original_graph = graph.duplicate(true)
	var c = SceneControl.new()
	c.configure("session", pin, state, graph, limits)
	expect(state, original_state, "configure does not mutate initial input")
	expect(graph, original_graph, "configure does not mutate graph input")
	state.camera.eye[0] = 100.0; state.placements.target[3] = 100.0
	graph[0].source_world[3] = 100.0; pin.revision = 100; limits.max_requests = 1
	var s = c.snapshot()
	expect(s.camera, camera(), "model owns camera deep copy")
	expect(s.placements, initial().placements, "model owns all placements deep copy")
	expect(s.scene, identity(), "model owns scene identity copy")
	expect(s.limits.max_requests, 20, "model owns limits copy")
	expect(s.draw_worlds.d0, matrix(7.0, 2.0), "model owns immutable graph copy")
	s.camera.eye[0] = 200.0; s.placements.target[3] = 200.0; s.scene.revision = 200
	s.draw_worlds.d0[3] = 200.0; s.limits.max_requests = 1
	expect(c.snapshot().camera, camera(), "snapshot camera cannot mutate model")
	expect(c.snapshot().draw_worlds.d0, matrix(7.0, 2.0), "snapshot derived worlds cannot mutate model")
	var r = request("state.apply", 1, "copy", {"expected_state_revision": 0, "camera": camera()})
	var r_copy = r.duplicate(true)
	var raw = JSON.stringify(r).to_utf8_buffer(); var saved_raw = raw.duplicate()
	var p = c.prepare(raw, 1)
	expect(raw, saved_raw, "prepare never mutates raw")
	expect(r, r_copy, "caller request remains unchanged")
	var alternate = p.duplicate(true); alternate.candidate_state.camera.eye[0] = 200.0
	expect(c.snapshot().camera, camera(), "mutating prepare result does not adopt state")
	c.commit(p, outcome("applied"))
	p.candidate_state.camera.eye[0] = 300.0
	expect(c.snapshot().camera, camera(), "commit owns candidate deep copy")


func _test_limits() -> void:
	var bounds = {"poll_ms": [1, 1000], "max_requests": [1, 100000],
		"max_request_bytes": [1, 1048576], "max_response_bytes": [4096, 16777216],
		"max_captures": [1, 100000], "max_session_output_bytes": [1048576, 9007199254740991]}
	for key in bounds:
		for value in [true, "1", 0.5, NAN, bounds[key][0] - 1, bounds[key][1] + 1]:
			expect(SceneControl.new().configure("session", identity(), initial(), draws(), {key: value}).ok, false, "invalid control limit " + key + " " + str(value))
		for value in bounds[key]:
			expect(SceneControl.new().configure("session", identity(), initial(), draws(), {key: value}).ok, true, "limit boundary " + key + " " + str(value))
	expect(SceneControl.new().configure("session", identity(), initial(), draws(), {"unexpected": 1}).ok, false, "unknown control limit")
	var c = model({"max_requests": 1})
	expect(c.snapshot().last_request, true, "last request flag before quota file")
	expect(c.snapshot().request_limit_reached, false, "quota not consumed by prepare")
	var p = prepare(c, request())
	expect(c.snapshot().consumed_requests, 0, "prepare does not spend quota")
	c.commit(p, outcome("completed"))
	expect(c.snapshot().request_limit_reached, true, "last committed file reaches request limit")
	expect(c.snapshot().closed, false, "quota termination remains worker responsibility")
	var before = c.snapshot()
	var exhausted = prepare(c, request("state.get", 2, "second"), 2)
	expect(exhausted.error.code, "request_limit", "no request beyond quota")
	expect(c.commit(exhausted, outcome("rejected", exhausted.error)).status, "error", "quota cannot grow ID history")
	expect(c.snapshot(), before, "quota overflow no mutation")
	var tiny = model({"max_request_bytes": 1})
	expect(prepare(tiny, request()).error.code, "json_bytes", "request byte cap via Admission")
	expect(tiny.snapshot().limit_origins.max_request_bytes, "caller", "effective limit caller origin")
	expect(tiny.snapshot().limit_origins.poll_ms, "default", "effective limit default origin")
