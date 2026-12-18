extends SceneTree
## Same-process development worker. Main-thread file polling only; the native
## parent owns Job/process identity, finite run budget and abnormal termination.
const Validation = preload("res://scene_package_validation.gd")
const Runtime = preload("res://scene_runtime.gd")
const SceneControl = preload("res://scene_control.gd")
const SessionIO = preload("res://scene_session_io.gd")
const ResidencyCapture = preload("res://scene_residency_capture.gd")
const DEPENDENCIES = ["scene_worker.gd","scene_session_io.gd","scene_control.gd","scene_runtime.gd",
	"scene_capture_config.gd","scene_package_validation.gd","scene_json_admission.gd","bgs_preview.gdshader","position_contrast.gdshaderinc","project.godot"]
var _v=Validation.new()
var _runtime=Runtime.new()
var _model=SceneControl.new()
var _io=SessionIO.new()
var _scene: Dictionary = {}
var _adopted: Dictionary = {}
var _sequence=1
var _revision=0
var _last_sequence=0
var _poll_elapsed=0.0
var _running=false
var _busy=false
var _finished=false
var _owner_probe_at_ms := 0
var _last_command_ms := 0
var _prepared: Dictionary = {}
var _members_before: Dictionary = {}
var _pre_draw_state_us := 0
var _stable_members: Dictionary = {}
var _diagnostic: Dictionary = {}
var _diagnostic_raw_sha256=""
var _diagnostic_quality: Dictionary = {}
var _capture_dir=""
var _capture_written_before=0
var _capture_revision=0
var _batch_frames: Array = []
var _batch_start_stamp: Dictionary = {}
var _batch_fov: Variant = null
var _batch_pose_us := 0
var _batch_shadow_wait_us := 0
var _manual_draw_count=0
var _runtime_state_consistent=true
var _residency_capture: RefCounted


func _initialize() -> void:
	root.unfocusable=true
	DisplayServer.window_set_flag(DisplayServer.WINDOW_FLAG_NO_FOCUS,true)
	var user_args := OS.get_cmdline_user_args()
	if not user_args.is_empty() and user_args[0]=="--residency-capture":
		# Device path: the resident cell package and the captured frame share one
		# SubViewport and one Camera3D owned by the capture consumer.
		_residency_capture=ResidencyCapture.new()
		_residency_capture.start(self,user_args)
		return
	call_deferred("_start_session")


func _start_session() -> void:
	if not _io.load_startup(OS.get_cmdline_user_args()): _terminal("startup",_io.error,64); return
	var entry=_io.startup.scene
	var begin := Time.get_ticks_usec()
	if not _v.load_pinned(entry.path,int(entry.bytes),entry.sha256,_io.startup.package_limits): _terminal("package",_v.error,65); return
	var admitted := Time.get_ticks_usec()
	_scene={"dataset_id":_v.scene.dataset_id,"revision":_v.scene.revision,"entry_sha256":_v.scene_pin.sha256}
	var placements: Dictionary = {}
	for id in _v.tables.instances:
		var matrix: Array = []
		for value in _v.tables.instances[id].placement_source: matrix.append(_v.fp(value))
		placements[id]=matrix
	_adopted={"camera":{"eye":_io.capture.eye.duplicate(),"look_at":_io.capture.look_at.duplicate(),"up":_io.capture.up.duplicate(),"span":_io.capture.span},"placements":placements}
	var draw_sources: Array = []
	for draw in _v.scene.draws:
		draw_sources.append({"draw_id":draw.draw_id,"instance_id":draw.instance_id,"surface_id":draw.surface_id,
			"source_world":_v.tables.surfaces[draw.surface_id].source_world.duplicate()})
	var configured=_model.configure(_io.startup.session_id,_scene.duplicate(true),_adopted.duplicate(true),draw_sources,_io.limits.duplicate(true))
	if not configured.get("ok",false): _terminal("control_configure",configured.get("error",{}),65); return
	var protected_paths: Array = [entry.path.replace("\\","/").get_base_dir(),_v.scene.provider.root]
	for source in _v.scene.sources: protected_paths.append(source.physical_path)
	if not _io.claim(protected_paths): _terminal("output_claim",_io.error,73); return
	if _owner_lost(Time.get_ticks_msec()): _terminal("parent_exited",{},0); return
	var arguments={"width":int(_io.capture.width),"height":int(_io.capture.height),"eye":_io.capture.eye,
		"target":_io.capture.look_at,"up":_io.capture.up,"span":_io.capture.span,
		"starfield_resident_winding":_v.scene.game == "starfield",
		"--expected-device-name":_io.startup.expected_device_name}
	var assembled_at := Time.get_ticks_usec()
	if not _runtime.initialize(self,_v,arguments,_io.capture.duplicate(true),_io.capture_origins.duplicate(true)):
		_terminal("runtime_initialize",_v.error,79); return
	var proof_at := Time.get_ticks_usec()
	# One actual snapshot suffices: no await or frame boundary before publication.
	var initial_members: Dictionary = _runtime.members()
	if not _source_products_match(initial_members,_adopted): _terminal("initial_state",_error("adoption","Initial actual source matrices differ from validated state"),79); return
	_stable_members=_resource_identity(initial_members)
	var pins: Dictionary = {}
	for name in DEPENDENCIES:
		var path=ProjectSettings.globalize_path("res://"+name)
		if not FileAccess.file_exists(path): _terminal("dependency",_error("dependency","Missing staged consumer dependency"),65); return
		var file=FileAccess.open(path,FileAccess.READ)
		if file==null: _terminal("dependency",_error("dependency","Cannot read staged dependency"),65); return
		var length=file.get_length(); file.close()
		pins[name]={"bytes":length,"sha256":FileAccess.get_sha256(path)}
	var setup=_runtime.setup_receipt()
	setup["compact_interaction_receipts"] = true
	setup["fast_capture_raw"] = true
	setup["max_capture_poses"] = SceneControl.MAX_CAPTURE_POSES
	var ready={"schema":"bgs-scene-godot-ready/v1","session_id":_io.startup.session_id,"worker_pid":OS.get_process_id(),
		"engine":Engine.get_version_info(),"scene":_scene,"scene_pin":_v.scene_pin,"dataset_id":_scene.dataset_id,"package_revision":_scene.revision,
		"state_revision":_revision,"next_sequence":_sequence,"initial_state":_adopted,"members":initial_members,
		"device":_runtime.device_facts(),"quality":_runtime.quality_snapshot(),"setup":setup,"sources":_v.scene.sources,"normal_source":_runtime.normal_source(),
		"producer":_v.scene.producer,"provider":_v.scene.provider,"consumer_pins":pins,"dependency_pins":pins,
		"startup_pin":_io.startup_pin,"capture_config_pin":_io.startup.capture_config,
		"capture_settings":{"effective":_io.capture,"origins":_io.capture_origins},
		"capture_preflight":_io.capture_preflight,"capture_preflight_scope":"unchanged four-image CONSERVATIVE bound; each capture publishes ONE colour PNG/raw and two draw callbacks",
		"package_budget_report":_v.budget_report,"control_limits":_io.limits,"control_limit_origins":_io.origins,
		"lifecycle_authority":"resident owner watchdog and idle timeout; terminal intent is not OS exit proof",
		"lifecycle":_io.startup.get("lifecycle",{})}
	if _v.scene_pin.has("parts"):
		# The validated composed roster can have many draws per instance.
		# Keep the complete REFR state; attest per-draw identity by digest
		# only after _source_products_match has checked every source matrix.
		var instance_ids := {}
		for node in ready.members.nodes.values(): instance_ids[node.instance_id]=true
		ready["members"]=_response_members(ready.members)
		ready.members["instance_ids"]=instance_ids.keys()
	setup.ready_us["package_read_validate"] = admitted - begin
	for stage in _v.admission_us:
		setup.ready_us["package_"+stage] = _v.admission_us[stage]
	setup.ready_us["control_prepare"] = assembled_at - admitted
	setup.ready_us["runtime_total"] = proof_at - assembled_at
	setup.ready_us["adoption_proof"] = Time.get_ticks_usec() - proof_at
	print("BGS_SCENE_READY_US " + JSON.stringify(setup.ready_us))
	var admission=_io.admit_operation()
	if not admission.ok: _terminal("ready_budget",admission.error,73); return
	if not _io.publish_ready(ready): _terminal("ready_publication",_io.error,73); return
	_last_command_ms=Time.get_ticks_msec()
	_running=true


func _owner_lost(now_ms: int) -> bool:
	if not _io.startup.has("lifecycle") or now_ms < _owner_probe_at_ms: return false
	_owner_probe_at_ms=now_ms+500
	# The native process HANDLE watcher marks this before closing the Job.
	return FileAccess.file_exists(_io.startup.work_root.path_join("parent-exited"))


func _process(delta: float) -> bool:
	if _residency_capture!=null:
		_residency_capture.process(delta)
		return false
	if not _running or _finished: return false
	var now_ms := Time.get_ticks_msec()
	if _owner_lost(now_ms): _terminal("parent_exited",{},0); return false
	if _busy: return false
	_poll_elapsed+=delta*1000.0
	if _poll_elapsed<float(_io.limits.poll_ms): return false
	_poll_elapsed=0.0
	var file_started := Time.get_ticks_usec()
	var found=_io.next_file(_sequence)
	var file_us := Time.get_ticks_usec()-file_started
	if found.get("terminal",false): _terminal("request_io",found.error,73); return false
	if not found.found:
		var idle_ms := int(_io.startup.get("lifecycle",{}).get("idle_ms",1800000))
		if now_ms-_last_command_ms>=idle_ms: _terminal("idle_timeout",{},0)
		return false
	_last_command_ms=now_ms
	_busy=true
	var prepare_started := Time.get_ticks_usec()
	_prepared=_model.prepare(found.raw,_sequence)
	var prepare_us := Time.get_ticks_usec()-prepare_started
	# A formally consumed oversize/read-rejected file still commits once. Never
	# reuse the runtime validator for request validation or override its first error.
	if not found.error.is_empty():
		_prepared=SessionIO.request_io_rejection(_prepared,found.error)
	if not _prepared.ok:
		_complete("rejected",_prepared.error,{})
		return false
	var admission=_io.admit_operation()
	if not admission.ok: _complete("rejected",admission.error,{}); return false
	if _prepared.compact and int(_io.limits.max_response_bytes) < 16384:
		_complete("rejected",_error("max_response_bytes","Compact interactive response needs a 16 KiB reserve"),{}); return false
	var state_started := Time.get_ticks_usec()
	_members_before=_runtime.members()
	if not _stable(_members_before): _terminal("members_changed",_error("members_changed","Viewport/world/node/resource identity drifted between commands"),79); return false
	_pre_draw_state_us = Time.get_ticks_usec() - state_started
	match _prepared.action:
		"state.get":
			_complete_read_only(false)
		"state.apply":
			if not _prepared.records.is_empty():
				_apply_room_records()
				return false
			if not _prepared.compact and _response_bound(_prepared.candidate_state)>int(_io.limits.max_response_bytes):
				_complete("rejected",_error("max_response_bytes","Complete post-apply response cannot fit conservative bound"),{}); return false
			var candidate=_prepared.candidate_state
			_runtime_state_consistent=false
			var began := Time.get_ticks_usec()
			var camera_only: bool = candidate.placements == _adopted.placements
			if not _runtime.apply_absolute(candidate.camera,candidate.placements,camera_only): _terminal("runtime_apply",_v.error,79); return false
			var applied := Time.get_ticks_usec()
			var actual=_runtime.members()
			var readback := Time.get_ticks_usec()
			var transforms_match: bool = _same_placements(actual,_members_before) if camera_only else _source_products_match(actual,candidate)
			if not _stable(actual) or not transforms_match: _terminal("runtime_apply_readback",_error("adoption","Actual source matrices/resources differ after runtime apply; no rollback claimed"),79); return false
			var verified := Time.get_ticks_usec()
			_adopted=candidate.duplicate(true)
			var result := _interactive_state(actual)
			if _prepared.compact:
				result["phase_us"]={"worker_request_file":file_us,"worker_prepare":prepare_us,
					"worker_admission_readback":_pre_draw_state_us,"worker_apply":applied-began,
					"worker_applied_readback":readback-applied,"worker_verify":verified-readback,
					"worker_adopt_receipt":Time.get_ticks_usec()-verified}
			_complete("applied",{},result)
		"capture":
			# Capture does not modify placement state. Its two additional member
			# snapshots must equal the current readback; bound their actual bytes
			# instead of charging for hypothetical per-draw matrix mutations.
			if not _prepared.compact and _capture_response_bound()>int(_io.limits.max_response_bytes):
				_complete("rejected",_error("max_response_bytes","Complete capture response cannot fit conservative bound"),{}); return false
			var poses: Array = _prepared.poses
			var reply_reserve := 4096 + 3072*poses.size()
			if not poses.is_empty() and int(_io.limits.max_response_bytes)<reply_reserve:
				_complete("rejected",_error("max_response_bytes","Batch capture needs a bounded receipt per pose"),{}); return false
			_batch_fov = _runtime.camera_fov()
			if _batch_fov == null:
				for pose in poses:
					if pose.fov != null:
						_complete("rejected",_error("capture_poses","FOV override requires an already perspective session"),{}); return false
			var capture_admission=_io.begin_capture(maxi(1,poses.size()))
			if not capture_admission.ok: _complete("rejected",capture_admission.error,{}); return false
			_capture_revision=_revision
			_capture_written_before=_io.written_bytes
			if not poses.is_empty():
				_batch_frames=[]
				_batch_start_stamp=_runtime._frame_stamp()
				_runtime_state_consistent=false
				_draw_batch_pose()
				return false
			_capture_dir=_io.new_capture_dir()
			if _capture_dir.is_empty(): _terminal("capture_output",_io.error,73); return false
			if _prepared.fast:
				_manual_draw_count+=1
				if not _runtime.draw(_on_fast_colour, _prepared.compact): _terminal("runtime_draw",_v.error,79)
			else:
				_runtime.set_diagnostic(true)
				_manual_draw_count+=1
				if not _runtime.draw(_on_diagnostic): _terminal("runtime_draw",_v.error,79)
		"session.close":
			_complete_read_only(true)
		_:
			_terminal("control_api",_error("control_api","Prepared action is not a contract operation"),65)
	return false


func _response_bound(candidate: Dictionary) -> int:
	# Only mutating/drawing operations need this conservative future-state bound.
	# get/close measure their complete actual response instead; no fixed 16 KiB
	# estimate is allowed to defeat legitimate low response budgets.
	var current=_runtime.members()
	if _v.scene_pin.has("parts"):
		# The full placement state and member IDs stay in the worker. Only
		# the camera, counts and fixed-width digests cross this response.
		return JSON.stringify(candidate.camera,"",true,true).to_utf8_buffer().size()+16384
	var encoded=JSON.stringify({"state":candidate,"members":current},"",true,true).to_utf8_buffer().size()
	return encoded*4+_v.scene.draws.size()*16*32*4+16384


func _capture_response_bound() -> int:
	var projected := _state_result()
	var stamp := _response_members(_members_before)
	projected["capture"] = {"members_before":stamp,"members_after":stamp}
	# Remaining capture fields are fixed-shape metadata and digests. Image
	# bytes are stored separately; _complete checks the exact final JSON size.
	return JSON.stringify(projected,"",true,true).to_utf8_buffer().size()+16384


func _complete_read_only(close: bool) -> void:
	var result=_state_result()
	# A narrow projection of commit's documented metadata, not a second model.
	# No state/capture mutation or model commit occurs until complete JSON fits.
	var base={"ok":true,"status":"completed","error":{},"sequence":_sequence,"request_id":_prepared.request_id,
		"request_sha256":_prepared.request_sha256,"state_revision":_revision,"next_sequence":_sequence+1}
	var candidate=SessionIO.response_record(base,_io.startup.session_id,_scene,result,_io.written_bytes)
	var measured=SessionIO.measure_response(candidate,int(_io.limits.max_response_bytes),int(_io.limits.max_response_bytes))
	if not measured.ok: _complete("rejected",measured.error,{}); return
	if close:
		var final_record=_terminal_record("closed",{},0,_sequence,_revision,_sequence+1,_io.written_bytes+int(measured.response_bytes))
		var final_size=SessionIO.measure_response(final_record,int(_io.limits.max_response_bytes),0)
		if not final_size.ok: _complete("rejected",final_size.error,{}); return
	_complete("completed",{},result,close,measured.raw)


func _response_members(actual: Dictionary) -> Dictionary:
	if not _v.scene_pin.has("parts"): return actual
	return {"scope":"cell-set-member-digest-v1","nodes_count":actual.nodes.size(),
		"sha256":_v.sha(JSON.stringify(actual,"",true,true).to_utf8_buffer())}


func _apply_room_records() -> void:
	var staged := {}
	var scope := str(_io.startup.work_root).replace("\\", "/").path_join("record-edits/%d" % _sequence)
	for i in _prepared.records.size():
		var e = _prepared.records[i]
		if not e is Dictionary or not e.get("id") is String or not e.id.begins_with("refr-") \
			or e.id.length()!=13 or not e.id.substr(5).is_valid_hex_number() or staged.has(e.id) \
			or e.get("action") not in ["upsert","deleted","disabled"] or not e.get("original") is String \
			or not e.original in ["",e.id,"refr-"+e.id.right(6)]:
			_complete("rejected",_error("records","Invalid record membership change"),{}); return
		staged[e.id] = null
		if e.action != "upsert": continue
		var pin = e.get("package")
		var expected := scope.path_join("%d/package/scene.json" % i)
		var v = Validation.new()
		if not pin is Dictionary or str(pin.get("path","")).replace("\\", "/") != expected \
			or v.u(pin.get("bytes"),1)==null or not v.hash_string(pin.get("sha256"),"$record/pin") \
			or not v.load_pinned(pin.path,int(pin.bytes),pin.sha256,_io.startup.package_limits) \
			or v.scene.get("game","starfield") != _v.scene.get("game","starfield") \
			or v.tables.instances.size()!=1 or not v.tables.instances.has(e.id):
			_complete("rejected",_error("record_package","Invalid single-REFR package: "+str(v.error)),{}); return
		var part = Runtime.new()
		if not part.prepare_record(v,_runtime):
			_complete("rejected",_error("record_upload","Record upload failed: "+str(v.error)),{}); return
		staged[e.id] = part
	var ack := _runtime.adopt_records(_prepared.records,staged)
	var result := _interactive_state(_members_before)
	result.records = ack
	_complete("applied",{},result)


func _state_result() -> Dictionary:
	if _v.scene_pin.has("parts"):
		return {"adopted_state":{"camera":_adopted.camera.duplicate(true),"placement_count":_adopted.placements.size(),
			"placements_sha256":_v.sha(JSON.stringify(_adopted.placements,"",true,true).to_utf8_buffer())},
			"members":_response_members(_runtime.members()),"device":_runtime.device_facts(),
			"quality":_runtime.quality_snapshot(),"captures":_io.capture_count,
			"scope":"multipart cell: verified actual member and placement digests; full source checks remain local"}
	return {"adopted_state":_adopted.duplicate(true),"members":_runtime.members(),"device":_runtime.device_facts(),
		"quality":_runtime.quality_snapshot(),"captures":_io.capture_count,
		"scope":"adopted source values plus actual runtime member readback; source values are not reverse-derived from camera pixels"}


func _interactive_state(actual: Dictionary) -> Dictionary:
	if not _prepared.compact: return _state_result()
	return {"adopted_state":{"camera":_adopted.camera.duplicate(true)}, "device":_runtime.device_facts(),
		"quality":_runtime.quality_snapshot(),"captures":_io.capture_count,
		"live_records":_runtime.live_record_summary(),
		"receipt_detail":"compact","checked_draw_members":actual.nodes.size()}


func _same_placements(left: Dictionary, right: Dictionary) -> bool:
	if left.nodes.size() != right.nodes.size(): return false
	for id in left.nodes:
		if left.nodes[id] != right.nodes.get(id): return false
	return true


func _resource_identity(members: Dictionary) -> Dictionary:
	var nodes: Dictionary = {}
	for id in members.get("nodes",{}):
		var node=members.nodes[id]
		nodes[id]={"node":node.node,"instance_id":node.instance_id,"surface_id":node.surface_id,"model_id":node.model_id}
	return {"viewport_instance_id":members.get("viewport_instance_id"),"viewport_rid":members.get("viewport_rid"),
		"world_rid":members.get("world_rid"),"surface_resources":members.get("surface_resources"),"texture_resources":members.get("texture_resources"),
		"nodes":nodes,"scene_pin":members.get("scene_pin"),"dataset_id":members.get("dataset_id"),"revision":members.get("revision")}


func _same(left: Dictionary, right: Dictionary) -> bool:
	return JSON.stringify(left,"",true,true)==JSON.stringify(right,"",true,true)


func _stable(members: Dictionary) -> bool:
	return _resource_identity(members) == _stable_members


func _source_products_match(members: Dictionary, candidate: Dictionary) -> bool:
	var check=Validation.new()
	if members.get("nodes",{}).size()!=_v.scene.draws.size(): return false
	for draw in _v.scene.draws:
		if not members.nodes.has(draw.draw_id): return false
		var wanted=check.mul_f32(candidate.placements[draw.instance_id],_v.tables.surfaces[draw.surface_id].source_world)
		if not check.matrix_equal(members.nodes[draw.draw_id].applied_source_world,wanted,"$actual/matrix"): return false
	return true


func _draw_ok(value: Dictionary) -> bool:
	if not value.get("ok",false): _terminal("runtime_draw",value.get("error",_v.error),79); return false
	var compact: bool = _prepared.fast and _prepared.compact and value.get("compact_snapshot_verified", false)
	if _revision!=_capture_revision or (not compact and (value.members != _members_before or not _stable(value.members))):
		_terminal("capture_members",_error("members_changed","Actual revision/members changed during capture"),79); return false
	if not value.image is Image or value.image.is_empty() or value.image.get_format()!=Image.FORMAT_RGBA8 or value.image.get_size()!=Vector2i(int(_io.capture.width),int(_io.capture.height)) or value.raw!=value.image.get_data() or value.raw.size()!=int(_io.capture.width)*int(_io.capture.height)*4:
		_terminal("capture_raw",_error("capture_raw","Actual image/RGBA8 dimensions/bytes differ"),74); return false
	return true


func _on_diagnostic(value: Dictionary) -> void:
	if _finished or not _draw_ok(value): return
	var bad=0; var covered=0
	var raw: PackedByteArray = value.raw
	for i in range(0,raw.size(),4):
		if raw[i]>96 and raw[i]>raw[i+1]*1.5: bad+=1
		if raw[i+1]>96 and raw[i+1]>raw[i]*1.5: covered+=1
	_diagnostic={"invalid":bad,"covered":covered,"quality_before":value.quality_before,"quality_after":value.quality_after,
		"draw_to_capture_us":value.draw_to_capture_us,"scope":"normal red/green shader diagnostic; no diagnostic image published"}
	_diagnostic_raw_sha256=_v.sha(raw)
	_diagnostic_quality=value.quality_after.duplicate(true)
	# An empty frame is a degraded frame, not a fatal session error: after an edit, every object can
	# legitimately sit outside the camera. Publish the frame and record the coverage numbers in the
	# receipt so the caller can see why it is empty; the resident session must stay usable.
	if bad!=0 or covered==0:
		_diagnostic["degraded"]=true
		_diagnostic["degraded_reason"]="empty_or_invalid_shading"
	_runtime.set_diagnostic(false)
	# Callback can be invoked after the shared runtime has cleared its single
	# in-flight flag. Defer the next draw without admitting any next request.
	call_deferred("_draw_colour")


func _draw_colour() -> void:
	if _finished: return
	_manual_draw_count+=1
	if not _runtime.draw(_on_colour): _terminal("runtime_draw",_v.error,79)


func _draw_batch_pose() -> void:
	if _finished: return
	var i := _batch_frames.size()
	if i == _prepared.poses.size():
		var restored := Time.get_ticks_usec()
		if not _runtime.apply_absolute(_adopted.camera,{},true,_batch_fov) or _runtime._frame_stamp() != _batch_start_stamp:
			_terminal("capture_pose_restore",_error("camera_restore","Batch did not restore the resident camera"),79); return
		_runtime_state_consistent=true
		var result := _interactive_state(_members_before)
		result["frames"]=_batch_frames
		result["base_fov"]=_batch_fov
		result["phase_us"]={"request_state_readback":_pre_draw_state_us,"camera_restore":Time.get_ticks_usec()-restored}
		_complete("completed",{},result)
		_batch_frames=[]
		_batch_start_stamp={}
		return
	var pose: Dictionary = _prepared.poses[i]
	var began := Time.get_ticks_usec()
	var previous_lights: Array = _runtime.shadow_light_ids()
	if not _runtime.apply_absolute(pose.camera,{},true,pose.fov if pose.fov != null else _batch_fov):
		_terminal("capture_pose",_v.error,79); return
	_batch_pose_us = Time.get_ticks_usec()-began
	# Godot RD's positional atlas retains allocations for 500 ms. Only a
	# change of caster membership needs a settling window; don't delay ordinary
	# poses or change the lighting settings of the existing single-shot path.
	var current_lights: Array = _runtime.shadow_light_ids()
	previous_lights.sort(); current_lights.sort()
	_batch_shadow_wait_us=0
	if previous_lights != current_lights:
		var wait_started := Time.get_ticks_usec()
		await create_timer(0.55).timeout
		if _finished: return
		_batch_shadow_wait_us=Time.get_ticks_usec()-wait_started
	_capture_dir=_io.new_capture_dir()
	if _capture_dir.is_empty(): _terminal("capture_output",_io.error,73); return
	_manual_draw_count+=1
	if not _runtime.draw(_on_fast_colour,true): _terminal("runtime_draw",_v.error,79)


func _on_fast_colour(value: Dictionary) -> void:
	if _finished or not _draw_ok(value): return
	var started := Time.get_ticks_usec()
	var raw: PackedByteArray = value.raw
	if not _io.publish(_capture_dir+"/colour.rgba8",raw):
		_terminal("capture_publication",_io.error,73); return
	# The client writes PNG into this capture directory after verifying the raw pin;
	# charge its full reserved size now so later requests cannot overcommit the session.
	_io.written_bytes += int(_io.capture_preflight.png_reserve_bytes)
	var frame := {"capture_sequence":_io.capture_count,"sequence":_prepared.sequence,
		"request_id":_prepared.request_id,"state_revision":_revision,
		"size":[value.image.get_width(),value.image.get_height()],"scene":_scene,"manual_draw_count":1,
		"raw":{"path":_capture_dir+"/colour.rgba8","bytes":raw.size(),"sha256":_v.sha(raw)},
		"render_performance":value.render_performance,"draw_to_capture_us":value.draw_to_capture_us,
		"phase_us":{"diagnostic":0,"png_encode":0,"png_decode":0,"rgba_publish":Time.get_ticks_usec()-started,
			"request_state_readback":_pre_draw_state_us},
		"diagnostic_mode":"off","output_mode":"raw_for_fast_png",
		"png_budget_bytes":int(_io.capture_preflight.png_reserve_bytes)}
	if not _prepared.poses.is_empty():
		var i := _batch_frames.size()
		frame["pose_index"]=i
		frame["camera"]=_prepared.poses[i].camera
		frame["fov"]=_runtime.camera_fov()
		frame.phase_us["camera_apply"]=_batch_pose_us
		frame.phase_us["shadow_atlas_settle"]=_batch_shadow_wait_us
		_batch_frames.append(frame)
		call_deferred("_draw_batch_pose")
		return
	var result := _interactive_state(_members_before if value.get("compact_snapshot_verified",false) else value.members)
	result["capture"]=frame
	_complete("completed",{},result)


func _on_colour(value: Dictionary) -> void:
	if _finished or not _draw_ok(value): return
	if not _same(value.quality_before,_diagnostic_quality) or not _same(value.quality_after,_diagnostic_quality):
		_terminal("capture_quality",_error("quality_changed","Quality changed between diagnostic and colour draw"),79); return
	var raw: PackedByteArray = value.raw
	var phase_started := Time.get_ticks_usec()
	var png: PackedByteArray = value.image.save_png_to_buffer()
	var png_encode_us := Time.get_ticks_usec()-phase_started
	phase_started = Time.get_ticks_usec()
	var decoded=Image.new()
	if png.is_empty() or decoded.load_png_from_buffer(png)!=OK or decoded.get_size()!=value.image.get_size():
		_terminal("png_encode_decode",_error("png_decode","Encoded PNG failed actual dimensions/decode"),74); return
	decoded.convert(Image.FORMAT_RGBA8)
	if decoded.get_data()!=raw: _terminal("png_integrity",_error("png_decode","Decoded PNG differs byte-for-byte from actual RGBA8"),74); return
	var png_decode_us := Time.get_ticks_usec()-phase_started
	if raw.size()+png.size()>int(_io.capture.max_output_bytes)-int(_io.limits.max_response_bytes):
		_terminal("capture_output_bound",_error("max_output_bytes","Actual PNG/raw exceeded reserved per-capture bound"),73); return
	var bound=int(_io.capture_preflight.raw_bytes)+int(_io.capture_preflight.png_reserve_bytes)
	if raw.size()+png.size()>bound: _terminal("capture_output_bound",_error("image_bound","Actual encoded images exceed conservative preflight"),73); return
	if not _io.publish(_capture_dir+"/colour.rgba8",raw) or not _io.publish(_capture_dir+"/colour.png",png):
		_terminal("capture_publication",_io.error,73); return
	var result=_interactive_state(value.members)
	result["capture"]={"capture_sequence":_io.capture_count,"sequence":_prepared.sequence,"request_id":_prepared.request_id,
		"state_revision":_revision,"scene":_scene,
		"diagnostic":_diagnostic,"diagnostic_raw_sha256":_diagnostic_raw_sha256,
		"diagnostic_degraded":bool(_diagnostic.get("degraded",false)),"manual_draw_count":2,
		"raw":{"path":_capture_dir+"/colour.rgba8","bytes":raw.size(),"sha256":_v.sha(raw)},
		"png":{"path":_capture_dir+"/colour.png","bytes":png.size(),"sha256":_v.sha(png)},
		"png_decoded_raw_sha256":_v.sha(decoded.get_data()),"png_decoded_size":[decoded.get_width(),decoded.get_height()],
		"size":[value.image.get_width(),value.image.get_height()],"original_format_enum":value.original_format,"stored_format_enum":Image.FORMAT_RGBA8,
		"quality_before":value.quality_before,"quality_after":value.quality_after,"draw_to_capture_us":value.draw_to_capture_us,
		"render_performance":value.render_performance,
		"diagnostic_mode":"audit",
		"phase_us":{"diagnostic":_diagnostic.draw_to_capture_us,"png_encode":png_encode_us,"png_decode":png_decode_us},
		"image_domain":"actual viewport converted to RGBA8; not linear HDR",
		"budget":{"image_actual_bytes":raw.size()+png.size(),"per_capture_limit":_io.capture.max_output_bytes,
			"per_capture_limit_origin":_io.capture_origins.max_output_bytes,"conservative_preflight":_io.capture_preflight}}
	if not _prepared.compact:
		result.capture["members_before"] = _response_members(_members_before)
		result.capture["members_after"] = _response_members(value.members)
	_complete("completed",{},result)


func _complete(status: String, problem: Dictionary, result: Dictionary, close: bool = false, prospective_raw: PackedByteArray = PackedByteArray()) -> void:
	if _finished: return
	# Only actual runtime success can commit applied. Every recoverably rejected
	# consumed file also commits once, including malformed and IO-budget rejects.
	var commit_started := Time.get_ticks_usec()
	var response=_model.commit(_prepared,{"status":status,"error":problem})
	if status=="applied" and result.has("phase_us"):
		result.phase_us["worker_commit"]=Time.get_ticks_usec()-commit_started
	if response.get("sequence",0)!=_sequence or response.get("next_sequence",0)!=_sequence+1 or response.get("status","")!=status or response.get("ok")!=(status!="rejected"):
		_terminal("control_commit",response.get("error",_error("control_api","Commit did not advance exactly one authoritative sequence")),65); return
	_revision=int(response.state_revision)
	if status=="applied": _runtime_state_consistent=true
	_last_sequence=_sequence; _sequence=int(response.next_sequence)
	response=SessionIO.response_record(response,_io.startup.session_id,_scene,result,_io.written_bytes)
	# Capture bytes plus this COMPLETE response must also obey its independent
	# single-capture budget. Compute from bytes actually about to be published.
	var raw=JSON.stringify(response,"",true,true).to_utf8_buffer()
	if not prospective_raw.is_empty() and raw!=prospective_raw:
		_terminal("response_projection",_error("response_projection","Actual commit envelope differs from fully measured prospective response"),65); return
	if raw.size()>int(_io.limits.max_response_bytes): _terminal("response_size",_error("max_response_bytes","Complete result exceeds admitted response bound; runtime state is NOT rolled back"),73); return
	if _prepared.action=="capture" and status=="completed" and _io.written_bytes-_capture_written_before+raw.size()>int(_io.capture.max_output_bytes)*maxi(1,_prepared.poses.size()):
		_terminal("capture_response_budget",_error("max_output_bytes","Actual images plus response exceed capture budget"),73); return
	if not _io.publish("responses/%08d.json"%_last_sequence,raw): _terminal("response_publication",_io.error,73); return
	_prepared={}
	if close: _terminal("closed",{},0); return
	if _last_sequence>=int(_io.limits.max_requests): _terminal("request_limit",_error("request_limit","Last permitted request consumed and responded; no next file consumed"),75); return
	_last_command_ms=Time.get_ticks_msec()
	_busy=false


func _error(code: String, message: String) -> Dictionary:
	return {"path":"$worker","code":code,"message":message}


func _terminal_record(reason: String, problem: Dictionary, exit_code: int, sequence: int, revision: int, next_sequence: int, output_bytes: int) -> Dictionary:
	return {"schema":"bgs-scene-godot-closed/v1","session_id":_io.startup.get("session_id",null),"scene":_scene,
		"ok":exit_code==0,"reason":reason,"sequence":sequence,"state_revision":revision,"next_sequence":next_sequence,
		"exit_code_intent":exit_code,"error":{"code":str(problem.get("code",reason)).left(128),"path":str(problem.get("path","$worker")).left(256),"message":str(problem.get("message","")).left(512)} if not problem.is_empty() else {},
		"session_output_bytes_before_closed":output_bytes,"captures":_io.capture_count,"manual_draw_count":_manual_draw_count,
		"runtime_matches_committed_revision":_runtime_state_consistent,
		"scope":"quit intent only; parent retained process/Job proves exit; partial output/state are not rolled back"}


func _terminal(reason: String, problem: Dictionary, exit_code: int) -> void:
	if _finished: return
	_finished=true; _running=false; _busy=true
	# Exactly ONE bounded terminal publication. Never a second failed.json, never
	# truncate JSON, never assert OS exit, rollback or successful capture on failure.
	var terminal=_terminal_record(reason,problem,exit_code,_last_sequence,_revision,_sequence,_io.written_bytes)
	var recorded=false
	if _io.owned: recorded=_io.publish_json("closed.json",terminal,true)
	var actual_exit=73 if _io.owned and not recorded else exit_code
	print(JSON.stringify({"ok":actual_exit==0,"reason":"terminal_publication" if actual_exit!=exit_code else reason,"original_reason":reason,"exit_code_intent":actual_exit,"closed_published":recorded,
		"publication_error":_io.error if _io.owned and not recorded else {},"error":terminal.error}))
	quit(actual_exit)
