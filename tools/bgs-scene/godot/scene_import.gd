extends SceneTree
## Finite development CLI only. No IPC, inbox, database, plugin/source-file parser.
const Validation = preload("res://scene_package_validation.gd")
const Admission = preload("res://scene_json_admission.gd")
const CaptureConfig = preload("res://scene_capture_config.gd")
const Runtime = preload("res://scene_runtime.gd")
var _v = Validation.new()
var _runtime = Runtime.new()
var _args: Dictionary = {}
var _limits: Dictionary = {}
var _receipt: Dictionary = {}
var _phase = 0
var _diagnostic = true
var _finished = false
var _owned_output = false
var _started = Time.get_ticks_usec()
var _draw_started = 0
var _baseline_hash = ""
var _previous_hash = ""
var _written_bytes = 0
var _capture_config_pin: Variant = null
var _capture_effective: Dictionary = {}
var _capture_origins: Dictionary = {}
var _capture_preflight: Dictionary = {}
var _capture_error_code = 64
var _draw_quality: Dictionary = {}
var _quality_history: Array = []
var _published_files: Dictionary = {}
var _published_images = 0
var _aa_index = -1
var _aa_baseline_members_hash = ""
var _aa_baseline_diagnostic: Dictionary = {}
var _aa_current_diagnostic: Dictionary = {}
var _draw_members: Dictionary = {}


func _initialize() -> void:
	root.unfocusable = true
	DisplayServer.window_set_flag(DisplayServer.WINDOW_FLAG_NO_FOCUS,true)
	call_deferred("_run")


func _number(text: String) -> Variant:
	var parsed = Admission.new().admit(text.to_utf8_buffer(),4096)
	return parsed.value if parsed.ok else null


func _array(text: String) -> Variant:
	return _number("["+text+"]")


func _parse_args() -> bool:
	var argv = OS.get_cmdline_user_args()
	var allowed = ["--scene","--scene-bytes","--scene-sha256","--work-root","--out","--expected-device-name",
		"--target-instance","--placement","--eye","--look-at","--up","--span","--changed-eye","--width","--height","--local-limit",
		"--capture-config","--capture-config-bytes","--capture-config-sha256","--device-kind","--msaa-samples",
		"--max-capture-pixels","--max-capture-output-bytes","--max-capture-estimated-bytes","--capture-headroom-bytes","--capture-receipt-reserve-bytes","--aa-compare"]
	if argv.size()%2!=0: return _v.fail("$argv","usage","Every custom argument requires one value")
	var package_limit_tokens: Array = []
	for i in range(0,argv.size(),2):
		var key = argv[i]; var value = argv[i+1]
		if not key in allowed: return _v.fail("$argv","usage","Unknown custom flag: "+key)
		if key=="--local-limit":
			package_limit_tokens.append(value)
		elif _args.has(key): return _v.fail("$argv","usage","Repeated custom flag: "+key)
		else: _args[key] = value
	# Check all-or-none before parsing ANY quality value (including a bad camera).
	var config_flags = 0
	for key in ["--capture-config","--capture-config-bytes","--capture-config-sha256"]:
		if _args.has(key): config_flags+=1
	if config_flags!=0 and config_flags!=3: return _v.fail("$argv/capture-config","config_pin_triad","All three capture-config pin flags are required together")
	for key in ["--scene","--scene-bytes","--scene-sha256","--work-root","--out","--expected-device-name","--target-instance","--placement"]:
		if not _args.has(key): return _v.fail("$argv","usage","Required custom flag: "+key)
	_args.bytes = _v.u(_number(_args["--scene-bytes"]),1)
	if typeof(_args.bytes)!=TYPE_INT: return _v.fail("$argv/scene-bytes","usage","Invalid bounded entry bytes")
	for token in package_limit_tokens:
		var pair = token.split("=",true)
		if pair.size()!=2 or not Validation.DEFAULTS.has(pair[0]) or _limits.has(pair[0]): return _v.fail("$argv","usage","Expected unique --local-limit name=JSON-integer")
		var limit = _v.u(_number(pair[1]),1)
		if typeof(limit)!=TYPE_INT: return _v.fail("$argv","usage","Invalid local package budget")
		_limits[pair[0]] = limit
	_args.placement = _array(_args["--placement"])
	if not _v.matrix(_args.placement,"$argv/placement") or not _v.id(_args["--target-instance"],"$argv/target-instance"): return false
	return true


func _resolve_capture() -> bool:
	var file_value: Variant = null
	if _args.has("--capture-config"):
		_capture_error_code=65
		var length=_v.u(_number(_args["--capture-config-bytes"]),1,65536)
		var digest=_args["--capture-config-sha256"]
		var path=_args["--capture-config"]
		if typeof(length)!=TYPE_INT or not _v.hash_string(digest,"$capture_config/sha256") or not _v._guard_absolute(path,"file"):
			return _v.fail("$capture_config","config_pin","Invalid bounded config pin/path")
		var file=FileAccess.open(path,FileAccess.READ)
		if file==null: return _v.fail("$capture_config","config_read","Cannot open pinned capture config")
		if file.get_length()!=length: file.close(); return _v.fail("$capture_config","config_pin","Config length differs before allocation")
		var bytes=file.get_buffer(length); var after=file.get_length(); file.close()
		if bytes.size()!=length or after!=length or _v.sha(bytes)!=digest: return _v.fail("$capture_config","config_pin","Actual once-read config bytes/hash differ")
		var admitted=Admission.new().admit(bytes,65536)
		if not admitted.ok: _v.error=admitted.error; return false
		if not admitted.value is Dictionary: return _v.fail("$capture_config","config_root","Provided config must be an object; null is not absence")
		file_value=admitted.value
		_capture_config_pin={"path":path,"bytes":length,"sha256":digest}
	_capture_error_code=64
	var cli: Dictionary = {}
	var strings={"--device-kind":"device_kind"}
	var numbers={"--width":"width","--height":"height","--span":"span","--msaa-samples":"msaa_samples",
		"--max-capture-pixels":"max_pixels","--max-capture-output-bytes":"max_output_bytes","--max-capture-estimated-bytes":"max_estimated_bytes",
		"--capture-headroom-bytes":"headroom_bytes","--capture-receipt-reserve-bytes":"receipt_reserve_bytes","--aa-compare":"aa_compare"}
	var vectors={"--eye":"eye","--look-at":"look_at","--up":"up","--changed-eye":"changed_eye"}
	for flag in strings:
		if _args.has(flag): cli[strings[flag]]=_args[flag]
	for flag in numbers:
		if _args.has(flag): cli[numbers[flag]]=_number(_args[flag])
	for flag in vectors:
		if _args.has(flag): cli[vectors[flag]]=_array(_args[flag])
	# A owns this pure API. No duplicate resolver/defaults or IO hidden inside it.
	var result=CaptureConfig.resolve(cli,file_value,{})
	if not result.ok: _v.error=result.error; return false
	_capture_effective=result.effective.duplicate(true)
	_capture_origins=result.origins.duplicate(true)
	_capture_error_code=65
	_capture_preflight=CaptureConfig.preflight(_capture_effective)
	if not _capture_preflight.ok: _v.error=_capture_preflight.error; return false
	if int(_capture_preflight.planned_images)!=(9 if _capture_effective.aa_compare else 4): return _v.fail("$capture_preflight","preflight_api","Resolver image plan differs from finite consumer schedule")
	_args.width=int(_capture_effective.width); _args.height=int(_capture_effective.height)
	_args.eye=_capture_effective.eye; _args.target=_capture_effective.look_at; _args.up=_capture_effective.up
	_args.changed_eye=_capture_effective.changed_eye; _args.span=_capture_effective.span
	return true


func _run() -> void:
	if not _parse_args(): _stop(64); return
	if not _resolve_capture(): _stop(_capture_error_code); return
	if not _v.load_pinned(_args["--scene"],_args.bytes,_args["--scene-sha256"],_limits): _stop(65); return
	if not _v.tables.instances.has(_args["--target-instance"]): _v.fail("$argv","target","Unknown target instance"); _stop(64); return
	var changed = false
	var original = _v.tables.instances[_args["--target-instance"]].placement_source
	for i in range(16): changed = changed or _v.fp(original[i])!=_v.fp(_args.placement[i])
	if not changed: _v.fail("$argv","placement","Replacement must differ in f32"); _stop(64); return
	# Validate every prospective product before first manual draw, not after mutation.
	for d in _v.scene.draws:
		if d.instance_id==_args["--target-instance"]:
			if not _v.matrix(_v.mul_f32(_args.placement,_v.tables.surfaces[d.surface_id].source_world),"$preview/changed_world"):
				_stop(65); return
	var initialized=_runtime.initialize(self,_v,_args,_capture_effective,_capture_origins)
	var setup=_runtime.setup_receipt()
	_capture_preflight=setup.capture_preflight
	_quality_history=setup.quality_observed
	if not initialized: _stop(int(setup.initialization_exit_code)); return
	if not _claim_output(): _stop(73); return
	_receipt = {"schema":"bgs-scene-godot-capture/v1","status":"running","dataset_id":_v.scene.dataset_id,
		"revision":_v.scene.revision,"scene_pin":_v.scene_pin,"producer":_v.scene.producer,"provider":_v.scene.provider,
		"sources":_v.scene.sources,"pid":OS.get_process_id(),"engine":Engine.get_version_info(),
		"backend":_runtime.device_facts(),"requested_gpu_index":null,"native_launch_authority":"parent raw argv/DXGI/Job receipt",
		"actual_child_luid_observed":null,"native_attachment_samples_observed":null,"effective_samples_derived":null,"vram_bytes_observed":null,
		"cmdline_partial_diagnostic":Array(OS.get_cmdline_args()),"user_data_dir":OS.get_user_data_dir(),
		"budget_report":_v.budget_report,"process_private_bytes":null,"frames":[],"diagnostics":[],"manual_draw_count":0,
		"capture_settings":{"config_pin":_capture_config_pin,"effective":_capture_effective,"origins":_capture_origins,"fixed_quality":_fixed_quality()},
		"capture_preflight":_capture_preflight,"quality_observed":_quality_history,"aa_controls":[],
		"pre_draw_validation":"strict entry/graph/material/bytes/all texels/mips complete",
		"matrix_contract":_v.scene.coordinate_contract,"resource_counts":setup.resource_counts,
		"consumer_pins":{},"uploads":setup.uploads,"load_validate_upload_us":Time.get_ticks_usec()-_started}
	for name in ["scene_import.gd","scene_runtime.gd","scene_capture_config.gd","scene_package_validation.gd","scene_json_admission.gd","bgs_preview.gdshader","project.godot"]:
		_receipt.consumer_pins[name] = FileAccess.get_sha256(ProjectSettings.globalize_path("res://"+name))
	call_deferred("_apply_phase")


func _fixed_quality() -> Dictionary:
	return CaptureConfig.FIXED_QUALITY.duplicate(true)


func _set_msaa(samples: int) -> bool:
	var applied=_runtime.set_msaa(samples)
	var observed=_runtime.quality_snapshot()
	_quality_history.append({"event":"setter_getter","quality":observed})
	return applied


func _claim_output() -> bool:
	var output = _args["--out"]; var work = _args["--work-root"]
	if not _v._guard_absolute(work,"directory") or not _v.physical(output,"$output") or not output.replace("\\","/").to_lower().begins_with(work.replace("\\","/").trim_suffix("/").to_lower()+"/"):
		return _v.fail("$output","ownership","Output must be a new child of explicitly owned work root")
	if work.replace("\\","/").length()<=3: return _v.fail("$output","ownership","Drive root cannot be work root")
	for protected in [_args["--scene"].replace("\\","/").get_base_dir(),ProjectSettings.globalize_path("res://").trim_suffix("/"),_v.scene.provider.root]:
		var a = output.replace("\\","/").trim_suffix("/").to_lower(); var b = protected.replace("\\","/").trim_suffix("/").to_lower()
		if a==b or a.begins_with(b+"/") or b.begins_with(a+"/"): return _v.fail("$output","ownership","Output overlaps protected package/source/provider")
	if not _v._guard_absolute(output.get_base_dir(),"directory"):
		return false
	var parent = DirAccess.open(output.get_base_dir())
	if parent==null: return _v.fail("$output","path_open","Cannot open checked output parent")
	# is_link may report a dangling reparse leaf even when exists probes fail.
	if parent.is_link(output) or parent.file_exists(output) or parent.dir_exists(output):
		return _v.fail("$output","ownership","Existing/reparse output leaf; no overwrite")
	# False existence probes alone do not establish absence. Only successful
	# exclusive directory creation claims the new leaf in this owned namespace.
	if DirAccess.make_dir_absolute(output)!=OK:
		return _v.fail("$output","ownership","Existing/unclaimable output; no overwrite")
	_owned_output=true
	if not _v._guard_absolute(output,"directory"): return false
	return true


func _apply_phase() -> void:
	if _finished: return
	var camera={"eye":_args.changed_eye if _phase in [1,2] else _args.eye,"look_at":_args.target,"up":_args.up,"span":_args.span}
	var placements: Dictionary = {}
	for id in _v.tables.instances: placements[id]=_v.tables.instances[id].placement_source.duplicate()
	if _phase==2: placements[_args["--target-instance"]]=_args.placement.duplicate()
	if not _runtime.apply_absolute(camera,placements): _stop(79); return
	_diagnostic=true
	_runtime.set_diagnostic(true)
	call_deferred("_draw")


func _draw() -> void:
	if _finished: return
	_draw_quality=_runtime.quality_snapshot()
	if not _runtime.quality_matches(_draw_quality): _stop(79); return
	_draw_members=_runtime.members()
	if _aa_index>=1 and _members_hash(_draw_members)!=_aa_baseline_members_hash: _v.fail("$aa_controls","members_changed","AA transition changed viewport/camera/nodes/resources"); _stop(74); return
	_quality_history.append({"event":"before_draw","phase":_phase,"aa_control":_aa_index,"diagnostic":_diagnostic,"quality":_draw_quality})
	_draw_started=Time.get_ticks_usec()
	_receipt.manual_draw_count+=1
	print("BGS_SCENE_DRAW ",JSON.stringify({"phase":_phase,"aa_control":_aa_index,"diagnostic":_diagnostic,"manual_draw_count":_receipt.manual_draw_count,"dataset_id":_v.scene.dataset_id,"revision":_v.scene.revision,"quality":_draw_quality}))
	if not _runtime.draw(Callable(self,"_capture")): _stop(79)


func _capture(value: Dictionary) -> void:
	if _finished: return
	if not value.ok:
		_stop(79 if _v.error.get("code","")=="quality_readback" else 74)
		return
	var image: Image=value.image
	var data: PackedByteArray=value.raw
	var original: int=value.original_format
	var quality_after: Dictionary=value.quality_after
	var members_after: Dictionary=value.members
	_draw_quality=value.quality_before
	_quality_history.append({"event":"after_draw_readback","phase":_phase,"aa_control":_aa_index,"diagnostic":_diagnostic,"image_size":[image.get_width(),image.get_height()],"quality":quality_after})
	if _diagnostic:
		var bad=0; var covered=0
		for i in range(0,data.size(),4):
			if data[i]>96 and data[i]>data[i+1]*1.5: bad+=1
			if data[i+1]>96 and data[i+1]>data[i]*1.5: covered+=1
		var saved: Dictionary = {}
		if _capture_effective.aa_compare and (_aa_index>=1 or _phase==0):
			var prefix="aa-baseline-diagnostic" if _aa_index<1 else ("aa-off-diagnostic" if _aa_index==1 else "aa-restore-diagnostic")
			saved=_save_image(prefix,image,data,original,quality_after,members_after)
			if saved.is_empty(): _stop(74); return
		_receipt.diagnostics.append({"phase":_phase,"aa_control":_aa_index,"invalid":bad,"covered":covered,"saved_image":saved,"quality_before":_draw_quality,"quality_after":quality_after,"scope":"unchanged red/green invalid-marker constraints; not native sample-count observation"})
		if bad!=0 or covered==0: _v.fail("$shader","diagnostic","Invalid visible normal/shader output; raw native logs required"); _stop(79); return
		if _capture_effective.aa_compare and (_aa_index>=1 or _phase==0):
			if _aa_index<1: _aa_baseline_diagnostic=saved
			else: _aa_current_diagnostic=saved
		_diagnostic=false
		_runtime.set_diagnostic(false)
		call_deferred("_draw"); return
	var hash=_v.sha(data)
	if _aa_index>=1:
		if _aa_index==2 and (hash!=_baseline_hash or _aa_current_diagnostic.raw.sha256!=_aa_baseline_diagnostic.raw.sha256): _v.fail("$aa_controls","aa_restore","Baseline4/restored4 colour or diagnostic raw differs"); _stop(74); return
		var prefix="aa-off-colour" if _aa_index==1 else "aa-restore-colour"
		var colour=_save_image(prefix,image,data,original,quality_after,members_after)
		if colour.is_empty(): _stop(74); return
		_receipt.aa_controls.append(_aa_record(_aa_index,colour,_aa_current_diagnostic,members_after))
		if _aa_index==1:
			_aa_index=2
			if not _set_msaa(4): _stop(79); return
			_begin_control_draw(); return
		_aa_index=-1
		_phase=1
		call_deferred("_apply_phase"); return
	if _phase==0: _baseline_hash=hash
	if (_phase in [1,2] and hash==_previous_hash) or (_phase==3 and hash!=_baseline_hash): _v.fail("$frame","comparison","Camera/placement unchanged or raw restore mismatch"); _stop(74); return
	_previous_hash=hash
	var name="frame-%02d"%(_phase+1)
	var colour=_save_image(name,image,data,original,quality_after,members_after)
	if colour.is_empty(): _stop(74); return
	_receipt.frames.append({"phase":["baseline","camera","placement","restore"][_phase],"sequence":_phase+1,
		"dataset_id":_v.scene.dataset_id,"revision":_v.scene.revision,"scene_pin":_v.scene_pin,
		"camera_source":{"eye":_args.changed_eye if _phase in [1,2] else _args.eye,"target":_args.target,"up":_args.up,"span":_args.span},
		"camera_observed":members_after.camera_observed,"target_instance":_args["--target-instance"],
		"absolute_target_placement":_args.placement if _phase==2 else _v.tables.instances[_args["--target-instance"]].placement_source,
		"nodes":members_after.nodes,"world_rid":members_after.world_rid,"raw":colour.raw,
		"png":colour.png,"original_format_enum":original,"stored_format_enum":Image.FORMAT_RGBA8,
		"quality_before":_draw_quality,"quality_after":quality_after,"png_decoded_size":colour.png_decoded_size,"png_decoded_raw_sha256":colour.png_decoded_raw_sha256,
		"size":[_args.width,_args.height],"image_domain":"viewport capture converted to RGBA8 PNG/raw; not linear HDR",
		"draw_to_capture_us":Time.get_ticks_usec()-_draw_started,"since_start_us":Time.get_ticks_usec()-_started,
		"godot_static_bytes":OS.get_static_memory_usage(),"godot_static_peak_bytes":OS.get_static_memory_peak_usage()})
	print("BGS_SCENE_FRAME ",JSON.stringify({"sequence":_phase+1,"raw_sha256":hash,"png":_args["--out"].path_join(name+".png")}))
	if _phase==0 and _capture_effective.aa_compare:
		_aa_baseline_members_hash=_members_hash(members_after)
		# Reuse baseline colour pins and its already-saved diagnostic: NO re-publish.
		_receipt.aa_controls.append(_aa_record(0,colour,_aa_baseline_diagnostic,members_after))
		_aa_index=1
		if not _set_msaa(0): _stop(79); return
		_begin_control_draw(); return
	_phase+=1
	if _phase<4: call_deferred("_apply_phase"); return
	_finish_capture()


func _members_hash(value: Dictionary) -> String:
	return _v.sha(JSON.stringify(value,"",true,true).to_utf8_buffer())


func _begin_control_draw() -> void:
	# Same viewport/camera/nodes/material parameters. Only the explicitly named
	# frontend MSAA transition and diagnostic uniform change; no _apply_phase call.
	_diagnostic=true
	_runtime.set_diagnostic(true)
	call_deferred("_draw")


func _save_image(prefix: String, image: Image, data: PackedByteArray, original: int, quality_after: Dictionary, members: Dictionary) -> Dictionary:
	var png=image.save_png_to_buffer()
	if png.is_empty(): _v.fail("$frame","png_encode","PNG encoding returned no bytes"); return {}
	var decoded=Image.new()
	if decoded.load_png_from_buffer(png)!=OK or decoded.get_size()!=Vector2i(_args.width,_args.height): _v.fail("$frame","png_decode","Encoded PNG dimensions/decode differ from native capture"); return {}
	decoded.convert(Image.FORMAT_RGBA8)
	var decoded_bytes=decoded.get_data()
	if decoded_bytes!=data: _v.fail("$frame","png_decode","Encoded PNG decoded pixels differ from actual raw capture"); return {}
	if not _publish(prefix+".rgba8",data) or not _publish(prefix+".png",png): return {}
	_published_images+=1
	return {"raw":{"path":prefix+".rgba8","bytes":data.size(),"sha256":_v.sha(data)},"png":{"path":prefix+".png","bytes":png.size(),"sha256":_v.sha(png)},
		"original_format_enum":original,"stored_format_enum":Image.FORMAT_RGBA8,"size":[_args.width,_args.height],
		"png_decoded_size":[decoded.get_width(),decoded.get_height()],"png_decoded_raw_sha256":_v.sha(decoded_bytes),
		"quality_before":_draw_quality,"quality_after":quality_after,"members":members,"members_sha256":_members_hash(members),
		"scene_pin":_v.scene_pin,"dataset_id":_v.scene.dataset_id,"revision":_v.scene.revision,
		"draw_to_capture_us":Time.get_ticks_usec()-_draw_started,"since_start_us":Time.get_ticks_usec()-_started,
		"image_domain":"actual viewport converted to RGBA8 PNG/raw, not linear HDR"}


func _aa_record(index: int, colour: Dictionary, diagnostic: Dictionary, members: Dictionary) -> Dictionary:
	return {"control_index":index,"label":["baseline_4x","off","restored_4x"][index],
		"requested_msaa_samples":0 if index==1 else 4,"requested_msaa_name":"MSAA_DISABLED" if index==1 else "MSAA_4X",
		"colour":colour,"diagnostic":diagnostic,"colour_reuses_regular_baseline":index==0,
		"members":members,"members_sha256":_members_hash(members),"baseline_members_sha256":_aa_baseline_members_hash,
		"scene_pin":_v.scene_pin,"dataset_id":_v.scene.dataset_id,"revision":_v.scene.revision,
		"native_attachment_samples_observed":null,"effective_samples_derived":null,
		"proof_scope":"frontend/getter + stable member/image observations; parent fixed source/three-format capabilities and independent edge ROI qualify MSAA adoption"}


func _finish_capture() -> void:
	var compare=bool(_capture_effective.aa_compare)
	if _receipt.frames.size()!=4 or _receipt.aa_controls.size()!=(3 if compare else 0) or _published_images!=int(_capture_preflight.planned_images) or _receipt.manual_draw_count!=(12 if compare else 8):
		_v.fail("$capture","capture_schedule","Finite regular/control/image/draw counts differ from preflight"); _stop(74); return
	_receipt.status="captured"; _receipt.exit_code=0; _receipt.elapsed_us=Time.get_ticks_usec()-_started
	_receipt.capture_output_budget={"limit":int(_capture_effective.max_output_bytes),"origin":_capture_origins.max_output_bytes,
		"receipt_reserve_bytes":int(_capture_effective.receipt_reserve_bytes),"receipt_reserve_origin":_capture_origins.receipt_reserve_bytes,
		"bytes_before_receipt":_written_bytes,"actual_bytes_with_receipt":0,"published_images":_published_images,
		"published_files":_published_files,"published_files_scope":"image files before final receipt; final receipt pin is returned on stdout",
		"scope":"capture publication accounting only; scene-package output_bytes unchanged"}
	var receipt_bytes=PackedByteArray()
	var converged=false
	for unused in range(8):
		receipt_bytes=JSON.stringify(_receipt,"\t",true,true).to_utf8_buffer()
		var total=_v.add(_written_bytes,receipt_bytes.size(),"$capture_output/receipt")
		if total<0: _stop(74); return
		if int(_receipt.capture_output_budget.actual_bytes_with_receipt)==total:
			converged=true; break
		_receipt.capture_output_budget.actual_bytes_with_receipt=total
	if not converged: _v.fail("$capture_output/receipt","receipt_fixed_point","Capture receipt byte accounting did not converge"); _stop(74); return
	if not _publish("capture.json",receipt_bytes): _stop(74); return
	_finished=true; print(JSON.stringify({"ok":true,"receipt":{"path":_args["--out"].path_join("capture.json"),"bytes":receipt_bytes.size(),"sha256":_v.sha(receipt_bytes)}})); quit(0)


func _publish(name: String, bytes: PackedByteArray) -> bool:
	if _capture_effective.is_empty(): return _v.fail("$capture_output","capture_settings","No independently admitted capture budget")
	var is_receipt=name in ["capture.json","failed.json"]
	var reserve=int(_capture_effective.receipt_reserve_bytes)
	if is_receipt and bytes.size()>reserve: return _v.fail("$capture_output/receipt","receipt_reserve_bytes","Actual receipt exceeds reserved bytes")
	if _published_files.has(name): return _v.fail(name,"duplicate_publication","Capture/control reference attempted a duplicate file publication")
	var next_size = _v.add(_written_bytes,bytes.size(),"$capture_output")
	var cap=int(_capture_effective.max_output_bytes)
	var allowed=cap if is_receipt else cap-reserve
	if next_size<0 or next_size>allowed: return _v.fail("$capture_output","max_output_bytes","Actual capture publication exceeds independent cap or consumes reserved receipt space")
	var target=_args["--out"].path_join(name); var pending=_args["--out"].path_join("."+name+".pending")
	if not _owned_output or not _v._guard_absolute(_args["--out"],"directory"): return false
	var directory=DirAccess.open(_args["--out"])
	if directory==null: return _v.fail(target,"path_open","Cannot open checked owned output directory")
	if directory.is_link(target) or directory.is_link(pending) or directory.file_exists(target) or directory.dir_exists(target) or directory.file_exists(pending) or directory.dir_exists(pending): return _v.fail(target,"output_exists","Refusing existing/reparse output or pending leaf")
	var file=FileAccess.open(pending,FileAccess.WRITE)
	if file==null: return _v.fail(target,"write","Cannot create owned pending file")
	file.store_buffer(bytes); file.flush(); var error=file.get_error(); file.close()
	if error!=OK or not _v._guard_absolute(pending,"file") or FileAccess.get_sha256(pending)!=_v.sha(bytes): return _v.fail(pending,"write","Owned pending output/hash failed")
	if directory.is_link(target) or directory.file_exists(target) or directory.dir_exists(target) or DirAccess.rename_absolute(pending,target)!=OK or not _v._guard_absolute(target,"file") or FileAccess.get_sha256(target)!=_v.sha(bytes): return _v.fail(target,"write","Atomic owned output/hash failed")
	_written_bytes=next_size
	_published_files[name]={"bytes":bytes.size(),"sha256":_v.sha(bytes)}
	return true


func _stop(code: int) -> void:
	if _finished: return
	_finished=true
	var primary_error=_v.error.duplicate(true)
	var failed={"ok":false,"exit_code":code,"error":primary_error,"partial_frames":_receipt.get("frames",[]),"partial_aa_controls":_receipt.get("aa_controls",[]),
		"capture_settings":{"config_pin":_capture_config_pin,"effective":_capture_effective,"origins":_capture_origins,"fixed_quality":_fixed_quality()},
		"capture_preflight":_capture_preflight,"quality_observed":_quality_history,"published_files":_published_files,"published_images":_published_images,
		"manual_draw_count":_receipt.get("manual_draw_count",0),"actual_child_luid_observed":null,"native_attachment_samples_observed":null}
	var failure_receipt_error: Variant = null
	if _owned_output:
		_v.error={}
		if not _publish("failed.json",JSON.stringify(failed,"\t",true,true).to_utf8_buffer()):
			failure_receipt_error=_v.error.duplicate(true)
	# A secondary publication failure must not replace the original failure.
	_v.error=primary_error
	print(JSON.stringify({"ok":false,"exit_code":code,"error":primary_error,"failure_receipt_error":failure_receipt_error,"phase":_phase,"aa_control":_aa_index,"capture_settings":failed.capture_settings,"capture_preflight":_capture_preflight}))
	push_error(JSON.stringify({"ok":false,"exit_code":code,"error":primary_error,"failure_receipt_error":failure_receipt_error}))
	quit(code)
