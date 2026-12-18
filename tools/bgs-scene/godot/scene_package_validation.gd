extends RefCounted
## Internal bgs-scene-cpu-package/v1 admission. No source game files are opened.
const Admission = preload("res://scene_json_admission.gd")
const MAX_U = 9007199254740991
const F32_MAX = 3.4028234663852886e38
const ROLES = ["color", "normal", "roughness", "metalness", "occlusion"]
## Starfield packages carry CDB materials and complete TBN frames. The other native dialects
## (FO4 BGSM, TES5 embedded NIF lighting) derive materials inline and have no frame stream, so the
## consumer supplies flat geometric normals; every other v1 rule is unchanged.
const GAMES = ["starfield", "fallout4", "skyrim-se-classic", "skyrim-ng"]
const DEFAULTS = {"models":4096,"instances":4096,"draws":65536,"object_surfaces":4096,
	"source_file_bytes":536870912,"unique_input_bytes":536870912,"object_input_bytes":536870912,
	"geometry_bytes":536870912,"object_geometry_bytes":536870912,"textures":4096,
	"decoded_texture_bytes":536870912,"decode_scratch_bytes":1048576,"manifest_bytes":16777216,
	"output_bytes":2147483648,"working_set_estimate_bytes":2147483648,"working_set_headroom_bytes":268435456}
# Qualified source: Godot 4.7.2-stable, commit
# ed1daf0bf001b61586d9930840f2f1394092c079, drivers/windows/dir_access_windows.cpp
# https://github.com/godotengine/godot/blob/ed1daf0bf001b61586d9930840f2f1394092c079/drivers/windows/dir_access_windows.cpp#L470-L479
# is_link checks ALL FILE_ATTRIBUTE_REPARSE_POINT tags, but INVALID attributes
# also return false. Existence/type/open checks below are therefore mandatory.
# This is managed local owned-directory checking, NOT atomic no-follow IO.

var error: Dictionary = {}
var scene: Dictionary = {}
var tables: Dictionary = {}
var buffers: Dictionary = {}
var budget_report: Dictionary = {}
var scene_pin: Dictionary = {}
var _root = ""
var _local: Dictionary = {}
var _memory: Dictionary = {}
var _memory_only = false
var _file_uses: Dictionary = {}
var _texture_uses: Dictionary = {}
var _cube_faces: Dictionary = {}
var _surface_geometry: Dictionary = {}
var _manifest_bytes = 0
var _defer_payloads := false
var _part_ok := false
var _checked_mips := {}
var admission_us := {}


func fail(path: String, code: String, message: String) -> bool:
	if error.is_empty():
		error = {"path":path,"code":code,"message":message}
	return false


func keys(value: Variant, expected: Array, path: String) -> bool:
	if not value is Dictionary or value.size() != expected.size():
		return fail(path,"record_keys","Missing/unknown record fields")
	for name in expected:
		if not value.has(name):
			return fail(path + "/" + name,"record_keys","Missing field")
	return true


func u(value: Variant, lo: int = 0, hi: int = MAX_U) -> Variant:
	if typeof(value) != TYPE_INT and typeof(value) != TYPE_FLOAT:
		return null
	if not is_finite(float(value)) or value < lo or value > hi or float(value) != floorf(float(value)):
		return null
	return int(value)


func uint(value: Variant, lo: int, hi: int, path: String) -> bool:
	return typeof(u(value,lo,hi)) == TYPE_INT or fail(path,"integer","Expected bounded integral JSON number, not bool/string")


func eq_u(value: Variant, expected: int, path: String) -> bool:
	return (typeof(u(value)) == TYPE_INT and int(value) == expected) or fail(path,"integer_equal","Integer field differs from recomputed value")


func boolean(value: Variant, path: String) -> bool:
	return typeof(value) == TYPE_BOOL or fail(path,"boolean","Expected actual JSON boolean")


func f(value: Variant) -> bool:
	return (typeof(value) == TYPE_INT or typeof(value) == TYPE_FLOAT) and is_finite(float(value)) and absf(float(value)) <= F32_MAX


func vector(value: Variant, count: int, path: String, unit: bool = false) -> bool:
	if not value is Array or value.size() != count:
		return fail(path,"vector","Wrong finite f32 vector length")
	for i in range(count):
		if not f(value[i]) or (unit and (value[i] < 0 or value[i] > 1)):
			return fail(path+"/%d"%i,"f32","Expected finite f32 in declared domain")
	return true


func id(value: Variant, path: String) -> bool:
	if not value is String or value.is_empty() or value.to_utf8_buffer().size() > 256:
		return fail(path,"id","ID must be nonempty UTF-8, at most 256 bytes")
	for i in range(value.length()):
		var cp = value.unicode_at(i)
		if cp < 32 or (cp >= 127 and cp <= 159):
			return fail(path,"id","Control character in ID")
	return true


func hash_string(value: Variant, path: String) -> bool:
	if not value is String or value.length() != 64:
		return fail(path,"sha256","Expected lowercase SHA-256")
	for ch in value:
		if not ch in "0123456789abcdef":
			return fail(path,"sha256","Expected lowercase SHA-256")
	return true


func logical(value: Variant, path: String) -> bool:
	if not value is String or value.is_empty() or value.begins_with("/") or value != value.to_lower():
		return fail(path,"logical_path","Expected canonical lowercase relative path")
	for i in range(value.length()):
		var cp = value.unicode_at(i)
		if cp < 32 or cp >= 127 or value[i] in "\\:*?\"<>|":
			return fail(path,"logical_path","Non-ASCII/control/ADS/wildcard in path")
	for part in value.split("/",true):
		var stem = part.split(".")[0]
		if part.is_empty() or part in [".",".."] or part.ends_with(".") or part.ends_with(" ") or stem in ["con","prn","aux","nul"] or (stem.length()==4 and stem.left(3) in ["com","lpt"] and stem[3] in "123456789"):
			return fail(path,"logical_path","Empty/dot/DOS alias component")
	return true


func physical(value: Variant, path: String) -> bool:
	if not value is String or value.length() < 3:
		return fail(path,"physical_path_profile","Expected ordinary absolute DOS/UNC identity")
	var normalized = value.replace("\\","/")
	var components: Array = []
	if normalized.begins_with("//"):
		if normalized.begins_with("//?/") or normalized.begins_with("//./"): return fail(path,"physical_namespace","Expected ordinary namespace identity, not device/extended IO syntax")
		components=Array(normalized.substr(2).split("/",true))
		if components.size()<2: return fail(path,"physical_path","UNC server/share required")
	elif normalized[1]==":" and normalized[0].to_lower() in "abcdefghijklmnopqrstuvwxyz" and normalized[2]=="/":
		components=Array(normalized.substr(3).split("/",true)) if normalized.length()>3 else []
	else:
		return fail(path,"physical_path_profile","Expected ordinary absolute DOS/UNC identity")
	for part in components:
		if part.is_empty() or part in [".",".."] or part.contains(":"): return fail(path,"physical_path","Empty/dot/ADS physical component")
	for i in range(value.length()):
		var cp = value.unicode_at(i)
		if cp < 32 or (cp >= 127 and cp <= 159):
			return fail(path,"physical_path","Control character in path")
	return true


func add(a: int, b: int, path: String) -> int:
	if a < 0 or b < 0 or a > MAX_U-b:
		fail(path,"size_overflow","Checked size addition overflow")
		return -1
	return a+b


func multiply(a: int, b: int, path: String) -> int:
	if a < 0 or b < 0 or (b != 0 and a > MAX_U/b):
		fail(path,"size_overflow","Checked size multiplication overflow")
		return -1
	return a*b


func fp(value: float) -> float:
	if not is_finite(value) or absf(value)>F32_MAX: return INF
	var data = PackedByteArray()
	data.resize(4)
	data.encode_float(0,value)
	return data.decode_float(0)


func matrix(value: Variant, path: String) -> bool:
	if not vector(value,16,path):
		return false
	for i in [12,13,14,15]:
		if fp(value[i]) != (1.0 if i == 15 else 0.0):
			return fail(path,"affine","Expected affine last row")
	var a: Array = []
	for x in value:
		a.append(fp(x))
	var det = float(a[0])*(float(a[5])*a[10]-float(a[6])*a[9])-float(a[1])*(float(a[4])*a[10]-float(a[6])*a[8])+float(a[2])*(float(a[4])*a[9]-float(a[5])*a[8])
	return (is_finite(det) and det > 0.0) or fail(path,"determinant","Nonpositive/nonfinite source determinant")


func mul_f32(a: Array, b: Array) -> Array:
	var result: Array = []
	result.resize(16)
	for row in range(4):
		for col in range(4):
			var sum = 0.0
			for k in range(4):
				sum = fp(sum + fp(fp(a[row*4+k])*fp(b[k*4+col])))
			result[row*4+col] = sum
	return result


func matrix_equal(a: Array, b: Array, path: String) -> bool:
	for i in range(16):
		if not f(a[i]) or fp(a[i]) != fp(b[i]):
			return fail(path+"/%d"%i,"root_once","Draw differs from f32 placement * immutable source_world")
	return true


func sha(bytes: PackedByteArray) -> String:
	var h = HashingContext.new()
	h.start(HashingContext.HASH_SHA256)
	if not bytes.is_empty():
		h.update(bytes)
	return h.finish().hex_encode()


func _guard_absolute(raw: String, expected_kind: String = "any") -> bool:
	# Never normalize away a raw dot/link component before checking it.
	if not physical(raw,"$filesystem"):
		return false
	if raw.replace("\\","/").begins_with("//"):
		return fail(raw,"unc_path_guard_unqualified","UNC source identities are retained, but Godot share-root traversal guard is not qualified for filesystem IO")
	if OS.get_name()!="Windows" or not expected_kind in ["any","file","directory"]:
		return fail(raw,"filesystem_profile","Only qualified ordinary Windows DOS IO and known expected types are supported")
	var normalized = raw.replace("\\","/")
	var anchor = normalized.left(3)
	var parts = normalized.substr(3).split("/",true) if normalized.length()>3 else PackedStringArray()
	if not DirAccess.dir_exists_absolute(anchor) or FileAccess.file_exists(anchor):
		return fail(anchor,"path_missing_or_unqueryable","Filesystem anchor absent, inaccessible, or type-uncertain")
	# Opening only the filesystem anchor is necessary to obtain DirAccess. Never
	# start by opening a package/work root whose ancestors have not been checked.
	var dir = DirAccess.open(anchor)
	if dir==null: return fail(anchor,"path_open","Cannot open filesystem anchor")
	if dir.is_link(anchor): return fail(anchor,"path_reparse","Filesystem anchor is a reparse point")
	if not dir.dir_exists(anchor) or dir.file_exists(anchor): return fail(anchor,"path_missing_or_unqueryable","Anchor changed or cannot be queried")
	if parts.is_empty():
		return expected_kind!="file" or fail(raw,"path_type","Filesystem anchor is a directory, not a file")
	var current = anchor
	for i in range(parts.size()):
		var part = parts[i]
		if part.is_empty() or part in [".",".."]:
			return fail(raw,"raw_path_component","Invalid raw path component")
		var child = current.path_join(part)
		if dir.is_link(child): return fail(child,"path_reparse","Reparse component refused before descent")
		var is_dir = dir.dir_exists(child)
		var is_file = dir.file_exists(child)
		if is_dir==is_file:
			return fail(child,"path_missing_or_unqueryable","Component missing, inaccessible, or type-uncertain; not-is_link is insufficient")
		if dir.is_link(child): return fail(child,"path_reparse","Reparse observed after existence/type query")
		var last = i==parts.size()-1
		if not last and not is_dir: return fail(child,"path_component_not_directory","Intermediate component is not a directory")
		if last and ((expected_kind=="file" and not is_file) or (expected_kind=="directory" and not is_dir)):
			return fail(child,"path_type","Leaf differs from expected file/directory type")
		if is_dir:
			var opened = DirAccess.open(child)
			if opened==null: return fail(child,"path_open","Existing directory cannot be opened")
			# A second metadata observation narrows, but cannot eliminate, the race.
			if dir.is_link(child) or opened.is_link(child): return fail(child,"path_reparse","Directory changed to reparse around open")
			if not opened.dir_exists(child) or opened.file_exists(child): return fail(child,"path_missing_or_unqueryable","Opened directory cannot be re-observed consistently")
			dir=opened
		current=child
	return true


func load_pinned(path: String, length: int, digest: String, local_limits: Dictionary = {}) -> bool:
	error = {}
	_local = local_limits
	if not _locals_ok(): return false
	if not hash_string(digest,"$entry/sha256") or length <= 0 or not _guard_absolute(path,"file"):
		return false
	var leaf: String = path.replace("\\","/").get_file()
	if not leaf in ["scene.json","scene-set.json"] or path.contains(".bgs-scene-stage-"):
		return fail(path,"entry_path","Only final scene.json packages are consumable")
	_root = path.replace("\\","/").get_base_dir()
	_memory_only = false
	_local = local_limits
	var cap = int(local_limits.get("manifest_bytes",DEFAULTS.manifest_bytes))
	if length > cap:
		return fail(path,"manifest_bytes","Entry pin exceeds independent local manifest cap")
	# Only the known entry allocation lower bound here. Effective headroom is
	# min(local, package), which is not known until strict manifest admission.
	var early_estimate = multiply(8,length,"$entry/estimate")
	if early_estimate < 0 or early_estimate > int(local_limits.get("working_set_estimate_bytes",DEFAULTS.working_set_estimate_bytes)):
		return fail(path,"working_set_estimate_bytes","Entry allocation estimate exceeds independent local working-set limit")
	var file = FileAccess.open(path,FileAccess.READ)
	if file == null:
		return fail(path,"read","Cannot open entry")
	if file.get_length()!=length:
		file.close(); return fail(path,"entry_pin","Entry length differs before allocation")
	var bytes = file.get_buffer(length)
	var size_after = file.get_length()
	file.close()
	if bytes.size() != length or size_after!=length or sha(bytes) != digest:
		return fail(path,"entry_pin","Entry bytes/hash mismatch")
	scene_pin = {"path":path,"bytes":length,"sha256":digest}
	return _validate_set(bytes) if leaf=="scene-set.json" else _validate(bytes)


# Per-part normal admission remains authoritative. Namespacing happens only in
# the in-memory composition and never changes the original package or REFR IDs.
func _set_namespace(value: Variant, prefix: String, key: String = "") -> Variant:
	if value is Dictionary:
		var out := {}
		for k in value: out[k]=_set_namespace(value[k],prefix,str(k))
		return out
	if value is Array:
		var out: Array = []
		for item in value: out.append(prefix+item if key in ["surface_ids","faces"] else _set_namespace(item,prefix))
		return out
	if value is String and key in ["source_id","asset_id","model_id","surface_id","draw_id","texture_id","texture","decal_opacity","file_id","nif_source_id","mesh_source_id","material_source_id","cdb_source_id"]:
		return prefix+value
	return value


# Worker callbacks only touch their own validator, file handles and buffers.
# Every group is joined before composition or any possible failure return.
func _part_manifest(path: String, pin: Dictionary, limits: Dictionary) -> void:
	_defer_payloads = true
	_part_ok = load_pinned(path,int(pin.bytes),pin.sha256,limits)


func _part_payloads() -> void:
	_part_ok = false
	_part_ok = _load_payloads()


func _validate_set(bytes: PackedByteArray) -> bool:
	const SET_TABLES = {"sources":"source_id","assets":"asset_id","models":"model_id","surfaces":"surface_id",
		"instances":"instance_id","draws":"draw_id","textures":"texture_id","files":"file_id"}
	var admitted = Admission.new().admit(bytes,64 * 1024)
	if not admitted.ok:
		error=admitted.error
		return false
	var entry = admitted.value
	if not keys(entry,["schema","dataset_id","revision","game","parts"],"$set") or entry.schema!="bgs-scene-cell-parts/v1" or not entry.parts is Array or entry.parts.size()<2 or entry.parts.size()>16:
		return fail("$set","parts","Expected a bounded set of 2..16 independently pinned packages")
	# Aggregate capacity is distinct from per-package admission. Preserve any
	# explicit lower local limit, including for externally supplied manifests.
	var payload_cap := mini(int(_local.get("output_bytes", 5 * 1024 ** 3)), 5 * 1024 ** 3)
	var working_cap := mini(int(_local.get("working_set_estimate_bytes",16 * 1024 ** 3)), 16 * 1024 ** 3)
	var seen := {}
	var part_reports: Array = []
	var payload_total := 0
	var working_total := 0
	var summed_counts := {}
	var readers := []
	var mip_owners := {}
	for index in range(entry.parts.size()):
		var pin = entry.parts[index]
		var label := "$set/parts/%d" % index
		if not keys(pin,["bytes","sha256"],label) or not uint(pin.bytes,1,int(_local.get("manifest_bytes",DEFAULTS.manifest_bytes)),label) or not hash_string(pin.sha256,label):
			return false
		readers.append(get_script().new())
	# Bound parallel work even if the machine has many hardware threads.
	# Validate the aggregate against recomputed counts BEFORE loading payloads.
	var begin := Time.get_ticks_usec()
	var manifest_task := WorkerThreadPool.add_group_task(func(i: int) -> void:
		readers[i]._part_manifest(_root.path_join("part-%d/scene.json" % i),entry.parts[i],_local.duplicate()),
		readers.size(),mini(4,readers.size()),false,"scene manifest admission")
	WorkerThreadPool.wait_for_group_task_completion(manifest_task)
	admission_us["manifest"] = Time.get_ticks_usec()-begin
	for index in range(readers.size()):
		var label := "$set/parts/%d" % index
		var part: RefCounted = readers[index]
		if not part._part_ok:
			error=part.error
			return fail(label,"part_manifest","Part manifest validation failed")
		var doc: Dictionary = part.scene
		if doc.dataset_id!=entry.dataset_id or doc.revision!=entry.revision or doc.game!=entry.game:
			return fail(label,"part_binding","Package disagrees with the set identity")
		if index==0:
			if doc.game not in GAMES:
				return fail(label,"game","Unsupported cell part game")
			scene=doc.duplicate()
			for name in SET_TABLES:
				scene[name]=[]
				tables[name]={}
		else:
			for key in ["game","dataset_id","revision","producer","provider","coordinate_contract"]:
				if doc[key]!=scene[key]: return fail(label,"part_binding","Package set identity differs at "+key)
			if doc.has("lights") or doc.has("cell_lighting"):
				return fail(label,"lighting_ownership","Only the first part may own cell lighting")
		for row in doc.instances:
			if seen.has(row.instance_id): return fail(label,"duplicate_instance","Placement occurs in more than one part")
			seen[row.instance_id]=true
		payload_total+=int(doc.counts.payload_bytes)+int(entry.parts[index].bytes)
		working_total+=maxi(int(part.budget_report.working_set_estimate_bytes.declared_observed),int(part.budget_report.working_set_estimate_bytes.consumer_observed))
		if payload_total>payload_cap or working_total>working_cap:
			return fail(label,"aggregate_budget","Composed payload %d/%d B, working set %d/%d B" % [payload_total,payload_cap,working_total,working_cap])
		# Exactly one owner validates a repeated mip chain. Every physical
		# payload still has its own file length and SHA checked. The set
		# cannot pass unless all owners independently succeed.
		for t in doc.textures:
			var fingerprint := str(part.tables.files[t.file_id].sha256)+JSON.stringify(t.mips,"",true,true)
			if mip_owners.has(fingerprint): part._checked_mips[t.texture_id]=true
			else: mip_owners[fingerprint]=true
	var payload_at := Time.get_ticks_usec()
	var payload_task := WorkerThreadPool.add_group_task(func(i: int) -> void:
		readers[i]._part_payloads(),readers.size(),mini(4,readers.size()),false,"scene payload admission")
	WorkerThreadPool.wait_for_group_task_completion(payload_task)
	var compose_at := Time.get_ticks_usec()
	admission_us["payload"] = compose_at-payload_at
	for index in range(readers.size()):
		var part: RefCounted = readers[index]
		if not part._part_ok:
			error=part.error
			return fail("$set/parts/%d"%index,"part_payload","Part payload validation failed")
		var doc: Dictionary = part.scene
		var prefix := "p%d-" % index
		for name in SET_TABLES:
			for row in doc[name]:
				var bound = _set_namespace(row,prefix)
				scene[name].append(bound)
				tables[name][bound[SET_TABLES[name]]]=bound
		for key in part.buffers: buffers[prefix+key]=part.buffers[key]
		for key in doc.counts: summed_counts[key]=int(summed_counts.get(key,0))+int(doc.counts[key])
		part_reports.append({"scene":part.scene_pin,"budgets":part.budget_report,"counts":doc.counts})
		readers[index]=null
	admission_us["compose"] = Time.get_ticks_usec()-compose_at
	scene.counts=summed_counts
	budget_report={"parts":part_reports,"aggregate":{"payload_bytes":payload_total,"working_set_estimate_bytes":working_total,"payload_limit":payload_cap,"working_set_limit":working_cap},
		"working_set_estimate_bytes":{"consumer_observed":working_total}}
	scene_pin["parts"]=part_reports.map(func(row): return row.scene)
	return true


func validate_memory(bytes: PackedByteArray, payloads: Dictionary, local_limits: Dictionary = {}) -> bool:
	# Unit fixture seam only. No CLI flag enables it; never reads/writes filesystem.
	error = {}
	_memory_only = true
	_memory = payloads
	_local = local_limits
	_root = ""
	scene_pin = {"path":null,"bytes":bytes.size(),"sha256":sha(bytes),"scope":"synthetic_memory_test"}
	return _validate(bytes)


func _table(name: String, id_key: String, cap: int) -> bool:
	var rows = scene[name]
	if not rows is Array or rows.size() > cap:
		return fail("$/"+name,"table_budget","Array absent/over structural cap")
	var map: Dictionary = {}
	for i in range(rows.size()):
		if not rows[i] is Dictionary or not id(rows[i].get(id_key),"$/%s/%d/%s"%[name,i,id_key]):
			return false
		if map.has(rows[i][id_key]):
			return fail("$/"+name,"duplicate_id","Duplicate table ID")
		map[rows[i][id_key]] = rows[i]
	tables[name] = map
	return true


func _budgets() -> bool:
	if not scene.budgets is Array or scene.budgets.size() != DEFAULTS.size():
		return fail("$/budgets","budget_keys","All budget rows required")
	for name in _local:
		if not DEFAULTS.has(name) or not uint(_local[name],1,MAX_U,"$local_limits/"+str(name)):
			return fail("$local_limits","budget_keys","Unknown/invalid local limit")
	for row in scene.budgets:
		if not keys(row,["name","limit","origin","observed"],"$/budgets") or not row.name is String or not DEFAULTS.has(row.name) or budget_report.has(row.name) or not row.origin in ["default","caller"] or not uint(row.limit,1,MAX_U,"$/budgets/limit") or not uint(row.observed,0,MAX_U,"$/budgets/observed"):
			return fail("$/budgets","budget_row","Unknown/duplicate/invalid budget")
		if row.origin == "default" and int(row.limit) != DEFAULTS[row.name]:
			return fail("$/budgets/"+row.name,"default_limit","Default limit differs from contract")
		var local = int(_local.get(row.name,DEFAULTS[row.name]))
		var effective = mini(local,int(row.limit))
		budget_report[row.name] = {"package_limit":int(row.limit),"package_origin":row.origin,
			"local_limit":local,"local_origin":"caller" if _local.has(row.name) else "default",
			"effective_limit":effective,"declared_observed":int(row.observed),"consumer_observed":null}
		if row.observed > effective:
			return fail("$/budgets/"+row.name,"budget_exceeded",JSON.stringify(budget_report[row.name]))
	return true


func _measure(name: String, value: int, exact: bool = true) -> bool:
	if value < 0 or not error.is_empty():
		return false
	var row = budget_report[name]
	row.consumer_observed = value
	if value > row.effective_limit or (exact and value != row.declared_observed):
		return fail("$/budgets/"+name,"budget_measurement",JSON.stringify(row))
	return true


func _validate(bytes: PackedByteArray) -> bool:
	_manifest_bytes = bytes.size()
	tables = {}; buffers = {}; budget_report = {}; _file_uses = {}; _texture_uses = {}; _surface_geometry = {}
	if not _locals_ok(): return false
	var cap = int(_local.get("manifest_bytes",DEFAULTS.manifest_bytes))
	var admitted = Admission.new().admit(bytes,cap)
	if not admitted.ok:
		error = admitted.error
		return false
	scene = admitted.value if admitted.value is Dictionary else {}
	# `lights` and `cell_lighting` are optional tables: a package exported without a light list
	# is byte-identical to before, and a package with one carries the authored light set.
	var root_required = ["schema","artifact_kind","dataset_id","revision","game","coordinate_contract","producer","provider","sources","assets","models","surfaces","instances","draws","textures","files","counts","budgets"]
	for name in root_required:
		if not scene.has(name):
			return fail("$/" + name,"record_keys","Missing field")
	for name in scene.keys():
		if not name in root_required and not name in ["lights","cell_lighting"]:
			return fail("$/" + str(name),"record_keys","Unknown field")
	# Every adapter writes the same v1 layout. The starfield domain is the only one
	# with an explicit material CDB; the NIF-embedded adapters carry their material
	# and geometry in the surface NIF, so cdb_source_id/material_source_id are null
	# and mesh_source_id resolves to the asset's own nif_source_id.
	if not scene.game in ["starfield","fallout4","skyrim-se-classic","skyrim-ng"]:
		return fail("$","schema","Unsupported schema/game/coordinate contract or non-native example")
	if scene.schema != "bgs-scene-cpu-package/v1" or scene.artifact_kind != "native_export" or scene.coordinate_contract != "row-major-column-vector-root-once-source-v1":
		return fail("$","schema","Unsupported schema/game/coordinate contract or non-native example")
	if scene.game != "starfield":
		if not scene.sources is Array or scene.sources.any(func(s): return s.origin == "explicit-cdb"):
			return fail("$","schema","A NIF-embedded adapter package must not cite an explicit CDB source")
	if not id(scene.dataset_id,"$/dataset_id") or not uint(scene.revision,1,MAX_U,"$/revision") or not keys(scene.producer,["executable_sha256","source_manifest_sha256"],"$/producer") or not hash_string(scene.producer.executable_sha256,"$/producer/executable_sha256") or not hash_string(scene.producer.source_manifest_sha256,"$/producer/source_manifest_sha256"):
		return false
	if not keys(scene.provider,["scope","root"],"$/provider") or scene.provider.scope != "frozen-root" or not physical(scene.provider.root,"$/provider/root"):
		return fail("$/provider","provider","Only declared frozen-root receipt is supported")
	if not _budgets() or not _measure("manifest_bytes",bytes.size()):
		return false
	for row in [["sources","source_id",_manifest_bytes],["assets","asset_id",4096],["models","model_id",4096],["surfaces","surface_id",262144],["instances","instance_id",4096],["draws","draw_id",65536],["textures","texture_id",4096],["files","file_id",_manifest_bytes]]:
		if not _table(row[0],row[1],row[2]):
			return false
	if scene.models.is_empty() or scene.instances.is_empty() or scene.assets.is_empty():
		return fail("$","empty_scene","Nonempty reachable scene required")
	if not _sources() or not _files_schema() or not _geometry_schema() or not _textures_schema() or not _materials() or not _graph():
		return false
	if _file_uses.size() != tables.files.size() or _texture_uses.size() != tables.textures.size():
		return fail("$","unreferenced_payload","Unreferenced file/texture row")
	if scene.has("lights") and not _lights():
		return false
	if scene.has("cell_lighting") and not _cell_lighting():
		return false
	if not _counts_and_budgets():
		return false
	return _defer_payloads or _load_payloads()


func _load_payloads() -> bool:
	if not _memory_only and not _inventory(_root):
		return false
	if _memory_only:
		if _memory.size()!=scene.files.size(): return fail("$memory","inventory","Extra/missing synthetic payload")
		for row in scene.files:
			if not _memory.has(row.path): return fail(row.path,"inventory","Missing synthetic payload")
	for file_id in tables.files:
		var descriptor = tables.files[file_id]
		var data = _read_payload(descriptor)
		if not error.is_empty():
			return false
		buffers[file_id] = data
	return _validate_binary()


func _locals_ok() -> bool:
	for name in _local:
		if not DEFAULTS.has(name) or not uint(_local[name],1,MAX_U,"$local_limits/"+str(name)):
			return fail("$local_limits","budget_keys","Unknown/invalid local limit")
	return true


func _sources() -> bool:
	for row in scene.sources:
		var p = "$/sources/"+row.source_id
		if not keys(row,["source_id","origin","logical_path","physical_path","bytes","sha256"],p) or not row.origin in ["frozen-root","explicit-cdb"] or not logical(row.logical_path,p+"/logical_path") or not physical(row.physical_path,p+"/physical_path") or not uint(row.bytes,0,MAX_U,p+"/bytes") or not hash_string(row.sha256,p+"/sha256"):
			return fail(p,"source_record","Invalid source receipt/origin")
		if row.origin == "frozen-root":
			var root = scene.provider.root.replace("\\","/").trim_suffix("/").to_lower()+"/"
			if not row.physical_path.replace("\\","/").to_lower().begins_with(root):
				return fail(p,"source_root","Declared frozen-root source outside declared provider root")
	return true


func _files_schema() -> bool:
	var paths: Dictionary = {}
	var directories: Dictionary = {}
	for row in scene.files:
		var p = "$/files/"+row.file_id
		if not keys(row,["file_id","path","bytes","sha256"],p) or not logical(row.path,p+"/path") or row.path == "scene.json" or not uint(row.bytes,1,MAX_U,p+"/bytes") or not hash_string(row.sha256,p+"/sha256"):
			return fail(p,"file_record","Invalid payload descriptor/reserved scene entry path")
		if paths.has(row.path) or directories.has(row.path):
			return fail(p,"path_alias","Duplicate payload path or file/directory collision")
		var parent = row.path.get_base_dir()
		while not parent.is_empty() and parent!=".":
			if parent=="scene.json" or paths.has(parent): return fail(p,"path_alias","Payload crosses an existing/reserved file component")
			directories[parent]=true
			parent=parent.get_base_dir()
		paths[row.path] = true
	return true


func _use_file(file_id: Variant, layout: String, expected: int, path: String, exclusive: bool = false) -> bool:
	if not file_id is String or not tables.files.has(file_id):
		return fail(path,"file_reference","Unknown payload file_id")
	if not eq_u(tables.files[file_id].bytes,expected,path+"/bytes"):
		return false
	if _file_uses.has(file_id) and (exclusive or _file_uses[file_id] != layout):
		return fail(path,"file_layout_alias","Payload descriptor reused across layouts or texture qualifiers")
	_file_uses[file_id] = layout
	return true


func _native_dialect() -> bool:
	return scene.get("game","") != "starfield"


func _cdb_ok(a: Dictionary, path: String) -> bool:
	if _native_dialect():
		return a.cdb_source_id == null
	return _source_kind(a.cdb_source_id,"explicit-cdb","","",path)


func _surface_sources_ok(s: Dictionary, a: Dictionary, path: String) -> bool:
	if _native_dialect():
		return s.material_source_id == null and s.mesh_source_id == a.nif_source_id
	var material_source: Variant = a.cdb_source_id
	if s.logical_material == "materials/__bgs_preview__/unnamed.mat":
		material_source = a.nif_source_id
		# A fileless neutral preview is not an alternate material-source route.
		if not s.material is Dictionary or s.material.get("kind") != "single-layer-v1" or not s.material.get("bindings") is Array:
			return false
		for binding in s.material.bindings:
			if not binding is Dictionary or binding.get("kind") == "texture":
				return false
	return s.material_source_id == material_source and _source_kind(s.mesh_source_id,"frozen-root","geometries/",".mesh",path)


func _geometry_schema() -> bool:
	for s in scene.surfaces:
		var p = "$/surfaces/"+s.surface_id
		if not keys(s,["surface_id","asset_id","source_surface_index","geometry_block","mesh_slot","name","mesh_source_id","logical_material","material_source_id","source_world","vertex_count","index_count","geometry","material"],p):
			return false
		if not id(s.asset_id,p+"/asset_id") or not uint(s.source_surface_index,0,4294967295,p) or not uint(s.geometry_block,0,4294967295,p) or not eq_u(s.mesh_slot,0,p+"/mesh_slot") or not s.name is String or not logical(s.logical_material,p+"/logical_material") or not s.logical_material.begins_with("materials/") or not s.logical_material.ends_with(".mat") or not matrix(s.source_world,p+"/source_world"):
			return fail(p,"surface","Unsupported surface selection/material/matrix")
		if not uint(s.vertex_count,1,2147483647,p+"/vertex_count") or not uint(s.index_count,1,2147483647,p+"/index_count") or int(s.index_count)%3 != 0:
			return fail(p,"counts","Invalid vertex/triangle counts")
		if not keys(s.geometry,["vertices","frames","indices","rgba8","uv2"],p+"/geometry"):
			return false
		var total = 0
		# A native dialect may ship decoded TBN frames or none at all (flat substitute).
		var frames_expect: int = -2 if _native_dialect() else int(s.vertex_count)
		for row in [["vertices",20,int(s.vertex_count)],["frames",28,frames_expect],["indices",4,int(s.index_count)],["rgba8",4,-1],["uv2",8,-1]]:
			var stream = s.geometry[row[0]]
			var q = p+"/geometry/"+row[0]
			if not keys(stream,["file_id","count","stride_bytes"],q) or not uint(stream.count,0,2147483647,q) or not eq_u(stream.stride_bytes,row[1],q):
				return false
			var count = int(stream.count)
			if row[2] == -2 and count != 0 and count != int(s.vertex_count):
				return fail(q,"stream_count","Native frames must be complete or absent")
			if row[2] >= 0 and count != row[2]:
				return fail(q,"stream_count","Required stream count mismatch")
			if row[2] < 0 and count != 0 and count != int(s.vertex_count):
				return fail(q,"partial_stream","Optional stream is partial")
			if count == 0:
				if stream.file_id != null:
					return fail(q,"absent_stream","Absent stream must have null file_id")
				continue
			var length = multiply(count,row[1],q)
			if not _use_file(stream.file_id,"geometry/"+row[0]+"/"+str(count),length,q):
				return false
			total = add(total,length,q)
		_surface_geometry[s.surface_id] = total
	return error.is_empty()


# Only this owner can admit six fragments of one DDS. Ordinary 2D colour
# uploads must still cover their entire source; never infer a cube by size.
func _index_environment_faces() -> bool:
	_cube_faces.clear()
	for s in scene.surfaces:
		var m = s.material
		if not m is Dictionary or not m.has("tes5_environment"): continue
		var p: String = "$/surfaces/"+s.surface_id+"/material/tes5_environment"
		var e = m.tes5_environment
		if scene.game not in ["skyrim-se-classic","skyrim-ng"] or m.get("kind") != "single-layer-v1" or not m.has("tes5_specular"):
			return fail(p,"tes5_environment","Expected a TES5 single layer with specular metadata")
		var fields := ["faces","scale","specular_enabled"]
		if e is Dictionary and e.has("mask"): fields.append("mask")
		if not keys(e,fields,p) or not f(e.scale) or e.scale < 0 or not e.specular_enabled is bool or not e.faces is Array or e.faces.size()!=6:
			return fail(p,"tes5_environment","Expected scale, specular flag and six ordered texture IDs")
		var first: Dictionary = {}
		for i in 6:
			var face = e.faces[i]
			if not face is String or not tables.textures.has(face) or _cube_faces.get(face,i)!=i:
				return fail(p,"cube_face","Missing, repeated or reordered environment face")
			var t: Dictionary = tables.textures[face]
			if i==0: first=t
			for property in ["source_id","width","height","mip_count"]:
				if t.get(property)!=first.get(property):
					return fail(p,"cube_face","All faces must belong to one DDS and have the same layout")
			_cube_faces[face]=i
			_texture_uses[face]=true
	return true


func _textures_schema() -> bool:
	if not _index_environment_faces(): return false
	for t in scene.textures:
		var p = "$/textures/"+t.texture_id
		if not keys(t,["texture_id","source_id","qualifier","source_format","srgb_tagged","header_bytes","dxgi_format","width","height","mip_count","domain","image_format","channels","file_id","mips"],p) or not tables.sources.has(t.source_id):
			return fail(p,"texture_source","Texture source missing")
		var src = tables.sources[t.source_id]
		if src.origin != "frozen-root" or not src.logical_path.begins_with("textures/") or not src.logical_path.ends_with(".dds") or not keys(t.qualifier,["kind","value"],p+"/qualifier"):
			return fail(p,"qualifier","Texture source/qualifier invalid")
		var role = t.qualifier.value
		# Texture payloads carry the authored source slices, so image_format names
		# the consumer GPU format that source_format maps to one-to-one.
		var image_by_format = {"BC1":"DXT1","BC2":"DXT3","BC3":"DXT5","RGBA8":"RGBA8","BC4_UNORM":"RGTC_R","BC5_SNORM":"RGTC_RG","BC6H":"BPTC_RGBFU","BC7":"BPTC_RGBA"}
		var expected: Array = []
		if t.qualifier.kind == "lit-role" and role in ROLES:
			if role == "color": expected = ["linear-rgba",4,["BC1","BC2","BC3","BC6H","BC7","RGBA8"]]
			elif role == "normal": expected = ["signed-tangent-xy",2,["BC5_SNORM"]]
			else: expected = ["linear-r",1,["BC4_UNORM"]]
		elif t.qualifier.kind == "scalar-mask" and role in ["blender","global_detail","decal_opacity"]:
			expected = ["linear-r",1,["BC4_UNORM"]]
		else:
			return fail(p,"qualifier","Unknown lit role or scalar-mask purpose")
		if t.domain != expected[0] or not eq_u(t.channels,expected[1],p+"/channels") or not t.source_format in expected[2] or not boolean(t.srgb_tagged,p) or t.image_format != image_by_format.get(t.source_format,""):
			return fail(p,"texture_domain","Qualifier/format/domain mismatch")
		if not uint(t.width,1,16384,p+"/width") or not uint(t.height,1,16384,p+"/height") or not uint(t.mip_count,1,15,p+"/mip_count") or not uint(t.header_bytes,0,MAX_U,p) or not uint(t.dxgi_format,0,4294967295,p) or not t.mips is Array or t.mips.size() != int(t.mip_count):
			return fail(p,"texture_dimensions","Invalid texture dimensions/mip array")
		# Legacy FourCC headers carry no DXGI code and are never sRGB-tagged; a DX10
		# extension carries the code the reader classified. The sRGB tag belongs to the
		# DXGI variant of the same family (an _SRGB code is the only tagged form).
		var dxgi_srgb = int(t.dxgi_format) in [29,72,75,78,99]
		if not ((int(t.header_bytes)==128 and int(t.dxgi_format)==0 and not t.srgb_tagged) or (int(t.header_bytes)==148 and int(t.dxgi_format)!=0 and t.srgb_tagged==dxgi_srgb)):
			return fail(p,"dds_header_profile","Unsupported source header/format/sRGB combination")
		var w = int(t.width); var h = int(t.height)
		var maximum = 1; var side = maxi(w,h)
		while side > 1:
			side = maxi(1,side >> 1); maximum += 1
		# Any contiguous prefix of the original chain is decodable: the writer keeps the tail the
		# game asset actually ships (a diffuse may be truncated before the 1x1 level), and every
		# supplied level's source bytes must still cover the file end exactly. No tail level is
		# invented for a truncated source.
		if int(t.mip_count) > maximum:
			return fail(p,"unsupported_mip_chain","Mip chain exceeds the original chain length")
		var decoded = 0; var source_offset = int(t.header_bytes)
		var end_offset := int(src.bytes)
		if _cube_faces.has(t.texture_id):
			var payload: int = end_offset-source_offset
			if t.qualifier.kind!="lit-role" or role!="color" or t.source_format!="BC3" or int(t.header_bytes)!=128 or w!=h or payload<=0 or payload%6!=0:
				return fail(p,"cube_format","Expected six square legacy DXT5 faces in one source")
			var face_bytes := int(payload/6)
			source_offset += int(_cube_faces[t.texture_id])*face_bytes
			end_offset = source_offset+face_bytes
		for level in range(t.mips.size()):
			var m = t.mips[level]
			var q = p+"/mips/%d"%level
			if not keys(m,["level","width","height","source_offset_bytes","source_row_pitch_bytes","source_bytes","offset_bytes","texel_count","bytes","sha256"],q):
				return false
			var texels = multiply(w,h,q)
			var block = 8 if t.source_format in ["BC1","BC4_UNORM"] else 16
			var row_bytes = w*4 if t.source_format=="RGBA8" else maxi(1,(w+3)/4)*block
			var source_bytes = row_bytes*h if t.source_format=="RGBA8" else row_bytes*maxi(1,(h+3)/4)
			# The payload slice IS the authored source slice for this level, so the
			# descriptor's `bytes` must equal its `source_bytes` exactly.
			var length = source_bytes
			for pair in [["level",level],["width",w],["height",h],["source_offset_bytes",source_offset],["source_row_pitch_bytes",row_bytes],["source_bytes",source_bytes],["offset_bytes",decoded],["texel_count",texels],["bytes",length]]:
				if not eq_u(m[pair[0]],pair[1],q+"/"+pair[0]):
					return false
			if not hash_string(m.sha256,q+"/sha256"):
				return false
			decoded = add(decoded,length,q)
			source_offset = add(source_offset,source_bytes,q)
			w = maxi(1,w >> 1); h = maxi(1,h >> 1)
		if not eq_u(end_offset,source_offset,p+"/source_eof") or not _use_file(t.file_id,"texture/"+t.texture_id,decoded,p,true):
			return false
	return true


func _uv(uv: Variant, legacy: bool, surface: Dictionary, path: String) -> bool:
	var fields = ["coordinates","scale","offset","wrap_u","wrap_v"] if legacy else ["source_channel","coordinates","scale","offset","address"]
	if not keys(uv,fields,path) or not uint(uv.coordinates,0,0 if legacy else 1,path) or not vector(uv.scale,2,path+"/scale") or not vector(uv.offset,2,path+"/offset"):
		return false
	if int(uv.coordinates)==1 and int(surface.geometry.uv2.count)==0:
		return fail(path,"missing_uv2","Selected UV2 is absent, including inactive owners")
	if legacy:
		return boolean(uv.wrap_u,path+"/wrap_u") and boolean(uv.wrap_v,path+"/wrap_v")
	if not uint(uv.source_channel,0,3,path) or not uint(uv.address,0,1,path):
		return false
	return int(uv.coordinates)==(0 if int(uv.source_channel)<2 else 1) or fail(path,"uv_channel","Raw channel/coordinates mismatch")


func _raster(r: Variant, path: String, single_layer: bool = false) -> bool:
	if not r is Dictionary:
		return fail(path,"unsupported_raster","Expected a raster object")
	var fields := ["alpha","alpha_blend","alpha_test","two_sided","z_test","z_write"]
	var blend: bool = r.has("blend_mode") or r.has("opacity")
	if blend: fields.append_array(["blend_mode","opacity"])
	if r.has("decal"):
		if not single_layer or not blend or not r.decal in ["color", "normal"]:
			return fail(path, "unsupported_raster", "Decals need an explicit single-layer blend")
		fields.append("decal")
		if r.has("decal_write_mask"):
			fields.append("decal_write_mask")
			if not uint(r.decal_write_mask, 0, 4294967295, path+"/decal_write_mask"): return false
		if r.has("decal_opacity"):
			fields.append("decal_opacity")
			var id = r.decal_opacity
			if not id is String or not tables.get("textures") is Dictionary or not tables.textures.has(id):
				return fail(path, "decal_opacity", "Undeclared decal opacity page")
			var texture = tables.textures[id]
			if texture.qualifier.kind != "scalar-mask" or texture.qualifier.value != "decal_opacity" or texture.domain != "linear-r":
				return fail(path, "decal_opacity", "Expected linear-R decal opacity coverage")
			_texture_uses[id] = true
	# Optional authored cutout reference (BGSM iAlphaTestRef, 0..255). Absent keeps the
	# consumer's legacy 0.5 threshold, so packages that never carried it stay valid.
	var authored_ref: bool = r.has("alpha_test_ref")
	if authored_ref: fields.append("alpha_test_ref")
	if not keys(r,fields,path) or not f(r.alpha) or float(r.alpha) < 0.0 or float(r.alpha) > 1.0:
		return fail(path,"unsupported_raster","Authored alpha outside [0,1]")
	# The v1 draw arm is opaque with the authored cutout mask: alpha and two-sided
	# state are projected from the source, so only the depth pair has to hold.
	for key in ["alpha_blend","alpha_test","two_sided","z_test","z_write"]:
		if not boolean(r[key],path+"/"+key):
			return fail(path,"unsupported_raster","Unsupported blend/test/cull/depth")
	if authored_ref and (typeof(u(r.alpha_test_ref,0,255)) != TYPE_INT or not r.alpha_test):
		return fail(path+"/alpha_test_ref","unsupported_raster","Authored cutout reference needs an integral 0..255 and an alpha-tested raster")
	if blend:
		return (single_layer and r.blend_mode == "alpha_blend" and f(r.opacity)
			and r.opacity >= 0 and r.opacity <= 1 and r.alpha == r.opacity
			and r.alpha_blend and not r.alpha_test and r.z_test and not r.z_write) or fail(path,"unsupported_raster","Invalid single-layer alpha blend state")
	for key in ["z_test","z_write"]:
		if not r[key]:
			return fail(path,"unsupported_raster","Surface cannot be depth-composited")
	return true


func _texture_reference(texture_id: Variant, kind: String, value: String, logical_path: String, path: String) -> bool:
	if not texture_id is String or not tables.textures.has(texture_id) or _cube_faces.has(texture_id):
		return fail(path,"texture_reference","Missing declared texture; no placeholder")
	var t = tables.textures[texture_id]
	if t.qualifier.kind != kind or t.qualifier.value != value or tables.sources[t.source_id].logical_path != logical_path:
		return fail(path,"texture_qualifier","Role/purpose/source path mismatch")
	_texture_uses[texture_id] = true
	return true


func _layer(layer: Dictionary, surface: Dictionary, legacy: bool, path: String) -> bool:
	if not legacy and not keys(layer,["bindings","uv","normal_strength","color_transform"],path):
		return false
	if not f(layer.normal_strength) or layer.normal_strength < 0 or layer.normal_strength > 1 or not keys(layer.color_transform,["operation","linear_tint"],path+"/color_transform") or not uint(layer.color_transform.operation,0,2,path) or not vector(layer.color_transform.linear_tint,4,path,true) or not _uv(layer.uv,legacy,surface,path+"/uv"):
		return fail(path,"layer","Invalid layer projection")
	if not layer.bindings is Array or layer.bindings.size()!=5:
		return fail(path,"bindings","Five ordered roles required")
	for i in range(5):
		var b = layer.bindings[i]
		var q = path+"/bindings/%d"%i
		if not keys(b,["role","kind","logical_path","constant","texture_id"],q) or b.role != ROLES[i] or not b.kind in ["texture","authored_constant","reference_default"] or not vector(b.constant,4,q+"/constant"):
			return fail(q,"binding","Unknown/missing/unordered binding")
		if b.kind=="texture":
			if not logical(b.logical_path,q) or not b.logical_path.begins_with("textures/") or not b.logical_path.ends_with(".dds") or not _texture_reference(b.texture_id,"lit-role",b.role,b.logical_path,q):
				return false
		else:
			if b.logical_path!="" or b.texture_id!=null or (b.role=="color" and b.kind!="authored_constant"):
				return fail(q,"fileless_binding","Invalid authored/reference constant")
		var domain_components = (4 if b.kind!="texture" else 0) if b.role=="color" else (3 if b.role=="normal" else 1)
		for j in range(domain_components):
			if b.constant[j] < (-1.0 if b.role=="normal" else 0.0) or b.constant[j]>1:
				return fail(q,"constant_domain","Typed constant outside declared role domain")
	return true


func _mask(mask: Variant, purpose: String, surface: Dictionary, path: String) -> bool:
	if not keys(mask,["purpose","kind","logical_path","linear_r","texture_id","uv"],path) or mask.purpose!=purpose or not mask.kind in ["texture","authored_constant","reference_one"] or not f(mask.linear_r) or mask.linear_r<0 or mask.linear_r>1 or not _uv(mask.uv,false,surface,path+"/uv"):
		return fail(path,"mask","Invalid independent scalar-mask projection")
	if mask.kind=="texture":
		return logical(mask.logical_path,path) and _texture_reference(mask.texture_id,"scalar-mask",purpose,mask.logical_path,path)
	return (mask.logical_path=="" and mask.texture_id==null and (mask.kind!="reference_one" or fp(mask.linear_r)==1.0)) or fail(path,"mask_constant","Invalid fileless mask")


func _emissive(value: Variant, path: String) -> bool:
	var fields := ["color","multiplier"]
	if value is Dictionary and value.has("texture"): fields.append("texture")
	if not keys(value,fields,path) or not vector(value.color,3,path+"/color") or not f(value.multiplier) or value.multiplier < 0:
		return fail(path,"emissive","Expected finite nonnegative emission values")
	for channel in value.color:
		if channel < 0: return fail(path,"emissive","Expected nonnegative linear RGB")
	if value.has("texture"):
		var id = value.texture
		if not id is String or not tables.get("textures") is Dictionary or not tables.textures.has(id) or _cube_faces.has(id):
			return fail(path,"emissive_texture","Expected packaged 2D color texture ID")
		var t = tables.textures[id]
		if t.qualifier.kind != "lit-role" or t.qualifier.value != "color" or t.domain != "linear-rgba":
			return fail(path,"emissive_texture","Expected lit-role/color in linear-rgba domain")
		_texture_uses[id] = true
	return true


func _blender(b: Variant, surface: Dictionary, path: String) -> bool:
	if not keys(b,["position","effective_contrast_uniform","mask_intensity","vertex_channel","use_vertex_mask","use_detail_mask","channels","normal_mode"],path):
		return false
	for name in ["position","effective_contrast_uniform","mask_intensity"]:
		if not f(b[name]) or b[name]<0 or b[name]>1:
			return fail(path+"/"+name,"blend_domain","Expected unit finite f32")
	if not uint(b.vertex_channel,0,3,path+"/vertex_channel") or not uint(b.normal_mode,0,1,path+"/normal_mode") or not boolean(b.use_vertex_mask,path+"/use_vertex_mask") or not boolean(b.use_detail_mask,path+"/use_detail_mask") or not keys(b.channels,ROLES,path+"/channels"):
		return false
	for name in ROLES:
		if not boolean(b.channels[name],path+"/channels/"+name): return false
	return (not b.use_vertex_mask or int(surface.geometry.rgba8.count)>0) or fail(path.get_base_dir(),"missing_rgba","Vertex mask requires real RGBA stream")


func _materials() -> bool:
	for s in scene.surfaces:
		var m = s.material
		var p = "$/surfaces/"+s.surface_id+"/material"
		if not m is Dictionary or not m.get("kind") in ["single-layer-v1","fixed-opaque-two-layer-v1","fixed-opaque-n-layer-v1"]:
			return fail(p,"material_kind","Unsupported material")
		var single = m.kind=="single-layer-v1"
		var three = m.kind=="fixed-opaque-n-layer-v1"
		var fields = ["kind","raster","bindings","uv","normal_strength","color_transform","vertex_color_affects_material"] if single else ["kind","raster","layers","detail_mask","detail_enabled"]
		if not single: fields.append_array(["blends"] if three else ["blender","blender_mask"])
		elif _native_dialect() and m.has("vertex_alpha_affects_material"):
			fields.append("vertex_alpha_affects_material")
		if m.has("emissive"):
			if not single: return fail(p,"emissive","Emission requires a single-layer material")
			fields.append("emissive")
			if not _emissive(m.emissive,p+"/emissive"): return false
		if m.has("fo4_palette"):
			var lut: Variant = m.fo4_palette
			var lp: String = p + "/fo4_palette"
			if not single or scene.game != "fallout4" or not keys(lut,["texture","row","alpha","bgra"],lp) \
					or not f(lut.row) or lut.row < 0 or lut.row > 1 or not lut.bgra is bool or not lut.alpha is bool \
					or not lut.texture is String or not tables.textures.has(lut.texture):
				return fail(lp,"fo4_palette","Expected FO4 single-layer palette, unit row and a color texture")
			var page: Dictionary = tables.textures[lut.texture]
			if page.qualifier.kind != "lit-role" or page.qualifier.value != "color" or page.domain != "linear-rgba" \
					or (lut.bgra and page.image_format != "RGBA8"):
				return fail(lp,"fo4_palette","Palette has an incompatible texture format or role")
			_texture_uses[lut.texture] = true
			fields.append("fo4_palette")
		if m.has("facegen"):
			var q = p+"/facegen"
			if not single or scene.game != "fallout4" or not m.facegen is Dictionary:
				return fail(q,"facegen","FaceGen requires an FO4 single layer")
			fields.append("facegen")
			var layer = m.facegen
			var face_fields := ["texture", "logical_path"]
			if layer.has("hair_index"):
				face_fields.append("hair_index")
				if not f(layer.hair_index) or layer.hair_index < 0 or layer.hair_index > 1:
					return fail(q,"facegen","Expected a CLFM lookup coordinate in [0,1]")
			if not keys(layer,face_fields,q) or not logical(layer.logical_path,q) or not _texture_reference(layer.texture,"lit-role","color",layer.logical_path,q):
				return false
		if m.has("tes5_environment"):
			fields.append("tes5_environment") # Cube faces checked before mip admission.
			if m.tes5_environment.has("mask"):
				var mask = m.tes5_environment.mask
				var mp: String = p+"/tes5_environment/mask"
				if not keys(mask,["texture","slot","channel"],mp) or not mask.texture is String or not tables.textures.has(mask.texture) or _cube_faces.has(mask.texture):
					return fail(mp,"environment_mask","Expected packaged 2D texture")
				var t: Dictionary = tables.textures[mask.texture]
				if t.qualifier.kind!="lit-role" or t.qualifier.value!="color" or t.image_format!="DXT5" or not ((u(mask.slot)==1 and mask.channel=="a") or (u(mask.slot)==5 and mask.channel=="r")):
					return fail(mp,"environment_mask","Expected DXT5 slot 1 alpha or slot 5 red")
				_texture_uses[mask.texture] = true
		if m.has("tes5_specular"):
			if not single or scene.game not in ["skyrim-se-classic","skyrim-ng"]:
				return fail(p,"tes5_specular","Specular evidence requires a TES5 single layer")
			fields.append("tes5_specular")
			var h = m.tes5_specular
			var q = p+"/tes5_specular"
			if not keys(h,["glossiness","specularStrength","specularColor","source"],q):
				return false
			if not f(h.glossiness) or not f(h.specularStrength) or not vector(h.specularColor,3,q+"/specularColor"):
				return fail(q,"tes5_specular","Expected finite authored f32 values")
			if not keys(h.source,["kind","block","offset"],q+"/source") or h.source.kind != "BSLightingShaderProperty":
				return fail(q,"tes5_specular","Expected BSLightingShaderProperty provenance")
			var nif = tables.sources.get(s.mesh_source_id,{})
			var size = u(nif.get("bytes"))
			if size == null or not uint(h.source.block,0,4294967294,q+"/source/block") or not uint(h.source.offset,0,int(size)-20,q+"/source/offset"):
				return fail(q,"tes5_specular","Expected a source span inside the surface NIF")
		if not keys(m,fields,p) or not _raster(m.raster,p+"/raster",single):
			return false
		if single:
			var vertex_alpha: Variant = m.get("vertex_alpha_affects_material",false)
			if not boolean(m.vertex_color_affects_material,p) or not boolean(vertex_alpha,p): return false
			if m.vertex_color_affects_material or vertex_alpha:
				if not _native_dialect() or int(s.geometry.rgba8.count) != int(s.vertex_count):
					return fail(p,"single_color","Native vertex modulation requires a complete RGBA stream")
				if vertex_alpha and not (m.raster.alpha_test or m.raster.get("blend_mode") == "alpha_blend"):
					return fail(p,"vertex_alpha","Vertex alpha requires cutout or source-over coverage")
			if not _layer(m,s,true,p): return false
		else:
			var layer_count := 3 if three else 2
			if not m.layers is Array or m.layers.size()!=layer_count:
				return fail(p,"layers","Expected exactly %d fixed layers"%layer_count)
			for i in range(layer_count):
				if not m.layers[i] is Dictionary: return fail(p+"/layers/%d"%i,"layer","Expected an object")
				if not _layer(m.layers[i],s,false,p+"/layers/%d"%i): return false
			if three:
				if not m.blends is Array or m.blends.size()!=2:
					return fail(p+"/blends","blends","Exactly two ordered blend stages required")
				for i in range(2):
					var stage = m.blends[i]
					var q: String = p+"/blends/%d"%i
					if not keys(stage,["blender","blender_mask"],q) or not _blender(stage.blender,s,q+"/blender") or not _mask(stage.blender_mask,"blender",s,q+"/blender_mask"):
						return false
			elif not _blender(m.blender,s,p+"/blender") or not _mask(m.blender_mask,"blender",s,p+"/blender_mask"):
				return false
			if not boolean(m.detail_enabled,p+"/detail_enabled") or not _mask(m.detail_mask,"global_detail",s,p+"/detail_mask"):
				return false
	return true


func _source_kind(source_id: Variant, origin: String, prefix: String, suffix: String, path: String) -> bool:
	if not source_id is String or not tables.sources.has(source_id):
		return fail(path,"source_reference","Unknown source_id")
	var src = tables.sources[source_id]
	if origin=="explicit-cdb" and src.logical_path!=src.logical_path.get_file():
		return fail(path,"cdb_logical_receipt","Explicit CDB logical receipt must be its filename, not a materials graph path")
	return (src.origin==origin and src.logical_path.begins_with(prefix) and src.logical_path.ends_with(suffix)) or fail(path,"source_kind","Wrong source selection/origin")


func _graph() -> bool:
	var surface_owner: Dictionary = {}
	for a in scene.assets:
		var p = "$/assets/"+a.asset_id
		var asset_keys = ["asset_id","nif_source_id","cdb_source_id","root_block","surface_ids"]
		if a.has("member_selection"): asset_keys.append("member_selection")
		# NIF-embedded adapters declare cdb_source_id null and use their own NIF as
		# both geometry and material source; starfield keeps the explicit-CDB rule.
		var embedded = scene.game != "starfield"
		var material_ok = a.cdb_source_id == null if embedded else _source_kind(a.cdb_source_id,"explicit-cdb","","",p)
		if not keys(a,asset_keys,p) or not _source_kind(a.nif_source_id,"frozen-root","meshes/",".nif",p) or not material_ok or not uint(a.root_block,0,4294967294,p) or not a.surface_ids is Array or a.surface_ids.is_empty() or a.surface_ids.size()>4096:
			return fail(p,"asset","Invalid asset/retained membership")
		for i in range(a.surface_ids.size()):
			var sid = a.surface_ids[i]
			if not sid is String or not tables.surfaces.has(sid) or surface_owner.has(sid):
				return fail(p,"surface_membership","Missing/duplicate surface membership")
			var s = tables.surfaces[sid]
			var surface_material_ok = _surface_sources_ok(s,a,p)
			if s.asset_id!=a.asset_id or not eq_u(s.source_surface_index,i,p) or not surface_material_ok:
				return fail(p,"surface_membership","Surface source/asset/order mismatch")
			surface_owner[sid] = a.asset_id
		if a.has("member_selection"):
			var m: Variant = a.member_selection
			if not keys(m,["mode","original_count","exported_count","selected_block","original_blocks","skipped_blocks"],p) or m.mode!="original-root-slot0-member" or a.surface_ids.size()!=1 or not eq_u(m.exported_count,1,p) or not m.original_blocks is Array or not m.skipped_blocks is Array or not uint(m.original_count,1,4096,p) or not eq_u(m.original_count,m.original_blocks.size(),p):
				return fail(p,"member_selection","Invalid single-member coverage")
			if not eq_u(m.selected_block,int(tables.surfaces[a.surface_ids[0]].geometry_block),p):
				return fail(p,"member_selection","Exported geometry differs from selected block")
			var skipped: Array = []
			var found := false
			var prev := -1
			for block in m.original_blocks:
				if not uint(block,0,4294967294,p) or int(block)<=prev:
					return fail(p,"member_selection","Original blocks must be ordered and unique")
				prev=int(block)
				if prev==int(m.selected_block): found=true
				else: skipped.append(prev)
			if not found or skipped.size()!=m.skipped_blocks.size():
				return fail(p,"member_selection","Incomplete skipped roster")
			for i in skipped.size():
				if not eq_u(m.skipped_blocks[i],skipped[i],p): return fail(p,"member_selection","Incorrect skipped roster")
	if surface_owner.size()!=tables.surfaces.size():
		return fail("$/surfaces","unowned_surface","Every surface must belong to one asset")
	var assets_used: Dictionary = {}; var models_used: Dictionary = {}
	for m in scene.models:
		if not keys(m,["model_id","asset_id"],"$/models") or not tables.assets.has(m.asset_id):
			return fail("$/models","model_asset","Unknown model asset")
		assets_used[m.asset_id] = true
	for i in scene.instances:
		if not keys(i,["instance_id","model_id","placement_source"],"$/instances") or not tables.models.has(i.model_id) or not matrix(i.placement_source,"$/instances/"+i.instance_id):
			return fail("$/instances","instance_model","Unknown model/invalid placement")
		models_used[i.model_id] = true
	if assets_used.size()!=tables.assets.size() or models_used.size()!=tables.models.size():
		return fail("$","unreachable_rows","Unused asset/model")
	var pairs: Dictionary = {}
	for d in scene.draws:
		var p = "$/draws/"+d.draw_id
		if not keys(d,["draw_id","model_id","instance_id","surface_id","effective_world_source"],p) or not tables.instances.has(d.instance_id) or not tables.surfaces.has(d.surface_id):
			return fail(p,"draw_reference","Unknown instance/surface")
		var instance = tables.instances[d.instance_id]
		var surface = tables.surfaces[d.surface_id]
		if d.model_id!=instance.model_id or surface.asset_id!=tables.models[instance.model_id].asset_id:
			return fail(p,"draw_join","Wrong model/asset relationship")
		if not pairs.has(d.instance_id): pairs[d.instance_id] = {}
		if pairs[d.instance_id].has(d.surface_id):
			return fail(p,"duplicate_draw","Instance/surface pair repeated")
		pairs[d.instance_id][d.surface_id] = true
		if not matrix(d.effective_world_source,p) or not matrix_equal(mul_f32(instance.placement_source,surface.source_world),d.effective_world_source,p):
			return false
	for i in scene.instances:
		var asset = tables.assets[tables.models[i.model_id].asset_id]
		if not pairs.has(i.instance_id) or pairs[i.instance_id].size()!=asset.surface_ids.size():
			return fail("$/draws","missing_draw","Every instance must cover every retained surface")
	return true


func _lights() -> bool:
	# Authored omni light set: the runtime maps each row onto an OmniLight3D and later prunes to
	# the nearest N. Positions/radii are native game units in the same z-up frame as instances.
	for row in scene.lights:
		var p = "$/lights/" + str(row.get("id","?")) if row is Dictionary else "$/lights"
		var light_fields = ["id","formId","base","kind","position","rotationDegrees","scale","radius","color","flags"]
		if row is Dictionary and row.has("flicker"):
			light_fields.append("flicker")
		if not keys(row,light_fields,p):
			return false
		if row.has("flicker") and (not keys(row.flicker,["period","intensity","movement"],p+"/flicker") or not f(row.flicker.period) or not f(row.flicker.intensity) or not f(row.flicker.movement)):
			return false
		if not id(row.id,p+"/id") or not id(row.formId,p+"/formId") or not id(row.base,p+"/base"):
			return false
		if row.kind != "omni":
			return fail(p+"/kind","light_kind","Only authored omni lights are supported")
		if not vector(row.position,3,p+"/position") or not vector(row.rotationDegrees,3,p+"/rotationDegrees"):
			return false
		if not vector(row.color,3,p+"/color"):
			return false
		for c in row.color:
			if not f(c) or c < 0 or c > 1:
				return fail(p+"/color","light_color","Authored color must be 0..1")
		if not f(row.scale) or row.scale <= 0 or not f(row.radius) or row.radius <= 0:
			return fail(p+"/radius","light_radius","Scale/radius must be positive")
		if not uint(row.flags,0,2147483647,p+"/flags"):
			return false
	return true


func _lighting_error(path: String, value: Variant, reason: String) -> bool:
	# Avoid serializing an untrusted container just to report its type.
	var actual := ""
	if value is Array or value is Dictionary:
		actual = "%s(size=%d)" % [type_string(typeof(value)),value.size()]
	else:
		actual = JSON.stringify(value.left(96) if value is String else value)
	return fail(path,"cell_lighting",reason + "; got " + actual)


func _lighting_record(value: Variant, fields: Array, path: String) -> bool:
	if not value is Dictionary:
		return _lighting_error(path,value,"Expected an object")
	for key in fields:
		if not value.has(key):
			return fail(path+"/"+key,"cell_lighting","Required field is missing; got <absent>")
	for key in value:
		if not key in fields:
			return _lighting_error(path+"/"+str(key),value[key],"Unknown field")
	return true


func _cell_lighting() -> bool:
	const P := "$/cell_lighting"
	var row = scene.cell_lighting
	if not _lighting_record(row,["cell","ambient","directional","fog","units"],P): return false
	for spec in [["cell",["file","formId","editorId","interior"]], ["directional",["color","rotationDegrees","fade"]],
			["fog",["color","near","far","power"]], ["units",["length","angle","color"]]]:
		if not _lighting_record(row[spec[0]],spec[1],P+"/"+spec[0]): return false
	if not row.cell.file is String or row.cell.file.is_empty():
		return _lighting_error(P+"/cell/file",row.cell.file,"Expected a nonempty plugin name")
	if not id(row.cell.formId,P+"/cell/formId"):
		error.message += "; got " + JSON.stringify(row.cell.formId).left(96)
		return false
	if not row.cell.editorId is String:
		return _lighting_error(P+"/cell/editorId",row.cell.editorId,"Expected a string")
	if not row.cell.interior is bool:
		return _lighting_error(P+"/cell/interior",row.cell.interior,"Expected a boolean")
	for pair in [["ambient",row.ambient],["directional/color",row.directional.color],
			["directional/rotationDegrees",row.directional.rotationDegrees],["fog/color",row.fog.color]]:
		var path: String = P+"/"+pair[0]
		if not pair[1] is Array or pair[1].size()!=3:
			return _lighting_error(path,pair[1],"Expected exactly three components")
		for i in range(3):
			if not f(pair[1][i]): return _lighting_error(path+"/%d"%i,pair[1][i],"Expected a finite f32")
	if not f(row.directional.fade):
		return _lighting_error(P+"/directional/fade",row.directional.fade,"Expected a finite f32")
	for key in ["near","far","power"]:
		if not f(row.fog[key]): return _lighting_error(P+"/fog/"+key,row.fog[key],"Expected a finite f32")
	if row.fog.far < 0:
		return _lighting_error(P+"/fog/far",row.fog.far,"Expected a nonnegative distance; zero disables distance fog")
	for key in ["length","angle","color"]:
		if not row.units[key] is String: return _lighting_error(P+"/units/"+key,row.units[key],"Expected a string")
	return true

func _counts_and_budgets() -> bool:
	var count = {"assets":scene.assets.size(),"models":scene.models.size(),"surfaces":scene.surfaces.size(),
		"instances":scene.instances.size(),"draws":scene.draws.size(),"textures":scene.textures.size(),
		"sources":scene.sources.size(),"files":scene.files.size(),"vertices":0,"indices":0,
		"geometry_bytes":0,"texture_bytes":0,"payload_bytes":0}
	var max_geometry = 0; var max_surfaces = 0
	for a in scene.assets:
		var size = 0
		max_surfaces = maxi(max_surfaces,a.surface_ids.size())
		for sid in a.surface_ids: size = add(size,_surface_geometry[sid],"$/counts")
		max_geometry = maxi(max_geometry,size)
	for s in scene.surfaces:
		count.vertices = add(count.vertices,int(s.vertex_count),"$/counts")
		count.indices = add(count.indices,int(s.index_count),"$/counts")
		count.geometry_bytes = add(count.geometry_bytes,_surface_geometry[s.surface_id],"$/counts")
	for t in scene.textures: count.texture_bytes = add(count.texture_bytes,int(tables.files[t.file_id].bytes),"$/counts")
	for file in scene.files: count.payload_bytes = add(count.payload_bytes,int(file.bytes),"$/counts")
	if scene.has("lights") and (not scene.lights is Array or not scene.counts.has("lights")):
		return fail("$/counts/lights","counts","A light table requires its count row")
	for name in scene.counts.keys():
		if not name in count and name != "lights":
			return fail("$/counts/" + str(name),"counts","Unknown count row")
	if not error.is_empty() or not keys(scene.counts,count.keys() if not scene.has("lights") else count.keys() + ["lights"],"$/counts"):
		return false
	for name in count:
		if not eq_u(scene.counts[name],count[name],"$/counts/"+name): return false
	var source_max = 0; var unique = 0; var physical_receipts: Dictionary = {}
	for src in scene.sources:
		source_max = maxi(source_max,int(src.bytes))
		var key = JSON.stringify([src.physical_path.replace("\\","/").to_lower(),int(src.bytes),src.sha256])
		if not physical_receipts.has(key):
			unique = add(unique,int(src.bytes),"$/budgets/unique_input_bytes")
			physical_receipts[key] = true
	var scratch = 0
	for t in scene.textures: scratch = maxi(scratch,int(t.width)*int(t.channels)*4)
	for pair in [["models",count.models],["instances",count.instances],["draws",count.draws],["object_surfaces",max_surfaces],
		["geometry_bytes",count.geometry_bytes],["object_geometry_bytes",max_geometry],["textures",count.textures],
		["decoded_texture_bytes",count.texture_bytes],["source_file_bytes",source_max],["unique_input_bytes",unique],
		["decode_scratch_bytes",scratch],["output_bytes",add(count.payload_bytes,_manifest_bytes,"$/budgets/output_bytes")]]:
		if not _measure(pair[0],pair[1]): return false
	var headroom = budget_report.working_set_headroom_bytes
	if budget_report.object_input_bytes.declared_observed<=0:
		return fail("$/budgets/object_input_bytes","producer_counter","Nonempty retained scene cannot declare unknown object input as zero")
	if headroom.declared_observed != headroom.package_limit:
		return fail("$/budgets/working_set_headroom_bytes","headroom","Producer headroom observed must equal package limit")
	headroom.consumer_observed=headroom.effective_limit
	var producer_minimum=add(add(unique,multiply(4,count.geometry_bytes,"$/producer_estimate"),"$/producer_estimate"),add(add(multiply(2,source_max,"$/producer_estimate"),scratch,"$/producer_estimate"),add(multiply(2,budget_report.manifest_bytes.package_limit,"$/producer_estimate"),headroom.package_limit,"$/producer_estimate"),"$/producer_estimate"),"$/producer_estimate")
	if producer_minimum<0 or budget_report.working_set_estimate_bytes.declared_observed<producer_minimum:
		return fail("$/budgets/working_set_estimate_bytes","producer_estimate","Declared producer peak is below the final-state formula lower bound")
	# Internal object-input/producer peak counters cannot be reconstructed from this
	# public graph alone. They remain declared, cap-checked, not invented as zero/RSS.
	# More conservative than the contract minimum for UTF-32 String/strict scan
	# plus decoder temporaries. Still an estimate, never an RSS/heap guarantee.
	budget_report.working_set_estimate_bytes.consumer_formula="2*geometry + 3*texture + 8*manifest + effective_headroom"
	var estimate = add(add(multiply(2,count.geometry_bytes,"$/estimate"),multiply(3,count.texture_bytes,"$/estimate"),"$/estimate"),add(multiply(8,_manifest_bytes,"$/estimate"),headroom.effective_limit,"$/estimate"),"$/estimate")
	return _measure("working_set_estimate_bytes",estimate,false)


func _inventory(path: String) -> bool:
	var expected: Dictionary = {"scene.json":true}; var dirs: Dictionary = {}
	for file in scene.files:
		expected[file.path] = true
		var parent = file.path.get_base_dir()
		while not parent.is_empty() and parent != ".":
			dirs[parent] = true; parent = parent.get_base_dir()
	var found: Dictionary = {}
	var pending: Array = [""]
	while not pending.is_empty():
		var relative: String = pending.pop_back()
		var current = path if relative.is_empty() else path.path_join(relative)
		if not _guard_absolute(current,"directory"): return false
		var dir = DirAccess.open(current)
		if dir==null: return fail(current,"inventory_read","Cannot enumerate package")
		dir.include_hidden=true; dir.include_navigational=false
		if dir.list_dir_begin()!=OK: return fail(current,"inventory_read","Cannot enumerate package")
		var name=dir.get_next()
		while not name.is_empty():
			var child=name if relative.is_empty() else relative.path_join(name)
			# The containing directory just passed the full DOS prefix guard.
			# Check the enumerated leaf here; _read_payload repeats the full
			# guard immediately before opening each file. Pending directories
			# likewise get the full guard before we ever descend into them.
			if dir.is_link(path.path_join(child)):
				dir.list_dir_end(); return fail(child,"path_reparse","Reparse entry during inventory")
			if dir.current_is_dir():
				if not dirs.has(child): dir.list_dir_end(); return fail(child,"extra_directory","Undeclared directory")
				pending.append(child)
			elif not expected.has(child) or found.has(child):
				dir.list_dir_end(); return fail(child,"extra_file","Undeclared/case-alias file")
			else: found[child]=true
			name=dir.get_next()
		dir.list_dir_end()
	return found.size()==expected.size() or fail(path,"inventory_missing","Declared package files missing")


func _read_payload(descriptor: Dictionary) -> PackedByteArray:
	var data = PackedByteArray()
	if _memory_only:
		if not _memory.has(descriptor.path) or not _memory[descriptor.path] is PackedByteArray:
			fail(descriptor.path,"payload_missing","Synthetic payload absent"); return data
		data = _memory[descriptor.path]
	else:
		var path = _root.path_join(descriptor.path)
		if not _guard_absolute(path,"file"): return data
		var file = FileAccess.open(path,FileAccess.READ)
		if file == null:
			fail(path,"payload_read","Cannot read declared payload"); return data
		if file.get_length()!=int(descriptor.bytes):
			file.close(); fail(path,"payload_pin","Length mismatch before allocation"); return data
		data = file.get_buffer(int(descriptor.bytes))
		var size_after = file.get_length()
		file.close()
		if size_after!=int(descriptor.bytes): fail(path,"payload_pin","Payload changed during read")
	if data.size()!=int(descriptor.bytes) or sha(data)!=descriptor.sha256:
		fail(descriptor.path,"payload_pin","Actual once-read bytes/hash mismatch")
	return data


func _validate_binary() -> bool:
	for s in scene.surfaces:
		var g = s.geometry
		var v: PackedByteArray = buffers[g.vertices.file_id]
		var frames: PackedByteArray = buffers[g.frames.file_id] if int(g.frames.count)>0 else PackedByteArray()
		# Material admission checked the shape and stream selection. Validate
		# the arithmetic for every UV owner, including inactive masks.
		var m: Dictionary = s.material
		var owners: Array = []
		if m.kind=="single-layer-v1":
			owners.append(m.uv)
		else:
			for layer in m.layers: owners.append(layer.uv)
			if m.kind=="fixed-opaque-n-layer-v1":
				for stage in m.blends: owners.append(stage.blender_mask.uv)
			else:
				owners.append(m.blender_mask.uv)
			owners.append(m.detail_mask.uv)
		for i in range(int(s.vertex_count)):
			for n in range(5):
				if not is_finite(v.decode_float(i*20+n*4)): return fail(s.surface_id,"vertex_finite","Nonfinite position/UV1")
			if not frames.is_empty():
				for n in range(7):
					if not is_finite(frames.decode_float(i*28+n*4)): return fail(s.surface_id,"frame_finite","Nonfinite frame")
				var normal = Vector3(frames.decode_float(i*28),frames.decode_float(i*28+4),frames.decode_float(i*28+8))
				var tangent = Vector3(frames.decode_float(i*28+12),frames.decode_float(i*28+16),frames.decode_float(i*28+20))
				var sign_value = frames.decode_float(i*28+24)
				# Double products of original f32 components avoid a false collinearity
				# verdict from Vector3's f32 squared-length/cross underflow or overflow.
				var cx=float(normal.y)*float(tangent.z)-float(normal.z)*float(tangent.y)
				var cy=float(normal.z)*float(tangent.x)-float(normal.x)*float(tangent.z)
				var cz=float(normal.x)*float(tangent.y)-float(normal.y)*float(tangent.x)
				if normal==Vector3.ZERO or tangent==Vector3.ZERO or (cx==0.0 and cy==0.0 and cz==0.0) or (sign_value!=1.0 and sign_value!=-1.0):
					return fail(s.surface_id,"degenerate_tbn","Invalid TBN/sign; no flat substitute")
			for uv in [g.uv2]:
				if int(uv.count)>0:
					var bytes: PackedByteArray = buffers[uv.file_id]
					if not is_finite(bytes.decode_float(i*8)) or not is_finite(bytes.decode_float(i*8+4)): return fail(s.surface_id,"uv2_finite","Nonfinite real UV2")
			for uv in owners:
				var coord = Vector2(v.decode_float(i*20+12),v.decode_float(i*20+16))
				if int(uv.coordinates)==1:
					var bytes: PackedByteArray = buffers[g.uv2.file_id]
					coord = Vector2(bytes.decode_float(i*8),bytes.decode_float(i*8+4))
				for axis in range(2):
					if not is_finite(fp(fp(coord[axis]*fp(uv.scale[axis]))+fp(uv.offset[axis]))): return fail(s.surface_id,"uv_overflow","Transformed UV overflow")
		var indices: PackedByteArray = buffers[g.indices.file_id]
		for i in range(int(s.index_count)):
			var value = indices.decode_u32(i*4)
			if value>2147483647 or value>=int(s.vertex_count): return fail(s.surface_id,"index_range","Invalid int32 triangle index")
	# The payload is the authored source slice, so texel domain is implied by the
	# declared source format (BC1/BC3/RGBA8 unorm in [0,1], BC5 SNORM in [-1,1]) and
	# each level is hash-pinned to the DDS span it came from. Reconstructing texels
	# on the CPU just to re-check a bound the format already guarantees would be a
	# second decode path, so it is deliberately not done here.
	for t in scene.textures:
		if _checked_mips.has(t.texture_id): continue
		var data: PackedByteArray = buffers[t.file_id]
		var total = 0
		for m in t.mips:
			var slice = data.slice(int(m.offset_bytes),int(m.offset_bytes)+int(m.bytes))
			if sha(slice)!=m.sha256: return fail(t.texture_id,"mip_hash","Mip slice hash mismatch")
			total = add(total,int(m.bytes),t.texture_id)
		if total != data.size(): return fail(t.texture_id,"payload_bytes","Mip slices do not cover the payload")
	return true
