extends RefCounted
## Strict UTF-8/JSON lexical admission BEFORE Godot's permissive decoder.
## Does not evaluate input, accept comments/trailing commas, or erase duplicate keys.
##
## Byte-level scan: the same grammar and the same rejections as the original
## character-level reader, but no per-character String allocation, no
## per-key JSON decoder instance, and native byte comparisons. A package-sized
## document is tens of megabytes, so this walk is on the consumer's critical path.

var error: Dictionary = {}
var _b := PackedByteArray()
var _n := 0
var _at := 0
var _depth_limit = 32
var _last_text := ""

const _QUOTE := 34
const _BACKSLASH := 92
const _COLON := 58
const _COMMA := 44
const _LBRACE := 123
const _RBRACE := 125
const _LBRACKET := 91
const _RBRACKET := 93
const _MINUS := 45
const _DOT := 46
const _ZERO := 48
const _NINE := 57
const _LOWER_E := 101
const _UPPER_E := 69
const _PLUS := 43


func admit(bytes: PackedByteArray, max_bytes: int) -> Dictionary:
	var checked := validate(bytes, max_bytes)
	if not bool(checked.get("ok", false)):
		return checked
	var decoder := JSON.new()
	if decoder.parse(_last_text) != OK:
		_bad("json_decode", decoder.get_error_message())
		return {"ok": false, "error": error}
	return {"ok": true, "value": decoder.data}


## The strict scan without the Godot decode. Callers that need the parsed value anyway
## (the exterior streaming consumer parses beside this scan) use this and keep the same
## rejections: a package that fails it is never published.
func validate(bytes: PackedByteArray, max_bytes: int) -> Dictionary:
	error = {}
	_at = 0
	_last_text = ""
	if bytes.is_empty() or bytes.size() > max_bytes:
		_bad("json_bytes", "Empty or over-budget JSON")
		return {"ok": false, "error": error}
	var text := bytes.get_string_from_utf8()
	if text.to_utf8_buffer() != bytes:
		_bad("utf8", "Invalid/non-roundtripping UTF-8")
		return {"ok": false, "error": error}
	_last_text = text
	_b = bytes
	_n = bytes.size()
	_space()
	if not _value(0):
		return {"ok": false, "error": error}
	_space()
	if _at != _n:
		_bad("json_trailing", "Trailing non-whitespace content")
		return {"ok": false, "error": error}
	return {"ok": true}


func _bad(code: String, message: String) -> bool:
	if error.is_empty():
		error = {"code": code, "path": "$@character:%d" % _at, "message": message}
	return false


func _peek() -> int:
	return -1 if _at >= _n else _b[_at]


func _space() -> void:
	while _at < _n:
		var c := _b[_at]
		if c != 32 and c != 9 and c != 13 and c != 10:
			return
		_at += 1


func _take(ch: int) -> bool:
	if _peek() != ch:
		return _bad("json_syntax", "Expected " + String.chr(ch))
	_at += 1
	_space()
	return true


func _value(depth: int) -> bool:
	if depth > _depth_limit:
		return _bad("json_depth", "JSON depth exceeds 32")
	var ch := _peek()
	if ch == _LBRACE:
		_at += 1
		_space()
		var seen: Dictionary = {}
		if _peek() == _RBRACE:
			_at += 1
			return true
		while true:
			var key := _string_value()
			if not error.is_empty():
				return false
			if seen.has(key):
				return _bad("json_duplicate_key", "Duplicate decoded object member: " + key)
			seen[key] = true
			_space()
			if not _take(_COLON) or not _value(depth + 1):
				return false
			_space()
			if _peek() == _RBRACE:
				_at += 1
				return true
			if not _take(_COMMA):
				return false
	elif ch == _LBRACKET:
		_at += 1
		_space()
		if _peek() == _RBRACKET:
			_at += 1
			return true
		while true:
			if not _value(depth + 1):
				return false
			_space()
			if _peek() == _RBRACKET:
				_at += 1
				return true
			if not _take(_COMMA):
				return false
	elif ch == _QUOTE:
		_string_value()
		return error.is_empty()
	elif ch == _MINUS or _digit(ch):
		return _number()
	else:
		for literal in ["true", "false", "null"]:
			if _match_literal(literal):
				return true
	return _bad("json_value", "Expected JSON value")


func _match_literal(literal: String) -> bool:
	var size := literal.length()
	if _at + size > _n:
		return false
	for i in size:
		if _b[_at + i] != literal.unicode_at(i):
			return false
	_at += size
	return true


## Scans one quoted string, validates its escapes/surrogates, and returns its decoded
## value. Only the returned key allocates; the body walk is integer-only.
func _string_value() -> String:
	var begin := _at
	if _peek() != _QUOTE:
		_bad("json_string", "Expected quoted string")
		return ""
	_at += 1
	var escaped := false
	while _at < _n:
		var c := _b[_at]
		if c == _QUOTE:
			_at += 1
			if escaped:
				return _decode_escaped(_b.slice(begin, _at))
			return _b.slice(begin + 1, _at - 1).get_string_from_utf8()
		if c < 32:
			_bad("json_string", "Unescaped control character")
			return ""
		if c != _BACKSLASH:
			_at += 1
			continue
		escaped = true
		_at += 1
		var escape := _peek()
		_at += 1
		if escape == 34 or escape == 92 or escape == 47 or escape == 98 or escape == 102 \
				or escape == 110 or escape == 114 or escape == 116:
			continue
		if escape != 117:
			_bad("json_escape", "Invalid string escape")
			return ""
		var unit := _hex4()
		if unit < 0:
			return ""
		if unit >= 0xd800 and unit <= 0xdbff:
			if _peek() != _BACKSLASH or _at + 1 >= _n or _b[_at + 1] != 117:
				_bad("json_surrogate", "Unpaired high surrogate")
				return ""
			_at += 2
			var low := _hex4()
			if low < 0xdc00 or low > 0xdfff:
				_bad("json_surrogate", "Invalid low surrogate")
				return ""
		elif unit >= 0xdc00 and unit <= 0xdfff:
			_bad("json_surrogate", "Unpaired low surrogate")
			return ""
	_bad("json_string", "Unclosed string")
	return ""


## Escaped keys need the real decoder; unescaped ones never take this path.
func _decode_escaped(quoted: PackedByteArray) -> String:
	var decoder := JSON.new()
	var text := quoted.get_string_from_utf8()
	if decoder.parse(text) != OK or not decoder.data is String:
		_bad("json_string", "String decoding failed")
		return ""
	return decoder.data


func _hex4() -> int:
	var value := 0
	for unused in 4:
		var c := _peek()
		if c < 0:
			_bad("json_escape", "Expected four hex digits")
			return -1
		var n := -1
		if c >= 48 and c <= 57:
			n = c - 48
		elif c >= 97 and c <= 102:
			n = c - 97 + 10
		elif c >= 65 and c <= 70:
			n = c - 65 + 10
		if n < 0:
			_bad("json_escape", "Expected four hex digits")
			return -1
		_at += 1
		value = value * 16 + n
	return value


func _digit(ch: int) -> bool:
	return ch >= _ZERO and ch <= _NINE


func _number() -> bool:
	var begin := _at
	if _peek() == _MINUS:
		_at += 1
	if _peek() == _ZERO:
		_at += 1
		if _digit(_peek()):
			return _bad("json_number", "Leading zero")
	else:
		if not _digit(_peek()):
			return _bad("json_number", "Missing integer digits")
		while _digit(_peek()):
			_at += 1
	if _peek() == _DOT:
		_at += 1
		if not _digit(_peek()):
			return _bad("json_number", "Missing fractional digits")
		while _digit(_peek()):
			_at += 1
	if _peek() == _LOWER_E or _peek() == _UPPER_E:
		_at += 1
		if _peek() == _PLUS or _peek() == _MINUS:
			_at += 1
		if not _digit(_peek()):
			return _bad("json_number", "Missing exponent digits")
		while _digit(_peek()):
			_at += 1
	# Overflow is a value-domain rejection, so it still asks the built-in conversion.
	var literal := _b.slice(begin, _at).get_string_from_utf8()
	if not is_finite(literal.to_float()):
		return _bad("json_number_overflow", "Nonfinite/overflow number")
	return true
