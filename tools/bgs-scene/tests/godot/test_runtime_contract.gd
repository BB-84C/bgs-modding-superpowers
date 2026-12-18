extends SceneTree
## SOURCE parse/API inspection only. No Runtime.new(), initialize(), draw() or GPU.
## Parent executes this under its original headless Job; staging never executes it.
const Runtime = preload("res://scene_runtime.gd")
const SceneControl = preload("res://scene_control.gd")
const Worker = preload("res://scene_worker.gd")
const SessionIO = preload("res://scene_session_io.gd")
var failures: Array = []

func methods(script: Script, expected: Dictionary) -> void:
	var actual: Dictionary = {}
	for entry in script.get_script_method_list():
		# Check the arity a caller must supply. camera_only and compact are
		# optional fast paths, not new required arguments for existing users.
		actual[entry.name] = entry.args.size() - entry.default_args.size()
	for name in expected:
		if not actual.has(name) or actual[name] != expected[name]:
			failures.append({"method":name,"expected_arity":expected[name],"actual_arity":actual.get(name)})

func _initialize() -> void:
	methods(Runtime, {"initialize":5,"apply_absolute":2,"members":0,"device_facts":0,
		"setup_receipt":0,"set_diagnostic":1,"set_msaa":1,"quality_snapshot":0,
		"quality_matches":1,"draw":1})
	methods(SceneControl, {"configure":5,"prepare":2,"commit":2,"snapshot":0})
	# IO/worker public method names are not specified by CONTROL v2. Loading these
	# scripts checks parser/dependency availability without inventing an API.
	if not Worker is Script or not SessionIO is Script:
		failures.append({"error":"worker/IO Script resource unavailable"})
	print(JSON.stringify({"ok":failures.is_empty(),"scope":"SOURCE parse/API arity only; not behavior or GPU proof", "failures":failures}))
	quit(0 if failures.is_empty() else 1)
