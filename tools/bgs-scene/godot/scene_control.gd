extends RefCounted
## Pure, single-session request/state model. No filesystem, SceneTree or GPU.
## The trusted worker supplies runtime outcomes; admission is never application.
const Admission = preload("res://scene_json_admission.gd")
const Validation = preload("res://scene_package_validation.gd")
const SCHEMA = "bgs-scene-godot-control/v1"
const DEFAULT_LIMITS = {"poll_ms": 50, "max_requests": 512, "max_request_bytes": 65536,
	"max_response_bytes": 1048576, "max_captures": 32, "max_session_output_bytes": 1073741824}
const LIMIT_BOUNDS = {"poll_ms": [1, 1000], "max_requests": [1, 100000],
	"max_request_bytes": [1, 1048576], "max_response_bytes": [4096, 16777216],
	"max_captures": [1, 100000], "max_session_output_bytes": [1048576, Validation.MAX_U]}
const PREPARE_KEYS = ["ok", "error", "action", "sequence", "request_id",
	"request_sha256", "before_state_revision", "candidate_state", "compact", "fast", "poses", "records"]
const MAX_CAPTURE_POSES := 8
const ACTIONS = ["state.get", "state.apply", "capture", "session.close"]
# Per diagnostic string, including JSON quotes/escaping; leave room at 4096 bytes.
const MAX_REJECTION_DIAGNOSTIC_BYTES = 256
var _configured = false
var _session_id = ""
var _scene: Dictionary = {}
var _state: Dictionary = {}
var _draw_sources: Array = []
var _draw_worlds: Dictionary = {}
var _limits: Dictionary = {}
var _limit_origins: Dictionary = {}
var _state_revision = 0
var _next_sequence = 1
var _closed = false
var _used_ids: Dictionary = {}


func configure(session_id: Variant, scene_identity: Variant, initial_state: Variant, draw_sources: Variant, limits: Variant) -> Dictionary:
	if _configured: return _configuration_error(_error("$configure", "configured", "Session cannot be reconfigured"))
	var v = Validation.new()
	if not v.id(session_id, "$session_id") or not _identity(v, scene_identity, "$scene"):
		return _configuration_error(v.error)
	if not limits is Dictionary:
		return _configuration_error(_error("$limits", "record_keys", "Control limits must be an object"))
	var effective = DEFAULT_LIMITS.duplicate(true)
	var origins: Dictionary = {}
	for key in effective: origins[key] = "default"
	for key in limits:
		if not LIMIT_BOUNDS.has(key):
			return _configuration_error(_error("$limits/" + str(key), "record_keys", "Unknown control limit"))
		if not v.uint(limits[key], LIMIT_BOUNDS[key][0], LIMIT_BOUNDS[key][1], "$limits/" + str(key)):
			return _configuration_error(v.error)
		effective[key] = int(limits[key]); origins[key] = "caller"
	if not draw_sources is Array or draw_sources.is_empty():
		return _configuration_error(_error("$draw_sources", "draw_sources", "Nonempty validated draw projection required"))
	if not v.keys(initial_state, ["camera", "placements"], "$initial_state"):
		return _configuration_error(v.error)
	if not initial_state.placements is Dictionary or initial_state.placements.is_empty():
		return _configuration_error(_error("$initial_state/placements", "placements", "All package placements required"))
	var ids: Dictionary = {}
	for id in initial_state.placements:
		if not v.id(id, "$initial_state/placements"): return _configuration_error(v.error)
		ids[id] = true
	var draw_ids: Dictionary = {}
	var surfaces: Dictionary = {}
	var pairs: Dictionary = {}
	var covered: Dictionary = {}
	var normalized_draws: Array = []
	for i in range(draw_sources.size()):
		var d = draw_sources[i]
		var path = "$draw_sources/%d" % i
		if not v.keys(d, ["draw_id", "instance_id", "surface_id", "source_world"], path): return _configuration_error(v.error)
		for key in ["draw_id", "instance_id", "surface_id"]:
			if not v.id(d[key], path + "/" + key): return _configuration_error(v.error)
		if draw_ids.has(d.draw_id) or not ids.has(d.instance_id):
			return _configuration_error(_error(path, "draw_reference", "Duplicate draw or unknown instance"))
		if not pairs.has(d.instance_id): pairs[d.instance_id] = {}
		if pairs[d.instance_id].has(d.surface_id):
			return _configuration_error(_error(path, "draw_reference", "Repeated instance/surface pair"))
		var m = _matrix(v, d.source_world, path + "/source_world")
		if not v.error.is_empty(): return _configuration_error(v.error)
		if surfaces.has(d.surface_id) and surfaces[d.surface_id] != m:
			return _configuration_error(_error(path, "surface_identity", "Shared surface has inconsistent source_world"))
		draw_ids[d.draw_id] = true; covered[d.instance_id] = true
		pairs[d.instance_id][d.surface_id] = true; surfaces[d.surface_id] = m
		normalized_draws.append({"draw_id": d.draw_id, "instance_id": d.instance_id,
			"surface_id": d.surface_id, "source_world": m})
	if covered.size() != ids.size():
		return _configuration_error(_error("$initial_state/placements", "draw_reference", "Every placement must occur in the validated projection"))
	var normalized = _validate_state(initial_state, ids, normalized_draws)
	if not normalized.ok: return _configuration_error(normalized.error)
	# Publish only after the entire graph, camera and every world product pass.
	_session_id = session_id
	_scene = {"dataset_id": scene_identity.dataset_id, "revision": int(scene_identity.revision), "entry_sha256": scene_identity.entry_sha256}
	_state = normalized.state.duplicate(true)
	_draw_sources = normalized_draws.duplicate(true)
	_draw_worlds = normalized.worlds.duplicate(true)
	_limits = effective; _limit_origins = origins; _configured = true
	return {"ok": true, "error": {}, "state": snapshot()}


func prepare(raw: PackedByteArray, expected_sequence: int) -> Dictionary:
	var p = {"ok": false, "error": {}, "action": null, "sequence": expected_sequence,
		"request_id": null, "request_sha256": Validation.new().sha(raw),
		"before_state_revision": _state_revision, "candidate_state": _state.duplicate(true), "compact": false, "fast": false, "poses": [], "records": []}
	if not _configured: return _deny(p, _error("$session", "not_configured", "Configure the model first"))
	if _closed: return _deny(p, _error("$session", "closed", "Session already closed"))
	if _next_sequence > _limits.max_requests: return _deny(p, _error("$sequence", "request_limit", "Request quota consumed; worker must terminate"))
	if expected_sequence != _next_sequence: return _deny(p, _error("$sequence", "sequence", "File ordinal is not next_sequence"))
	var admitted = Admission.new().admit(raw, _limits.max_request_bytes)
	if not admitted.ok: return _deny(p, admitted.error)
	var r = admitted.value
	# Recover opaque valid IDs even if another envelope field is rejected.
	if r is Dictionary:
		if _valid_request_id(r.get("request_id")): p.request_id = r.request_id
		if r.get("op") is String and r.op in ACTIONS: p.action = r.op
	var v = Validation.new()
	if not v.keys(r, ["schema", "session_id", "sequence", "request_id", "scene", "op", "payload"], "$"):
		return _deny(p, v.error)
	if not r.schema is String or r.schema != SCHEMA: return _deny(p, _error("$/schema", "schema", "Unsupported control schema"))
	if not r.session_id is String or r.session_id != _session_id: return _deny(p, _error("$/session_id", "session_identity", "Session differs from configured session"))
	if not _identity(v, r.scene, "$/scene"): return _deny(p, v.error)
	if r.scene.dataset_id != _scene.dataset_id or int(r.scene.revision) != _scene.revision or r.scene.entry_sha256 != _scene.entry_sha256:
		return _deny(p, _error("$/scene", "scene_identity", "Immutable package identity differs"))
	var sequence = v.u(r.sequence, 1)
	if sequence == null or sequence != expected_sequence: return _deny(p, _error("$/sequence", "sequence", "Request sequence must equal authoritative file ordinal"))
	if p.request_id == null: return _deny(p, _error("$/request_id", "request_id", "Expected nonempty string of at most 256 UTF-8 bytes"))
	if _used_ids.has(p.request_id): return _deny(p, _error("$/request_id", "request_id_reused", "Request ID already consumed"))
	if p.action == null: return _deny(p, _error("$/op", "operation", "Unsupported operation"))
	if not r.payload is Dictionary: return _deny(p, _error("$/payload", "record_keys", "Payload must be an object"))
	var payload = r.payload
	var keys: Array = []
	if p.action in ["state.apply", "capture"]:
		keys.append("expected_state_revision")
		if payload.has("compact"):
			keys.append("compact")
			if typeof(payload.compact) != TYPE_BOOL:
				return _deny(p, _error("$/payload/compact", "record_keys", "Expected boolean receipt preference"))
			p.compact = payload.compact
	if p.action == "capture" and payload.has("fast"):
		keys.append("fast")
		if typeof(payload.fast) != TYPE_BOOL:
			return _deny(p, _error("$/payload/fast", "record_keys", "Expected boolean capture preference"))
		p.fast = payload.fast
	if p.action == "capture" and payload.has("poses"):
		keys.append("poses")
		if not p.fast or not p.compact:
			return _deny(p,_error("$/payload/poses","capture_poses","Poses require fast capture with compact receipts"))
	if p.action == "state.apply":
		if payload.has("camera"): keys.append("camera")
		if payload.has("placements"): keys.append("placements")
		if payload.has("records"):
			keys.append("records")
			if not p.compact or payload.has("camera") or payload.has("placements") \
				or not payload.records is Array or payload.records.is_empty() or payload.records.size()>16:
				return _deny(p, _error("$/payload/records", "records", "Expected a separate compact batch of 1..16 record edits"))
			p.records=payload.records
		if not payload.has("camera") and not payload.has("placements") and not payload.has("records"): return _deny(p, _error("$/payload", "record_keys", "Absolute apply needs camera and/or placements"))
	if not v.keys(payload, keys, "$/payload"): return _deny(p, v.error)
	if p.action in ["state.apply", "capture"]:
		var revision = v.u(payload.expected_state_revision)
		if revision == null or revision != _state_revision:
			return _deny(p, _error("$/payload/expected_state_revision", "state_revision", "Expected revision differs from actual state"))
	if p.action == "state.apply":
		var candidate = _state.duplicate(true)
		if payload.has("camera"): candidate.camera = payload.camera
		if payload.has("placements"):
			if not payload.placements is Dictionary or payload.placements.is_empty():
				return _deny(p, _error("$/payload/placements", "placements", "Nonempty placement update object required"))
			for id in payload.placements:
				# Configured IDs already passed this check. Invalid IDs are necessarily
				# unknown; retain the instance error without echoing an unbounded key.
				if not v.id(id, "$/payload/placements"):
					return _deny(p, _error("$/payload/placements", "instance", "Unknown instance"))
				if not _state.placements.has(id): return _deny(p, _error("$/payload/placements/" + str(id), "instance", "Unknown instance"))
				candidate.placements[id] = payload.placements[id]
		var normalized = _validate_candidate(candidate)
		if not normalized.ok: return _deny(p, normalized.error)
		p.candidate_state = normalized.state
	if payload.has("poses"):
		p.poses = _capture_poses(v,payload.poses)
		if not v.error.is_empty(): return _deny(p,v.error)
	p.ok = true
	return p


func _capture_poses(v: RefCounted, value: Variant) -> Array:
	var path := "$/payload/poses"
	if not value is Array or value.is_empty() or value.size() > MAX_CAPTURE_POSES:
		v.fail(path,"capture_poses","Expected 1 to %d ordered poses"%MAX_CAPTURE_POSES); return []
	var poses: Array = []
	for i in range(value.size()):
		var row = value[i]
		var q := path+"/%d"%i
		var keys := ["eye","look_at"]
		if row is Dictionary and row.has("fov"): keys.append("fov")
		if not v.keys(row,keys,q): return []
		var cam := _camera(v,{"eye":row.eye,"look_at":row.look_at,"up":_state.camera.up,"span":_state.camera.span})
		if not v.error.is_empty():
			v.error.path=q+str(v.error.path).trim_prefix("$state/camera"); return []
		var fov: Variant = null
		if row.has("fov"):
			if not v.f(row.fov) or row.fov < 1 or row.fov > 179:
				v.fail(q+"/fov","capture_poses","Perspective FOV must be 1 to 179 degrees"); return []
			fov=v.fp(float(row.fov))
		poses.append({"camera":cam,"fov":fov})
	return poses


func commit(prepared: Dictionary, outcome: Dictionary) -> Dictionary:
	# Prepared receipts are in-process trusted-worker data, not authenticated
	# capabilities. Recheck shape, position and complete math before any mutation.
	var v = Validation.new()
	if not _configured: return _commit_error(prepared, _error("$session", "not_configured", "Configure the model first"))
	if _closed: return _commit_error(prepared, _error("$session", "closed", "Session already closed"))
	if _next_sequence > _limits.max_requests: return _commit_error(prepared, _error("$sequence", "request_limit", "Request quota consumed"))
	if not v.keys(prepared, PREPARE_KEYS, "$prepared"): return _commit_error(prepared, v.error)
	if typeof(prepared.ok) != TYPE_BOOL or typeof(prepared.compact) != TYPE_BOOL or typeof(prepared.fast) != TYPE_BOOL or not prepared.error is Dictionary:
		return _commit_error(prepared, _error("$prepared", "prepared", "Invalid admission result"))
	if v.u(prepared.sequence, 1) == null or prepared.sequence != _next_sequence or v.u(prepared.before_state_revision) == null or prepared.before_state_revision != _state_revision:
		return _commit_error(prepared, _error("$prepared", "stale_commit", "Receipt sequence/revision is no longer current"))
	if prepared.request_id != null and not _valid_request_id(prepared.request_id):
		return _commit_error(prepared, _error("$prepared/request_id", "request_id", "Invalid recovered ID"))
	if not v.keys(outcome, ["status", "error"], "$outcome"): return _commit_error(prepared, v.error)
	if not outcome.status is String or outcome.status not in ["applied", "completed", "rejected"] or not outcome.error is Dictionary:
		return _commit_error(prepared, _error("$outcome", "outcome", "Expected applied/completed/rejected and error object"))
	if prepared.request_sha256 == null:
		# Only the trusted worker's unreadable/oversize IO admission may lack
		# bytes. Never substitute SHA(empty) or drop a fully read request's hash.
		if prepared.ok or prepared.action != "reject" or prepared.request_id != null \
			or prepared.error.get("code") != "request_io_admission" \
			or outcome.status != "rejected" or outcome.error != prepared.error:
			return _commit_error(prepared, _error("$prepared/request_sha256", "sha256", "Null digest requires matching internal request_io_admission rejection"))
	elif not v.hash_string(prepared.request_sha256, "$prepared/request_sha256"):
		return _commit_error(prepared, v.error)
	if outcome.status == "rejected":
		if outcome.error.is_empty(): return _commit_error(prepared, _error("$outcome/error", "outcome", "Rejection needs a nonempty error object"))
	elif not outcome.error.is_empty():
		return _commit_error(prepared, _error("$outcome/error", "outcome", "Successful outcome cannot contain an error"))
	if not prepared.ok:
		if outcome.status != "rejected" or prepared.error.is_empty():
			return _commit_error(prepared, _error("$outcome", "false_success", "Rejected admission can only be committed rejected"))
	else:
		if not prepared.error.is_empty() or prepared.action not in ACTIONS or prepared.request_id == null or _used_ids.has(prepared.request_id):
			return _commit_error(prepared, _error("$prepared", "prepared", "Successful admission has invalid action, error or ID"))
		if outcome.status != "rejected" and outcome.status != ("applied" if prepared.action == "state.apply" else "completed"):
			return _commit_error(prepared, _error("$outcome/status", "false_success", "Outcome does not match admitted action"))
	var normalized = _validate_candidate(prepared.candidate_state)
	if not normalized.ok: return _commit_error(prepared, normalized.error)
	if (not prepared.ok or prepared.action != "state.apply") and normalized.state != _state:
		return _commit_error(prepared, _error("$prepared/candidate_state", "prepared", "Non-apply or rejected admission must preserve actual state"))
	# This is the only mutating request boundary. Runtime failure must never be
	# represented as applied/completed by the worker.
	if outcome.status == "applied":
		_state = normalized.state.duplicate(true)
		_draw_worlds = normalized.worlds.duplicate(true)
		_state_revision += 1
	if outcome.status == "completed" and prepared.action == "session.close": _closed = true
	if prepared.request_id != null and not _used_ids.has(prepared.request_id):
		_used_ids[prepared.request_id] = {"sequence": _next_sequence, "sha256": prepared.request_sha256}
	_next_sequence += 1
	return {"ok": outcome.status != "rejected", "status": outcome.status, "error": outcome.error.duplicate(true),
		"sequence": int(prepared.sequence), "request_id": prepared.request_id, "request_sha256": prepared.request_sha256,
		"state_revision": _state_revision, "next_sequence": _next_sequence}


func snapshot() -> Dictionary:
	# draw_worlds are derived source-space math, NEVER observed runtime members.
	return {"configured": _configured, "session_id": _session_id, "scene": _scene.duplicate(true),
		"state_revision": _state_revision, "next_sequence": _next_sequence,
		"camera": _state.get("camera", {}).duplicate(true), "placements": _state.get("placements", {}).duplicate(true),
		"draw_worlds": _draw_worlds.duplicate(true), "closed": _closed,
		"limits": _limits.duplicate(true), "limit_origins": _limit_origins.duplicate(true),
		"consumed_requests": _next_sequence - 1,
		"last_request": _configured and not _closed and _next_sequence == _limits.max_requests,
		"request_limit_reached": _configured and _next_sequence > _limits.max_requests}


func _validate_candidate(value: Variant) -> Dictionary:
	# Immutable admitted placements and world products carry forward on camera-only
	# and read-only requests. Edited or malformed placements still take the full path.
	if value is Dictionary and value.size() == 2 and value.has("camera") and value.get("placements") == _state.placements:
		var v = Validation.new()
		var cam := _camera(v,value.camera)
		if not v.error.is_empty(): return {"ok":false,"error":v.error}
		return {"ok":true,"error":{},"state":{"camera":cam,"placements":_state.placements},"worlds":_draw_worlds}
	return _validate_state(value, _state.placements, _draw_sources)


func _validate_state(value: Variant, instance_ids: Dictionary, sources: Array) -> Dictionary:
	# Every invocation owns a fresh validator: error is first-error-wins upstream.
	var v = Validation.new()
	if not v.keys(value, ["camera", "placements"], "$state"): return {"ok": false, "error": v.error}
	if not value.placements is Dictionary or value.placements.size() != instance_ids.size():
		return {"ok": false, "error": _error("$state/placements", "placements", "Complete placement set required")}
	var cam = _camera(v, value.camera)
	if not v.error.is_empty(): return {"ok": false, "error": v.error}
	var placements: Dictionary = {}
	for id in instance_ids:
		if not value.placements.has(id): return {"ok": false, "error": _error("$state/placements/" + str(id), "instance", "Missing known instance")}
		placements[id] = _matrix(v, value.placements[id], "$state/placements/" + str(id))
		if not v.error.is_empty(): return {"ok": false, "error": v.error}
	var worlds: Dictionary = {}
	for d in sources:
		# source_world already includes the root. No delta, reversed order or root2.
		var world = v.mul_f32(placements[d.instance_id], d.source_world)
		if not v.matrix(world, "$state/draw_worlds/" + d.draw_id): return {"ok": false, "error": v.error}
		worlds[d.draw_id] = world
	return {"ok": true, "error": {}, "state": {"camera": cam, "placements": placements}, "worlds": worlds}


func _camera(v: RefCounted, value: Variant) -> Dictionary:
	if not v.keys(value, ["eye", "look_at", "up", "span"], "$state/camera"): return {}
	var camera: Dictionary = {}
	for key in ["eye", "look_at", "up"]:
		if not v.vector(value[key], 3, "$state/camera/" + key): return {}
		camera[key] = []
		for x in value[key]: camera[key].append(v.fp(float(x)))
	if not v.f(value.span):
		v.fail("$state/camera/span", "f32", "Expected finite f32 span"); return {}
	camera.span = v.fp(float(value.span))
	if camera.span <= 0.0:
		v.fail("$state/camera/span", "camera", "Span must remain positive in f32"); return {}
	# Same finite/f32/nondegenerate standard as CaptureConfig, without its
	# finite-demo changed_eye requirement (not part of this control protocol).
	var delta: Array = []
	for i in range(3):
		var x = camera.look_at[i] - camera.eye[i]
		if not v.f(x):
			v.fail("$state/camera/eye", "camera", "Eye-target difference exceeds f32"); return {}
		delta.append(v.fp(x))
	var forward = _direction(delta)
	var up = _direction(camera.up)
	if forward.is_empty() or up.is_empty():
		v.fail("$state/camera", "camera", "Eye-target and up must be nonzero in f32"); return {}
	var cross = [forward[1] * up[2] - forward[2] * up[1],
		forward[2] * up[0] - forward[0] * up[2], forward[0] * up[1] - forward[1] * up[0]]
	if cross[0] == 0.0 and cross[1] == 0.0 and cross[2] == 0.0:
		v.fail("$state/camera/up", "camera", "Up must not be parallel to eye-target"); return {}
	return camera


func _direction(value: Array) -> Array:
	var magnitude = maxf(absf(value[0]), maxf(absf(value[1]), absf(value[2])))
	return [] if magnitude == 0.0 else [value[0] / magnitude, value[1] / magnitude, value[2] / magnitude]


func _matrix(v: RefCounted, value: Variant, path: String) -> Array:
	if not v.matrix(value, path): return []
	var result: Array = []
	for x in value: result.append(v.fp(float(x)))
	return result


func _identity(v: RefCounted, value: Variant, path: String) -> bool:
	return v.keys(value, ["dataset_id", "revision", "entry_sha256"], path) \
		and v.id(value.dataset_id, path + "/dataset_id") \
		and v.uint(value.revision, 1, Validation.MAX_U, path + "/revision") \
		and v.hash_string(value.entry_sha256, path + "/entry_sha256")


func _valid_request_id(value: Variant) -> bool:
	return value is String and not value.is_empty() and value.to_utf8_buffer().size() <= 256


func _deny(prepared: Dictionary, error: Dictionary) -> Dictionary:
	prepared.error = error.duplicate(true)
	# Both model paths and strict JSON admission messages can echo user keys.
	# Bound the encoded strings, not character counts; never copy request text
	# into the fixed fallback or alter error codes/request identity/state.
	for field in ["path", "message"]:
		if JSON.stringify(prepared.error[field]).to_utf8_buffer().size() > MAX_REJECTION_DIAGNOSTIC_BYTES:
			prepared.error[field] = "$request" if field == "path" else "Request rejected; diagnostic exceeds encoded-byte limit"
	return prepared


func _error(path: String, code: String, message: String) -> Dictionary:
	return {"path": path, "code": code, "message": message}


func _configuration_error(error: Dictionary) -> Dictionary:
	return {"ok": false, "error": error.duplicate(true), "state": snapshot()}


func _commit_error(prepared: Dictionary, error: Dictionary) -> Dictionary:
	return {"ok": false, "status": "error", "error": error.duplicate(true),
		"sequence": prepared.get("sequence", _next_sequence), "request_id": prepared.get("request_id"),
		"request_sha256": prepared.get("request_sha256"), "state_revision": _state_revision, "next_sequence": _next_sequence}
