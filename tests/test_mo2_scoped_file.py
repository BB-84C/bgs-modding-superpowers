"""Portable bridge contract tests. No Qt, Win32 API calls, or MO2 installation."""
import ctypes
import json
import os
import sys
import threading
import types
import unittest
from pathlib import Path
from unittest.mock import Mock, patch

BRIDGE = Path(__file__).resolve().parents[1] / "tools" / "mo2-control-plane" / "live-bridge" / "mo2_agent_control.py"
PROFILE = r"C:\fixture\profiles\Approved"
RESOLVED = r"C:\fixture\mods\Provider\Example.esp"
REQUEST = {"close_ack": "peer-close-v1", "file_id": "one-file"}
POLICY = {"file_id": "one-file", "leaf": "Example.esp", "profile_name": "Approved", "profile_path": PROFILE}


class NeverCallDLL:
    def __getattr__(self, name):
        fn = Mock(side_effect=AssertionError(f"unexpected native call: {name}"))
        setattr(self, name, fn)
        return fn


def load_bridge():
    # Evaluate the original module with signature-only native declarations.
    # If any real native function is attempted, the test fails here.
    stub = types.ModuleType("mobase")
    stub.IPluginTool = type("IPluginTool", (), {})
    bridge = types.ModuleType("private_bridge_fixture")
    bridge.__file__ = str(BRIDGE)
    with patch.dict(sys.modules, {"mobase": stub, bridge.__name__: bridge}), \
         patch.object(ctypes, "WinDLL", create=True, return_value=NeverCallDLL()):
        exec(compile(BRIDGE.read_bytes(), str(BRIDGE), "exec"), bridge.__dict__)
    return bridge


class OrganizerFixture:
    def __init__(self, *, origins=None, resolved=RESOLVED, in_origins=None):
        self.calls = []
        self.origins = ["Provider"] if origins is None else origins
        self.resolved = resolved
        self.in_origins = in_origins

    def profileName(self):
        self.calls.append("profileName")
        return "Approved"

    def profilePath(self):
        self.calls.append("profilePath")
        return PROFILE

    def getFileOrigins(self, leaf):
        assert leaf == "Example.esp"
        self.calls.append("getFileOrigins")
        if self.in_origins:
            self.in_origins()
        return self.origins

    def resolvePath(self, leaf):
        assert leaf == "Example.esp"
        self.calls.append("resolvePath")
        return self.resolved


class Request:
    def __init__(self, callback):
        self.done = threading.Event()
        self.result = None
        self.error = None
        self.thread = threading.Thread(target=self._run, args=(callback,), daemon=True)
        self.thread.start()

    def _run(self, callback):
        try:
            self.result = callback()
        except BaseException as exc:
            self.error = exc
        finally:
            self.done.set()

    def finish(self):
        self.thread.join(2)
        assert not self.thread.is_alive(), "worker did not finish"
        if self.error:
            raise self.error
        return self.result


class ScopedFileTest(unittest.TestCase):
    def setUp(self):
        self.bridge = load_bridge()
        self.clock = 100.0
        self.bridge.time = types.SimpleNamespace(monotonic=lambda: self.clock)
        self.pump = self.bridge.MainThreadCallPump()
        self.queued = threading.Event()
        # Observe queue insertion for both the old invoke path and the new lane.
        original_put = self.pump._calls.put
        def put(call):
            original_put(call)
            self.queued.set()
        self.pump._calls.put = put
        policy = patch.dict(os.environ, {"BGS_MO2_SCOPED_VFS": json.dumps(POLICY)})
        policy.start()
        self.addCleanup(policy.stop)

    def request(self, organizer, payload=REQUEST):
        return self.bridge._handle_scoped_file(organizer, self.pump, payload)["result"]

    def drain_request(self, organizer):
        self.queued.clear()
        worker = Request(lambda: self.request(organizer))
        self.assertTrue(self.queued.wait(2))
        self.assertTrue(self.pump.pump_once())
        return worker.finish()

    def test_bad_file_id_never_queues_or_calls_api(self):
        api = OrganizerFixture()
        self.assertEqual(self.request(api, {**REQUEST, "file_id": "not-allowed"}), {"status": "not_granted"})
        self.assertEqual(self.pump.pending_count(), 0)
        self.assertEqual(api.calls, [])

    def test_both_empty_and_partial_results_are_unavailable(self):
        for origins, resolved in (([], ""), ([], RESOLVED), (["Provider"], "")):
            with self.subTest(origins=origins, resolved=resolved):
                self.assertEqual(self.drain_request(OrganizerFixture(origins=origins, resolved=resolved)), {"status": "unavailable"})

    def test_expired_queue_keeps_the_only_slot_until_zero_api_drain(self):
        stale = OrganizerFixture()
        worker = Request(lambda: self.request(stale))
        self.assertTrue(self.queued.wait(2))
        self.clock += 2
        expired_before_drain = worker.done.wait(1.7)
        if expired_before_drain:
            # The zero-time reply cannot race a UI drain: no UI callback runs here.
            self.assertEqual(self.request(OrganizerFixture()), {"status": "busy"})
            self.assertEqual(self.pump.pending_count(), 1)
        # Always unblock the old bridge too, so the red test leaves no thread.
        self.assertTrue(self.pump.pump_once())
        outcome = worker.finish()
        self.assertTrue(expired_before_drain, "old bridge waited for the stalled UI")
        self.assertEqual(outcome, {"status": "deadline_exceeded"})
        self.assertEqual(stale.calls, [])
        self.assertEqual(self.drain_request(OrganizerFixture())["status"], "file_observed")

    def test_native_call_cannot_be_cancelled_and_the_late_result_is_discarded(self):
        seen = {}
        entered, release = threading.Event(), threading.Event()
        def hold():
            entered.set()
            assert release.wait(3), "fixture API gate did not release"
        api = OrganizerFixture(in_origins=hold)
        first = Request(lambda: self.request(api))
        self.assertTrue(self.queued.wait(2))
        def check_inflight():
            try:
                assert entered.wait(2)
                self.clock += 2
                seen["returned_before_native"] = first.done.wait(1.7)
                if seen["returned_before_native"]:
                    seen["busy"] = self.request(OrganizerFixture())
                    seen["queued_during_native"] = self.pump.pending_count()
            finally:
                release.set()
        witness = Request(check_inflight)
        self.assertTrue(self.pump.pump_once())
        witness.finish()
        outcome = first.finish()
        self.assertTrue(seen["returned_before_native"], "old bridge waited for native work to finish")
        self.assertEqual(seen["busy"], {"status": "busy"})
        self.assertEqual(seen["queued_during_native"], 0)
        self.assertEqual(outcome, {"status": "deadline_exceeded"})
        self.assertEqual(api.calls, ["profileName", "profilePath", "getFileOrigins"])
        self.assertEqual(self.drain_request(OrganizerFixture())["status"], "file_observed")

    def test_profile_only_is_unchanged(self):
        api = OrganizerFixture()
        request = {"protocol_version": "1", "method": "profile.active", "request_id": "req", "session_id": "session",
                   "payload": {"close_ack": "peer-close-v1"}}
        reply = self.bridge._handle_profile_active(api, request["payload"])
        self.assertTrue(self.bridge.wants_profile_close_ack(request, reply))
        self.assertEqual(reply["result"], {"name": "Approved", "path": PROFILE})
        self.assertEqual(api.calls, ["profileName", "profilePath"])

    def test_accepts_only_separator_equivalence_for_scoped_profile(self):
        for configured, api_path, after_path in (
            (PROFILE, PROFILE.replace("\\", "/"), PROFILE),
            (PROFILE.replace("\\", "/"), PROFILE, PROFILE.replace("\\", "/")),
        ):
            with self.subTest(configured=configured):
                with patch.dict(os.environ, {"BGS_MO2_SCOPED_VFS": json.dumps({**POLICY, "profile_path": configured})}):
                    o = OrganizerFixture()
                    o.profilePath = Mock(side_effect=[api_path, after_path])
                    self.assertEqual(self.drain_request(o), {"status": "file_observed", "profile": {"name": "Approved", "path": PROFILE}, "resolved": RESOLVED, "origins": ["Provider"]})
                    self.assertEqual(o.profilePath.call_count, 2)

    def test_canonical_authorized_path_does_not_grant_other_profiles(self):
        slash = PROFILE.replace("\\", "/")
        for name, path in (("approved", slash), ("Other", slash), ("Approved", slash + "Sibling"), ("Approved", "c" + slash[1:]), ("Approved", slash.replace("fixture", "Fixture"))):
            with self.subTest(name=name, path=path):
                o = OrganizerFixture()
                o.profileName = Mock(return_value=name)
                o.profilePath = Mock(return_value=path)
                self.assertEqual(self.drain_request(o), {"status": "profile_mismatch"})
                self.assertNotIn("getFileOrigins", o.calls)
        for changed in (slash + "Sibling", slash + "/", slash.replace("/profiles/", "//profiles/")):
            o = OrganizerFixture()
            o.profilePath = Mock(side_effect=[slash, changed])
            self.assertEqual(self.drain_request(o), {"status": "profile_mismatch"})
            self.assertEqual(o.profilePath.call_count, 2)
            self.assertIn("resolvePath", o.calls)

    def test_bad_profile_path_rejected_on_both_sides(self):
        slash = PROFILE.replace("\\", "/")
        bad_paths = (slash + "/", slash.replace("/profiles/", "//profiles/"), slash.replace("/profiles/", "/./profiles/"),
                     slash.replace("/profiles/", "/other/../profiles/"), "//server/share/Approved", "//?/" + slash,
                     "C:fixture/profiles/Approved", "/fixture/profiles/Approved", "\u0130" + slash[1:], None)
        for path in bad_paths:
            with self.subTest(path=path):
                o = OrganizerFixture()
                with patch.dict(os.environ, {"BGS_MO2_SCOPED_VFS": json.dumps({**POLICY, "profile_path": path})}):
                    self.assertEqual(self.request(o), {"status": "not_granted"})
                    self.assertEqual(o.calls, [])
                o.profilePath = Mock(return_value=path)
                self.assertEqual(self.drain_request(o), {"status": "profile_mismatch"})
                self.assertNotIn("resolvePath", o.calls)

    def test_resolve_and_legacy_path_contracts_are_not_rewritten(self):
        slash = PROFILE.replace("\\", "/")
        o = OrganizerFixture(resolved=RESOLVED.replace("\\", "/"))
        o.profilePath = Mock(return_value=slash)
        self.assertEqual(self.drain_request(o), {"status": "unavailable"})
        self.assertEqual(self.bridge._handle_profile_active(o, {})["result"], {"name": "Approved", "path": slash})


if __name__ == "__main__":
    unittest.main()
