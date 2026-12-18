"""Filesystem caller tests; all writes belong to --scratch-root and are cleaned."""
import argparse
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
SPEC = importlib.util.spec_from_file_location("session_client", HERE.parent.parent / "scripts" / "godot_session.py")
SCRATCH = None


class ClientTests(unittest.TestCase):
    def setUp(self):
        if SCRATCH is None or not SCRATCH.is_absolute() or not SCRATCH.is_dir() or SCRATCH == Path(SCRATCH.anchor):
            raise RuntimeError("Use --scratch-root; default/system temporary destinations are forbidden")
        self.module = importlib.util.module_from_spec(SPEC)
        SPEC.loader.exec_module(self.module)
        self.temp = TemporaryDirectory(dir=SCRATCH, prefix="client-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.session = self.root / "session"
        self.session.mkdir()
        for folder in ("requests", "responses", "captures"):
            (self.session / folder).mkdir()
        self.identity = {"dataset_id": "fixture", "revision": 7, "entry_sha256": "a" * 64}
        self.ready = {"schema": "bgs-scene-godot-ready/v1", "session_id": "owned", "worker_pid": 123,
                      "scene": self.identity, "state_revision": 0, "next_sequence": 1,
                      "control_limits": {"max_request_bytes": 65536, "max_response_bytes": 1048576}}
        self.put("ready.json", self.ready)
        # Pure caller filesystem operations are portable; the qualified managed
        # Windows profile is explicit and separately tested BEFORE any effect.
        self.gate = patch.object(self.module, "windows_host", return_value=True)
        self.gate.start()
        self.addCleanup(self.gate.stop)
        self.client = self.module.SessionClient(self.root, self.session, "owned", self.identity)

    def put(self, name, value):
        (self.session / name).write_text(json.dumps(value), encoding="utf-8")

    def request(self, sequence=1, **changes):
        value = {"schema": "bgs-scene-godot-control/v1", "session_id": "owned", "scene": self.identity,
                 "sequence": sequence, "request_id": "request", "op": "state.get", "payload": {}}
        value.update(changes)
        return (" \n" + json.dumps(value, indent=2) + "\n").encode()

    def test_pending_is_invisible_exact_bytes_publish_and_no_response_yet(self):
        raw = self.request()
        (self.session / "requests" / ".00000002.json.pending").write_bytes(b"unfinished")
        out = self.client.submit(raw)
        self.assertEqual(out["status"], "submitted")
        self.assertEqual((self.session / "requests/00000001.json").read_bytes(), raw)
        self.assertEqual(out["request_sha256"], hashlib.sha256(raw).hexdigest())
        self.assertEqual(self.client.result(1)["status"], "pending")
        self.assertFalse((self.session / "requests/.00000001.json.pending").exists())
        self.assertEqual((self.session / "requests/.00000002.json.pending").read_bytes(), b"unfinished")

    def test_warm_ready_pin_loads_once_and_reloads_on_file_identity_change(self):
        path = self.session / "ready.json"
        admitted = path.read_bytes()
        pin = {"path": str(path), "bytes": len(admitted), "sha256": hashlib.sha256(admitted).hexdigest()}
        c = self.module.SessionClient(self.root, self.session, "owned", self.identity, ready_pin=pin)
        c.submit(self.request(), 1)
        c.result(1)
        self.assertEqual((c.ready_reads, c.ready_hits), (1, 1))
        pending = self.session / "ready-copy.json"
        pending.write_bytes(admitted)
        pending.replace(path)
        c.result(1)  # Same pinned bytes, different ordinary file; readmit them.
        self.assertEqual((c.ready_reads, c.ready_hits), (2, 1))
        pending.write_bytes(admitted.replace(b'123', b'124', 1))
        pending.replace(path)
        with self.assertRaisesRegex(self.module.SessionError, "ready_pin"):
            c.result(1)  # Same size and schema, but changed bytes cannot inherit trust.
        self.assertEqual((c.ready_reads, c.ready_hits), (3, 1))

    def test_pose_batches_require_advertised_bounded_worker_and_keep_single_sequence(self):
        pose = {"eye": [1, 2, 3], "look_at": [0, 0, 0]}
        payload = {"expected_state_revision": 0, "compact": True, "fast": True, "poses": [pose] * 8}
        raw = self.request(op="capture", payload=payload)
        with self.assertRaisesRegex(self.module.SessionError, "poses require worker support"):
            self.client.submit(raw, 1)
        self.assertFalse((self.session / "requests/00000001.json").exists())
        self.ready["setup"] = {"max_capture_poses": 8}
        self.put("ready.json", self.ready)
        for malformed in ([], [pose] * 9):
            with self.assertRaisesRegex(self.module.SessionError, "poses require worker support"):
                self.client.submit(self.request(op="capture", payload={**payload, "poses": malformed}), 1)
        result = self.client.submit(raw, 1)
        self.assertEqual(result["status"], "submitted")
        self.assertEqual((self.session / "requests/00000001.json").read_bytes(), raw)
        self.assertEqual(self.client.result(1)["status"], "pending")

    def test_same_bytes_retry_reads_original_result_different_bytes_conflict(self):
        raw = self.request()
        self.client.submit(raw, 1)
        response = {"schema": "bgs-scene-godot-control-result/v1", "session_id": "owned", "scene": self.identity,
                    "sequence": 1, "request_id": "request", "request_sha256": hashlib.sha256(raw).hexdigest(),
                    "ok": True, "status": "completed", "error": {}, "state_revision": 0, "next_sequence": 2,
                    "result": {"members": {"actual": "fixture"}}}
        self.put("responses/00000001.json", response)
        before = (self.session / "responses/00000001.json").read_bytes()
        self.assertEqual(self.client.submit(raw, 1)["response"], response)
        with self.assertRaisesRegex(self.module.SessionError, "sequence_conflict"):
            self.client.submit(raw + b" ", 1)
        self.assertEqual((self.session / "responses/00000001.json").read_bytes(), before)
        self.assertEqual((self.session / "requests/00000001.json").read_bytes(), raw)

    def test_io_admission_null_hash_rejection_readable_without_reading_oversize_request(self):
        self.ready["control_limits"]["max_request_bytes"] = 512
        self.put("ready.json", self.ready)
        original = b"x" * 513
        path = self.session / "requests/00000001.json"
        path.write_bytes(original)
        response = {"schema": "bgs-scene-godot-control-result/v1", "session_id": "owned", "scene": self.identity,
                    "sequence": 1, "request_id": None, "request_sha256": None, "ok": False, "status": "rejected",
                    "error": {"code": "request_io_admission", "path": "$request", "message": "IO admission rejected",
                              "detail": {"code": "max_request_bytes", "path": "$request", "message": "Length exceeds cap"}},
                    "state_revision": 0, "next_sequence": 2, "result": {}}
        self.put("responses/00000001.json", response)
        real_read = self.client._read

        def bounded_read(candidate, cap):
            if candidate == path:
                self.fail("IO-admission result must not read/hash the over-budget original")
            return real_read(candidate, cap)

        with patch.object(self.client, "_read", side_effect=bounded_read):
            result = self.client.result(1)
        self.assertEqual(result["status"], "responded")
        self.assertEqual(result["response"], response)
        self.assertIsNone(result["request_sha256"])
        self.assertEqual(result["request_binding"], "io_admission_unavailable")
        self.assertEqual(path.read_bytes(), original)
        next_raw = self.request(2, request_id="after-io-rejection")
        self.client.submit(next_raw, 2)
        next_response = {"schema": "bgs-scene-godot-control-result/v1", "session_id": "owned", "scene": self.identity,
                         "sequence": 2, "request_id": "after-io-rejection", "request_sha256": hashlib.sha256(next_raw).hexdigest(),
                         "ok": True, "status": "completed", "error": {}, "state_revision": 0, "next_sequence": 3,
                         "result": {"members": {"retained": "same-state"}}}
        self.put("responses/00000002.json", next_response)
        self.assertEqual(self.client.result(2)["response"], next_response)
        self.assertEqual((self.session / "requests/00000002.json").read_bytes(), next_raw)

    def test_null_hash_never_authorizes_success_or_unwrapped_rejection(self):
        raw = self.request()
        self.client.submit(raw)
        response = {"schema": "bgs-scene-godot-control-result/v1", "session_id": "owned", "scene": self.identity,
                    "sequence": 1, "request_id": None, "request_sha256": None, "ok": False, "status": "rejected",
                    "error": {"code": "request_io_admission", "detail": {"code": "request_read"}},
                    "state_revision": 0, "next_sequence": 2, "result": {}}
        variants = [dict(response, ok=True, status="completed", error={}),
                    dict(response, ok=True, status="applied", error={}),
                    dict(response, error={"code": "max_request_bytes"}),
                    dict(response, request_id="request"),
                    dict(response, request_sha256=""),
                    dict(response, error={"code": "request_io_admission"}),
                    dict(response, result={"adopted_state": "not allowed"})]
        for variant in variants:
            with self.subTest(variant=variant):
                self.put("responses/00000001.json", variant)
                with self.assertRaises(self.module.SessionError):
                    self.client.result(1)
        self.assertEqual((self.session / "requests/00000001.json").read_bytes(), raw)

    def test_actual_small_get_and_close_responses_readable_at_4096_byte_floor(self):
        self.ready["control_limits"]["max_response_bytes"] = 4096
        self.put("ready.json", self.ready)
        for sequence, op in ((1, "state.get"), (2, "session.close")):
            raw = self.request(sequence, request_id=f"low-budget-{sequence}", op=op)
            self.client.submit(raw, sequence)
            response = {"schema": "bgs-scene-godot-control-result/v1", "session_id": "owned", "scene": self.identity,
                        "sequence": sequence, "request_id": f"low-budget-{sequence}", "request_sha256": hashlib.sha256(raw).hexdigest(),
                        "ok": True, "status": "completed", "error": {}, "state_revision": 0, "next_sequence": sequence + 1,
                        "result": {"adopted_state": {"retained": "fixture-state"}, "members": {"retained": "fixture-members"}}}
            self.put(f"responses/{sequence:08d}.json", response)
            self.assertLessEqual((self.session / f"responses/{sequence:08d}.json").stat().st_size, 4096)
            self.assertEqual(self.client.result(sequence)["response"], response)
        closed = {"schema": "bgs-scene-godot-closed/v1", "session_id": "owned", "scene": self.identity,
                  "sequence": 2, "reason": "closed", "state_revision": 0, "next_sequence": 3, "exit_code_intent": 0}
        self.put("closed.json", closed)
        self.assertEqual(self.client.status()["closed"], closed)

    def test_large_actual_get_response_still_refused_at_real_byte_cap(self):
        self.ready["control_limits"]["max_response_bytes"] = 4096
        self.put("ready.json", self.ready)
        raw = self.request()
        self.client.submit(raw)
        request_before = (self.session / "requests/00000001.json").read_bytes()
        ready_before = (self.session / "ready.json").read_bytes()
        self.put("responses/00000001.json", {"schema": "bgs-scene-godot-control-result/v1", "session_id": "owned",
                 "scene": self.identity, "sequence": 1, "request_id": "request", "request_sha256": hashlib.sha256(raw).hexdigest(),
                 "ok": True, "status": "completed", "error": {}, "state_revision": 0, "next_sequence": 2,
                 "result": {"members": {"large_actual_fixture": "x" * 4096}}})
        response_before = (self.session / "responses/00000001.json").read_bytes()
        self.assertGreater(len(response_before), 4096)
        with self.assertRaisesRegex(self.module.SessionError, "file_budget"):
            self.client.result(1)
        self.assertEqual((self.session / "requests/00000001.json").read_bytes(), request_before)
        self.assertEqual((self.session / "ready.json").read_bytes(), ready_before)
        self.assertEqual((self.session / "responses/00000001.json").read_bytes(), response_before)

    def test_bad_ready_and_response_identity_or_pin_rejected(self):
        raw = self.request()
        self.client.submit(raw)
        for field, value in (("schema", "wrong"), ("session_id", "stale"), ("scene", dict(self.identity, revision=8))):
            with self.subTest(field=field):
                self.put("ready.json", dict(self.ready, **{field: value}))
                with self.assertRaises(self.module.SessionError):
                    self.client.status()
        self.put("ready.json", self.ready)
        self.put("responses/00000001.json", {"schema": "bgs-scene-godot-control-result/v1", "session_id": "owned",
                 "scene": self.identity, "sequence": 1, "request_sha256": "b" * 64})
        with self.assertRaises(self.module.SessionError):
            self.client.result(1)

    def test_request_schema_identity_sequence_and_strict_json_before_effect(self):
        bad = [b'{"schema":1,"schema":2}', b'\xff', b'null', b'{"x":NaN}',
               b'{"x":' + b'9' * 5000 + b'}',
               self.request(session_id="stale"), self.request(scene=dict(self.identity, revision=8)),
               self.request(sequence=2), self.request(extra="secret-value"), self.request(op="cancel")]
        for raw in bad:
            with self.subTest(raw=raw[:20]):
                with self.assertRaises(self.module.SessionError) as error:
                    self.client.submit(raw, 1)
                self.assertNotIn("secret-value", str(error.exception))
                self.assertEqual(list((self.session / "requests").iterdir()), [])

    def test_pending_conflict_and_budget_refuse_without_overwriting(self):
        pending = self.session / "requests/.00000001.json.pending"
        pending.write_bytes(b"keep")
        with self.assertRaisesRegex(self.module.SessionError, "pending_conflict"):
            self.client.submit(self.request())
        self.assertEqual(pending.read_bytes(), b"keep")
        pending.unlink()
        self.ready["control_limits"]["max_request_bytes"] = 1
        self.put("ready.json", self.ready)
        with self.assertRaises(self.module.SessionError):
            self.client.submit(self.request())
        self.assertEqual(list((self.session / "requests").iterdir()), [])

    def test_platform_protected_path_and_symlink_gates_before_effect(self):
        raw = self.request()
        with patch.object(self.module, "windows_host", return_value=False):
            with self.assertRaisesRegex(self.module.SessionError, "windows_profile"):
                self.client.submit(raw)
        for protected in (self.root, self.session, self.session / "requests"):
            client = self.module.SessionClient(self.root, self.session, "owned", self.identity, [protected])
            with self.assertRaisesRegex(self.module.SessionError, "protected_path"):
                client.submit(raw)
        with self.assertRaises(self.module.SessionError):
            self.module.SessionClient(Path(self.root.anchor), self.session, "owned", self.identity).submit(raw)
        with self.assertRaises(self.module.SessionError):
            self.module.SessionClient(self.root, self.root / "x/../session", "owned", self.identity).submit(raw)
        with self.assertRaises(self.module.SessionError):
            self.module.SessionClient(self.root, str(self.root) + "/./session", "owned", self.identity).submit(raw)
        self.assertEqual(list((self.session / "requests").iterdir()), [])
        link = self.root / "link"
        try:
            link.symlink_to(self.session, target_is_directory=True)
        except OSError:
            return  # Windows without symlink privilege: reparse stat test below remains covered.
        with self.assertRaisesRegex(self.module.SessionError, "reparse"):
            self.module.SessionClient(self.root, link, "owned", self.identity).submit(raw)

    def test_reparse_stat_and_closed_refuse_submit(self):
        with patch.object(self.module, "is_reparse", return_value=True):
            with self.assertRaisesRegex(self.module.SessionError, "reparse"):
                self.client.submit(self.request())
        self.put("closed.json", {"schema": "bgs-scene-godot-closed/v1", "session_id": "owned", "scene": self.identity,
                               "reason": "closed", "sequence": 0, "state_revision": 0, "exit_code_intent": 0})
        self.assertEqual(self.client.status()["status"], "closed")
        with self.assertRaisesRegex(self.module.SessionError, "closed"):
            self.client.submit(self.request())

    def test_cli_status_and_result_are_one_shot_without_launch_or_replay(self):
        raw = self.request()
        request = self.root / "request.json"
        request.write_bytes(raw)
        ready_before = (self.session / "ready.json").read_bytes()
        common = ["--work-root", str(self.root), "--session-dir", str(self.session), "--session-id", "owned",
                  "--dataset-id", "fixture", "--revision", "7", "--entry-sha256", "a" * 64]
        for operation, extra, expected in (("submit", ["--request", str(request)], "submitted"),
                                           ("result", ["--sequence", "1"], "pending"),
                                           ("status", [], "ready")):
            with self.subTest(operation=operation):
                output = io.StringIO()
                with contextlib.redirect_stdout(output):
                    self.assertEqual(self.module.main([operation, *common, *extra]), 0)
                self.assertEqual(json.loads(output.getvalue())["status"], expected)
        self.assertEqual((self.session / "requests/00000001.json").read_bytes(), raw)
        self.assertEqual((self.session / "ready.json").read_bytes(), ready_before)
        self.assertEqual(list((self.session / "responses").iterdir()), [])


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--scratch-root", type=Path, required=True)
    args = parser.parse_args()
    SCRATCH = args.scratch_root
    if not SCRATCH.is_absolute() or not SCRATCH.is_dir() or SCRATCH == Path(SCRATCH.anchor):
        raise SystemExit("explicit existing owned scratch required")
    for name in ("TEMP", "TMP", "TMPDIR"):
        if os.environ.get(name) and SCRATCH.is_relative_to(Path(os.environ[name])):
            raise SystemExit("system temporary scratch refused")
    before = {p.name for p in Path(SCRATCH.anchor).iterdir()}
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(ClientTests))
    assert before == {p.name for p in Path(SCRATCH.anchor).iterdir()}, "drive root changed"
    raise SystemExit(0 if result.wasSuccessful() else 1)
