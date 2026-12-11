"""Managed development entry, not a service or a replacement control protocol.

Ordinary owned local files only. Publication and stable reads do not claim atomic
no-follow access or authenticate another local writer. Never adopts old sessions.
"""
import argparse
from contextlib import ExitStack
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import struct
import sys

from godot_session import (digest, guarded, identifier, integer, ordinary_path,
                           overlaps, strict_json)

REQUEST_SCHEMA = "bgs-scene-managed-launch/v1"
MAX_JSON = 65536
MAX_NATIVE = 20 * 1024 * 1024
CHUNK = 1024 * 1024
MAX_U = 9007199254740991
DEFAULT_WITNESS_TIMEOUT_MS = 30000  # Pre-release handshake only; caller may override.
NATIVE_LAUNCH_FAILURE_FILES = ("home/environment-launch-failed.json", "home/child-launch-failed.json")
REQUEST_KEYS = {"schema", "session_id", "work_root", "instance_root", "product_root",
                "native", "runtime", "scene", "capture_config", "device",
                "package_limits", "control_limits", "execution"}
ADAPTER_KEYS = {"order", "index", "luid_high", "luid_low", "vendor_id", "device_id",
                "subsystem_id", "revision", "name", "flags"}
# Existing startup IO override names/domains, not a second package validator.
PACKAGE_LIMIT_KEYS = {"models", "instances", "draws", "object_surfaces", "source_file_bytes",
                      "unique_input_bytes", "object_input_bytes", "geometry_bytes", "object_geometry_bytes",
                      "textures", "decoded_texture_bytes", "decode_scratch_bytes", "manifest_bytes",
                      "output_bytes", "working_set_estimate_bytes", "working_set_headroom_bytes"}
CONTROL_LIMIT_BOUNDS = {"poll_ms": (1, 1000), "max_requests": (1, 100000),
                        "max_request_bytes": (1, 1048576), "max_response_bytes": (4096, 16777216),
                        "max_captures": (1, 100000), "max_session_output_bytes": (1048576, MAX_U)}


def windows_host():
    return os.name == "nt"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def keys(value, expected, label):
    require(type(value) is dict and set(value) == set(expected), label + ": exact fields required")


def uint(value, low=0, high=MAX_U):
    return type(value) is int and low <= value <= high


def decode_json(raw):
    return strict_json(raw)


def encoded(value):
    return json.dumps(value, ensure_ascii=False, allow_nan=False, separators=(",", ":"),
                      sort_keys=True).encode("utf-8")


def pin_bytes(raw):
    return {"bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}


def descriptor(value, cap):
    keys(value, {"path", "bytes", "sha256"}, "descriptor")
    require(type(value["path"]) is str, "descriptor: path must be a string")
    ordinary_path(value["path"])
    require(uint(value["bytes"], 1, cap) and digest(value["sha256"]), "descriptor: invalid byte pin")


def read_bounded(path, cap):
    path = guarded(path, "file")
    with path.open("rb") as stream:
        length = os.fstat(stream.fileno()).st_size
        require(0 < length <= cap, "file: bounded nonempty read required")
        raw = stream.read(length + 1)
        require(len(raw) == length and os.fstat(stream.fileno()).st_size == length,
                "file: changed during read")
        return raw


def read_descriptor(value, cap):
    descriptor(value, cap)
    raw = read_bounded(value["path"], cap)
    require(pin_bytes(raw) == {k: value[k] for k in ("bytes", "sha256")}, "descriptor: raw byte mismatch")
    return raw


def stable_json(path, cap=16 * 1024 * 1024):
    """Two equal bounded reads; an ordinary local observation, not a transaction."""
    first = read_bounded(path, cap)
    require(read_bounded(path, cap) == first, "status: changed during stable read")
    return decode_json(first)


def publish_json(path, value, *, exclusive):
    path = ordinary_path(path)
    guarded(path.parent, "directory")
    if os.path.lexists(path):
        guarded(path, "file")
    raw = encoded(value)
    with path.open("xb" if exclusive else "wb") as stream:
        stream.write(raw)
        stream.flush()
        os.fsync(stream.fileno())
    require(read_bounded(path, len(raw)) == raw, "publication: readback mismatch")
    return dict(path=str(path), **pin_bytes(raw))


def load_registry():
    value = decode_json(read_bounded(Path(__file__).with_name("godot_runtime_profiles.json"), MAX_JSON))
    keys(value, {"schema", "profiles"}, "runtime registry")
    require(value["schema"] == "bgs-scene-godot-runtime-profiles/v1" and
            type(value["profiles"]) is dict and value["profiles"], "runtime registry: invalid schema")
    return value


def validate_request(request, registry):
    """Shape qualification only. Does not allocate, open a process or accept a GPU."""
    require(type(request) is dict and REQUEST_KEYS <= request.keys() and
            request.keys() <= REQUEST_KEYS | {"admission"}, "launch: exact required/optional fields required")
    require(request["schema"] == REQUEST_SCHEMA and identifier(request["session_id"]), "launch: schema/session")
    for field in ("work_root", "instance_root", "product_root"):
        require(type(request[field]) is str, "launch: string path required")
        ordinary_path(request[field])
    descriptor(request["native"], MAX_NATIVE)
    descriptor(request["scene"], 64 * 1024 * 1024)
    descriptor(request["capture_config"], MAX_JSON)
    runtime = request["runtime"]
    keys(runtime, {"profile", "executable"}, "runtime")
    require(type(runtime["profile"]) is str and runtime["profile"] in registry["profiles"],
            "runtime: separately qualified profile required")
    profile = registry["profiles"][runtime["profile"]]
    descriptor(runtime["executable"], profile["executable"]["bytes"])
    require({k: runtime["executable"][k] for k in ("bytes", "sha256")} == profile["executable"],
            "runtime: not the qualified GUI executable pin")
    keys(request["device"], {"kind", "adapter"}, "device")
    kind = request["device"]["kind"]
    require(type(kind) is str and kind in ("hardware", "software-regression"), "device: explicit kind required")
    adapter = request["device"]["adapter"]
    keys(adapter, ADAPTER_KEYS, "adapter")
    require(type(adapter["order"]) is str and adapter["order"] in ("high_performance", "enum_adapters1") and
            uint(adapter["index"], 0, 0xffffffff) and identifier(adapter["name"]), "adapter: order/index/name")
    require(type(adapter["luid_high"]) is int and -(2**31) <= adapter["luid_high"] < 2**31,
            "adapter: signed LUID high required")
    for field in ("luid_low", "vendor_id", "device_id", "subsystem_id", "revision", "flags"):
        require(uint(adapter[field], 0, 0xffffffff), "adapter: DWORD required")
    # DXGI_ADAPTER_FLAG_REMOTE=1, SOFTWARE=2. No remote/unknown flags or fallback.
    require(adapter["flags"] == (0 if kind == "hardware" else 2), "adapter: kind/flags mismatch")
    for field in ("package_limits", "control_limits"):
        require(type(request[field]) is dict and all(type(k) is str and uint(v, 1) for k, v in request[field].items()),
                field + ": positive integer overrides required; worker validates named domains")
    require(set(request["package_limits"]) <= PACKAGE_LIMIT_KEYS, "package_limits: unknown startup field")
    require(set(request["control_limits"]) <= set(CONTROL_LIMIT_BOUNDS), "control_limits: unknown startup field")
    for key, value in request["control_limits"].items():
        require(uint(value, *CONTROL_LIMIT_BOUNDS[key]), "control_limits: override outside original startup domain")
    execution = request["execution"]
    keys(execution, {"budget_ms", "terminate_owned_on_expiry"}, "execution")
    budget, terminate = execution["budget_ms"], execution["terminate_owned_on_expiry"]
    require(type(terminate) is bool and ((budget is None and not terminate) or
            (uint(budget, 1) and terminate)), "execution: null/false or positive integer/true required")
    resolve_admission(request)
    return request


def resolve_admission(request):
    if "admission" not in request:
        return {"witness_timeout_ms": DEFAULT_WITNESS_TIMEOUT_MS, "origin": "default"}
    admission = request["admission"]
    keys(admission, {"witness_timeout_ms"}, "admission")
    require(uint(admission["witness_timeout_ms"], 1), "admission: positive integer witness_timeout_ms required")
    return {"witness_timeout_ms": admission["witness_timeout_ms"],
            "origin": "launch_request.admission.witness_timeout_ms"}


def qualified_dispatch_timeout(dispatch, policy):
    """Join B's actual returned effective_ms/origin to C's caller policy."""
    value = dispatch.get("admission_timeout")
    keys(value, {"effective_ms", "origin"}, "dispatch admission_timeout")
    require(uint(value["effective_ms"], 1) and value["effective_ms"] == policy["witness_timeout_ms"] and
            type(value["origin"]) is str and value["origin"] == policy["origin"],
            "dispatch admission_timeout: effective value/origin differs from launch policy")
    return value


def capture_subset(value, kind):
    require(type(value) is dict and value.get("schema") == "bgs-scene-capture-settings/v1",
            "capture: explicit settings schema required")
    device, aa = value.get("device"), value.get("antialiasing")
    require(type(device) is dict and device.get("kind") == kind, "capture: explicit matching device.kind required")
    require(type(aa) is dict and integer(aa.get("msaa_samples")) and aa["msaa_samples"] in (0, 1, 2, 4, 8),
            "capture: explicit integral supported msaa_samples required")
    # JSON numbers reserialized by Godot may be integral floats. This declared
    # semantic subset is not compared using canonical JSON bytes.
    return int(aa["msaa_samples"])


def validate_paths(request):
    work = guarded(request["work_root"], "directory")
    product = guarded(request["product_root"], "directory")
    instance = ordinary_path(request["instance_root"])
    require(len(work.parts) >= 3 and instance != work and instance.is_relative_to(work),
            "ownership: strict descendant of non-shallow work root required")
    guarded(instance.parent, "directory")
    require(not os.path.lexists(instance), "ownership: existing instance refused, never adopted")
    forbidden = {"stock game", "steamapps", "data", "savegame", "saves", "my games", "my drive",
                 "dropbox", "onedrive", "google drive", "iclouddrive", "windows", "appdata", "programdata",
                 "program files", "program files (x86)", "temp", ".git"}
    names = {part.casefold() for part in instance.parts}
    require(not forbidden.intersection(names) and not any(name.startswith("onedrive - ") for name in names)
            and "~" not in str(instance), "ownership: protected path or short-name alias")
    for ancestor in (work, *work.parents):
        for marker in ("Starfield.exe", "SkyrimSE.exe", "Fallout4.exe", "CreationKit.exe", "FalloutNV.exe",
                       "Fallout3.exe", "Oblivion.exe", "falloutw.exe"):
            require(not os.path.lexists(ancestor / marker), "ownership: game installation is not an owned work root")
    protected = [product, Path(__file__).resolve().parent.parent]
    protected.extend(Path(request[k]["path"]).parent for k in ("native", "scene", "capture_config"))
    protected.append(Path(request["runtime"]["executable"]["path"]).parent)
    for name in ("TEMP", "TMP", "TMPDIR", "OneDrive", "OneDriveConsumer", "OneDriveCommercial"):
        if os.environ.get(name):
            protected.append(ordinary_path(os.environ[name]))
    if os.environ.get("LOCALAPPDATA"):
        protected.append(ordinary_path(os.environ["LOCALAPPDATA"]) / "Temp")
    for target in protected:
        require(not overlaps(instance, target), "ownership: output overlaps an input/protected tree")
    return instance


class LockedExecutable:
    """Windows read HANDLE denies write/delete sharing for the complete lifetime."""
    def __init__(self, value, *, cap, gui=False, pe=True):
        self.value, self.cap, self.gui, self.pe = value, cap, gui, pe
        self.stream = None

    def __enter__(self):
        require(os.name == "nt", "executable locking requires Windows")
        descriptor(self.value, self.cap)
        path = guarded(self.value["path"], "file")
        import msvcrt
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        create = kernel.CreateFileW
        create.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                           wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
        create.restype = wintypes.HANDLE
        handle = create(str(path), 0x80000000, 1, None, 3, 0x80, None)
        require(handle not in (None, ctypes.c_void_p(-1).value), "executable: exclusive read-sharing lock failed")
        try:
            fd = msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY)
        except BaseException:
            kernel.CloseHandle.argtypes = [wintypes.HANDLE]
            kernel.CloseHandle(handle)
            raise
        self.stream = os.fdopen(fd, "rb")
        try:
            verify_stream(self.stream, self.value)
            if self.pe:
                verify_pe(self.stream, gui=self.gui)
        except BaseException:
            self.stream.close()
            raise
        return self.stream

    def __exit__(self, *_):
        self.stream.close()


def verify_stream(stream, value):
    require(os.fstat(stream.fileno()).st_size == value["bytes"], "executable: length mismatch")
    stream.seek(0)
    sha, count = hashlib.sha256(), 0
    while True:
        block = stream.read(min(CHUNK, value["bytes"] + 1 - count))
        if not block:
            break
        sha.update(block)
        count += len(block)
        require(count <= value["bytes"], "executable: grew during hash")
    require(count == value["bytes"] and sha.hexdigest() == value["sha256"] and
            os.fstat(stream.fileno()).st_size == count, "executable: byte pin mismatch")
    stream.seek(0)


def verify_pe(stream, *, gui):
    stream.seek(0)
    dos = stream.read(64)
    require(len(dos) == 64 and dos[:2] == b"MZ", "PE: DOS header missing")
    offset = struct.unpack_from("<I", dos, 60)[0]
    require(64 <= offset <= 1024 * 1024, "PE: bounded header offset required")
    stream.seek(offset)
    pe = stream.read(94)
    require(len(pe) == 94 and pe[:4] == b"PE\0\0" and struct.unpack_from("<H", pe, 4)[0] == 0x8664 and
            struct.unpack_from("<H", pe, 24)[0] == 0x20b and not (struct.unpack_from("<H", pe, 22)[0] & 0x2000),
            "PE: AMD64 PE32+ executable required")
    if gui:
        require(struct.unpack_from("<H", pe, 92)[0] == 2, "PE: qualified GUI subsystem required")
    stream.seek(0)


def copy_native(stream, value, target):
    """Bounded streaming, exclusive small copy, then independent disk readback."""
    require(uint(value["bytes"], 1, MAX_NATIVE), "native: small executable limit")
    verify_stream(stream, value)
    with Path(target).open("xb") as output:
        remaining = value["bytes"]
        while remaining:
            block = stream.read(min(CHUNK, remaining))
            require(block, "native: short copy")
            output.write(block)
            remaining -= len(block)
        output.flush()
        os.fsync(output.fileno())
    with Path(target).open("rb") as readback:
        verify_stream(readback, value)


def native_argv(request, native_path, project, startup, msaa):
    instance = Path(request["instance_root"])
    runtime, adapter = request["runtime"], request["device"]["adapter"]
    values = [("mode", "run"), ("owned-root", instance), ("out", instance / "logs" / "native-result.json"),
              ("home", instance / "home"), ("godot", runtime["executable"]["path"]),
              ("godot-bytes", runtime["executable"]["bytes"]), ("godot-sha256", runtime["executable"]["sha256"]),
              ("godot-profile", runtime["profile"]), ("project", project), ("session", startup["path"]),
              ("session-bytes", startup["bytes"]), ("session-sha256", startup["sha256"]),
              ("device-kind", request["device"]["kind"]), ("expected-device-name", adapter["name"]),
              ("required-msaa", msaa), ("adapter-order", adapter["order"]), ("adapter-index", adapter["index"])]
    values.extend((flag, adapter[field]) for flag, field in (
        ("luid-high", "luid_high"), ("luid-low", "luid_low"), ("vendor-id", "vendor_id"),
        ("device-id", "device_id"), ("subsystem-id", "subsystem_id"), ("revision", "revision")))
    return [str(native_path), *(part for key, value in values for part in ("--" + key, str(value)))]


def qualify_stage(staged, instance):
    """Check D's actual result variant before consuming any staged file path."""
    require(type(staged) is dict, "source_stage_contract: expected staging result object")
    if staged.get("allocated") is False:
        missing = staged.get("integration_pending")
        require(type(missing) is list and missing and all(type(name) is str and name for name in missing),
                "source_stage_contract: unallocated result lacks named integration_pending")
        raise ValueError("source_integration_pending: missing planned source: " + ", ".join(missing))
    require(staged.get("allocated") is True, "source_stage_contract: allocated must be explicit true")
    # D success has these concrete paths and the complete source pin rows. Check
    # required fields/types first, so a malformed result cannot become KeyError,
    # Path(None), or a late partial native/logs instance authored by C.
    for name, expected in (("manifest", instance / "manifest.json"),
                           ("project", instance / "godot"),
                           ("python_root", instance / "scripts"), ("instance_root", instance)):
        require(type(staged.get(name)) is str and Path(staged[name]) == expected,
                "source_stage_contract: missing/invalid " + name)
    rows, pins = staged.get("source_pins"), staged.get("pins")
    require(type(rows) is list and rows and type(pins) is dict and pins,
            "source_stage_contract: required source_pins/pins missing")
    seen = set()
    for row in rows:
        keys(row, {"source", "path", "bytes", "sha256"}, "source_stage_contract: pin")
        require(type(row["source"]) is str and type(row["path"]) is str and
                row["source"] == row["path"] and row["source"] not in seen,
                "source_stage_contract: invalid/duplicate source path")
        relative = Path(row["path"])
        require(not relative.is_absolute() and ".." not in relative.parts,
                "source_stage_contract: escaped source path")
        descriptor({"path": str(instance / relative), "bytes": row["bytes"], "sha256": row["sha256"]}, 256 * 1024)
        require(pins.get(row["source"]) == {key: row[key] for key in ("bytes", "sha256")},
                "source_stage_contract: row/map pin mismatch")
        seen.add(row["source"])
    require(set(pins) == seen, "source_stage_contract: incomplete source pin rows")


def start(request_path):
    require(windows_host(), "managed launch requires Windows")
    # All imports/shape/input qualification precede staging/allocation.
    from godot_sources import stage_product
    from godot_win32 import dispatch_manager
    raw = read_bounded(request_path, MAX_JSON)
    request = validate_request(decode_json(raw), load_registry())
    admission_policy = resolve_admission(request)
    instance = validate_paths(request)
    capture = decode_json(read_descriptor(request["capture_config"], MAX_JSON))
    msaa = capture_subset(capture, request["device"]["kind"])
    scene_raw = read_descriptor(request["scene"], 64 * 1024 * 1024)
    scene = decode_json(scene_raw)
    # Only output-protection paths are examined here, not package/render semantics.
    require(type(scene) is dict, "scene: object required")
    package_paths = []
    if type(scene.get("provider")) is dict and type(scene["provider"].get("root")) is str:
        package_paths.append(scene["provider"]["root"])
    require(type(scene.get("sources", [])) is list, "scene: source path protection requires an array")
    for source in scene.get("sources", []):
        if type(source) is dict and type(source.get("physical_path")) is str:
            package_paths.append(source["physical_path"])
    for path in package_paths:
        require(not overlaps(instance, ordinary_path(path)), "ownership: output overlaps package source/provider")
    startup_value = {"schema": "bgs-scene-godot-session/v1", "session_id": request["session_id"],
                     "scene": request["scene"], "capture_config": request["capture_config"],
                     "expected_device_name": request["device"]["adapter"]["name"],
                     "work_root": str(instance), "output": str(instance / "worker"),
                     "package_limits": request["package_limits"], "control_limits": request["control_limits"]}
    require(len(encoded(startup_value)) <= MAX_JSON, "startup: original worker byte limit")
    with ExitStack() as locks:
        locks.enter_context(LockedExecutable(request["runtime"]["executable"], cap=request["runtime"]["executable"]["bytes"], gui=True))
        native = locks.enter_context(LockedExecutable(request["native"], cap=MAX_NATIVE))
        # D reads/qualifies the complete graph BEFORE exclusively claiming instance.
        staged = stage_product(request["product_root"], instance)
        qualify_stage(staged, instance)
        guarded(instance, "directory")
        for row in staged["source_pins"]:
            locks.enter_context(LockedExecutable({k: row[k] for k in ("bytes", "sha256")} |
                {"path": str(instance / row["path"])}, cap=256 * 1024, pe=False))
        # Native run owns the exclusive NEW_HOME allocation and its flags=0
        # KnownFolder probe. Do not pre-create it (A's --home contract).
        for name in ("native", "logs"):
            (instance / name).mkdir()
        request_copy = instance / "request.json"
        with request_copy.open("xb") as stream:
            stream.write(raw)
        request_pin = dict(path=str(request_copy), **pin_bytes(raw))
        copied_native = instance / "native" / "worker.exe"
        copy_native(native, request["native"], copied_native)
        locks.enter_context(LockedExecutable(dict(request["native"], path=str(copied_native)), cap=MAX_NATIVE))
        startup_pin = publish_json(instance / "startup.json", startup_value, exclusive=True)
        manifest_pin = dict(path=staged["manifest"], **pin_bytes(read_bounded(staged["manifest"], 1024 * 1024)))
        owner = {"schema": "bgs-scene-managed-owner/v1", "session_id": request["session_id"],
                 "instance_root": str(instance), "request_pin": request_pin, "startup_pin": startup_pin,
                  "native_pin": dict(request["native"], path=str(copied_native)),
                  "staged": staged, "manifest_pin": manifest_pin,
                  "msaa_samples": msaa, "execution_origin": "launch_request.execution", "admission": admission_policy}
        owner_pin = publish_json(instance / "owner.json", owner, exclusive=True)
        python_root = guarded(staged["python_root"], "directory")
        context = {"schema": "bgs-scene-managed-dispatch-context/v1", "session_id": request["session_id"],
                   "instance_root": str(instance), "request_pin": request_pin, "owner_pin": owner_pin}
        manager_argv = [sys.executable, "-B", str(python_root / "godot_host.py"),
                        "--instance", str(instance), "--session-id", request["session_id"]]
        witness_argv = [sys.executable, "-B", str(python_root / "godot_witness.py")]
        dispatch = dispatch_manager(manager_argv, witness_argv, cwd=str(instance), log_root=str(instance / "logs"),
                                    admission_path=str(instance / "admission.json"), context=context,
                                    admission_timeout_ms=admission_policy["witness_timeout_ms"],
                                    admission_timeout_origin=admission_policy["origin"])
        actual_timeout = qualified_dispatch_timeout(dispatch, admission_policy)
        receipt = {"schema": "bgs-scene-managed-dispatched/v1", "status": "DISPATCHED",
                   "session_id": request["session_id"], "instance_root": str(instance),
                    "worker_output": str(instance / "worker"), "dispatch": dispatch,
                    "admission": admission_policy,
                    "admission_timeout": actual_timeout, "witness_admission": dispatch["witness_admission"],
                    "witness_admission_scope": "B verified pre-release handshake only; not worker readiness or OS exit proof",
                   "scope": "created identities and dispatch only; not worker readiness"}
        publish_json(instance / "dispatch.json", receipt, exclusive=True)
        return receipt


def observe_process(identity):
    """Fresh query-only observation. NEVER a retained-handle claim or adoption."""
    if os.name != "nt":
        return {"state": "unavailable", "scope": "Windows query-only observation"}
    if type(identity) is not dict or not uint(identity.get("pid"), 1, 0xffffffff):
        return {"state": "unknown", "reason": "no valid created identity"}
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.GetProcessTimes.argtypes = [wintypes.HANDLE, *([ctypes.POINTER(wintypes.FILETIME)] * 4)]
    kernel.GetProcessTimes.restype = wintypes.BOOL
    kernel.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    kernel.WaitForSingleObject.restype = wintypes.DWORD
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    handle = kernel.OpenProcess(0x100000 | 0x1000, False, identity["pid"])
    if not handle:
        return {"state": "unknown", "reason": "query open failed", "winerror": ctypes.get_last_error()}
    try:
        times = [wintypes.FILETIME() for _ in range(4)]
        require(kernel.GetProcessTimes(handle, *(ctypes.byref(t) for t in times)), "OS identity query failed")
        creation = (times[0].dwHighDateTime << 32) | times[0].dwLowDateTime
        expected = identity.get("creation_time")
        if str(creation) != str(expected):
            return {"state": "identity_mismatch", "pid": identity["pid"], "observed_creation_time": creation}
        waited = kernel.WaitForSingleObject(handle, 0)
        return {"state": "running" if waited == 258 else "exited" if waited == 0 else "unknown",
                "pid": identity["pid"], "creation_time": creation,
                "scope": "fresh query HANDLE, not SAME-held or Job continuity"}
    finally:
        kernel.CloseHandle(handle)


def witness_output_path(admission, instance):
    """Consume B's returned path, not a second hard-coded witness filename."""
    require(type(admission) is dict and type(admission.get("witness_output")) is str,
            "witness_output: missing dispatch output path")
    path = ordinary_path(admission["witness_output"])
    require(path.parent == instance / "logs", "witness_output: expected leaf within owned logs")
    return path


def status(instance, session_id):
    instance = guarded(instance, "directory")
    require(identifier(session_id), "status: valid session ID required")
    request = stable_json(instance / "request.json", MAX_JSON)
    validate_request(request, load_registry())
    require(request["session_id"] == session_id and Path(request["instance_root"]) == instance,
            "status: stale session or instance")
    files = {}

    def observe_file(path):
        leaf = path.relative_to(instance).as_posix()
        if not os.path.lexists(path):
            files[leaf] = {"state": "absent"}
            return
        try:
            files[leaf] = {"state": "observed", "value": stable_json(path)}
        except (ValueError, OSError):
            files[leaf] = {"state": "unavailable_or_changing"}

    for leaf in ("owner.json", "admission.json", "dispatch.json", "manager-status.json", "final.json",
                 "logs/witness-admission.json", "logs/witness-context.json",
                 "logs/native-result.json", "home/environment-probe.json",
                 "home/admission.json", "home/child-created.json", "home/child-exited.json",
                 *NATIVE_LAUNCH_FAILURE_FILES,
                 "worker/ready.json", "worker/closed.json"):
        observe_file(instance / leaf)
    admission = files.get("admission.json", {}).get("value", {})
    try:
        witness_path = witness_output_path(admission, instance)
    except ValueError:
        # The raw admission observation remains available; no invented witness
        # filename or reads outside the owned log directory on missing/bad data.
        witness_path = None
    if witness_path is not None:
        observe_file(witness_path)
    manager = admission.get("manager", {}) if type(admission) is dict else {}
    return {"schema": "bgs-scene-managed-status/v1", "session_id": session_id,
            "instance_root": str(instance), "files": files, "manager_os_observation": observe_process(manager),
            "witness_admission": admission.get("witness_admission") if type(admission) is dict else None,
            "witness_context": admission.get("witness_context") if type(admission) is dict else None,
            "admission_timeout": admission.get("admission_timeout") if type(admission) is dict else None,
            "witness_admission_scope": "file/dispatch observations only; ACK is not worker readiness, liveness or OS exit proof",
            "scope": "single file/OS observations; ready is not liveness, closed is not OS exit proof; no adoption"}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    launch = commands.add_parser("start")
    launch.add_argument("--request", required=True)
    query = commands.add_parser("status")
    query.add_argument("--instance", required=True)
    query.add_argument("--session-id", required=True)
    args = parser.parse_args(argv)
    try:
        result = start(args.request) if args.command == "start" else status(args.instance, args.session_id)
        print(encoded(result).decode("utf-8"))
        return 0
    except (OSError, ValueError, ImportError) as error:
        print(encoded({"status": "ERROR", "error": type(error).__name__, "message": str(error)}).decode("utf-8"))
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
