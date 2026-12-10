"""T6 reconnect state-machine tests (pure; no Godot, no xEdit, no files).

Two composed session fixtures stand in for "old xEdit session closed, a new one
opened". The REFR leaves are the 2026-11-20 recorded mixed22 readback; the session
identity values are fixture constants, not a live session.
"""
import sys
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))

import bgs_scene_reconnect as reconnect  # noqa: E402

BASELINE_FIELDS = [
    {"path": "DATA\\Position\\X", "bits": "40A00000"},
    {"path": "DATA\\Position\\Y", "bits": "BD0A6281"},
    {"path": "DATA\\Position\\Z", "bits": "BBEEC000"},
    {"path": "DATA\\Rotation\\X", "bits": "00000000"},
    {"path": "DATA\\Rotation\\Y", "bits": "80000000"},
    {"path": "DATA\\Rotation\\Z", "bits": "4096CBE4"},
    {"path": "XSCL", "bits": "3F7AE147"},
]
EDITED_FIELDS = [dict(entry) for entry in BASELINE_FIELDS]
EDITED_FIELDS[0]["bits"] = "40C80000"  # X 5.0 -> 6.25
PLUGINS = "1" * 64


def session(pid=94432, created="133400000000000000", contract="0.26",
            profile="BgsSceneNativeAuthoring", plugins=PLUGINS, dirty=True, pending=0):
    return {"pid": pid, "created_time": created, "contract": contract, "profile": profile,
            "plugins_sha256": plugins, "dirty": dirty, "pending": pending}


def records(fields=None):
    return [{"instance_id": "owned-live-table",
             "record": {"file": "BgsSceneLiveMove.esp", "formId": "0x02000800"},
             "fields": fields or BASELINE_FIELDS}]


BASELINE_SHA = reconnect.records_digest(records())
EDITED_SHA = reconnect.records_digest(records(EDITED_FIELDS))


class FirstAttachTests(unittest.TestCase):
    def test_first_session_attaches_generation_one(self):
        state = reconnect.empty_state()
        decision = reconnect.decide(state, session(), BASELINE_SHA, 1000)
        self.assertEqual((decision["op"], decision["apply"], decision["generation"]), ("attach", True, 1))
        advanced = reconnect.advance(state, decision, {"sequence": 1, "state_revision": 1, "records_sha256": BASELINE_SHA})
        self.assertEqual(advanced["generation"], 1)
        self.assertEqual(advanced["binding"]["pid"], 94432)
        self.assertEqual(advanced["last_records_sha256"], BASELINE_SHA)
        self.assertEqual(advanced["last_applied"], {"sequence": 1, "state_revision": 1,
                                                    "records_sha256": BASELINE_SHA,
                                                    "op": "attach", "generation": 1})
        self.assertIsNone(state["binding"], "decide must not mutate the caller's state")

    def test_apply_decisions_require_applied_evidence(self):
        decision = reconnect.decide(reconnect.empty_state(), session(), BASELINE_SHA, 1000)
        with self.assertRaises(reconnect.ReconnectError):
            reconnect.advance(reconnect.empty_state(), decision, None)


class SameSessionTests(unittest.TestCase):
    def bound(self, records_sha=BASELINE_SHA):
        state = reconnect.empty_state()
        state = reconnect.advance(state, reconnect.decide(state, session(), records_sha, 1000),
                                  {"sequence": 1, "state_revision": 1, "records_sha256": records_sha})
        return state

    def test_unchanged_records_noop(self):
        state = self.bound()
        decision = reconnect.decide(state, session(dirty=False), BASELINE_SHA, 2000)
        self.assertEqual((decision["op"], decision["apply"]), ("noop", False))
        advanced = reconnect.advance(state, decision)
        self.assertEqual(advanced["generation"], 1)
        self.assertEqual(advanced["last_applied"]["sequence"], 1, "noop must not fabricate an apply")

    def test_changed_leaves_refresh_without_new_generation(self):
        state = self.bound()
        decision = reconnect.decide(state, session(), EDITED_SHA, 2000)
        self.assertEqual((decision["op"], decision["apply"], decision["generation"]), ("refresh", True, 1))
        advanced = reconnect.advance(state, decision, {"sequence": 2, "state_revision": 2, "records_sha256": EDITED_SHA})
        self.assertEqual(advanced["generation"], 1)
        self.assertEqual(advanced["last_applied"]["op"], "refresh")
        self.assertEqual(advanced["last_records_sha256"], EDITED_SHA)


class SessionChangeTests(unittest.TestCase):
    def bound(self):
        state = reconnect.empty_state()
        return reconnect.advance(state, reconnect.decide(state, session(), BASELINE_SHA, 1000),
                                 {"sequence": 1, "state_revision": 1, "records_sha256": BASELINE_SHA})

    def test_new_pid_reconnects_with_a_new_generation(self):
        state = self.bound()
        decision = reconnect.decide(state, session(pid=41008, created="133400000999999999"), EDITED_SHA, 2000)
        self.assertEqual((decision["op"], decision["apply"], decision["generation"]), ("reconnect", True, 2))
        advanced = reconnect.advance(state, decision, {"sequence": 2, "state_revision": 2, "records_sha256": EDITED_SHA})
        self.assertEqual(advanced["generation"], 2)
        self.assertEqual(advanced["binding"]["pid"], 41008)

    def test_same_pid_new_creation_time_is_a_reconnect(self):
        state = self.bound()
        decision = reconnect.decide(state, session(created="133400001111111111"), BASELINE_SHA, 2000)
        self.assertEqual(decision["op"], "reconnect")

    def test_reopened_session_with_same_leaves_still_reports_reconnect(self):
        state = self.bound()
        decision = reconnect.decide(state, session(pid=41008), BASELINE_SHA, 2000)
        self.assertEqual((decision["op"], decision["generation"]), ("reconnect", 2),
                         "a fresh PID is a new session even when the leaves match")

    def test_incompatible_load_order_is_rejected_and_keeps_the_binding(self):
        state = self.bound()
        kwargs = {"plugins_sha256": "plugins", "profile": "profile", "contract": "contract"}
        for field, value in (("plugins_sha256", "2" * 64), ("profile", "OtherProfile"), ("contract", "0.27")):
            candidate = session(**{"pid": 41008, "created": "133400000999999999", kwargs[field]: value})
            decision = reconnect.decide(state, candidate, BASELINE_SHA, 3000)
            self.assertEqual((decision["op"], decision["apply"]), ("reject", False), field)
            advanced = reconnect.advance(state, decision)
            self.assertEqual(advanced["binding"]["pid"], 94432, field)
            self.assertEqual(advanced["generation"], 1, field)


class ClockAndDigestTests(unittest.TestCase):
    def bound(self):
        state = reconnect.empty_state()
        return reconnect.advance(state, reconnect.decide(state, session(), BASELINE_SHA, 5000),
                                 {"sequence": 1, "state_revision": 1, "records_sha256": BASELINE_SHA})

    def test_older_or_equal_observation_is_stale_and_never_moves_the_clock_back(self):
        state = self.bound()
        for clock in (4000, 5000):
            decision = reconnect.decide(state, session(pid=41008), EDITED_SHA, clock)
            self.assertEqual((decision["op"], decision["apply"]), ("stale", False), clock)
            advanced = reconnect.advance(state, decision)
            self.assertEqual(advanced["last_observed_at_ms"], 5000)
            self.assertEqual(advanced["binding"]["pid"], 94432)

    def test_records_digest_is_order_and_form_id_case_insensitive(self):
        second = {"instance_id": "refr-00266285",
                  "record": {"file": "Starfield.esm", "formId": "00266285"},
                  "fields": BASELINE_FIELDS}
        ordered = records() + [second]
        shuffled = [dict(second), dict(records()[0])]
        shuffled[0]["record"]["formId"] = "0x266285"
        shuffled[1]["record"]["formId"] = "2000800"
        self.assertEqual(reconnect.records_digest(shuffled), reconnect.records_digest(ordered))
        self.assertNotEqual(EDITED_SHA, BASELINE_SHA)


class SessionValidationTests(unittest.TestCase):
    def test_rejections(self):
        bad = [
            dict(session(), extra=1),
            dict(session(), pid=0),
            dict(session(), pid=True),
            dict(session(), created_time=""),
            dict(session(), plugins_sha256="A" * 64),
            dict(session(), plugins_sha256="1" * 63),
            dict(session(), dirty="yes"),
            dict(session(), pending=-1),
        ]
        for value in bad:
            with self.assertRaises(reconnect.ReconnectError):
                reconnect.validate_session(value)

    def test_unknown_state_schema_rejected(self):
        with self.assertRaises(reconnect.ReconnectError):
            reconnect.decide({"schema": "other"}, session(), BASELINE_SHA, 1000)


if __name__ == "__main__":
    unittest.main()
