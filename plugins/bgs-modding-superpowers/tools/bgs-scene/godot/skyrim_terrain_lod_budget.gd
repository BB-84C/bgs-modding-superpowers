extends RefCounted
## Main-thread bookkeeping for one fine terrain group. The caller alone owns
## file I/O, actual resource construction/freeing, and scene visibility.

const MAX_GRID := 1048576
const MAX_LOD := 1024
const MAX_BYTES := 1099511627776
const MAX_NATIVE := 1.0e12

var _configured := false
var _max_requests := 0
var _max_bytes := 0
var _max_slots := 0
var _winner: Array = []
var _generation := 0
var _serial := 0
var _lease: Dictionary = {}
var _slot_state := "idle"
var _pending: Dictionary = {}
var _permits: Dictionary = {}
var _built: Array = []
var _input_bytes := 0

static func _number(v: Variant, limit: float) -> bool:
	return (v is int or v is float) and is_finite(float(v)) and absf(float(v)) <= limit

static func _integer(v: Variant, low: int, high: int) -> bool:
	return _number(v, float(high) if low >= 0 else maxf(absf(float(low)), float(high))) and float(v) >= low and float(v) <= high and floor(float(v)) == float(v)

static func _tile(v: Variant, parent: bool) -> Array:
	if not v is Array or v.size() != 3 or not _integer(v[0], -MAX_GRID, MAX_GRID) or not _integer(v[1], -MAX_GRID, MAX_GRID) or not _integer(v[2], 2 if parent else 1, MAX_LOD):
		return []
	var lod := int(v[2])
	if (lod & (lod-1)) != 0 or int(v[0])+lod > MAX_GRID or int(v[1])+lod > MAX_GRID:
		return []
	return [int(v[0]),int(v[1]),lod]

static func _children(p: Array) -> Array:
	var half := int(p[2]) >> 1
	return [[p[0],p[1],half],[p[0],p[1]+half,half],[p[0]+half,p[1],half],[p[0]+half,p[1]+half,half]]

static func _result(ok: bool, reason: String, adopt: bool = false) -> Dictionary:
	return {"ok":ok,"reason":reason,"adopt":adopt}

func configure(max_requests: Variant, max_input_bytes: Variant, max_fine_slots: Variant) -> Dictionary:
	if _configured:
		return _result(false,"already_configured")
	if not _integer(max_requests,0,65536) or not _integer(max_input_bytes,0,MAX_BYTES) or not _integer(max_fine_slots,0,4):
		return _result(false,"invalid_limits")
	_max_requests=int(max_requests)
	_max_bytes=int(max_input_bytes)
	_max_slots=int(max_fine_slots)
	_configured=true
	return _result(true,"configured")

func snapshot() -> Dictionary:
	var visible: Array = []
	if _slot_state == "resident" and _lease.generation == _generation and _lease.parent == _winner:
		visible = _children(_winner)
	return {"winner":_winner.duplicate(),"generation":_generation,"lease":_lease.duplicate(true),
		"slot_state":_slot_state,"reserved_slots":0 if _lease.is_empty() else 4,"inflight":_pending.size(),
		"reserved_input_bytes":_input_bytes,"visible_children":visible}

func choose(candidates: Variant) -> Dictionary:
	if not _configured:
		return _result(false,"not_configured")
	if not candidates is Array or candidates.size() > 4096:
		return _result(false,"invalid_candidates")
	var ranked: Array = []
	var seen: Dictionary = {}
	var current: Array = _winner if _slot_state == "resident" and _lease.generation == _generation and _lease.parent == _winner else []
	for row in candidates:
		if not row is Dictionary or not row.get("eligible") is bool or not _number(row.get("distance"), MAX_NATIVE) or row.distance < 0:
			return _result(false,"invalid_candidate")
		var p := _tile(row.get("parent"),true)
		if p.is_empty():
			return _result(false,"invalid_candidate")
		var key := Vector3i(p[0],p[1],p[2])
		if seen.has(key):
			return _result(false,"duplicate_candidate")
		seen[key]=true
		if row.eligible:
			ranked.append({"parent":p,"distance":float(row.distance),"resident":p==current})
	ranked.sort_custom(func(a: Dictionary,b: Dictionary) -> bool:
		if a.distance != b.distance: return a.distance < b.distance
		if a.resident != b.resident: return a.resident
		for i in range(3):
			if a.parent[i] != b.parent[i]: return a.parent[i] < b.parent[i]
		return false)
	var next: Array = [] if ranked.is_empty() else ranked[0].parent
	var changed := next != _winner
	if changed:
		_winner=next.duplicate()
		_generation+=1
		_permits.clear()
	var order: Array = []
	for row in ranked: order.append(row.parent)
	return {"ok":true,"reason":"ranked","winner":_winner.duplicate(),"generation":_generation,"ranked":order,"changed":changed}

func reserve_group() -> Dictionary:
	if not _configured or _winner.is_empty():
		return _result(false,"no_winner")
	if not _lease.is_empty():
		return _result(false,"lease_busy")
	if _max_slots < 4:
		return _result(false,"slot_budget")
	_serial+=1
	_lease={"id":_serial,"owner":get_instance_id(),"generation":_generation,"parent":_winner.duplicate()}
	_slot_state="building"
	return {"ok":true,"reason":"reserved","lease":_lease.duplicate(true),"children":_children(_winner)}

func begin_request(child: Variant, byte_cost: Variant) -> Dictionary:
	if not _configured or _winner.is_empty():
		return _result(false,"no_winner")
	var t := _tile(child,false)
	if t.is_empty() or t not in _children(_winner):
		return _result(false,"unexpected_child")
	if not _integer(byte_cost,1,MAX_BYTES):
		return _result(false,"invalid_byte_cost")
	if _pending.size() >= _max_requests:
		return _result(false,"request_budget")
	var n := int(byte_cost)
	if n > _max_bytes - _input_bytes:
		return _result(false,"byte_budget")
	for ticket in _pending.values():
		if ticket.generation == _generation and ticket.child == t:
			return _result(false,"duplicate_child_request")
	for ticket in _permits.values():
		if ticket.child == t:
			return _result(false,"duplicate_child_request")
	if not _lease.is_empty() and _lease.generation == _generation and t in _built:
		return _result(false,"duplicate_child_request")
	_serial+=1
	var request := {"id":_serial,"owner":get_instance_id(),"generation":_generation,"parent":_winner.duplicate(),"child":t,"bytes":n}
	_pending[_serial]=request
	_input_bytes+=n
	return {"ok":true,"reason":"dispatched","request":request.duplicate(true)}

func finish_request(request: Variant, observed_bytes: Variant, read_ok: Variant) -> Dictionary:
	if not request is Dictionary or not request.get("id") is int or not _pending.has(request.id) or _pending[request.id] != request:
		return _result(false,"unknown_request")
	if not _integer(observed_bytes,0,MAX_BYTES) or not read_ok is bool:
		return _result(false,"invalid_completion")
	var exact: Dictionary = _pending[request.id]
	_pending.erase(request.id)
	_input_bytes-=exact.bytes
	if exact.generation != _generation or exact.parent != _winner:
		return _result(true,"obsolete_generation")
	if not read_ok:
		return _result(true,"read_failed")
	if int(observed_bytes) != exact.bytes:
		return _result(true,"byte_mismatch")
	_permits[exact.id]=exact
	return _result(true,"build_permit",true)

func record_child(lease: Variant, request: Variant) -> Dictionary:
	if not lease is Dictionary or _lease.is_empty() or lease != _lease or _slot_state != "building" or _lease.generation != _generation:
		return _result(false,"not_current_build")
	if not request is Dictionary or not request.get("id") is int or not _permits.has(request.id) or _permits[request.id] != request or request.child in _built:
		return _result(false,"unknown_build_permit")
	_built.append(_permits[request.id].child.duplicate())
	_permits.erase(request.id)
	return _result(true,"child_built")

func commit_group(lease: Variant) -> Dictionary:
	if not lease is Dictionary or _lease.is_empty() or lease != _lease or _slot_state != "building" or _lease.generation != _generation or _lease.parent != _winner:
		return _result(false,"not_current_build")
	if _built.size() != 4:
		return _result(false,"incomplete_group")
	_slot_state="resident"
	return _result(true,"committed")

func begin_retire(lease: Variant) -> Dictionary:
	if not lease is Dictionary or _lease.is_empty() or lease != _lease or _slot_state == "retiring":
		return _result(false,"unknown_or_retiring_lease")
	_slot_state="retiring"
	if _lease.generation == _generation:
		_generation+=1
		_permits.clear()
	return _result(true,"retiring")

func confirm_released(lease: Variant) -> Dictionary:
	if not lease is Dictionary or _lease.is_empty() or lease != _lease or _slot_state != "retiring":
		return _result(false,"unknown_or_unretired_lease")
	_lease={}
	_built.clear()
	_slot_state="idle"
	return _result(true,"released")
