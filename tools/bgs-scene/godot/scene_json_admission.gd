extends RefCounted
## Strict UTF-8/JSON lexical admission BEFORE Godot's permissive decoder.
## Does not evaluate input, accept comments/trailing commas, or erase duplicate keys.

var error: Dictionary = {}
var _text = ""
var _at = 0
var _depth_limit = 32


func admit(bytes: PackedByteArray, max_bytes: int) -> Dictionary:
	error = {}
	_at = 0
	if bytes.is_empty() or bytes.size() > max_bytes:
		_bad("json_bytes", "Empty or over-budget JSON")
		return {"ok": false, "error": error}
	_text = bytes.get_string_from_utf8()
	if _text.to_utf8_buffer() != bytes:
		_bad("utf8", "Invalid/non-roundtripping UTF-8")
		return {"ok": false, "error": error}
	_space()
	if not _value(0):
		return {"ok": false, "error": error}
	_space()
	if _at != _text.length():
		_bad("json_trailing", "Trailing non-whitespace content")
		return {"ok": false, "error": error}
	var decoder = JSON.new()
	if decoder.parse(_text) != OK:
		_bad("json_decode", decoder.get_error_message())
		return {"ok": false, "error": error}
	return {"ok": true, "value": decoder.data}


func _bad(code: String, message: String) -> bool:
	if error.is_empty():
		error = {"code": code, "path": "$@character:%d" % _at, "message": message}
	return false


func _peek() -> String:
	return "" if _at >= _text.length() else _text[_at]


func _space() -> void:
	while _at < _text.length() and _text[_at] in [" ", "\t", "\r", "\n"]:
		_at += 1


func _take(ch: String) -> bool:
	if _peek() != ch:
		return _bad("json_syntax", "Expected " + ch)
	_at += 1
	_space()
	return true


func _value(depth: int) -> bool:
	if depth > _depth_limit:
		return _bad("json_depth", "JSON depth exceeds 32")
	var ch = _peek()
	if ch == "{":
		_at += 1
		_space()
		var seen: Dictionary = {}
		if _peek() == "}":
			_at += 1
			return true
		while true:
			var key = _string()
			if not error.is_empty():
				return false
			if seen.has(key):
				return _bad("json_duplicate_key", "Duplicate decoded object member: " + key)
			seen[key] = true
			_space()
			if not _take(":") or not _value(depth + 1):
				return false
			_space()
			if _peek() == "}":
				_at += 1
				return true
			if not _take(","):
				return false
	elif ch == "[":
		_at += 1
		_space()
		if _peek() == "]":
			_at += 1
			return true
		while true:
			if not _value(depth + 1):
				return false
			_space()
			if _peek() == "]":
				_at += 1
				return true
			if not _take(","):
				return false
	elif ch == "\"":
		_string()
		return error.is_empty()
	elif ch == "-" or _digit(ch):
		return _number()
	else:
		for literal in ["true", "false", "null"]:
			if _text.substr(_at, literal.length()) == literal:
				_at += literal.length()
				return true
	return _bad("json_value", "Expected JSON value")


func _string() -> String:
	var begin = _at
	if _peek() != "\"":
		_bad("json_string", "Expected quoted string")
		return ""
	_at += 1
	while _at < _text.length():
		var cp = _text.unicode_at(_at)
		var ch = _text[_at]
		_at += 1
		if ch == "\"":
			var decoder = JSON.new()
			if decoder.parse(_text.substr(begin, _at - begin)) != OK or not decoder.data is String:
				_bad("json_string", "String decoding failed")
				return ""
			return decoder.data
		if cp < 32:
			_bad("json_string", "Unescaped control character")
			return ""
		if ch != "\\":
			continue
		var escape = _peek()
		_at += 1
		if escape in ["\"", "\\", "/", "b", "f", "n", "r", "t"]:
			continue
		if escape != "u":
			_bad("json_escape", "Invalid string escape")
			return ""
		var unit = _hex4()
		if unit < 0:
			return ""
		if unit >= 0xd800 and unit <= 0xdbff:
			if _text.substr(_at, 2) != "\\u":
				_bad("json_surrogate", "Unpaired high surrogate")
				return ""
			_at += 2
			var low = _hex4()
			if low < 0xdc00 or low > 0xdfff:
				_bad("json_surrogate", "Invalid low surrogate")
				return ""
		elif unit >= 0xdc00 and unit <= 0xdfff:
			_bad("json_surrogate", "Unpaired low surrogate")
			return ""
	_bad("json_string", "Unclosed string")
	return ""


func _hex4() -> int:
	var value = 0
	for unused in range(4):
		var ch = _peek().to_lower()
		var n = "0123456789abcdef".find(ch) if not ch.is_empty() else -1
		if n < 0:
			_bad("json_escape", "Expected four hex digits")
			return -1
		_at += 1
		value = value * 16 + n
	return value


func _digit(ch: String) -> bool:
	return ch.length() == 1 and ch >= "0" and ch <= "9"


func _number() -> bool:
	var begin = _at
	if _peek() == "-":
		_at += 1
	if _peek() == "0":
		_at += 1
		if _digit(_peek()):
			return _bad("json_number", "Leading zero")
	else:
		if not _digit(_peek()):
			return _bad("json_number", "Missing integer digits")
		while _digit(_peek()):
			_at += 1
	if _peek() == ".":
		_at += 1
		if not _digit(_peek()):
			return _bad("json_number", "Missing fractional digits")
		while _digit(_peek()):
			_at += 1
	if _peek() in ["e", "E"]:
		_at += 1
		if _peek() in ["+", "-"]:
			_at += 1
		if not _digit(_peek()):
			return _bad("json_number", "Missing exponent digits")
		while _digit(_peek()):
			_at += 1
	if not is_finite(_text.substr(begin, _at - begin).to_float()):
		return _bad("json_number_overflow", "Nonfinite/overflow number")
	return true
