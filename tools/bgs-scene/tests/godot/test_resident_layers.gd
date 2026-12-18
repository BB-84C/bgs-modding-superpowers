extends SceneTree
## Exercise material admission independently of the compressed geometry fixture.
const Validation = preload("res://scene_package_validation.gd")
const Fixture = preload("res://tests/godot/package_fixture.gd")

func _initialize() -> void:
	var fixture = Fixture.new()
	var bundle: Dictionary = fixture.make(true)
	var input: Dictionary = bundle.scene
	var v = Validation.new()
	v.scene = input
	v.tables = {"textures": {}, "sources": {}}
	for t in input.textures: v.tables.textures[t.texture_id] = t
	for s in input.sources: v.tables.sources[s.source_id] = s
	var two: Dictionary = input.surfaces[1].material
	var three: Dictionary = two.duplicate(true)
	three.kind = "fixed-opaque-n-layer-v1"
	three.layers.append(three.layers[1].duplicate(true))
	var stage := {"blender":three.blender,"blender_mask":three.blender_mask}
	three.erase("blender"); three.erase("blender_mask")
	three.blends = [stage,stage.duplicate(true)]
	var failures: Array = []
	if not v._materials(): failures.append(["two layers accepted", v.error.duplicate()])
	input.surfaces[1].material = three
	v.error = {}
	if not v._materials(): failures.append(["three layers accepted", v.error.duplicate()])
	var last: Dictionary = three.blends.pop_back()
	v.error = {}
	if v._materials() or v.error.get("code") != "blends": failures.append(["arity", v.error.duplicate()])
	three.blends.append(last)
	last.blender_mask.texture_id = "t3"
	v.error = {}
	if v._materials() or v.error.get("code") != "texture_qualifier" or not str(v.error.get("path")).ends_with("blends/1/blender_mask"):
		failures.append(["second mask cannot use global detail", v.error.duplicate()])
	last.blender_mask.texture_id = "t2"
	input.surfaces[1].geometry.rgba8.count = 0
	stage.blender.use_vertex_mask = false
	v.error = {}
	if v._materials() or v.error.get("code") != "missing_rgba" or not str(v.error.get("path")).ends_with("blends/1"):
		failures.append(["second stage requires real RGBA", v.error.duplicate()])
	input.surfaces[1].geometry.rgba8.count = 3
	for f in input.files: v.buffers[f.file_id] = bundle.payloads[f.path]
	last.blender_mask.uv.scale[0] = 3.4e38
	last.blender_mask.uv.offset[0] = 3.4e38
	v.error = {}
	if v._validate_binary() or v.error.get("code") != "uv_overflow":
		failures.append(["second mask's transformed UV arithmetic checked", v.error.duplicate()])
	print(JSON.stringify({"checks":6,"failures":failures}))
	quit(0 if failures.is_empty() else 1)
