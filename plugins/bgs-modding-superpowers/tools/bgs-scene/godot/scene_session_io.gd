extends RefCounted
## Managed-local Windows files only. This is not authentication, a filesystem
## sandbox or an atomic no-follow transaction against hostile local writers.
const Validation = preload("res://scene_package_validation.gd")
const Admission = preload("res://scene_json_admission.gd")
const CaptureConfig = preload("res://scene_capture_config.gd")
const SceneControl = preload("res://scene_control.gd")
const DEFAULTS = {"poll_ms":50,"max_requests":512,"max_request_bytes":65536,
	"max_response_bytes":8388608,"max_captures":32,"max_session_output_bytes":1073741824}
const DOMAINS = {"poll_ms":[1,1000],"max_requests":[1,100000],"max_request_bytes":[1,1048576],
	"max_response_bytes":[4096,16777216],"max_captures":[1,100000],"max_session_output_bytes":[1048576,9007199254740991]}
var error: Dictionary = {}
var startup: Dictionary = {}
var startup_pin: Dictionary = {}
var limits: Dictionary = {}
var origins: Dictionary = {}
var capture: Dictionary = {}
var capture_origins: Dictionary = {}
var capture_preflight: Dictionary = {}
var output = ""
var owned = false
var written_bytes = 0
var published: Dictionary = {}
var capture_count = 0


func fail(path: String, code: String, message: String) -> bool:
	error={"path":path,"code":code,"message":message}
	return false


func _guard(path: String, kind: String) -> bool:
	var v=Validation.new()
	if v._guard_absolute(path,kind): return true
	error=v.error.duplicate(true)
	return false


func _pin(value: Variant, path: String, cap: int) -> Dictionary:
	var v=Validation.new()
	if not v.keys(value,["path","bytes","sha256"],path) or not value.path is String or not v.uint(value.bytes,1,cap,path+"/bytes") or not v.hash_string(value.sha256,path+"/sha256"):
		error=v.error if not v.error.is_empty() else {"path":path,"code":"pin","message":"Invalid pin"}
		return {"ok":false}
	if not _guard(value.path,"file"): return {"ok":false}
	var file=FileAccess.open(value.path,FileAccess.READ)
	if file==null: fail(path,"read","Cannot open pinned file"); return {"ok":false}
	if file.get_length()!=int(value.bytes): file.close(); fail(path,"pin_length","Pinned length differs before allocation"); return {"ok":false}
	var raw=file.get_buffer(int(value.bytes)); var after=file.get_length(); file.close()
	if raw.size()!=int(value.bytes) or after!=int(value.bytes) or v.sha(raw)!=value.sha256:
		fail(path,"pin_hash","Once-read pinned bytes differ"); return {"ok":false}
	var parsed=Admission.new().admit(raw,cap)
	if not parsed.ok: error=parsed.error; return {"ok":false}
	return {"ok":true,"value":parsed.value}


func load_startup(argv: PackedStringArray) -> bool:
	if OS.get_name()!="Windows": return fail("$session","filesystem_profile","Qualified managed-local IO requires Windows")
	var flags: Dictionary = {}
	if argv.size()!=6: return fail("$argv","usage","Only --session/--session-bytes/--session-sha256 are accepted")
	for i in range(0,argv.size(),2):
		if not argv[i] in ["--session","--session-bytes","--session-sha256"] or flags.has(argv[i]): return fail("$argv","usage","Unknown/repeated startup flag")
		flags[argv[i]]=argv[i+1]
	var v=Validation.new()
	var count=Admission.new().admit(str(flags["--session-bytes"]).to_utf8_buffer(),32)
	if not count.ok or not v.uint(count.get("value"),1,65536,"$session/bytes"): return fail("$session/bytes","pin_length","Invalid bounded startup length")
	startup_pin={"path":flags["--session"],"bytes":int(count.value),"sha256":flags["--session-sha256"]}
	var entry=_pin(startup_pin,"$session",65536)
	if not entry.ok: return false
	var startup_keys := ["schema","session_id","scene","capture_config","expected_device_name","work_root","output","package_limits","control_limits"]
	if entry.value is Dictionary and entry.value.has("lifecycle"): startup_keys.append("lifecycle")
	if not v.keys(entry.value,startup_keys,"$session"):
		error=v.error; return false
	startup=entry.value
	if startup.has("lifecycle"):
		var life = startup.lifecycle
		if not v.keys(life,["launcher_pid","owner_pid","idle_ms"],"$session/lifecycle") or not v.uint(life.launcher_pid,1,4294967295,"$session/lifecycle/launcher_pid") or not v.uint(life.owner_pid,0,4294967295,"$session/lifecycle/owner_pid") or not v.uint(life.idle_ms,100,604800000,"$session/lifecycle/idle_ms"):
			error=v.error; return false
	if startup.schema!="bgs-scene-godot-session/v1" or not v.id(startup.session_id,"$session/session_id") or not v.id(startup.expected_device_name,"$session/expected_device_name"):
		return fail("$session","schema","Invalid startup schema or identity")
	if not startup.work_root is String or not startup.output is String or not startup.package_limits is Dictionary or not startup.control_limits is Dictionary:
		return fail("$session","record_keys","Invalid startup path/limit types")
	for name in startup.package_limits:
		if not Validation.DEFAULTS.has(name) or not v.uint(startup.package_limits[name],1,Validation.MAX_U,"$session/package_limits/"+str(name)):
			return fail("$session/package_limits","budget_keys","Unknown/invalid local package limit")
	if not v.keys(startup.scene,["path","bytes","sha256"],"$session/scene") or not startup.scene.path is String or not v.uint(startup.scene.bytes,1,int(startup.package_limits.get("manifest_bytes",Validation.DEFAULTS.manifest_bytes)),"$session/scene/bytes") or not v.hash_string(startup.scene.sha256,"$session/scene/sha256"):
		error=v.error if not v.error.is_empty() else {"path":"$session/scene","code":"pin","message":"Invalid scene pin"}; return false
	limits=DEFAULTS.duplicate(true)
	for name in limits: origins[name]="default"
	for name in startup.control_limits:
		if not DOMAINS.has(name) or not v.uint(startup.control_limits[name],DOMAINS[name][0],DOMAINS[name][1],"$session/control_limits/"+str(name)):
			return fail("$session/control_limits","control_limit","Unknown/out-of-domain control limit")
		limits[name]=int(startup.control_limits[name]); origins[name]="session"
	if int(limits.max_response_bytes)*2>int(limits.max_session_output_bytes): return fail("$session/control_limits","output_reserve","Session cap cannot reserve a response and final terminal record")
	var config=_pin(startup.capture_config,"$session/capture_config",65536)
	if not config.ok: return false
	if not config.value is Dictionary: return fail("$session/capture_config","config_root","Pinned capture config must be an object")
	var resolved=CaptureConfig.resolve({},config.value,{})
	if not resolved.ok: error=resolved.error; return false
	capture=resolved.effective.duplicate(true); capture_origins=resolved.origins.duplicate(true)
	if capture.aa_compare: return fail("$session/capture_config","aa_compare","Persistent worker does not schedule AA comparisons")
	capture_preflight=CaptureConfig.preflight(capture)
	if not capture_preflight.ok: error=capture_preflight.error; return false
	# Keep the original FOUR-image conservative preflight, not a four-image run.
	if int(capture_preflight.planned_images)!=4: return fail("$capture_preflight","preflight_api","Expected unchanged conservative four-image bound")
	return true


func _normal(path: String) -> String:
	return path.replace("\\","/").trim_suffix("/").to_lower()


func _overlap(left: String, right: String) -> bool:
	var a=_normal(left); var b=_normal(right)
	return a==b or a.begins_with(b+"/") or b.begins_with(a+"/")


func claim(protected_paths: Array) -> bool:
	var v=Validation.new()
	var work=startup.work_root
	output=startup.output
	if not _guard(work,"directory") or not v.physical(output,"$output"): return fail("$output","ownership","Expected guarded local work root and ordinary output")
	if _normal(work).length()<=3 or not _normal(output).begins_with(_normal(work)+"/"): return fail("$output","ownership","Output must be fresh child below non-root owned work root")
	var protected=protected_paths.duplicate()
	protected.append(ProjectSettings.globalize_path("res://").trim_suffix("/"))
	protected.append(startup_pin.path)
	protected.append(startup.capture_config.path)
	for name in ["TEMP","TMP","TMPDIR","OneDrive","OneDriveConsumer","OneDriveCommercial"]:
		var path=OS.get_environment(name)
		if not path.is_empty(): protected.append(path)
	var local=OS.get_environment("LOCALAPPDATA")
	if not local.is_empty(): protected.append(local.path_join("Temp"))
	for path in protected:
		if _overlap(output,str(path)): return fail("$output","ownership","Output overlaps protected package/provider/source/staged/temporary tree")
	if not _guard(output.get_base_dir(),"directory"): return false
	var parent=DirAccess.open(output.get_base_dir())
	if parent==null or parent.is_link(output) or parent.file_exists(output) or parent.dir_exists(output): return fail("$output","output_exists","Fresh output leaf required; no overwrite")
	if DirAccess.make_dir_absolute(output)!=OK: return fail("$output","output_claim","Exclusive session directory creation failed")
	owned=true
	if not _guard(output,"directory"): return false
	for name in ["requests","responses","captures"]:
		if DirAccess.make_dir_absolute(output.path_join(name))!=OK or not _guard(output.path_join(name),"directory"): return fail("$output","output_claim","Cannot create fixed new session subdirectory")
	return true


func _has_leaf(directory: DirAccess, path: String) -> bool:
	return directory.is_link(path) or directory.file_exists(path) or directory.dir_exists(path)


func next_file(sequence: int) -> Dictionary:
	var dir_path=output.path_join("requests")
	if not owned or not _guard(dir_path,"directory"): return {"found":false,"terminal":true,"error":error.duplicate(true)}
	var directory=DirAccess.open(dir_path)
	if directory==null: fail("$requests","read","Cannot open checked request directory"); return {"found":false,"terminal":true,"error":error.duplicate(true)}
	var path=dir_path.path_join("%08d.json"%sequence)
	if not _has_leaf(directory,path): return {"found":false,"terminal":false}
	if not _guard(path,"file"): return {"found":true,"raw":PackedByteArray(),"error":error.duplicate(true),"sha256":null}
	var file=FileAccess.open(path,FileAccess.READ)
	if file==null: return {"found":true,"raw":PackedByteArray(),"error":{"path":"$request","code":"request_read","message":"Cannot open formal request"},"sha256":null}
	var length=file.get_length()
	if length>int(limits.max_request_bytes):
		file.close()
		# Do not stream an arbitrarily large rejected file on the main thread just
		# to hash it. Null is reserved for the explicit internal IO rejection.
		return {"found":true,"raw":PackedByteArray(),"error":{"path":"$request","code":"max_request_bytes","message":"Request exceeds cap before allocation; request ID/hash unavailable"},"sha256":null}
	var raw=file.get_buffer(length); var after=file.get_length(); var read_error=file.get_error(); file.close()
	if raw.size()!=length or after!=length or not read_error in [OK,ERR_FILE_EOF]:
		return {"found":true,"raw":PackedByteArray(),"error":{"path":"$request","code":"request_read","message":"Formal request changed or could not be read completely"},"sha256":null}
	return {"found":true,"raw":raw,"error":{},"sha256":Validation.new().sha(raw)}


static func request_io_rejection(prepared: Dictionary, detail: Dictionary) -> Dictionary:
	# Private integration seam, not a request operation or a model validator.
	# Preserve authoritative ordinal/revision/candidate from prepare. Call only
	# for next_file.error, never for fully read malformed JSON (which has a hash).
	var rejected=prepared.duplicate(true)
	rejected.ok=false
	rejected.action="reject"
	rejected.request_id=null
	rejected.request_sha256=null
	rejected.error={"path":"$request","code":"request_io_admission","message":"Formal request IO admission rejected before complete read",
		"detail":{"code":str(detail.get("code","request_read")).left(128),"path":str(detail.get("path","$request")).left(256),
			"message":str(detail.get("message","Request bytes/hash unavailable")).left(512)}}
	return rejected


static func response_record(base: Dictionary, session_id: String, scene: Dictionary, result: Dictionary, output_bytes: int) -> Dictionary:
	# Formatting only: base is a narrow prospective projection or actual model
	# commit result. The worker checks the latter before passing it here.
	var response=base.duplicate(true)
	response["schema"]="bgs-scene-godot-control-result/v1"
	response["session_id"]=session_id
	response["scene"]=scene.duplicate(true)
	response["result"]=result.duplicate(true)
	if not result.is_empty():
		response.result["state_revision"]=base.state_revision
		response.result["next_sequence"]=base.next_sequence
		response.result["session_output_bytes_before_response"]=output_bytes
	return response


static func measure_response(candidate: Dictionary, max_response_bytes: int, final_reserve_bytes: int) -> Dictionary:
	# Private pure sizing/admission seam for a COMPLETE actual prospective record.
	# Same serializer as publish_json; never a capture estimate or model validator.
	var check=Validation.new()
	if not check.uint(max_response_bytes,4096,16777216,"$response/max_response_bytes") or not check.uint(final_reserve_bytes,0,Validation.MAX_U,"$response/final_reserve_bytes"):
		return {"ok":false,"error":check.error,"raw":PackedByteArray(),"response_bytes":0,"reserved_bytes":0}
	var raw=JSON.stringify(candidate,"",true,true).to_utf8_buffer()
	if raw.size()>max_response_bytes:
		return {"ok":false,"error":{"path":"$response","code":"max_response_bytes","message":"Complete serialized response exceeds configured bound"},
			"raw":PackedByteArray(),"response_bytes":raw.size(),"reserved_bytes":0}
	var reserved=check.add(raw.size(),final_reserve_bytes,"$response/final_reserve_bytes")
	if reserved<0: return {"ok":false,"error":check.error,"raw":PackedByteArray(),"response_bytes":raw.size(),"reserved_bytes":0}
	return {"ok":true,"error":{},"raw":raw,"response_bytes":raw.size(),"reserved_bytes":reserved}


func admit_operation(image_reserve: int = 0) -> Dictionary:
	var response=int(limits.max_response_bytes)
	var cap=int(limits.max_session_output_bytes)
	if image_reserve<0 or written_bytes>cap-response-response or image_reserve>cap-written_bytes-response-response:
		return {"ok":false,"error":{"path":"$session_output","code":"max_session_output_bytes","message":"Cannot reserve full response and one final terminal record"}}
	return {"ok":true,"error":{}}


func begin_capture(count: int = 1) -> Dictionary:
	if count < 1 or count > SceneControl.MAX_CAPTURE_POSES or count > int(limits.max_captures)-capture_count:
		return {"ok":false,"error":{"path":"$capture","code":"max_captures","message":"Cannot reserve all requested frames"}}
	var reserve=int(capture_preflight.raw_bytes)+int(capture_preflight.png_reserve_bytes)
	if reserve>int(capture.max_output_bytes)-int(limits.max_response_bytes):
		return {"ok":false,"error":{"path":"$capture","code":"max_output_bytes","message":"Conservative image bound plus complete response exceeds single-capture cap"}}
	return admit_operation(reserve*count)


func new_capture_dir() -> String:
	var parent_path=output.path_join("captures")
	if not _guard(parent_path,"directory"): return ""
	var name="%08d"%(capture_count+1)
	var path=parent_path.path_join(name)
	var parent=DirAccess.open(parent_path)
	if parent==null or _has_leaf(parent,path) or DirAccess.make_dir_absolute(path)!=OK or not _guard(path,"directory"):
		fail("$captures","output_exists","Capture requires new server-sequence directory"); return ""
	capture_count+=1
	return "captures/"+name


func publish(relative: String, bytes: PackedByteArray, terminal: bool = false) -> bool:
	# Every name is selected by this module/worker, never a request string.
	if not owned or relative.is_empty() or relative.begins_with("/") or relative.contains("\\") or relative.contains(":"):
		return fail("$publication","ownership","Invalid owned publication")
	for part in relative.split("/",true):
		if part.is_empty() or part in [".",".."]: return fail("$publication","ownership","Invalid owned publication component")
	var cap=int(limits.max_session_output_bytes)
	var reserve=0 if terminal else int(limits.max_response_bytes)
	if written_bytes>cap-reserve or bytes.size()>cap-reserve-written_bytes: return fail("$publication","max_session_output_bytes","Actual bytes exceed session cap/final reserve")
	if published.has(relative): return fail("$publication","output_exists","Immutable publication already recorded")
	var target=output.path_join(relative); var parent_path=target.get_base_dir()
	if not _guard(parent_path,"directory"): return false
	var directory=DirAccess.open(parent_path)
	var pending=parent_path.path_join("."+target.get_file()+".pending")
	if directory==null or _has_leaf(directory,target) or _has_leaf(directory,pending): return fail("$publication","output_exists","Existing/reparse final or pending retained")
	var file=FileAccess.open(pending,FileAccess.WRITE)
	if file==null: return fail("$publication","write","Cannot create owned pending leaf")
	file.store_buffer(bytes); file.flush(); var result=file.get_error(); file.close()
	# Count bytes actually written even when publication later fails. Terminal
	# failures never claim rollback of either memory or partial output.
	if FileAccess.file_exists(pending):
		var observed=FileAccess.open(pending,FileAccess.READ)
		if observed!=null: written_bytes+=observed.get_length(); observed.close()
	if result!=OK or not _guard(pending,"file") or FileAccess.get_sha256(pending)!=Validation.new().sha(bytes): return fail("$publication","write","Pending write/readback failed")
	if _has_leaf(directory,target) or DirAccess.rename_absolute(pending,target)!=OK or not _guard(target,"file") or FileAccess.get_sha256(target)!=Validation.new().sha(bytes): return fail("$publication","write","Immutable publication/readback failed")
	published[relative]={"bytes":bytes.size(),"sha256":Validation.new().sha(bytes)}
	return true


func publish_ready(ready: Dictionary) -> bool:
	# Do not truncate or relax the response cap. Keep a byte-identical ready
	# record when it fits; an oversized roster is a separate, pinned artifact.
	var raw := JSON.stringify(ready,"",true,true).to_utf8_buffer()
	var cap := int(limits.max_response_bytes)
	if raw.size() <= cap: return publish("ready.json",raw)
	var room := admit_operation(raw.size())
	if not room.ok:
		error = room.error
		return false
	var detail := "ready-details.json"
	var summary := {}
	for key in ["schema","session_id","scene","worker_pid","startup_pin","device","state_revision","next_sequence","control_limits"]:
		summary[key] = ready[key]
	var uploads: Array = ready.setup.uploads
	var reasons := {"max_response_bytes":1}
	for item in uploads:
		if str(item.get("mip_source", "")).ends_with("level0-only-truncated-source"):
			reasons["level0-only-truncated-source"] = reasons.get("level0-only-truncated-source",0) + 1
	var layers: int = ready.setup.get("layered_materials",{}).get("surfaces",{}).get("layer0_fallback",0)
	if layers > 0: reasons["layer0_fallback"] = layers
	var fog: String = ready.setup.get("preview_fog",{}).get("degraded_reason","")
	if not fog.is_empty(): reasons[fog] = 1
	var ids: Array = ready.initial_state.placements.keys()
	summary["ready_summary"] = {"instances":ids.size(),"draws":ready.members.get("nodes_count",ready.members.get("nodes",{}).size()),
		"sources":ready.sources.size(),"uploads":uploads.size(),"degraded_reasons":reasons,
		"instance_sample":ids.slice(0,8),"upload_sample":uploads.slice(0,8)}
	summary["ready_details"] = {"path":output.path_join(detail),"bytes":raw.size(),"sha256":Validation.new().sha(raw)}
	# Also honour low configured limits with a very long path or sample row.
	if JSON.stringify(summary,"",true,true).to_utf8_buffer().size() > cap:
		summary.ready_summary.erase("upload_sample")
		summary.ready_summary.erase("instance_sample")
	if not publish(detail,raw): return false
	return publish_json("ready.json",summary)


func publish_json(relative: String, value: Dictionary, terminal: bool = false) -> bool:
	var bytes=JSON.stringify(value,"",true,true).to_utf8_buffer()
	if bytes.size()>int(limits.max_response_bytes): return fail("$publication","max_response_bytes","Complete JSON exceeds response bound; no truncation")
	return publish(relative,bytes,terminal)
