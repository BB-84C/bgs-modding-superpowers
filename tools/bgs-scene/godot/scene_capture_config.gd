extends RefCounted
## Pure capture policy, independent of scene-package/v1 budgets.
## Caller owns strict JSON/duplicate-key admission, CLI flag admission and pins.
## null means NO file; caller must reject an explicitly supplied JSON null file.
## No filesystem, renderer, device query, or persistent state is used here.
const SCHEMA = "bgs-scene-capture-settings/v1"
const MAX_U = 9007199254740991
const F32_MAX = 3.4028234663852886e38
const LIMITS = {
	"max_pixels": 16777216,
	"max_output_bytes": 536870912,
	"max_estimated_bytes": 1073741824,
	"headroom_bytes": 268435456,
	"receipt_reserve_bytes": 1048576,
}
const CAMERA = {
	"eye": [5.0, -7.0, 4.0], "look_at": [0.0, 0.0, 0.0], "up": [0.0, 0.0, 1.0],
	"span": 8.0, "changed_eye": [7.0, -5.0, 6.0],
}
const FIXED_QUALITY = {"render_scale": 1.0, "use_hdr_2d": false, "fxaa": "disabled", "taa": false}
const FILE_FIELDS = {
	"device": {"kind": "device_kind"},
	"resolution": {"width": "width", "height": "height"},
	"antialiasing": {"msaa_samples": "msaa_samples"},
	"camera": {"eye": "eye", "look_at": "look_at", "up": "up", "span": "span", "changed_eye": "changed_eye"},
	"limits": {"max_pixels": "max_pixels", "max_output_bytes": "max_output_bytes",
		"max_estimated_bytes": "max_estimated_bytes", "headroom_bytes": "headroom_bytes",
		"receipt_reserve_bytes": "receipt_reserve_bytes"},
}


static func resolve(cli_overrides: Dictionary, file_value: Variant = null, profile_overrides: Dictionary = {}) -> Dictionary:
	var file = _flatten_file(file_value)
	if not file.error.is_empty(): return _resolution_error(file.error)
	# Validate every supplied value BEFORE precedence can hide it. A Dictionary
	# has already lost duplicate keys; only the caller's byte admission sees them.
	var profile = _layer(profile_overrides, "$profile", false)
	if not profile.error.is_empty(): return _resolution_error(profile.error)
	var from_file = _layer(file.values, "$file", false)
	if not from_file.error.is_empty(): return _resolution_error(from_file.error)
	var cli = _layer(cli_overrides, "$cli", true)
	if not cli.error.is_empty(): return _resolution_error(cli.error)
	var kind = "hardware"
	for layer in [profile.values, from_file.values, cli.values]:
		if layer.has("device_kind"): kind = layer.device_kind
	var effective = _defaults(kind)
	var origins: Dictionary = {}
	for key in effective: origins[key] = "fixed" if FIXED_QUALITY.has(key) else "default"
	for entry in [[profile.values, "profile"], [from_file.values, "file"], [cli.values, "cli"]]:
		for key in entry[0]:
			effective[key] = entry[0][key]
			origins[key] = entry[1]
		# Cross-field camera defects in a lower layer must not be repaired away
		# by a higher layer. Partial cameras inherit the lower accepted camera.
		var camera_error = _camera_error(effective, "$" + entry[1] + "/camera")
		if not camera_error.is_empty(): return _resolution_error(camera_error)
	if effective.aa_compare and effective.msaa_samples != 4:
		return _resolution_error(_error("$cli/aa_compare", "aa_compare", "AA comparison requires msaa_samples=4"))
	return {"ok": true, "effective": effective, "origins": origins, "error": {}}


static func preflight(effective: Dictionary) -> Dictionary:
	# Public pure seam also checks its input. Never manufacture missing fields
	# here or accidentally trust bools/string sizes from an unvalidated caller.
	var shape = _defaults("hardware")
	if effective.size() != shape.size():
		return _preflight_error(_error("$capture", "record_keys", "Expected complete resolved capture fields"))
	for key in shape:
		if not effective.has(key):
			return _preflight_error(_error("$capture/" + key, "record_keys", "Missing resolved capture field"))
	var editable = effective.duplicate(true)
	for key in FIXED_QUALITY:
		if typeof(effective[key]) != typeof(FIXED_QUALITY[key]) or effective[key] != FIXED_QUALITY[key]:
			return _preflight_error(_error("$capture/" + key, "fixed_quality", "Fixed quality differs from capture policy"))
		editable.erase(key)
	var validated = _layer(editable, "$capture", true)
	if not validated.error.is_empty(): return _preflight_error(validated.error)
	var e = validated.values
	var camera_error = _camera_error(e, "$capture/camera")
	if not camera_error.is_empty(): return _preflight_error(camera_error)
	if e.aa_compare and e.msaa_samples != 4:
		return _preflight_error(_error("$capture/aa_compare", "aa_compare", "AA comparison requires msaa_samples=4"))
	var n = 9 if e.aa_compare else 4
	var pixels = _multiply(e.width, e.height)
	if pixels < 0: return _overflow("pixels")
	if pixels > e.max_pixels: return _cap("max_pixels", "Capture pixels exceed independent capture cap")
	var per_image_raw = _multiply(pixels, 4)
	var raw = _multiply(per_image_raw, n)
	if per_image_raw < 0 or raw < 0: return _overflow("raw_bytes")
	# Conservative PNG bound: filter bytes, stored-block overhead, fixed margin.
	# Ceil uses quotient/remainder, not float math or an overflowing x+d-1.
	var filtered = _add(per_image_raw, e.height)
	if filtered < 0: return _overflow("png_reserve_bytes")
	var block_overhead = _multiply(_ceil_div(filtered, 16383), 5)
	var per_image_png = _add(_add(filtered, block_overhead), 65536)
	var png = _multiply(per_image_png, n)
	if block_overhead < 0 or per_image_png < 0 or png < 0: return _overflow("png_reserve_bytes")
	var output = _add(_add(raw, png), e.receipt_reserve_bytes)
	if output < 0: return _overflow("planned_output_bytes")
	var bytes_per_pixel = _add(_multiply(16, maxi(1, e.msaa_samples)), 32)
	var estimated = _add(_multiply(pixels, bytes_per_pixel), e.headroom_bytes)
	if estimated < 0: return _overflow("capture_estimated_bytes")
	if output > e.max_output_bytes: return _cap("max_output_bytes", "Raw, PNG and receipt reserve exceed independent capture cap")
	if estimated > e.max_estimated_bytes: return _cap("max_estimated_bytes", "Additional capture estimate exceeds independent capture cap")
	return {"ok": true, "planned_images": n, "pixels": pixels, "raw_bytes": raw,
		"png_reserve_bytes": png, "receipt_reserve_bytes": e.receipt_reserve_bytes,
		"planned_output_bytes": output, "capture_estimated_bytes": estimated, "error": {}}


static func _defaults(kind: String) -> Dictionary:
	var software = kind == "software-regression"
	var result = {"device_kind": kind, "width": 640 if software else 2560,
		"height": 360 if software else 1440, "msaa_samples": 0 if software else 4, "aa_compare": false}
	result.merge(CAMERA.duplicate(true))
	result.merge(LIMITS)
	result.merge(FIXED_QUALITY)
	return result


static func _flatten_file(value: Variant) -> Dictionary:
	if value == null: return {"values": {}, "error": {}}
	if not value is Dictionary:
		return {"values": {}, "error": _error("$file", "record_keys", "Capture configuration must be an object")}
	if not value.has("schema") or not value.schema is String or value.schema != SCHEMA:
		return {"values": {}, "error": _error("$file/schema", "schema", "Expected " + SCHEMA)}
	var flat: Dictionary = {}
	for group in value:
		if group == "schema": continue
		if not FILE_FIELDS.has(group):
			return {"values": {}, "error": _error("$file/" + str(group), "record_keys", "Unknown capture group")}
		if not value[group] is Dictionary:
			return {"values": {}, "error": _error("$file/" + group, "record_keys", "Capture group must be an object")}
		for key in value[group]:
			if not FILE_FIELDS[group].has(key):
				return {"values": {}, "error": _error("$file/" + group + "/" + str(key), "record_keys", "Unknown capture field")}
			flat[FILE_FIELDS[group][key]] = value[group][key]
	return {"values": flat, "error": {}}


static func _layer(input: Dictionary, path: String, allow_compare: bool) -> Dictionary:
	var values: Dictionary = {}
	for key in input:
		var location = path + "/" + str(key)
		var value = input[key]
		if key == "device_kind":
			if not value is String or value not in ["hardware", "software-regression"]:
				return {"values": {}, "error": _error(location, "device_kind", "Expected hardware or software-regression")}
			values[key] = value
		elif key in ["width", "height"] or LIMITS.has(key) or key == "msaa_samples":
			var number = _unsigned(value, 0 if key == "msaa_samples" else 1)
			if number == null:
				return {"values": {}, "error": _error(location, "integer", "Expected finite safe integral number, not bool/string")}
			if key == "msaa_samples" and number not in [0, 2, 4, 8]:
				return {"values": {}, "error": _error(location, "msaa_samples", "Expected 0, 2, 4 or 8 samples")}
			values[key] = number
		elif key == "aa_compare" and allow_compare:
			if typeof(value) != TYPE_BOOL:
				return {"values": {}, "error": _error(location, "boolean", "Expected actual CLI boolean")}
			values[key] = value
		elif CAMERA.has(key):
			if key == "span":
				if not _finite_f32(value):
					return {"values": {}, "error": _error(location, "f32", "Expected finite f32 camera span")}
				var rounded = _f32(value)
				if rounded <= 0.0:
					return {"values": {}, "error": _error(location, "camera", "Span must remain positive after f32 conversion")}
				values[key] = rounded
			else:
				if not value is Array or value.size() != 3:
					return {"values": {}, "error": _error(location, "vector", "Expected three finite f32 components")}
				var vector: Array = []
				for i in range(3):
					if not _finite_f32(value[i]):
						return {"values": {}, "error": _error(location + "/" + str(i), "f32", "Expected finite f32 component")}
					vector.append(_f32(value[i]))
				values[key] = vector
		else:
			return {"values": {}, "error": _error(location, "record_keys", "Unknown or non-overridable capture field")}
	return {"values": values, "error": {}}


static func _camera_error(e: Dictionary, path: String) -> Dictionary:
	if e.eye == e.changed_eye:
		return _error(path + "/changed_eye", "camera", "Changed eye must differ in f32")
	# Built-in scalar arithmetic only. Normalize in double precision to avoid
	# overflowing a squared f32 length/cross product for legal large coordinates.
	var up = _direction(e.up)
	if up.is_empty(): return _error(path + "/up", "camera", "Up must be nonzero in f32")
	for key in ["eye", "changed_eye"]:
		var delta: Array = []
		for i in range(3):
			var component = e.look_at[i] - e[key][i]
			if not _finite_f32(component): return _error(path + "/" + key, "camera", "Eye-target difference exceeds f32")
			delta.append(_f32(component))
		var forward = _direction(delta)
		if forward.is_empty(): return _error(path + "/" + key, "camera", "Eye must differ from look_at in f32")
		var cross = [forward[1] * up[2] - forward[2] * up[1],
			forward[2] * up[0] - forward[0] * up[2], forward[0] * up[1] - forward[1] * up[0]]
		if cross[0] == 0.0 and cross[1] == 0.0 and cross[2] == 0.0:
			return _error(path + "/" + key, "camera", "Eye-target direction and up must not be parallel")
	return {}


static func _direction(value: Array) -> Array:
	var magnitude = maxf(absf(value[0]), maxf(absf(value[1]), absf(value[2])))
	if magnitude == 0.0: return []
	return [value[0] / magnitude, value[1] / magnitude, value[2] / magnitude]


static func _unsigned(value: Variant, minimum: int) -> Variant:
	if typeof(value) != TYPE_INT and typeof(value) != TYPE_FLOAT: return null
	if not is_finite(float(value)) or value < minimum or value > MAX_U or float(value) != floorf(float(value)): return null
	return int(value)


static func _finite_f32(value: Variant) -> bool:
	return (typeof(value) == TYPE_INT or typeof(value) == TYPE_FLOAT) and is_finite(float(value)) and absf(float(value)) <= F32_MAX


static func _f32(value: float) -> float:
	var bytes = PackedByteArray()
	bytes.resize(4)
	bytes.encode_float(0, value)
	return bytes.decode_float(0)


static func _add(a: int, b: int) -> int:
	if a < 0 or b < 0 or a > MAX_U - b: return -1
	return a + b


@warning_ignore("integer_division")
static func _multiply(a: int, b: int) -> int:
	if a < 0 or b < 0 or (b != 0 and a > MAX_U / b): return -1
	return a * b


@warning_ignore("integer_division")
static func _ceil_div(value: int, divisor: int) -> int:
	return value / divisor + (1 if value % divisor != 0 else 0)


static func _error(path: String, code: String, message: String) -> Dictionary:
	return {"path": path, "code": code, "message": message}


static func _resolution_error(error: Dictionary) -> Dictionary:
	return {"ok": false, "effective": {}, "origins": {}, "error": error}


static func _preflight_error(error: Dictionary) -> Dictionary:
	return {"ok": false, "planned_images": 0, "pixels": 0, "raw_bytes": 0,
		"png_reserve_bytes": 0, "receipt_reserve_bytes": 0, "planned_output_bytes": 0,
		"capture_estimated_bytes": 0, "error": error}


static func _overflow(field: String) -> Dictionary:
	return _preflight_error(_error("$capture/" + field, "size_overflow", "Capture arithmetic exceeds safe integer domain"))


static func _cap(field: String, message: String) -> Dictionary:
	return _preflight_error(_error("$capture/" + field, field, message))
