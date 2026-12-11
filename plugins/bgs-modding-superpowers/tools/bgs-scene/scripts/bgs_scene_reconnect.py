"""T6 reconnect state machine: keep one resident Godot worker across xEdit sessions.

The worker never talks to xEdit; a caller-side control plane owns that. This module
is that control plane's pure state machine: it consumes one *session observation*
(session identity + the current raw REFR leaves) and decides whether the resident
worker should take a refreshed batch, stay quiet, or refuse an incompatible session.
The CLI (`bgs_scene_worker.py reconnect`) owns the IO: it validates the batch,
submits `state.apply` to the running worker and persists this state.

Events: first session → attach; same session, new leaves → refresh; new PID/creation
→ reconnect; same leaves → noop; older observation → stale; different contract /
profile / loaded-plugin digest → reject (the worker's scene package was exported
under the previous load order, so the caller must restart rather than mix data).
Contract: docs/godot-reconnect.md.
"""
import hashlib
import json

SCHEMA_OBSERVATION = "bgs-scene-xedit-session/v1"
SCHEMA_STATE = "bgs-scene-reconnect-state/v1"
SCHEMA_BATCH = "bgs-scene-record-updates/v1"
SESSION_KEYS = {"pid", "created_time", "contract", "profile", "plugins_sha256", "dirty", "pending"}
BINDING_KEYS = ("pid", "created_time", "contract", "profile", "plugins_sha256")
COMPATIBLE_FIELDS = ("contract", "profile", "plugins_sha256")
APPLY_OPS = ("attach", "refresh", "reconnect")


class ReconnectError(ValueError):
    """Bounded diagnostic for an observation/state that cannot drive the machine."""

    def __init__(self, code, message):
        super().__init__(f"{code}: {message}")
        self.code = code


def require(condition, code, message):
    if not condition:
        raise ReconnectError(code, message)
    return True


def canonical(value):
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True, allow_nan=False).encode("utf-8")


def digest(value):
    return hashlib.sha256(canonical(value)).hexdigest()


def _form_id(value):
    text = str(value)
    if text[:2].lower() == "0x":
        text = text[2:]
    return text.upper().zfill(8)


def records_digest(records):
    """Digest the record leaves that drive the batch; order-insensitive by instance."""
    normalized = sorted(
        (
            {
                "instance_id": record["instance_id"],
                "record": {"file": record["record"]["file"],
                           "formId": _form_id(record["record"]["formId"])},
                "fields": [{"path": field["path"], "bits": str(field["bits"]).upper()} for field in record["fields"]],
            }
            for record in records
        ),
        key=lambda record: record["instance_id"],
    )
    return digest(normalized)


def empty_state():
    return {
        "schema": SCHEMA_STATE,
        "generation": 0,
        "binding": None,
        "last_records_sha256": None,
        "last_observed_at_ms": None,
        "last_decision": None,
        "last_applied": None,
    }


def validate_state(value):
    require(isinstance(value, dict) and value.get("schema") == SCHEMA_STATE, "state_schema",
            f"reconnect state schema must be {SCHEMA_STATE}")
    require(isinstance(value.get("generation"), int) and value["generation"] >= 0, "state_generation",
            "generation must be a non-negative integer")
    binding = value.get("binding")
    require(binding is None or (isinstance(binding, dict) and set(binding) == set(BINDING_KEYS)), "state_binding",
            "binding must be null or the five identity fields")
    for field in ("last_records_sha256",):
        require(value.get(field) is None or (isinstance(value[field], str) and len(value[field]) == 64), "state_digest",
                f"{field} must be null or a SHA-256")
    observed = value.get("last_observed_at_ms")
    require(observed is None or (isinstance(observed, int) and observed >= 0), "state_clock",
            "last_observed_at_ms must be null or a non-negative integer")
    return value


def validate_session(session):
    require(isinstance(session, dict) and set(session) == SESSION_KEYS, "session_shape",
            "session needs exactly pid/created_time/contract/profile/plugins_sha256/dirty/pending")
    require(isinstance(session["pid"], int) and not isinstance(session["pid"], bool) and session["pid"] >= 1, "session_pid",
            "pid must be a positive integer")
    for field in ("created_time", "contract", "profile"):
        require(isinstance(session[field], str) and 0 < len(session[field]) <= 260, "session_text",
                f"{field} must be a bounded non-empty string")
    plugins = session["plugins_sha256"]
    require(isinstance(plugins, str) and len(plugins) == 64 and all(c in "0123456789abcdef" for c in plugins),
            "session_plugins", "plugins_sha256 must be 64 lower-case hex digits")
    require(isinstance(session["dirty"], bool), "session_dirty", "dirty must be a boolean")
    require(isinstance(session["pending"], int) and not isinstance(session["pending"], bool) and session["pending"] >= 0,
            "session_pending", "pending must be a non-negative integer")
    return {field: session[field] for field in BINDING_KEYS} | {"dirty": session["dirty"], "pending": session["pending"]}


def compatible(binding, session):
    require(binding is not None, "internal", "compatibility needs a binding")
    return all(binding[field] == session[field] for field in COMPATIBLE_FIELDS)


def _emit(op, reason, apply, generation, binding, session, observed_at_ms):
    return {"op": op, "reason": reason, "apply": apply, "generation": generation,
            "binding": dict(binding) if binding is not None else None,
            "session": dict(session), "observed_at_ms": observed_at_ms}


def decide(state, session, records_sha256, observed_at_ms):
    """Pure transition. Returns a decision dict; never mutates `state`."""
    validate_state(state)
    require(isinstance(observed_at_ms, int) and not isinstance(observed_at_ms, bool) and observed_at_ms >= 0,
            "clock", "observed_at_ms must be a non-negative integer")
    require(isinstance(records_sha256, str) and len(records_sha256) == 64, "digest", "records digest required")
    binding = state["binding"]
    now = state["last_observed_at_ms"]
    if now is not None and observed_at_ms <= now:
        return _emit("stale", "observation_not_newer", False, state["generation"], binding, session, observed_at_ms)
    if binding is None:
        return _emit("attach", "first_session", True, state["generation"] + 1, session, session, observed_at_ms)
    same = binding["pid"] == session["pid"] and binding["created_time"] == session["created_time"]
    if not compatible(binding, session):
        return _emit("reject", "incompatible_session", False, state["generation"], binding, session, observed_at_ms)
    if same:
        if records_sha256 == state["last_records_sha256"]:
            return _emit("noop", "records_unchanged", False, state["generation"], binding, session, observed_at_ms)
        return _emit("refresh", "records_changed", True, state["generation"], binding, session, observed_at_ms)
    return _emit("reconnect", "session_changed", True, state["generation"] + 1, session, session, observed_at_ms)


def advance(state, decision, applied=None):
    """Persist one decision. `applied` is {sequence, state_revision, records_sha256} for apply ops."""
    validate_state(state)
    require(decision["op"] in ("attach", "refresh", "reconnect", "noop", "stale", "reject"), "decision",
            "unknown decision op")
    result = json.loads(json.dumps(state))
    result["last_decision"] = {"op": decision["op"], "reason": decision["reason"],
                               "at_ms": decision.get("observed_at_ms")}
    observed = decision.get("observed_at_ms")
    previous = result["last_observed_at_ms"]
    if isinstance(observed, int):
        result["last_observed_at_ms"] = observed if previous is None else max(previous, observed)
    if decision["op"] in APPLY_OPS:
        require(isinstance(applied, dict) and {"sequence", "state_revision", "records_sha256"} <= set(applied), "applied",
                "apply decisions need sequence/state_revision/records_sha256")
        result["generation"] = decision["generation"]
        result["binding"] = {field: decision["binding"][field] for field in BINDING_KEYS}
        result["last_records_sha256"] = applied["records_sha256"]
        result["last_applied"] = {"sequence": int(applied["sequence"]),
                                  "state_revision": int(applied["state_revision"]),
                                  "records_sha256": applied["records_sha256"],
                                  "op": decision["op"], "generation": decision["generation"]}
    return result
