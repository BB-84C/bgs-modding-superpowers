extends SceneTree
## Parent-run finite owned-filesystem test. No renderer/exporter/fixture creation.
const Validation = preload("res://scene_package_validation.gd")
const Admission = preload("res://scene_json_admission.gd")
var checks=0
var failures: Array = []

func check(value: bool, name: String) -> void:
	checks+=1
	if not value: failures.append(name); push_error("PATH TEST: "+name)

func stop_setup(message: String) -> void:
	print(JSON.stringify({"ok":false,"setup_error":message,"failures":failures}))
	quit(1)

func _initialize() -> void:
	call_deferred("_tests")

func _tests() -> void:
	if OS.get_name()!="Windows": stop_setup("Only ordinary Windows DOS path IO is qualified"); return
	var args=OS.get_cmdline_user_args()
	var parsed: Dictionary = {}
	if args.size()!=6: stop_setup("--fixture ABS --fixture-bytes U --fixture-sha256 H required"); return
	for i in range(0,args.size(),2):
		if not args[i] in ["--fixture","--fixture-bytes","--fixture-sha256"] or parsed.has(args[i]): stop_setup("Unknown/repeated fixture flag"); return
		parsed[args[i]]=args[i+1]
	var v=Validation.new()
	var number=Admission.new().admit(parsed["--fixture-bytes"].to_utf8_buffer(),128)
	if not number.ok or typeof(v.u(number.value,1,65536))!=TYPE_INT or not v.hash_string(parsed["--fixture-sha256"],"$fixture/pin") or not v._guard_absolute(parsed["--fixture"],"file"):
		stop_setup("Invalid/unreadable owned fixture pin: "+JSON.stringify(v.error)); return
	var file=FileAccess.open(parsed["--fixture"],FileAccess.READ)
	if file==null: stop_setup("Fixture open failed"); return
	var length=int(number.value)
	if file.get_length()!=length: file.close(); stop_setup("Fixture length mismatch"); return
	var bytes=file.get_buffer(length); var after=file.get_length(); file.close()
	if bytes.size()!=length or after!=length or v.sha(bytes)!=parsed["--fixture-sha256"]: stop_setup("Fixture bytes/hash mismatch"); return
	var admitted=Admission.new().admit(bytes,65536)
	if not admitted.ok or not v.keys(admitted.value,["schema","owned_root","ordinary_directory","ordinary_pin","absent_file","reparse_directory","reparse_tag"],"$fixture"):
		stop_setup("Invalid fixture schema"); return
	var fixture=admitted.value
	if not fixture.owned_root is String or fixture.owned_root.replace("\\","/").trim_suffix("/").length()<=2:
		stop_setup("Fixture owner cannot be a drive root or non-string"); return
	if fixture.schema!="bgs-scene-godot-path-fixture/v1" or not fixture.owned_root is String or not v._guard_absolute(fixture.owned_root,"directory") or not v.keys(fixture.ordinary_pin,["path","bytes","sha256"],"$fixture/ordinary_pin"):
		stop_setup("Invalid fixture ownership declaration"); return
	var owner=fixture.owned_root.replace("\\","/").trim_suffix("/").to_lower()+"/"
	for path in [parsed["--fixture"],fixture.ordinary_directory,fixture.ordinary_pin.path,fixture.absent_file,fixture.reparse_directory]:
		if not path is String or not v.physical(path,"$fixture/path") or not path.replace("\\","/").to_lower().begins_with(owner): stop_setup("Fixture path outside caller-owned root"); return
	if not v.uint(fixture.ordinary_pin.bytes,1,65536,"$fixture/ordinary_pin/bytes") or not v.hash_string(fixture.ordinary_pin.sha256,"$fixture/ordinary_pin/sha256") or not v.uint(fixture.reparse_tag,1,4294967295,"$fixture/reparse_tag"):
		stop_setup("Fixture ordinary-data/reparse receipt invalid"); return
	check(v._guard_absolute(fixture.ordinary_directory,"directory"),"ordinary existing directory")
	check(v._guard_absolute(fixture.ordinary_pin.path,"file"),"ordinary existing file")
	v.error={}
	check(not v._guard_absolute(fixture.absent_file,"file"),"absent leaf fails")
	check(v.error.get("code")=="path_missing_or_unqueryable","absent/unqueryable is not inferred safe")
	v.error={}
	check(not v._guard_absolute(fixture.ordinary_directory,"file"),"directory as file fails")
	check(v.error.get("code")=="path_type","directory/file mismatch classified")
	v.error={}
	check(not v._guard_absolute(fixture.ordinary_pin.path.path_join("child.bin"),"file"),"file in intermediate component fails")
	check(v.error.get("code")=="path_component_not_directory","intermediate file classified")
	v.error={}
	check(not v._guard_absolute(fixture.reparse_directory,"directory"),"existing junction/symlink/other reparse directory rejected")
	check(v.error.get("code")=="path_reparse","must observe actual reparse, not pass because fixture is missing")
	v.error={}
	check(not v._guard_absolute(fixture.reparse_directory.path_join("payload.bin"),"file"),"reparse ancestor rejected before child read")
	check(v.error.get("code")=="path_reparse","reparse prefix classified")
	v.error={}
	check(not v._guard_absolute(fixture.ordinary_directory.path_join("../ordinary/payload.bin"),"file"),"raw dot path not normalized into acceptance")
	v.error={}; v._root=fixture.ordinary_directory; v._memory_only=false
	var descriptor={"file_id":"unit-payload","path":fixture.ordinary_pin.path.replace("\\","/").get_file(),"bytes":fixture.ordinary_pin.bytes,"sha256":fixture.ordinary_pin.sha256}
	var actual=v._read_payload(descriptor)
	check(v.error.is_empty() and actual.size()==int(fixture.ordinary_pin.bytes) and v.sha(actual)==fixture.ordinary_pin.sha256,"production once-read payload length/hash helper")
	v.error={}; descriptor.sha256="0".repeat(64)
	v._read_payload(descriptor)
	check(v.error.get("code")=="payload_pin","wrong hash fails without fallback")
	print(JSON.stringify({"scope":"finite owned DOS path/once-read fixture; NOT all-tag runtime matrix or rendering acceptance","checks":checks,"failures":failures,
		"fixture_pin":{"path":parsed["--fixture"],"bytes":length,"sha256":v.sha(bytes)},"parent_reported_reparse_tag":fixture.reparse_tag}))
	quit(0 if failures.is_empty() else 1)
