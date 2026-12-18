"""Single-shot owned-file caller. Never launches, stops, waits for or replays a worker.

The supplied local owner/session/scene context is a trust declaration, not
authentication or an OS filesystem sandbox. A restarted worker needs a new
directory and session ID. Requests are published with their ORIGINAL bytes.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import stat
import sys

MAX_U = 9007199254740991
READY_SCHEMA = "bgs-scene-godot-ready/v1"
RESULT_SCHEMA = "bgs-scene-godot-control-result/v1"
CLOSED_SCHEMA = "bgs-scene-godot-closed/v1"


class SessionError(ValueError):
    """Bounded, value-free diagnostic; never includes request bodies or secrets."""


def windows_host():
    return os.name == "nt"


def is_reparse(path):
    info = path.lstat()
    return stat.S_ISLNK(info.st_mode) or bool(getattr(info, "st_file_attributes", 0) & 0x400)


def integer(value, low=0, high=MAX_U):
    if type(value) is int:
        return low <= value <= high
    return type(value) is float and math.isfinite(value) and low <= value <= high and value == int(value)


def digest(value):
    return isinstance(value, str) and len(value) == 64 and all(c in "0123456789abcdef" for c in value)


def identifier(value):
    try:
        return isinstance(value, str) and 0 < len(value.encode("utf-8")) <= 256 and not any(ord(c) < 32 or 127 <= ord(c) <= 159 for c in value)
    except UnicodeError:
        return False


def strict_json(raw):
    def pairs(items):
        result = {}
        for key, value in items:
            if key in result:
                raise SessionError("json_duplicate_key: repeated object member")
            result[key] = value
        return result

    def invalid(_):
        raise SessionError("json_number: nonfinite number")

    def walk(value, depth=0):
        if depth > 32:
            raise SessionError("json_depth: nesting exceeds 32")
        if isinstance(value, str):
            value.encode("utf-8", errors="strict")
        elif isinstance(value, float) and not math.isfinite(value):
            invalid(None)
        elif isinstance(value, dict):
            for key, child in value.items():
                walk(key, depth + 1)
                walk(child, depth + 1)
        elif isinstance(value, list):
            for child in value:
                walk(child, depth + 1)
    try:
        value = json.loads(raw.decode("utf-8", errors="strict"), object_pairs_hook=pairs, parse_constant=invalid)
        walk(value)
        return value
    except SessionError:
        raise
    except (UnicodeError, ValueError, RecursionError, OverflowError):
        raise SessionError("strict_json: invalid bounded UTF-8 JSON") from None


def ordinary_path(value):
    text = os.fspath(value)
    path = Path(text)
    # Check BEFORE resolving; resolve would erase traversal and reparse facts.
    if not path.is_absolute() or ".." in path.parts or "." in text.replace("\\", "/").split("/"):
        raise SessionError("path_profile: ordinary absolute path required")
    normalized = text.replace("\\", "/")
    if normalized.startswith("//") or any(ord(c) < 32 or 127 <= ord(c) <= 159 for c in text):
        raise SessionError("path_profile: UNC/device/control path refused")
    for component in path.parts[1:]:
        stem = component.split(".")[0].casefold()
        if component.endswith((".", " ")) or any(c in component for c in ':*?"<>|') or stem in ("con", "prn", "aux", "nul") or (len(stem) == 4 and stem[:3] in ("com", "lpt") and stem[3] in "123456789"):
            raise SessionError("path_profile: alias or special path refused")
    return path


def guarded(value, kind):
    path = ordinary_path(value)
    for part in (*reversed(path.parents), path):
        if is_reparse(part):
            raise SessionError("path_reparse: reparse/link component refused")
        if part != path and not part.is_dir():
            raise SessionError("path_type: parent is not a directory")
    if not (path.is_dir() if kind == "directory" else path.is_file()):
        raise SessionError("path_type: existing ordinary path required")
    return path


def overlaps(left, right):
    return left == right or left.is_relative_to(right) or right.is_relative_to(left)


class SessionClient:
    def __init__(self, work_root, session_dir, session_id, scene, protected_paths=(), *, ready_pin=None):
        self.raw_work_root = os.fspath(work_root)
        self.raw_session_dir = os.fspath(session_dir)
        self.work_root = Path(work_root)
        self.session_dir = Path(session_dir)
        self.session_id = session_id
        self.scene = scene
        self.protected = tuple(Path(p) for p in protected_paths)
        self._ready_pin = ready_pin
        self._cached_ready = None
        self.ready_hits = 0
        self.ready_reads = 0

    def _context(self):
        if not windows_host():
            raise SessionError("windows_profile: managed local session IO requires Windows")
        root = guarded(self.raw_work_root, "directory")
        folder = guarded(self.raw_session_dir, "directory")
        if root == Path(root.anchor) or folder == root or not folder.is_relative_to(root):
            raise SessionError("ownership: session must be beneath a non-root owned work directory")
        protected = [Path(__file__).resolve().parent.parent, *self.protected]
        for name in ("TEMP", "TMP", "TMPDIR"):
            if os.environ.get(name):
                protected.append(Path(os.environ[name]))
        local = os.environ.get("LOCALAPPDATA")
        if local:
            protected.append(Path(local) / "Temp")
        for name in ("OneDrive", "OneDriveConsumer", "OneDriveCommercial"):
            if os.environ.get(name):
                protected.append(Path(os.environ[name]))
        for target in protected:
            if overlaps(folder, ordinary_path(target)):
                raise SessionError("protected_path: session overlaps a protected tree")
        if not identifier(self.session_id) or not isinstance(self.scene, dict) or set(self.scene) != {"dataset_id", "revision", "entry_sha256"} or not identifier(self.scene["dataset_id"]) or not integer(self.scene["revision"], 1) or not digest(self.scene["entry_sha256"]):
            raise SessionError("context_identity: invalid session or scene context")
        for name in ("requests", "responses", "captures"):
            guarded(folder / name, "directory")

    def _read(self, path, cap):
        guarded(path, "file")
        with path.open("rb") as stream:
            size = os.fstat(stream.fileno()).st_size
            if not 0 < size <= cap:
                raise SessionError("file_budget: declared file length exceeds bounded read")
            raw = stream.read(size + 1)
            if len(raw) != size or os.fstat(stream.fileno()).st_size != size:
                raise SessionError("file_changed: file length changed during once-read")
        return raw

    def _identity(self, value, schema):
        if not isinstance(value, dict) or value.get("schema") != schema or value.get("session_id") != self.session_id or value.get("scene") != self.scene:
            raise SessionError("identity_schema: stale or malformed session record")
        return value

    @staticmethod
    def _ready_signature(path):
        st = path.stat()
        return (st.st_dev, st.st_ino, st.st_size, st.st_mtime_ns, st.st_ctime_ns)

    def _ready(self):
        path = self.session_dir / "ready.json"
        pin = self._ready_pin
        signature = None
        if pin is not None:
            guarded(path, "file")  # The warm path still checks the full path/reparse chain.
            signature = self._ready_signature(path)
            if self._cached_ready is not None and signature == self._cached_ready[0]:
                self.ready_hits += 1
                return self._cached_ready[1]
            self._cached_ready = None
        raw = self._read(path, 16777216)
        self.ready_reads += 1
        if pin is not None and (Path(pin["path"]) != path or len(raw) != pin["bytes"]
                                or hashlib.sha256(raw).hexdigest() != pin["sha256"]
                                or self._ready_signature(path) != signature):
            raise SessionError("ready_pin: worker-ready bytes differ from the admitted pin")
        ready = self._identity(strict_json(raw), READY_SCHEMA)
        if not integer(ready.get("worker_pid"), 1) or not integer(ready.get("state_revision")) or not integer(ready.get("next_sequence"), 1, 100001):
            raise SessionError("ready_schema: invalid process/revision/sequence")
        limits = ready.get("control_limits")
        if not isinstance(limits, dict) or not integer(limits.get("max_request_bytes"), 1, 1048576) or not integer(limits.get("max_response_bytes"), 4096, 16777216):
            raise SessionError("ready_limits: invalid bounded read limits")
        if signature is not None:
            self._cached_ready = (signature, ready)
        return ready

    def _closed(self, cap):
        path = self.session_dir / "closed.json"
        if not os.path.lexists(path):
            return None
        return self._identity(strict_json(self._read(path, cap)), CLOSED_SCHEMA)

    def status(self):
        self._context()
        ready = self._ready()
        closed = self._closed(int(ready["control_limits"]["max_response_bytes"]))
        return {"status": "closed" if closed else "ready", "ready": ready, "closed": closed,
                "scope": "single read; quit intent is not OS process-exit proof"}

    def _request(self, raw, sequence, ready):
        if not isinstance(raw, bytes) or not 0 < len(raw) <= ready["control_limits"]["max_request_bytes"]:
            raise SessionError("request_bytes: empty or over-budget request")
        value = strict_json(raw)
        if not isinstance(value, dict) or set(value) != {"schema", "session_id", "sequence", "request_id", "scene", "op", "payload"}:
            raise SessionError("request_schema: exact request keys required")
        self._identity(value, "bgs-scene-godot-control/v1")
        if not integer(value["sequence"], 1, 100000) or value["sequence"] != sequence or not identifier(value["request_id"]) or value["op"] not in ("state.get", "state.apply", "capture", "session.close") or not isinstance(value["payload"], dict):
            raise SessionError("request_schema: invalid sequence/ID/op/payload; cancel unsupported")
        payload = value["payload"]
        if value["op"] in ("state.get", "session.close") and payload:
            raise SessionError("request_payload: operation requires empty payload")
        if value["op"] in ("state.apply", "capture"):
            allowed = {"expected_state_revision", "compact"}
            if value["op"] == "state.apply":
                allowed |= {"camera", "placements", "records"}
            else:
                allowed |= {"fast", "poses"}
                if "poses" in payload:
                    maximum = (ready.get("setup") or {}).get("max_capture_poses", 0)
                    poses = payload["poses"]
                    if (not integer(maximum, 1, 8) or not isinstance(poses, list)
                            or not 1 <= len(poses) <= maximum or payload.get("fast") is not True
                            or payload.get("compact") is not True):
                        raise SessionError("request_payload: poses require worker support, 1..8 poses, fast and compact")
            if (set(payload) - allowed or not integer(payload.get("expected_state_revision"))
                    or type(payload.get("compact", False)) is not bool or type(payload.get("fast", False)) is not bool
                    or (value["op"] == "state.apply" and not ({"camera", "placements", "records"} & set(payload)))):
                raise SessionError("request_payload: invalid revision or payload keys")
        return value

    def result(self, sequence):
        self._context()
        ready = self._ready()
        if not integer(sequence, 1, 100000):
            raise SessionError("sequence: expected bounded positive integer")
        leaf = f"{int(sequence):08d}.json"
        request = self.session_dir / "requests" / leaf
        if not os.path.lexists(request):
            return {"status": "not_submitted", "sequence": int(sequence)}
        response_path = self.session_dir / "responses" / leaf
        response = None
        if os.path.lexists(response_path):
            response = self._identity(strict_json(self._read(response_path, int(ready["control_limits"]["max_response_bytes"]))), RESULT_SCHEMA)
            required = {"schema", "session_id", "scene", "sequence", "request_id", "request_sha256", "ok", "status", "error", "state_revision", "next_sequence", "result"}
            if set(response) != required or not integer(response["sequence"], 1, 100000) or response["sequence"] != sequence or type(response["ok"]) is not bool or response["status"] not in ("completed", "applied", "rejected") or not isinstance(response["error"], dict) or not isinstance(response["result"], dict) or not integer(response["state_revision"]) or not integer(response["next_sequence"], 2, 100001) or response["next_sequence"] != sequence + 1 or response["ok"] != (response["status"] != "rejected") or (response["status"] == "rejected") != bool(response["error"]):
                raise SessionError("response_binding: malformed response schema/sequence/outcome")
            if response["request_sha256"] is None:
                # This explicit worker IO-admission rejection cannot carry an
                # original-byte pin. Read it without opening/hashing an oversized
                # or unreadable request; never grant the exception to success.
                problem = response["error"]
                detail = problem.get("detail")
                if response["status"] != "rejected" or response["request_id"] is not None or response["result"] or problem.get("code") != "request_io_admission" or not isinstance(detail, dict) or not isinstance(detail.get("code"), str) or not detail["code"]:
                    raise SessionError("response_binding: null digest requires explicit internal IO-admission rejection")
                return {"status": "responded", "sequence": int(sequence), "request_sha256": None,
                        "request_binding": "io_admission_unavailable", "response": response}
            if not digest(response["request_sha256"]):
                raise SessionError("response_binding: non-IO response requires actual SHA-256")
        raw = self._read(request, int(ready["control_limits"]["max_request_bytes"]))
        parsed = self._request(raw, sequence, ready)
        sha = hashlib.sha256(raw).hexdigest()
        if response is None:
            return {"status": "pending", "sequence": int(sequence), "request_sha256": sha,
                    "closed": self._closed(int(ready["control_limits"]["max_response_bytes"]))}
        if response["request_id"] != parsed["request_id"] or response["request_sha256"] != sha:
            raise SessionError("response_binding: response does not match original bytes/schema/sequence")
        return {"status": "responded", "sequence": int(sequence), "request_sha256": sha, "response": response}

    def submit(self, raw, sequence=None):
        self._context()
        ready = self._ready()
        sequence = ready["next_sequence"] if sequence is None else sequence
        value = self._request(raw, sequence, ready)
        if not integer(sequence, 1, 100000):
            raise SessionError("sequence: expected bounded positive integer")
        leaf = f"{int(sequence):08d}.json"
        target = self.session_dir / "requests" / leaf
        pending = target.with_name("." + leaf + ".pending")
        if os.path.lexists(target):
            if self._read(target, int(ready["control_limits"]["max_request_bytes"])) != raw:
                raise SessionError("sequence_conflict: immutable request contains different bytes")
            return self.result(sequence)  # never publish or execute a retry
        if self._closed(int(ready["control_limits"]["max_response_bytes"])):
            raise SessionError("closed: cannot publish a new request to a terminated session")
        if sequence < ready["next_sequence"]:
            raise SessionError("sequence_conflict: old sequence has no immutable original request")
        if os.path.lexists(pending):
            raise SessionError("pending_conflict: existing pending leaf retained, no overwrite/delete")
        # Windows rename fails if destination exists. No os.replace, cleanup of
        # another writer's pending, mkdir, latest-file lookup, or replay loop.
        try:
            with pending.open("xb") as stream:
                stream.write(raw)
                stream.flush()
                os.fsync(stream.fileno())
            if self._read(pending, int(ready["control_limits"]["max_request_bytes"])) != raw:
                raise SessionError("publication: pending readback differs")
            if os.path.lexists(target):
                raise SessionError("sequence_conflict: final leaf appeared during publication")
            pending.rename(target)
        except OSError:
            raise SessionError("publication: owned new-leaf publication failed; inspect pending, do not replay") from None
        return {"status": "submitted", "sequence": int(sequence), "request_id": value["request_id"],
                "request_sha256": hashlib.sha256(raw).hexdigest()}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=("submit", "result", "status"))
    parser.add_argument("--work-root", required=True, type=Path)
    parser.add_argument("--session-dir", required=True, type=Path)
    parser.add_argument("--session-id", required=True)
    parser.add_argument("--dataset-id", required=True)
    parser.add_argument("--revision", required=True, type=int)
    parser.add_argument("--entry-sha256", required=True)
    parser.add_argument("--protected-path", action="append", default=[], type=Path)
    parser.add_argument("--sequence", type=int)
    parser.add_argument("--request", type=Path, help="original request file; never canonicalized")
    args = parser.parse_args(argv)
    client = SessionClient(args.work_root, args.session_dir, args.session_id,
                           {"dataset_id": args.dataset_id, "revision": args.revision, "entry_sha256": args.entry_sha256}, args.protected_path)
    try:
        if args.operation == "submit":
            if args.request is None:
                raise SessionError("usage: submit requires --request")
            client._context()  # platform/path gate precedes even request-file reading
            raw = client._read(args.request, 1048576)
            result = client.submit(raw, args.sequence)
        elif args.operation == "result":
            result = client.result(args.sequence)
        else:
            result = client.status()
        print(json.dumps(result, ensure_ascii=True, allow_nan=False))
        return 0
    except (SessionError, OSError):
        error = sys.exc_info()[1]
        message = str(error) if isinstance(error, SessionError) else "filesystem: owned IO failed"
        print(json.dumps({"ok": False, "error": message}), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
