"""Strict, offline snapshot/capture validation. Captures are data, not commands."""
import hashlib
import json
import math
import os
from pathlib import Path, PureWindowsPath
import stat

from starfield_ref_math import decode_f32

PREFIX = "BGS_SCENE_REF_METADATA_V1:"
FIELD_PATHS = tuple(f"DATA\\{group}\\{axis}" for group in ("Position", "Rotation") for axis in "XYZ") + ("XSCL",)
DEFAULT_BUDGETS = dict(max_snapshot_bytes=16*1024*1024, max_capture_bytes=16*1024*1024,
                       max_captures=512, max_members=4096, max_selected=64)


def require(condition, context, message):
    if not condition:
        raise ValueError(f"{context}: {message}")


def shape(value, required, context, optional=()):
    require(isinstance(value, dict), context, "expected object")
    require(set(required) <= set(value) <= set(required) | set(optional), context,
            f"unexpected/missing keys: {sorted(set(value) ^ set(required))}")
    return value


def integer(value, context, minimum=0, maximum=None):
    require(type(value) is int and value >= minimum and (maximum is None or value <= maximum),
            context, f"expected integer in [{minimum},{maximum}], not bool")
    return value


def text(value, context):
    require(isinstance(value, str) and bool(value) and not any(ord(c) < 32 or 127 <= ord(c) < 160 for c in value),
            context, "expected nonempty text without control characters")
    try:
        value.encode("utf-8", "strict")
    except UnicodeError as exc:
        raise ValueError(f"{context}: invalid Unicode") from exc
    return value


def parse_json(raw, context):
    def pairs(items):
        result = {}
        for key, value in items:
            require(key not in result, context, f"duplicate JSON key {key!r}")
            result[key] = value
        return result

    def finite(value):
        number = float(value)
        require(math.isfinite(number), context, "nonfinite JSON number")
        return number

    def constant(value):
        raise ValueError(f"{context}: nonfinite JSON constant {value}")

    try:
        return json.loads(raw, object_pairs_hook=pairs, parse_float=finite, parse_constant=constant)
    except (json.JSONDecodeError, UnicodeError, RecursionError) as exc:
        raise ValueError(f"{context}: invalid JSON: {exc}") from exc


def no_floats(value, context):
    if type(value) is float:
        raise ValueError(f"{context}: metadata must not contain floats")
    if isinstance(value, dict):
        for key, child in value.items():
            no_floats(child, context + "." + key)
    elif isinstance(value, list):
        for i, child in enumerate(value):
            no_floats(child, f"{context}[{i}]")


def safe_path(value, base, context):
    try:
        raw = text(os.fspath(value), context)
    except TypeError as exc:
        raise ValueError(f"{context}: expected filesystem path string") from exc
    windows = PureWindowsPath(raw)
    require(not any(part == ".." for part in windows.parts), context, "path traversal is forbidden")
    # Check Windows file-name rules even when running SOURCE tests on another OS.
    parts = windows.parts[1:] if windows.anchor else windows.parts
    for part in parts:
        require(not any(c in part for c in '<>:"|?*') and not part.endswith((" ", ".")), context, "unsafe path component")
        stem = part.split(".", 1)[0].rstrip(" ").upper()
        require(stem not in {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"}
                and stem not in {f"{p}{n}" for p in ("COM", "LPT") for n in (*range(1, 10), "¹", "²", "³")},
                context, "reserved device name")
    if os.name != "nt":
        require(not windows.drive and not raw.startswith("\\"), context, "Windows absolute path unavailable on this host")
    path = Path(raw)
    if not path.is_absolute():
        require(not windows.drive and not windows.root, context, "drive-relative/root-relative path is forbidden")
        path = Path(base) / path
    require(len(path.parts) > 1, context, "drive root is not a file/output target")
    path = path.absolute()
    for ancestor in [path, *path.parents]:
        try:
            info = ancestor.lstat()
        except (FileNotFoundError, NotADirectoryError):
            continue
        require(not stat.S_ISLNK(info.st_mode) and not (getattr(info, "st_file_attributes", 0) & 0x400),
                context, f"symlink/reparse point forbidden: {ancestor}")
    return path


def related(a, b):
    # normcase supplies Windows case-insensitive comparison without following links.
    a, b = Path(os.path.normcase(a)), Path(os.path.normcase(b))
    return a == b or a in b.parents or b in a.parents


def protect_output(out, inputs):
    require(not out.exists(), "out", f"output must not exist: {out}")
    require(out.parent.is_dir(), "out", "parent directory must already exist")
    for source in inputs:
        require(not related(out, source), "out", f"output overlaps protected input {source}")


def read_bytes(path, maximum, context):
    try:
        require(path.is_file(), context, f"regular input file missing: {path}")
        with path.open("rb") as stream:
            before = os.fstat(stream.fileno())
            require(stat.S_ISREG(before.st_mode) and before.st_size <= maximum, context, f"input byte budget {maximum} exceeded")
            raw = stream.read(maximum + 1)
            after = os.fstat(stream.fileno())
        require(len(raw) <= maximum and len(raw) == before.st_size and before.st_size == after.st_size
                and before.st_mtime_ns == after.st_mtime_ns, context, "input changed or exceeded budget while reading")
        return raw
    except OSError as exc:
        raise ValueError(f"{context}: cannot read {path}: {exc}") from exc


def pin(path, raw):
    return dict(path=str(path), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())


def descriptor(value, base, context):
    shape(value, ("path", "bytes", "sha256"), context)
    integer(value["bytes"], context + ".bytes")
    digest = value["sha256"]
    require(isinstance(digest, str) and len(digest) == 64 and all(c in "0123456789abcdefABCDEF" for c in digest),
            context, "sha256 must contain 64 hexadecimal digits")
    return safe_path(value["path"], base, context + ".path")


def verify_pin(value, path, raw, context):
    actual = pin(path, raw)
    require(actual["bytes"] == value["bytes"], context, "bytes mismatch")
    require(actual["sha256"] == value["sha256"].lower(), context, "sha256 mismatch")
    return actual


def locator(value, context):
    shape(value, ("file", "formId"), context)
    filename = text(value["file"], context + ".file")
    require(not any(c in filename for c in '\\/:') and filename.lower().endswith((".esm", ".esp", ".esl")), context, "invalid plugin filename")
    form_id = value["formId"]
    require(isinstance(form_id, str) and len(form_id) == 8 and all(c in "0123456789abcdefABCDEF" for c in form_id),
            context, "formId requires eight hexadecimal digits")
    require(int(form_id, 16) != 0, context, "null FormID is not a record identity")
    return filename.casefold(), form_id.upper()


def identity(value, context, signature=None, allow_deleted=False):
    shape(value, ("status", "file", "id", "fileFormId", "fileLoadOrder", "signature", "editorId", "deleted"), context)
    require(value["status"] == "resolved", context, "unresolved identity")
    key = locator(dict(file=value["file"], formId=value["id"]), context)
    locator(dict(file=value["file"], formId=value["fileFormId"]), context + ".fileFormId")
    integer(value["fileLoadOrder"], context + ".fileLoadOrder", maximum=255)
    require(isinstance(value["signature"], str) and len(value["signature"]) == 4, context, "invalid record signature")
    if signature:
        require(value["signature"] == signature, context, f"expected {signature}")
    require(type(value["deleted"]) is bool and (allow_deleted or not value["deleted"]), context, "deleted record is not selected-source eligible")
    require(isinstance(value["editorId"], str), context, "editorId must be a string")
    return key


def observed_identity(value, context):
    """Structural membership check, preserving unsupported/unresolved rows."""
    if value == {"status": "unresolved"}:
        return None
    return identity(value, context, allow_deleted=True)


def observed_field(value, path, context, string=False):
    shape(value, ("path", "present", "status"), context, ("value",))
    require(value["path"] == path and type(value["present"]) is bool
            and value["status"] in ("ok", "missing", "native-value-error"), context, "unknown metadata element shape/status")
    if value["status"] == "ok":
        require(value["present"] is True and "value" in value, context, "ok metadata element lacks value")
    if value["status"] == "missing":
        require(value["present"] is False and "value" not in value, context, "missing metadata element has a value/presence")
    if "value" in value:
        if string:
            require(isinstance(value["value"], str), context, "metadata string element must be string")
        else:
            integer(value["value"], context + ".value", maximum=0xffffffff)


def present_value(value, path, context):
    shape(value, ("path", "present", "status", "value"), context)
    require(value["path"] == path and value["present"] is True and value["status"] == "ok", context, "required element absent/failed/wrong path")
    return value["value"]


def complete_response(response, tool, context):
    # Accept the complete MCP JSON body as archived by intent tools, or the SDK
    # transport wrapper containing exactly that body. Never unwrap native result.
    if isinstance(response, dict) and "content" in response:
        shape(response, ("content",), context, ("isError", "_meta"))
        require(response.get("isError", False) is False, context, "MCP transport error")
        content = response["content"]
        require(isinstance(content, list) and len(content) == 1, context, "expected one complete MCP JSON text body")
        shape(content[0], ("type", "text"), context + ".content")
        require(content[0]["type"] == "text", context, "non-text MCP response")
        response = parse_json(content[0]["text"], context + ".content.text")
    shape(response, ("tool", "ok", "data"), context, ("summary", "status", "warnings", "dirty", "error", "_meta"))
    require(response["tool"] == tool and response["ok"] is True, context, "response tool mismatch or command failed")
    if tool != "xedit_status":
        require(response.get("status") == "completed", context, "command did not complete")
    require(response.get("error") is None, context, "response contains error")
    if "warnings" in response:
        require(isinstance(response["warnings"], list), context, "warnings must be an array")
    data = response["data"]
    require(isinstance(data, dict), context, "response.data must be object (not native result wrapper)")
    for key in ("truncated", "messagesTruncated", "timedOut", "statementBudgetExceeded", "terminatedEarly"):
        if key in data:
            require(data[key] is False, context, f"{key} must be false")
    for key in ("error", "errors"):
        if key in data:
            require(data[key] in (None, [], {}), context, f"{key} is not empty")
    if tool == "xedit_status" and "status" in response:
        require(response["status"] == "completed", context, "status response did not complete")
    return data


class CaptureReader:
    def __init__(self, base, budgets, out):
        self.base, self.budgets, self.out = base, budgets, out
        self.pins = []

    def read(self, desc, tool, command, context):
        require(len(self.pins) < self.budgets["max_captures"], context, "capture count budget exceeded")
        path = descriptor(desc, self.base, context)
        protect_output(self.out, [path])
        raw = read_bytes(path, self.budgets["max_capture_bytes"], context)
        self.pins.append(dict(role=context, **verify_pin(desc, path, raw, context)))
        capture = parse_json(raw, str(path))
        shape(capture, ("request", "response"), context)
        request = shape(capture["request"], ("tool", "command", "args"), context + ".request")
        require(request["tool"] == tool and request["command"] == command, context, "capture request tool/command mismatch")
        require(isinstance(request["args"], dict), context, "request.args must be object")
        return request["args"], complete_response(capture["response"], tool, context), capture


def metadata_packet(data, args, context, budgets):
    shape(args, ("id", "targets"), context + ".args", ("timeoutMs", "maxStatements", "acceptKnownBlockers"))
    text(args["id"], context + ".args.id")
    require(isinstance(args["targets"], list) and len(args["targets"]) == 1, context, "metadata requires exactly one CELL target")
    target = locator(args["targets"][0], context + ".target")
    shape(data, ("id", "compile", "lintBypassed", "lintWarnings", "ranInitialize", "ranFinalize", "processed",
                 "terminatedEarly", "terminationCode", "timedOut", "statementBudgetExceeded", "messages", "messagesTruncated", "dirtyFiles"),
          context + ".data")
    shape(data["compile"], ("ok",), context + ".compile")
    require(data["id"] == args["id"] and data["compile"]["ok"] is True, context, "script id/compile mismatch")
    for key in ("lintBypassed", "ranInitialize", "ranFinalize"):
        require(type(data[key]) is bool, context, f"{key} must be boolean")
    require(data["ranInitialize"] is True and data["ranFinalize"] is True, context, "script phases incomplete")
    require(isinstance(data["lintWarnings"], list) and isinstance(data["dirtyFiles"], list), context, "script warnings/dirtyFiles require arrays")
    for key in ("timeoutMs", "maxStatements"):
        if key in args:
            integer(args[key], context + ".args." + key, 1)
    if "acceptKnownBlockers" in args:
        require(type(args["acceptKnownBlockers"]) is bool, context, "acceptKnownBlockers must be boolean")
    require(type(data.get("processed")) is int and data["processed"] == 1, context, "script must process one CELL")
    for key in ("timedOut", "statementBudgetExceeded", "terminatedEarly", "messagesTruncated"):
        require(data.get(key) is False, context, f"missing/failed script {key}")
    require(data.get("terminationCode") is None, context, "script termination error")
    messages = data.get("messages")
    require(isinstance(messages, list) and all(isinstance(m, str) for m in messages), context, "script messages missing")
    matches = [m for m in messages if PREFIX in m]
    require(len(matches) == 1 and matches[0].startswith(PREFIX) and matches[0].count(PREFIX) == 1,
            context, "requires exactly one uniquely prefixed metadata packet")
    value = parse_json(matches[0][len(PREFIX):], context + ".packet")
    shape(value, ("schema", "exporter", "scope", "valueSemantics", "atomic", "readOnlyGuaranteed", "complete", "status",
                  "errors", "memberBudget", "childGroupPresent", "cell", "cellWinner", "cellFlags", "rows"), context)
    no_floats(value, context)
    for key, expected in (("schema", "starfield-ref-metadata-v1"), ("exporter", "bgs-scene/starfield-ref-metadata-v1"),
                          ("scope", "single-interior-cell-physical-members"),
                          ("valueSemantics", "identities-and-presence-only-no-floating-point-getters"), ("status", "ok")):
        require(value[key] == expected, context, f"unknown/failed {key}")
    require(value["atomic"] is False and value["readOnlyGuaranteed"] is False and value["complete"] is True
            and value["childGroupPresent"] is True and value["errors"] == [], context, "metadata incomplete/errored or false guarantee")
    integer(value["memberBudget"], context + ".memberBudget", 1)
    require(isinstance(value["rows"], list) and len(value["rows"]) <= min(value["memberBudget"], budgets["max_members"]),
            context, "member budget exceeded or rows missing")
    cell = identity(value["cell"], context + ".cell", "CELL")
    winner = identity(value["cellWinner"], context + ".cellWinner", "CELL")
    require(cell == target and cell == winner, context, "CELL target/winner chain mismatch")
    flags = present_value(value["cellFlags"], "DATA", context + ".cellFlags")
    integer(flags, context + ".cellFlags.value", maximum=0xffffffff)
    require(flags & 1, context, "requires interior CELL DATA bit 0")
    seen = set()
    for i, row in enumerate(value["rows"]):
        ctx = f"{context}.rows[{i}]"
        shape(row, ("status", "errors", "member", "winner", "memberCell", "winnerCell", "name", "base", "globalBase",
                    "model", "recordFlags", "hasXSCL", "hasXLMS", "xlms"), ctx)
        require(isinstance(row["errors"], list), ctx, "errors must be array")
        require(all(isinstance(error, str) for error in row["errors"]), ctx, "row errors must retain string codes")
        require(row["status"] in ("ok", "refused"), ctx, "unknown row status")
        for field in ("member", "winner", "memberCell", "winnerCell", "base", "globalBase", "xlms"):
            observed_identity(row[field], ctx + "." + field)
        member_key = observed_identity(row["member"], ctx + ".member")
        if member_key is not None:
            require(member_key not in seen, ctx, "duplicate physical member")
            seen.add(member_key)
        else:
            require(row["status"] == "refused" and bool(row["errors"]), ctx, "unresolved physical identity must retain its failure")
        for field, path in (("name", "NAME"), ("recordFlags", "Record Header\\Record Flags"), ("model", "Model\\MODL")):
            observed_field(row[field], path, ctx + "." + field, string=field == "model")
        require(type(row["hasXSCL"]) is bool and type(row["hasXLMS"]) is bool, ctx, "presence flags must be boolean")
        if row["hasXLMS"] is False:
            require(row["xlms"] == {"status": "unresolved"}, ctx, "XLMS identity contradicts absence")
    return value


def selected_row(row, metadata, context):
    require(row["status"] == "ok" and row["errors"] == [], context, "selected member has errors/unsupported status")
    member = identity(row["member"], context + ".member", "REFR")
    winner = identity(row["winner"], context + ".winner", "REFR")
    require(member[1] == winner[1], context, "member/winner FormID chain mismatch")
    require(identity(row["memberCell"], context + ".memberCell", "CELL") == identity(metadata["cell"], context + ".cell", "CELL"),
            context, "physical member CELL chain mismatch")
    require(identity(row["winnerCell"], context + ".winnerCell", "CELL") == identity(metadata["cellWinner"], context + ".cellWinner", "CELL"),
            context, "winner CELL chain mismatch")
    flags = present_value(row["recordFlags"], "Record Header\\Record Flags", context + ".recordFlags")
    integer(flags, context + ".recordFlags.value", maximum=0xffffffff)
    require(not flags & (0x20 | 0x800), context, "selected REFR is deleted/initially-disabled")
    require(row["hasXSCL"] is True, context, "selected REFR missing explicit XSCL; no default is inferred")
    require(row["hasXLMS"] is False, context, "selected REFR XLMS is unsupported")
    base = identity(row["base"], context + ".base", "STAT")
    global_base = identity(row["globalBase"], context + ".globalBase", "STAT")
    require(base[1] == global_base[1], context, "NAME/base/globalBase chain mismatch")
    name = present_value(row["name"], "NAME", context + ".name")
    integer(name, context + ".name.value", 1, 0xffffffff)
    # NAME is file-local UInt32; it must not be mistaken for a load-order ID.
    # LinksTo(NAME)==BaseRecord is witnessed by the exporter's empty row.errors.
    # No master-index table exists in this packet to independently remap NAME.
    raw_model = present_value(row["model"], "Model\\MODL", context + ".model")
    # The template reads MODL on globalBase (the current native base winner).
    # This does not establish an archive/VFS resource provider winner.
    return winner, global_base, raw_model


def raw_field(data, args, context):
    shape(args, ("file", "formId", "path", "includeValueDetails"), context + ".args")
    key = locator({k: args[k] for k in ("file", "formId")}, context + ".request.locator")
    require(args["includeValueDetails"] is True and args["path"] in FIELD_PATHS, context, "requires exact raw DATA/XSCL path with includeValueDetails=true")
    shape(data, ("object", "locator", "relations", "valueDetails"), context + ".data")
    loc = shape(data["locator"], ("file", "formId", "path"), context + ".locator")
    require(locator({k: loc[k] for k in ("file", "formId")}, context) == key and loc["path"] == args["path"],
            context, "response locator does not match exact request")
    obj = data["object"]
    shape(obj, ("kind", "elementType", "name", "path"), context + ".object", ("shortName",))
    require(obj["kind"] == "element" and obj["path"] == args["path"]
            and obj["elementType"] == ("etSubRecord" if args["path"] == "XSCL" else "etValue"), context, "response element/path/type mismatch")
    require(data["relations"] == {}, context, "unexpected raw scalar relations")
    value = decode_f32(data["valueDetails"], context + ":" + args["path"])
    return key, args["path"], value
