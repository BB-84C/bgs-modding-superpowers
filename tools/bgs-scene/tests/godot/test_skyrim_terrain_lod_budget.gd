extends SceneTree

const POLICY := "res://skyrim_terrain_lod_budget.gd"
const W := [-32,32,32]
const E := [0,32,32]
var failures: Array[String] = []
var count := 0

func expect(n: String, value: bool) -> void:
	count += 1
	if not value: failures.append(n)

func two(w: int, e: int) -> Array:
	return [{"parent":E,"distance":e,"eligible":true},{"parent":W,"distance":w,"eligible":true}]

func request(p: Variant, child: Array, n: int) -> Dictionary:
	return p.begin_request(child,n).get("request",{})

func ready(p: Variant, lease: Dictionary, child: Array, n: int) -> bool:
	var r := request(p,child,n)
	if r.is_empty(): return false
	return p.finish_request(r,n,true).adopt and p.record_child(lease,r).ok

func fixture(path: String, pin: String) -> Dictionary:
	var raw := FileAccess.get_file_as_bytes(path)
	var h := HashingContext.new()
	h.start(HashingContext.HASH_SHA256)
	h.update(raw)
	if h.finish().hex_encode() != pin: return {}
	var it: Variant = JSON.parse_string(raw.get_string_from_utf8())
	return it if it is Dictionary else {}

func _initialize() -> void:
	var no_device := RenderingServer.get_rendering_device() == null
	if not ResourceLoader.exists(POLICY):
		printerr("missing production LOD budget policy")
		quit(1)
		return
	var s: Variant = load(POLICY)
	if not s is GDScript or not s.can_instantiate():
		printerr("budget policy did not load")
		quit(1)
		return
	var p: Variant = s.new()
	expect("no rendering device",no_device)
	expect("before configure fail closed",not p.choose(two(0,0)).ok)
	expect("limit shape", not p.configure(1,INF,4).ok and not p.configure(1,100,5).ok and p.configure(2,100,4).ok)
	expect("configuration cannot reset ownership", not p.configure(2,100,0).ok)
	var tie: Dictionary = p.choose(two(0,0))
	expect("cold tie uses signed coordinate order",tie.ok and tie.winner==W and tie.changed and tie.generation==1 and tie.ranked==[W,E])
	var lease: Dictionary = p.reserve_group()
	var old: Dictionary = lease.lease
	var kids: Array = lease.children
	expect("four charged building slots before construction",lease.ok and p.snapshot().reserved_slots==4 and p.snapshot().slot_state=="building")
	expect("no second reservation",not p.reserve_group().ok)
	var a := request(p,kids[0],60)
	expect("60 accepted, 41 refused", not a.is_empty() and not p.begin_request(kids[1],41).ok and p.snapshot().reserved_input_bytes==60)
	var b := request(p,kids[1],40)
	expect("exact bytes and count limits", not b.is_empty() and p.snapshot().reserved_input_bytes==100 and not p.begin_request(kids[2],1).ok)
	var wrong := a.duplicate(true); wrong.bytes=1
	expect("forged and unknown request leave charge",not p.finish_request(wrong,1,true).ok and not p.finish_request({},1,true).ok and p.snapshot().inflight==2 and p.snapshot().reserved_input_bytes==100)
	expect("completion may arrive out of order",p.finish_request(b,40,true).adopt and p.record_child(old,b).ok and p.snapshot().reserved_input_bytes==60)
	expect("duplicate finish and completion cannot release twice",not p.finish_request(b,40,true).ok and not p.record_child(old,b).ok and p.snapshot().reserved_input_bytes==60)
	expect("without receipt cannot fabricate build",not p.record_child(old,a).ok and not p.commit_group(old).ok and p.snapshot().visible_children.is_empty())
	expect("observed-byte mismatch refunds exact original charge but cannot build", not p.finish_request(a,59,true).adopt and p.snapshot().reserved_input_bytes==0 and not p.record_child(old,a).ok)
	expect("complete four only",ready(p,old,kids[0],60) and ready(p,old,kids[2],30) and ready(p,old,kids[3],30) and p.commit_group(old).ok and p.snapshot().visible_children==kids)
	expect("committed group cannot double commit",not p.commit_group(old).ok and p.snapshot().reserved_slots==4)
	expect("resident tie retains current generation",p.choose(two(0,0)).winner==W and p.snapshot().generation==1)
	var malformed := two(0,0);malformed.append({"parent":E,"distance":1,"eligible":false})
	expect("malformed rank has no state side effects",not p.choose(malformed).ok and not p.choose([{"parent":E,"distance":NAN,"eligible":true}]).ok and p.snapshot().visible_children==kids)
	expect("closer east wins and coarse fallback before detach",p.choose(two(200,0)).winner==E and p.snapshot().visible_children.is_empty() and p.snapshot().reserved_slots==4 and not p.reserve_group().ok)
	expect("unverified release refused",not p.confirm_released(old).ok and p.snapshot().reserved_slots==4)
	expect("retire not a refund",p.begin_retire(old).ok and not p.begin_retire(old).ok and p.snapshot().slot_state=="retiring" and p.snapshot().reserved_slots==4)
	expect("confirmed release only",p.confirm_released(old).ok and not p.confirm_released(old).ok and p.snapshot().reserved_slots==0)
	var east: Dictionary = p.reserve_group()
	var newest: Dictionary = east.lease
	expect("obsolete release cannot clear new group",not p.confirm_released(old).ok and p.snapshot().reserved_slots==4)
	for child in east.children:
		expect("east live build",ready(p,newest,child,25))
	expect("resident east tie",p.commit_group(newest).ok and p.choose(two(0,0)).winner==E and p.snapshot().generation==2)
	expect("clear requested winner but retain until confirmation",p.choose([]).winner==[] and p.snapshot().visible_children.is_empty() and p.begin_retire(newest).ok and p.confirm_released(newest).ok)
	p.choose(two(0,200))
	var late := request(p, kids[0],65)
	p.choose(two(200,0))
	var late_e := request(p,east.children[0],35)
	expect("stale read stays charged while newer read is allowed",p.snapshot().inflight==2 and p.snapshot().reserved_input_bytes==100)
	expect("late successful bytes release only stale request; no adopt",not p.finish_request(late,65,true).adopt and p.snapshot().inflight==1 and p.snapshot().reserved_input_bytes==35 and not p.finish_request(late,65,true).ok)
	expect("matching failed read releases",not p.finish_request(late_e,35,false).adopt and p.snapshot().inflight==0 and p.snapshot().reserved_input_bytes==0)
	var psmall: Variant = s.new()
	psmall.configure(1,100,3); psmall.choose(two(0,0))
	expect("one group requires exactly four slots",not psmall.reserve_group().ok and psmall.snapshot().reserved_slots==0)
	var argv := OS.get_cmdline_user_args()
	var actual := 0
	if argv.size()==2:
		var pm := fixture(argv[0],"ebd3bb7b2dde2d80d9723918ab57ebcba72199cc3c7df1621af0646a584ab905")
		var cm := fixture(argv[1],"3e042ff58acdee16d90b4b015e169c332cf5ecc53c9c5619f46c326459fb5eac")
		var model: Variant = s.new(); var parent_rows: Array = []; var child_rows: Array = []; var maximum := 0
		for t in pm.get("tiles",[]):
			if [int(t.x),int(t.y),int(t.lod)] in [W,E] and t.status=="admitted": parent_rows.append(t)
		for t in cm.get("tiles",[]):
			if [int(t.parent_xy[0]),int(t.parent_xy[1]),32] not in [W,E] or t.status!="admitted": continue
			var native := FileAccess.get_file_as_bytes(t.stdout_path)
			var diffuse := FileAccess.get_file_as_bytes(t.diffuse.path)
			var h := HashingContext.new(); h.start(HashingContext.HASH_SHA256); h.update(native)
			expect("actual stdout pin",h.finish().hex_encode()==t.stdout_sha256)
			h.start(HashingContext.HASH_SHA256); h.update(diffuse)
			expect("actual diffuse pin",h.finish().hex_encode()==t.diffuse.sha256)
			var bytes := native.size()+diffuse.size(); maximum=maxi(maximum,bytes)
			child_rows.append({"owner":[int(t.parent_xy[0]),int(t.parent_xy[1]),32],"tile":[int(t.x),int(t.y),int(t.lod)],"n":bytes})
		if parent_rows.size()==2 and child_rows.size()==8 and model.configure(2,maximum*2,4).ok:
			for owner in [W,E]:
				model.choose(two(0,200) if owner==W else two(200,0)); var l: Dictionary = model.reserve_group()
				if not l.ok: continue
				for t in child_rows:
					if t.owner==owner and ready(model,l.lease,t.tile,t.n): actual+=1
				expect("actual 4-child group commit",model.commit_group(l.lease).ok and model.snapshot().visible_children.size()==4)
				model.begin_retire(l.lease); model.confirm_released(l.lease)
	expect("actual 8 fixture child byte costs used without writes",actual==8)
	print(JSON.stringify({"ok":failures.is_empty(),"assertions":count,"failures":failures,"no_device":no_device,"actual_children":actual}))
	quit(0 if failures.is_empty() else 1)
