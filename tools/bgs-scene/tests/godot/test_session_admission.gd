extends SceneTree
## CPU/startup IO only. No Runtime instance, package upload, device or GPU query.
## Actual C public methods: load_startup(argv), claim(protected_paths).
const SessionIO = preload("res://scene_session_io.gd")
const Admission = preload("res://scene_json_admission.gd")
const Validation = preload("res://scene_package_validation.gd")
const SceneControl = preload("res://scene_control.gd")
var failures: Array = []
var checks = 0
var json_oracle_probe: Dictionary = {}

func check(value: bool, name: String) -> void:
	checks += 1
	if not value: failures.append(name)

func stop(message: String) -> void:
	print(JSON.stringify({"ok":false,"setup_error":message,"checks":checks,"failures":failures}))
	quit(1)

func _oracle_domain(path: String) -> Array:
	# Domain belongs to the compared JSON field, not its incidental Variant tag.
	var integers={"/bytes":[1,65536],"/sequence":[1,100000],"/next_sequence":[2,100001],
		"/state_revision":[0,9007199254740991],"/scene/revision":[1,9007199254740991],
		"/result/state_revision":[0,9007199254740991],"/result/next_sequence":[2,100001],
		"/result/session_output_bytes_before_response":[0,9007199254740991]}
	if integers.has(path): return ["integer",integers[path][0],integers[path][1]]
	var parts=path.split("/",false)
	if parts.size()==4 and parts[0]=="result" and parts[1]=="adopted_state" and parts[2]=="camera" and parts[3]=="span": return ["f32"]
	if parts.size()==5 and parts[0]=="result" and parts[1]=="adopted_state":
		if parts[2]=="camera" and parts[3] in ["eye","look_at","up"] and parts[4] in ["0","1","2"]: return ["f32"]
		if parts[2]=="placements" and not parts[3].is_empty() and parts[4] in ["0","1","2","3","4","5","6","7","8","9","10","11","12","13","14","15"]: return ["f32"]
	return []

func _oracle_number(value: Variant, domain: Array) -> bool:
	if typeof(value) not in [TYPE_INT,TYPE_FLOAT] or domain.is_empty(): return false
	# Prevent lossy int->double equality; counts use the JSON exact-integer domain.
	if typeof(value)==TYPE_INT and (value < -9007199254740991 or value > 9007199254740991): return false
	if not is_finite(value): return false
	if domain[0]=="integer": return value>=domain[1] and value<=domain[2] and value==floor(value)
	if abs(value)>3.4028234663852886e38: return false
	# Eligibility check ONLY: never round either comparison operand into agreement.
	var stored=PackedFloat32Array([float(value)])
	return is_finite(stored[0]) and stored[0]==value

func _json_equal(left: Variant, right: Variant, path: String = "") -> bool:
	var a=typeof(left); var b=typeof(right)
	if a in [TYPE_INT,TYPE_FLOAT] or b in [TYPE_INT,TYPE_FLOAT]:
		var domain=_oracle_domain(path)
		return _oracle_number(left,domain) and _oracle_number(right,domain) and left==right
	if a!=b: return false
	if a==TYPE_DICTIONARY:
		if left.size()!=right.size(): return false
		for key in right:
			if typeof(key) not in [TYPE_STRING,TYPE_STRING_NAME]: return false
		for key in left:
			if typeof(key) not in [TYPE_STRING,TYPE_STRING_NAME] or not right.has(key): return false
			var child=path+"/"+String(key).replace("~","~0").replace("/","~1")
			if not _json_equal(left[key],right[key],child): return false
		return true
	if a==TYPE_ARRAY:
		if left.size()!=right.size(): return false
		for i in range(left.size()):
			if not _json_equal(left[i],right[i],path+"/"+str(i)): return false
		return true
	return a in [TYPE_NIL,TYPE_BOOL,TYPE_STRING] and left==right

func _legacy_all_string_keys(value: Variant) -> bool:
	# Diagnostic of the former member-name guard, not a second value oracle.
	if typeof(value)==TYPE_DICTIONARY:
		for key in value:
			if typeof(key)!=TYPE_STRING or not _legacy_all_string_keys(value[key]): return false
	elif typeof(value)==TYPE_ARRAY:
		for child in value:
			if not _legacy_all_string_keys(child): return false
	return true

func _camera_key_types(value: Variant) -> Dictionary:
	if not value is Dictionary or not value.get("result") is Dictionary: return {}
	var result=value["result"]
	if not result.get("adopted_state") is Dictionary: return {}
	var adopted=result["adopted_state"]
	if not adopted.get("camera") is Dictionary: return {}
	var types: Dictionary = {}
	for key in adopted["camera"]:
		if typeof(key) in [TYPE_STRING,TYPE_STRING_NAME]: types[String(key)]=type_string(typeof(key))
		else: types["<invalid member-name type>"]=type_string(typeof(key))
	return types

func _test_json_oracle() -> void:
	var native={"ok":true,"sequence":7,"next_sequence":8,"state_revision":0,"request_id":"r","request_sha256":"a".repeat(64),
		"scene":{"revision":1},"result":{"state_revision":0,"next_sequence":8,"session_output_bytes_before_response":1768,
		"adopted_state":{"camera":{"eye":[5.0,-7.0,4.0],"look_at":[0.0,0.0,0.0],"up":[0.0,0.0,1.0],"span":8.0},
		"placements":{"target":[1.0,0.0,0.0,1.25,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0]}}}}
	var decoded=Admission.new().admit(JSON.stringify(native,"",true,true).to_utf8_buffer(),65536)
	check(decoded.ok and _json_equal(decoded.get("value"),native),"JSON oracle exact semantic roundtrip")
	if decoded.ok:
		json_oracle_probe={"producer_sequence_type":typeof(native.sequence),"parsed_sequence_type":typeof(decoded.value.sequence),
			"native_dictionary_equal":decoded.value==native,"semantic_equal":_json_equal(decoded.value,native)}
	var original_pin={"path":"owned/source.json","bytes":1091,"sha256":"a".repeat(64)}
	var parsed_pin={"path":"owned/source.json","bytes":1091.0,"sha256":"a".repeat(64)}
	check(_json_equal(original_pin,parsed_pin),"JSON oracle integral pin count ignores only number tag")
	var wrong: Dictionary = {}
	for value in [1091.25,true,"1091",NAN,INF,0,9007199254740992]:
		wrong=parsed_pin.duplicate(true); wrong.bytes=value
		check(not _json_equal(original_pin,wrong),"JSON oracle rejects invalid/wrong pin count")
	wrong=parsed_pin.duplicate(true); wrong.path="owned/other.json"
	check(not _json_equal(original_pin,wrong),"JSON oracle keeps exact pin path")
	wrong=parsed_pin.duplicate(true); wrong.sha256="b".repeat(64)
	check(not _json_equal(original_pin,wrong),"JSON oracle keeps exact pin SHA")
	wrong=parsed_pin.duplicate(true); wrong["extra"]=false
	check(not _json_equal(original_pin,wrong),"JSON oracle rejects extra object key")
	wrong=parsed_pin.duplicate(true); wrong.erase("sha256")
	check(not _json_equal(original_pin,wrong),"JSON oracle rejects missing object key")
	for field in ["sequence","next_sequence","state_revision"]:
		wrong=native.duplicate(true); wrong[field]=float(native[field])+0.25
		check(not _json_equal(native,wrong),"JSON oracle rejects fractional response counter")
	wrong=native.duplicate(true); wrong.ok=1
	check(not _json_equal(native,wrong),"JSON oracle bool is not number")
	wrong=native.duplicate(true); wrong.request_id=true
	check(not _json_equal(native,wrong),"JSON oracle string is not bool")
	wrong=native.duplicate(true); wrong.result.adopted_state.camera.eye[0]=5.000000476837158
	check(not _json_equal(native,wrong),"JSON oracle rejects one-f32-ULP value change without epsilon")
	wrong=native.duplicate(true); wrong.result.adopted_state.placements.target.append(0.0)
	check(not _json_equal(native,wrong),"JSON oracle retains exact array shape")
	check(not _json_equal(0.1,0.1,"/result/adopted_state/camera/span"),"JSON oracle does not round non-f32 values into equality")
	check(not _json_equal(1,1.0,"/undeclared"),"JSON oracle rejects undeclared numeric domain")
	# Mirror SceneControl._camera's actual producer path: vector bracket writes,
	# then a FRESH named assignment. A literal "span" key would miss this case.
	var producer_camera: Dictionary = {}
	for key in ["eye","look_at","up"]: producer_camera[key]=native.result.adopted_state.camera[key].duplicate()
	producer_camera.span=8.0
	var dot_producer=native.duplicate(true)
	dot_producer.result.adopted_state["camera"]=producer_camera
	var dot_decoded=Admission.new().admit(JSON.stringify(dot_producer,"",true,true).to_utf8_buffer(),65536)
	check(dot_decoded.ok and _json_equal(dot_decoded.get("value"),dot_producer),"JSON oracle accepts fresh dot-inserted span member name")
	check(_camera_key_types(dot_producer).get("span")=="StringName","JSON oracle selftest actually covers named-assignment key path")
	check(not _legacy_all_string_keys(dot_producer),"JSON oracle counterfactual legacy String-only member guard rejects producer")
	wrong=dot_producer.duplicate(true); wrong.result.adopted_state.camera.span=9.0
	check(not _json_equal(dot_decoded.get("value"),wrong),"JSON oracle rejects wrong valid-f32 dot span value9")
	for value in ["8",true]:
		wrong=dot_producer.duplicate(true); wrong.result.adopted_state.camera.span=value
		check(not _json_equal(dot_decoded.get("value"),wrong),"JSON oracle rejects dot span string/bool")
	wrong=dot_producer.duplicate(true); wrong.result.adopted_state.camera.erase("span"); wrong.result.adopted_state.camera.spans=8.0
	check(not _json_equal(dot_decoded.get("value"),wrong),"JSON oracle keeps exact span member name, not spans")
	wrong=dot_producer.duplicate(true); wrong.result.adopted_state.camera.erase("span")
	check(not _json_equal(dot_decoded.get("value"),wrong),"JSON oracle keeps missing dot member rejection")
	wrong=dot_producer.duplicate(true); wrong.result.adopted_state.camera.extra=8.0
	check(not _json_equal(dot_decoded.get("value"),wrong),"JSON oracle keeps extra dot member rejection")
	check(not _json_equal({8:false},{"8":false}),"JSON oracle does not stringify integer member names")
	check(not _json_equal(StringName("scalar"),"scalar"),"JSON oracle does not allow StringName scalar as String value")

func read_pin(pin: Dictionary) -> PackedByteArray:
	var v = Validation.new()
	if pin.size()!=3 or not pin.has("path") or not pin.has("bytes") or not pin.has("sha256"): return PackedByteArray()
	if typeof(pin.path)!=TYPE_STRING or not v.hash_string(pin.sha256,"$test_pin/sha256"): return PackedByteArray()
	if not _oracle_number(pin.bytes,["integer",1,65536]): return PackedByteArray()
	if not v._guard_absolute(pin.path,"file"): return PackedByteArray()
	var file = FileAccess.open(pin.path,FileAccess.READ)
	if file==null: return PackedByteArray()
	if file.get_length()!=int(pin.bytes): file.close(); return PackedByteArray()
	var raw=file.get_buffer(int(pin.bytes)); var after=file.get_length(); file.close()
	if raw.size()!=int(pin.bytes) or after!=int(pin.bytes) or v.sha(raw)!=pin.sha256: return PackedByteArray()
	return raw

func _initialize() -> void:
	call_deferred("_tests")

func state_only(model: RefCounted) -> Dictionary:
	var observed=model.snapshot()
	return {"camera":observed.camera.duplicate(true),"placements":observed.placements.duplicate(true),
		"draw_worlds":observed.draw_worlds.duplicate(true),"state_revision":observed.state_revision}

func publish_request(io: RefCounted, sequence: int, raw: PackedByteArray) -> bool:
	# Tests act as the single caller, publishing real files in this freshly owned
	# IO session. Never modify/remove an existing request or use opaque IDs as paths.
	var final=io.output.path_join("requests/%08d.json"%sequence)
	var pending=io.output.path_join("requests/.%08d.json.pending"%sequence)
	if FileAccess.file_exists(final) or DirAccess.dir_exists_absolute(final) or FileAccess.file_exists(pending): return false
	var file=FileAccess.open(pending,FileAccess.WRITE)
	if file==null: return false
	file.store_buffer(raw); file.flush(); var write_error=file.get_error(); file.close()
	if write_error!=OK or FileAccess.get_sha256(pending)!=Validation.new().sha(raw): return false
	return DirAccess.rename_absolute(pending,final)==OK

func get_bytes(sequence: int, scene: Dictionary, operation: String = "state.get") -> PackedByteArray:
	return JSON.stringify({"schema":"bgs-scene-godot-control/v1","session_id":"synthetic-startup",
		"sequence":sequence,"request_id":"get-%d"%sequence,"scene":scene,"op":operation,"payload":{}},"",true,true).to_utf8_buffer()

func check_response_file(io: RefCounted, sequence: int, result: Dictionary) -> void:
	var relative="responses/%08d.json"%sequence
	var published=io.publish_json(relative,result)
	check(published,"IO integration response %d published"%sequence)
	if not published: return
	var path=io.output.path_join(relative)
	var expected_raw=JSON.stringify(result,"",true,true).to_utf8_buffer()
	var descriptor={"path":path,"bytes":expected_raw.size(),"sha256":Validation.new().sha(expected_raw)}
	var loaded=read_pin(descriptor)
	var actual=Admission.new().admit(loaded,65536)
	if sequence in [7,8]:
		# One concise line in the SAME run, before the assertion. These are actual
		# producer/decoded key tags, not reconstructed historical observations.
		print(JSON.stringify({"diagnostic":"session_json_member_keys","sequence":sequence,
			"bytes_equal":loaded==expected_raw,"admission_ok":actual.ok,
			"producer_camera_key_types":_camera_key_types(result),"decoded_camera_key_types":_camera_key_types(actual.get("value")),
			"legacy_all_string_keys":_legacy_all_string_keys(result) and _legacy_all_string_keys(actual.get("value")),
			"semantic_equal":actual.ok and _json_equal(actual.get("value"),result)},"",true,true))
	check(loaded==expected_raw and actual.ok and _json_equal(actual.get("value"),result),"IO integration response %d actual file bytes/JSON"%sequence)

func io_control_integration(io: RefCounted) -> void:
	# The startup fixture provides legal limits, not a private model patch.
	check(io.limits.max_request_bytes==512 and io.limits.max_response_bytes==4096,"integration uses startup limits 512/4096")
	var matrix=[1,0,0,1.25,0,1,0,0,0,0,1,0,0,0,0,1]
	var surface=[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]
	var scene={"dataset_id":"synthetic-io","revision":1,"entry_sha256":"a".repeat(64)}
	var initial={"camera":{"eye":[5,-7,4],"look_at":[0,0,0],"up":[0,0,1],"span":8},"placements":{"target":matrix}}
	var draws=[{"draw_id":"draw-target","instance_id":"target","surface_id":"surface","source_world":surface}]
	var model=SceneControl.new()
	var configured=model.configure("synthetic-startup",scene,initial,draws,io.limits.duplicate(true))
	check(configured.get("ok",false),"IO integration actual Control.configure")
	if not configured.get("ok",false): return
	var before=state_only(model)
	var oversize=PackedByteArray(); oversize.resize(int(io.limits.max_request_bytes)+1); oversize.fill(120)
	if not publish_request(io,1,oversize): check(false,"oversize owned request publication"); return
	var found=io.next_file(1)
	check(found.get("found",false) and not found.get("terminal",false),"oversize formal file discovered recoverably")
	check(found.get("sha256")==null,"oversize unread bytes have null digest, not empty-string or SHA(empty)")
	check(found.get("error",{}).get("code")=="max_request_bytes" and found.get("raw",PackedByteArray()).is_empty(),"oversize preallocation IO error with no fabricated content")
	var prepared=model.prepare(found.get("raw",PackedByteArray()),1)
	# Exact B/C agreement: trusted-worker IO rejection, retaining IO detail;
	# this is not a second user-request API and never pretends bytes were read.
	prepared=SessionIO.request_io_rejection(prepared,found.get("error",{}))
	check(prepared.action=="reject" and prepared.request_id==null and prepared.request_sha256==null and prepared.error.get("code")=="request_io_admission","actual C helper constructs only agreed internal IO rejection")
	check(not prepared.error.detail.is_empty() and not prepared.ok,"IO error detail retained in internal rejection")
	var wrong=prepared.duplicate(true); wrong.error.code="not-an-internal-io-error"
	var denied=model.commit(wrong,{"status":"rejected","error":wrong.error})
	check(denied.get("status")=="error" and model.snapshot().next_sequence==1,"null digest cannot be used for another rejection kind")
	denied=model.commit(prepared,{"status":"completed","error":{}})
	check(denied.get("status")=="error" and model.snapshot().next_sequence==1,"null digest cannot be committed completed")
	var result=model.commit(prepared,{"status":"rejected","error":prepared.error})
	check(result.get("status")=="rejected" and result.get("next_sequence")==2 and result.get("request_sha256")==null and result.get("request_id")==null,"oversize internal rejected commit consumes exact ordinal with null ID/digest")
	check(state_only(model)==before,"oversize IO rejection preserves adopted state/worlds/revision")
	check_response_file(io,1,result)
	var duplicate=model.commit(prepared,{"status":"rejected","error":prepared.error})
	check(duplicate.get("status")=="error" and model.snapshot().next_sequence==2,"IO rejection commits exactly once")
	# This is an actual next-file request, not an array passed directly to Control.
	var raw=get_bytes(2,scene)
	if not publish_request(io,2,raw): check(false,"next valid owned get publication"); return
	found=io.next_file(2)
	check(found.get("error",{}).is_empty() and found.get("sha256")==Validation.new().sha(raw),"next get read complete with actual digest")
	prepared=model.prepare(found.get("raw",PackedByteArray()),2)
	check(prepared.ok and prepared.action=="state.get","next get prepares after IO rejection")
	result=model.commit(prepared,{"status":"completed","error":{}})
	check(result.get("status")=="completed" and result.get("next_sequence")==3,"next valid get commits and advances")
	check(state_only(model)==before,"next get observes identical adopted state/revision")
	check_response_file(io,2,result)
	# Fully read malformed input is different: retain the real nonempty digest.
	var malformed="{".to_utf8_buffer()
	if not publish_request(io,3,malformed): check(false,"malformed owned request publication"); return
	found=io.next_file(3)
	check(found.get("error",{}).is_empty() and found.get("sha256")==Validation.new().sha(malformed),"fully read malformed file retains actual digest")
	prepared=model.prepare(found.get("raw",PackedByteArray()),3)
	check(not prepared.ok and prepared.request_sha256==Validation.new().sha(malformed),"malformed prepare is not unhashable IO sentinel")
	result=model.commit(prepared,{"status":"rejected","error":prepared.error})
	check(result.get("status")=="rejected" and result.get("request_sha256")==Validation.new().sha(malformed) and result.get("next_sequence")==4,"malformed rejected commit retains digest and advances")
	check(state_only(model)==before,"malformed rejection leaves state/revision intact")
	check_response_file(io,3,result)
	raw=get_bytes(4,scene)
	if not publish_request(io,4,raw): check(false,"post-malformed valid get publication"); return
	found=io.next_file(4); prepared=model.prepare(found.get("raw",PackedByteArray()),4)
	check(found.get("error",{}).is_empty() and prepared.ok,"post-malformed next actual get admitted")
	result=model.commit(prepared,{"status":"completed","error":{}})
	check(result.get("status")=="completed" and result.get("next_sequence")==5 and state_only(model)==before,"both error paths recover with identical actual state/revision")
	check_response_file(io,4,result)
	# Deterministic unreadable-as-a-file negative: an ordinary owned directory at
	# the formal filename. No ACL edits, foreign path, reparse trick or OS handle.
	var unreadable=io.output.path_join("requests/%08d.json"%5)
	if DirAccess.make_dir_absolute(unreadable)!=OK: check(false,"owned unreadable request directory creation"); return
	found=io.next_file(5)
	check(found.get("found",false) and not found.get("terminal",false) and not found.get("error",{}).is_empty(),"formal directory is consumed IO rejection, not missing request")
	check(found.get("sha256")==null and found.get("raw",PackedByteArray()).is_empty(),"unreadable formal leaf has null digest and no bytes")
	prepared=model.prepare(found.get("raw",PackedByteArray()),5)
	prepared=SessionIO.request_io_rejection(prepared,found.get("error",{}))
	result=model.commit(prepared,{"status":"rejected","error":prepared.error})
	check(result.get("status")=="rejected" and result.get("next_sequence")==6 and result.get("request_sha256")==null,"unreadable IO rejection commits once with unavailable digest")
	check(state_only(model)==before,"unreadable rejection preserves actual state/revision")
	check_response_file(io,5,result)
	raw=get_bytes(6,scene)
	if not publish_request(io,6,raw): check(false,"post-unreadable valid get publication"); return
	found=io.next_file(6); prepared=model.prepare(found.get("raw",PackedByteArray()),6)
	check(found.get("error",{}).is_empty() and prepared.ok,"valid get read after unreadable leaf")
	result=model.commit(prepared,{"status":"completed","error":{}})
	check(result.get("status")=="completed" and result.get("next_sequence")==7 and state_only(model)==before,"unreadable rejection recovery preserves state/revision")
	check_response_file(io,6,result)
	# C's actual pure response_record/measure_response seam. These are complete
	# CPU candidate records, with explicitly SYNTHETIC members, not GPU readback.
	for sequence in [7,8]:
		var operation="state.get" if sequence==7 else "session.close"
		raw=get_bytes(sequence,scene,operation)
		if not publish_request(io,sequence,raw): check(false,"low-budget owned request publication"); return
		found=io.next_file(sequence); prepared=model.prepare(found.get("raw",PackedByteArray()),sequence)
		check(found.get("error",{}).is_empty() and prepared.ok and prepared.action==operation,"low-budget actual get/close file admitted")
		var before_candidate=model.snapshot().duplicate(true)
		var base={"ok":true,"status":"completed","error":{},"sequence":sequence,"request_id":prepared.request_id,
			"request_sha256":prepared.request_sha256,"state_revision":before_candidate.state_revision,"next_sequence":sequence+1}
		var state_result={"adopted_state":{"camera":before_candidate.camera,"placements":before_candidate.placements},
			"members":{"scope":"SYNTHETIC CPU only, not runtime member observation"}}
		var candidate=SessionIO.response_record(base,"synthetic-startup",scene,state_result,io.written_bytes)
		var admission=SessionIO.measure_response(candidate,int(io.limits.max_response_bytes),int(io.limits.max_response_bytes))
		var encoded=JSON.stringify(candidate,"",true,true).to_utf8_buffer()
		check(admission.get("ok",false) and admission.response_bytes==encoded.size() and admission.raw==encoded,"complete actual get/close candidate fits legal4096, no universal16384 floor")
		check(admission.reserved_bytes==encoded.size()+4096,"candidate exact serialized bytes plus final reserve")
		check(model.snapshot()==before_candidate,"response candidate admission is pure before commit")
		var large=state_result.duplicate(true); large.members["oversize_probe"]="x".repeat(8192)
		var too_large=SessionIO.response_record(base,"synthetic-startup",scene,large,io.written_bytes)
		var rejected=SessionIO.measure_response(too_large,4096,4096)
		check(not rejected.get("ok",true) and rejected.error.get("code")=="max_response_bytes" and rejected.response_bytes>4096 and rejected.raw.is_empty(),"large complete candidate rejected before state commit, not truncated")
		check(model.snapshot()==before_candidate and state_only(model)==before,"oversize candidate admission changes no model state/revision/sequence")
		result=model.commit(prepared,{"status":"completed","error":{}})
		var actual=SessionIO.response_record(result,"synthetic-startup",scene,state_result,io.written_bytes)
		check(actual==candidate,"actual committed get/close response equals preadmitted candidate")
		check_response_file(io,sequence,actual)
		check(state_only(model)==before,"low-budget get/close keeps adopted state/revision")
	check(model.snapshot().closed and model.snapshot().next_sequence==9,"legal low-budget close completes model without renderer/process lifecycle")

func _publish_bounded_response(io: RefCounted, sequence: int, record: Dictionary, request_pin: Dictionary, context: String) -> bool:
	var cap=int(io.limits.max_response_bytes)
	var encoded=JSON.stringify(record,"",true,true).to_utf8_buffer()
	check(encoded.size()<cap,context+": COMPLETE response bytes strictly below legal cap")
	var measured=SessionIO.measure_response(record,cap,cap)
	check(measured.get("ok",false) and measured.raw==encoded and measured.response_bytes==encoded.size(),context+": actual serializer admission, no truncated diagnostic")
	var path_bytes=0; var path_budget=0
	if record.status=="rejected":
		check(record.error is Dictionary and not record.error.is_empty(),context+": genuine rejection error retained")
		if not record.error is Dictionary or record.error.is_empty(): return false
		check(record.error.get("path") is String and record.error.get("code") is String and not str(record.error.get("code","")).is_empty(),context+": actual error path/code types")
		if not record.error.get("path") is String: return false
		var empty_path=record.duplicate(true); empty_path.error["path"]=""
		var other_bytes=JSON.stringify(empty_path,"",true,true).to_utf8_buffer().size()
		path_bytes=JSON.stringify(record.error.path,"",true,true).to_utf8_buffer().size()
		# Dynamic encoded-path allowance derived from THIS actual wrapper. No
		# guessed error name/path length, no raw Unicode-character budget.
		path_budget=cap-other_bytes+2
		check(path_bytes<path_budget,context+": actual encoded error path fits remaining complete-wrapper budget")
	if encoded.size()>=cap or not measured.get("ok",false): return false
	var relative="responses/%08d.json"%sequence
	var published=io.publish_json(relative,record)
	check(published,context+": actual immutable response publication")
	if not published: return false
	var descriptor={"path":io.output.path_join(relative),"bytes":encoded.size(),"sha256":Validation.new().sha(encoded)}
	var loaded=read_pin(descriptor)
	var parsed=Admission.new().admit(loaded,65536)
	check(loaded==encoded and parsed.ok and _json_equal(parsed.get("value"),record),context+": published bytes/hash/strict JSON/qualified oracle")
	check(io.error.is_empty(),context+": recoverable model rejection did not poison IO or cause terminal publication")
	print(JSON.stringify({"diagnostic":"bounded_rejection_wire","case":context,"sequence":sequence,
		"request_pin":request_pin,"response_pin":descriptor,"response_bytes":encoded.size(),"response_limit":cap,
		"encoded_error_path_bytes":path_bytes,"dynamic_encoded_path_budget":path_budget,
		"state_revision":record.state_revision,"next_sequence":record.next_sequence},"",true,true))
	return loaded==encoded and parsed.ok and _json_equal(parsed.get("value"),record)

func bounded_rejection_integration(io: RefCounted, recipe: Dictionary) -> void:
	check(io.limits.max_request_bytes==65536 and io.limits.max_response_bytes==49152,"large rejection limits come from separate legal startup")
	check(recipe.ready_reference_bytes==33522 and recipe.ready_reference_bytes<io.limits.max_response_bytes,"actual06 Mixed ready byte-count reference fits selected cap; metadata only")
	check(not FileAccess.file_exists(io.output.path_join("ready.json")),"large rejection fixture does not fabricate renderer-ready/native evidence")
	var matrix=[1,0,0,1.25,0,1,0,0,0,0,1,0,0,0,0,1]
	var surface=[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]
	var scene={"dataset_id":"synthetic-io","revision":1,"entry_sha256":"a".repeat(64)}
	var initial={"camera":{"eye":[5,-7,4],"look_at":[0,0,0],"up":[0,0,1],"span":8},"placements":{"target":matrix}}
	var draws=[{"draw_id":"draw-target","instance_id":"target","surface_id":"surface","source_world":surface}]
	var model=SceneControl.new()
	var configured=model.configure(io.startup.session_id,scene,initial,draws,io.limits.duplicate(true))
	check(configured.get("ok",false),"large rejection actual model configure")
	if not configured.get("ok",false): return
	var before=state_only(model); var sequence=1
	for item in recipe.requests:
		var key=""
		if item.kind=="ascii": key=String.chr(int(item.codepoint)).repeat(int(item.repeat))
		else: key=(String.chr(int(item.escape_codepoint))+String.chr(int(item.unicode_codepoint))).repeat(int(item.repeat))
		var context="bounded-rejection/"+str(item.kind)
		var placements: Dictionary = {}; placements[key]=matrix.duplicate()
		var raw=JSON.stringify({"schema":"bgs-scene-godot-control/v1","session_id":io.startup.session_id,
			"sequence":sequence,"request_id":"large-%s-%d"%[item.kind,sequence],"scene":scene,"op":"state.apply",
			"payload":{"expected_state_revision":0,"placements":placements}},"",true,true).to_utf8_buffer()
		check(raw.size()<=int(io.limits.max_request_bytes),context+": valid full envelope is below request cap")
		check(JSON.stringify(key,"",true,true).to_utf8_buffer().size()>int(io.limits.max_response_bytes),context+": reflecting encoded member name alone would overflow response cap")
		if item.kind=="ascii": check(key.to_utf8_buffer().size()==50000,context+": exact50000 ASCII member bytes")
		else: check(key.to_utf8_buffer().size()<49152,context+": raw UTF8 fits but escaped JSON member exceeds response cap")
		if raw.size()>int(io.limits.max_request_bytes): return
		if not publish_request(io,sequence,raw): check(false,context+": owned formal request publication"); return
		var request_pin={"path":io.output.path_join("requests/%08d.json"%sequence),"bytes":raw.size(),"sha256":Validation.new().sha(raw)}
		var found=io.next_file(sequence)
		check(found.get("found",false) and found.get("error",{}).is_empty() and found.get("raw")==raw and found.get("sha256")==request_pin.sha256,context+": actual IO fully reads original bytes/hash, not IO-admission sentinel")
		var prepared=model.prepare(found.get("raw",PackedByteArray()),sequence)
		check(not prepared.ok and not prepared.error.is_empty() and prepared.request_sha256==request_pin.sha256 and prepared.request_id=="large-%s-%d"%[item.kind,sequence],context+": actual model rejection with original ID/hash")
		check(state_only(model)==before,context+": prepare leaves actual adopted state/revision unchanged")
		if prepared.ok or prepared.error.is_empty(): return
		var result=model.commit(prepared,{"status":"rejected","error":prepared.error})
		check(result.get("status")=="rejected" and result.get("next_sequence")==sequence+1 and result.get("state_revision")==0,context+": exact-once recoverable rejected commit")
		check(result.get("request_sha256")==request_pin.sha256 and state_only(model)==before,context+": commit retains actual hash/state/revision")
		var record=SessionIO.response_record(result,io.startup.session_id,scene,{},io.written_bytes)
		if not _publish_bounded_response(io,sequence,record,request_pin,context): return
		var duplicate=model.commit(prepared,{"status":"rejected","error":prepared.error})
		check(duplicate.get("status")=="error" and model.snapshot().next_sequence==sequence+1,context+": duplicate commit never consumes twice")
		sequence+=1
		raw=get_bytes(sequence,scene)
		if not publish_request(io,sequence,raw): check(false,context+": next formal get publication"); return
		request_pin={"path":io.output.path_join("requests/%08d.json"%sequence),"bytes":raw.size(),"sha256":Validation.new().sha(raw)}
		found=io.next_file(sequence); prepared=model.prepare(found.get("raw",PackedByteArray()),sequence)
		check(found.get("error",{}).is_empty() and found.get("sha256")==request_pin.sha256 and prepared.ok and prepared.action=="state.get",context+": next actual get remains admissible")
		result=model.commit(prepared,{"status":"completed","error":{}})
		check(result.get("status")=="completed" and result.get("next_sequence")==sequence+1 and state_only(model)==before,context+": next get reads same actual adopted state/revision")
		var observed=model.snapshot()
		var state_result={"adopted_state":{"camera":observed.camera.duplicate(true),"placements":observed.placements.duplicate(true)},
			"members":{"scope":"SYNTHETIC CPU state only; no renderer/member/RID observation"}}
		record=SessionIO.response_record(result,io.startup.session_id,scene,state_result,io.written_bytes)
		if not _publish_bounded_response(io,sequence,record,request_pin,context+"/next-get"): return
		sequence+=1
	check(sequence==5 and model.snapshot().next_sequence==5 and not model.snapshot().closed and state_only(model)==before,"both encoded-key rejection pipelines complete without terminal/error or state drift")

func _oversize_ready(io: RefCounted) -> void:
	var places := {}
	for i in range(200): places["fixture-%03d"%i] = [1,0,0,i,0,1,0,0,0,0,1,0,0,0,0,1]
	var full := {"schema":"synthetic-ready-test", "session_id":"synthetic-startup", "worker_pid":42,
		"startup_pin":io.startup_pin,"scene":{},"device":{},"state_revision":0,"next_sequence":1,
		"control_limits":io.limits,"initial_state":{"placements":places},"members":{"nodes_count":205},
		"setup":{"uploads":[{"mip_source":"level0-only-truncated-source"}]},"sources":[]}
	var bytes := JSON.stringify(full,"",true,true).to_utf8_buffer()
	check(bytes.size()>int(io.limits.max_response_bytes),"overflow fixture must exceed the actual wire limit")
	check(io.publish_ready(full),"oversized ready becomes a pinned sidecar without changing its roster")
	if not io.published.has("ready.json"): return
	var record = JSON.parse_string(FileAccess.get_file_as_string(io.output.path_join("ready.json")))
	check(io.published["ready.json"].bytes<=int(io.limits.max_response_bytes),"bounded ready summary")
	check(record.ready_summary.instances==200 and record.ready_summary.draws==205,"ready summary counts")
	check(record.ready_summary.degraded_reasons["level0-only-truncated-source"]==1,"ready degradation tally")
	check(record.ready_summary.instance_sample.size()==8,"bounded instance details")
	check(read_pin(record.ready_details)==bytes,"full ready roster survives byte-for-byte")

func _tests() -> void:
	if OS.get_name()!="Windows": stop("qualified managed-local startup IO is Windows only"); return
	_test_json_oracle()
	var args=OS.get_cmdline_user_args()
	if args.size()!=6 or args[0]!="--fixture" or args[2]!="--fixture-bytes" or args[4]!="--fixture-sha256":
		stop("exact fixture pin trio required"); return
	var length=Admission.new().admit(args[3].to_utf8_buffer(),32)
	if not length.ok: stop("invalid fixture byte count"); return
	var raw=read_pin({"path":args[1],"bytes":length.value,"sha256":args[5]})
	var parsed=Admission.new().admit(raw,65536)
	if not parsed.ok or not parsed.value is Dictionary: stop("fixture bytes/hash/JSON admission failed"); return
	var fixture=parsed.value
	if fixture.get("schema")!="bgs-scene-session-admission-fixture/v1": stop("wrong fixture schema"); return
	var wrong_pin=fixture.witness.duplicate(true); wrong_pin.bytes=float(wrong_pin.bytes)+0.25
	check(read_pin(wrong_pin).is_empty(),"pin reader rejects fractional count before int conversion")
	wrong_pin=fixture.witness.duplicate(true); wrong_pin.bytes=true
	check(read_pin(wrong_pin).is_empty(),"pin reader rejects bool count")
	wrong_pin=fixture.witness.duplicate(true); wrong_pin.sha256="0".repeat(64)
	check(read_pin(wrong_pin).is_empty(),"pin reader rejects wrong actual file SHA")
	var work=str(fixture.work_root).replace("\\","/").trim_suffix("/")
	# Parent-provided work is itself guarded before any test can call claim().
	if not Validation.new()._guard_absolute(work,"directory") or work.length()<=3: stop("owned fixture work root required"); return
	for row in fixture.cases:
		var io=SessionIO.new()
		var loaded=io.load_startup(PackedStringArray(row.argv))
		check(loaded==row.load_ok,row.name+": load_startup expected result")
		check(not io.owned,row.name+": loading does not claim output")
		if not row.load_ok:
			check(not io.error.is_empty(),row.name+": explicit load rejection")
			continue
		if not loaded: continue
		check(_json_equal(io.startup_pin,row.startup_pin),row.name+": actual startup pin")
		check(io.capture_preflight.planned_images==4,row.name+": unchanged conservative preflight")
		if row.claim_ok==null: continue
		var claimed=io.claim([fixture.inputs])
		check(claimed==row.claim_ok,row.name+": fresh/protected output admission")
		if claimed:
			check(io.output.replace("\\","/").begins_with(work+"/"),row.name+": inside declared work")
			for leaf in ["requests","responses","captures"]:
				check(DirAccess.dir_exists_absolute(io.output.path_join(leaf)),row.name+": fixed child "+leaf)
			check(not FileAccess.file_exists(io.output.path_join("ready.json")),row.name+": startup IO is not renderer ready")
			if row.name==fixture.bounded_rejection.startup_case: bounded_rejection_integration(io,fixture.bounded_rejection)
			else:
				io_control_integration(io)
				_oversize_ready(io)
			var second=SessionIO.new()
			check(second.load_startup(PackedStringArray(row.argv)),row.name+": second load remains read-only")
			check(not second.claim([fixture.inputs]),row.name+": existing leaf never overwritten")
		else: check(not io.error.is_empty(),row.name+": explicit ownership rejection")
	check(not read_pin(fixture.witness).is_empty(),"preexisting witness bytes/SHA unchanged")
	print(JSON.stringify({"ok":failures.is_empty(),"checks":checks,"failures":failures,"json_oracle_probe":json_oracle_probe,
		"scope":"synthetic startup and real owned-file IO/control rejection recovery; no package/device/GPU/lifecycle proof"}))
	quit(0 if failures.is_empty() else 1)
