"""Exercise the bridge's reply selection, with native calls replaced by in-memory spies."""
import ast
import json
import unittest
from pathlib import Path
from types import SimpleNamespace

BRIDGE = Path(__file__).resolve().parents[1] / "tools/mo2-control-plane/live-bridge/mo2_agent_control.py"
NAMES = {
    "ErrorCode", "PROTOCOL_VERSION", "PROFILE_CLOSE_ACK", "SCOPED_FILE_METHOD", "_DECODED_JSON_NULL",
    "build_transport_response", "build_invalid_request_response", "is_broker_handler_response",
    "dispatch_transport_request", "serve_named_pipe_client", "wants_profile_close_ack",
}
REQ = {"protocol_version": "1", "request_id": "fixture-request", "session_id": "fixture-session",
       "method": "profile.active", "payload": {"close_ack": "peer-close-v1"}}
PROFILE = {"name": "Fixture", "path": "C:/fixture/profiles/Example"}
LEGACY = ["write", "flush", "hooks", "disconnect", "close"]


def load_state_machine():
    # Do not import the module: it loads kernel32 at import time. Execute only
    # the original transport selection and envelope code, without native I/O.
    selected = []
    for node in ast.parse(BRIDGE.read_bytes()).body:
        if isinstance(node, (ast.ClassDef, ast.FunctionDef)) and node.name in NAMES:
            selected.append(node)
        if (isinstance(node, ast.Assign) and len(node.targets) == 1
                and isinstance(node.targets[0], ast.Name) and node.targets[0].id in NAMES):
            selected.append(node)
    ns = {"json": json}
    exec(compile(ast.Module(body=selected, type_ignores=[]), str(BRIDGE), "exec"), ns)
    return ns


def exercise(read_value=None, *, read_error=None, dispatch_error=None, business_error=False):
    ns = load_state_machine()
    events, replies = [], []
    dispatch = ns["dispatch_transport_request"]
    check = ns["wants_profile_close_ack"]

    def read(_):
        events.append("read")
        if read_error is not None:
            raise read_error
        if read_value is ...:
            return ns.get("_DECODED_JSON_NULL")
        return read_value

    def handle(_):
        events.append("handler")
        if business_error:
            return {"ok": False, "result": None, "error": {"code": "invalid_params", "message": "fixture declined"}}
        return PROFILE

    def route(req, handlers):
        events.append("dispatch")
        if dispatch_error is not None:
            raise dispatch_error
        return dispatch(req, handlers)

    def negotiate(req, reply):
        events.append("check_ack")
        return check(req, reply)

    def write(_, reply):
        events.append("write")
        replies.append(reply)

    def ack(_, req, reply):
        assert req == REQ
        events.append("ack")
        replies.append(reply)
        return "ack_branch"

    ns.update(read_named_pipe_message=read, write_named_pipe_message=write,
              dispatch_transport_request=route, wants_profile_close_ack=negotiate,
              write_profile_reply_and_wait_close_ack=ack,
              drain_post_response_hooks=lambda: events.append("hooks"),
              KERNEL32=SimpleNamespace(FlushFileBuffers=lambda _: events.append("flush"),
                                       DisconnectNamedPipe=lambda _: events.append("disconnect"),
                                       CloseHandle=lambda _: events.append("close")))
    error = None
    try:
        status = ns["serve_named_pipe_client"](1, {"profile.active": handle})
    except (AttributeError, UnicodeDecodeError) as exc:
        # Report legacy regressions as assertion failures, not runner errors.
        status, error = None, type(exc).__name__
    return events, replies, status, error


class LegacyReplyTest(unittest.TestCase):
    def invalid(self, run, prefix):
        events, replies, status, error = run
        self.assertEqual(error, None)
        self.assertEqual(events, prefix + LEGACY)
        self.assertIsNone(status)
        reply, = replies
        self.assertEqual({k: reply[k] for k in ("ok", "request_id", "session_id", "result")},
                         {"ok": False, "request_id": None, "session_id": None, "result": None})
        self.assertEqual(reply["error"]["code"], "invalid_request")

    def test_json_and_encoding_exceptions_take_legacy_error_path(self):
        for exception in (json.JSONDecodeError("fixture error", "", 0),
                          UnicodeDecodeError("utf-8", b"", 0, 0, "fixture error")):
            with self.subTest(kind=type(exception).__name__):
                self.invalid(exercise(read_error=exception), ["read"])

    def test_non_object_and_decoded_null_have_no_guessed_ids(self):
        for value in ([], "fixture scalar", 7, False, ...):
            with self.subTest(value=value):
                self.invalid(exercise(value), ["read"])

    def test_dispatch_decode_exception_never_negotiates(self):
        self.invalid(exercise(REQ, dispatch_error=json.JSONDecodeError("fixture error", "", 0)),
                     ["read", "dispatch"])

    def test_empty_connection_only_disconnects(self):
        self.assertEqual(exercise(), (["read", "disconnect", "close"], [], None, None))

    def test_business_refusal_preserves_original_ids_without_ack_check(self):
        events, replies, status, error = exercise(REQ, business_error=True)
        self.assertEqual((status, error), (None, None))
        self.assertEqual(events, ["read", "dispatch", "handler"] + LEGACY)
        reply, = replies
        self.assertEqual((reply["ok"], reply["request_id"], reply["session_id"], reply["result"]),
                         (False, REQ["request_id"], REQ["session_id"], None))
        self.assertEqual(reply["error"]["code"], "invalid_params")

    def test_valid_legacy_and_negotiated_reads_keep_their_paths(self):
        a = exercise({**REQ, "payload": {}})
        b = exercise(REQ)
        self.assertEqual(a[0], ["read", "dispatch", "handler", "check_ack"] + LEGACY)
        self.assertEqual(b[0], ["read", "dispatch", "handler", "check_ack", "ack", "disconnect", "close"])
        self.assertEqual(a[1], b[1])
        self.assertEqual(a[1][0]["result"], PROFILE)
        self.assertEqual(a[2:], (None, None))
        self.assertEqual(b[2:], ("ack_branch", None))


if __name__ == "__main__":
    unittest.main()
