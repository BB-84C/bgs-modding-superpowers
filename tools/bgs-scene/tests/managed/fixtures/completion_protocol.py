"""Pure actual-producer/consumer checks. No Job constructor, thread, or OS bind.

Only GetQueuedCompletionStatus's memory writes are mocked. The conversion,
JobOwner drain/poll and consumer predicate are the real product functions.
"""
from collections import deque
from contextlib import contextmanager
import ctypes
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import sys
import threading
from types import SimpleNamespace
import unittest


PRODUCT_ROOT = None  # Set only by the source verifier; no live permission surface.


@contextmanager
def modules(product):
    saved = {name: value for name, value in sys.modules.items() if name.startswith("godot_")}
    scripts = str(Path(product) / "scripts")
    sys.path.insert(0, scripts)
    try:
        for name in tuple(saved):
            del sys.modules[name]
        for name in ("godot_win32", "godot_host"):
            spec = importlib.util.spec_from_file_location(name, Path(scripts) / (name + ".py"))
            module = importlib.util.module_from_spec(spec)
            sys.modules[name] = module
            spec.loader.exec_module(module)
        yield sys.modules["godot_win32"], sys.modules["godot_host"]
    finally:
        sys.path.remove(scripts)
        for name in tuple(sys.modules):
            if name.startswith("godot_"):
                del sys.modules[name]
        sys.modules.update(saved)


def converted_completion(b):
    calls = []

    def completion(port, message, key, pid, timeout):
        calls.append({"port": port, "timeout": timeout})
        # Real OS out-param layout. Null pointer .value is None, not integer 0.
        ctypes.cast(message, ctypes.POINTER(b.w.DWORD))[0] = b.ACTIVE_PROCESS_ZERO
        ctypes.cast(key, ctypes.POINTER(ctypes.c_size_t))[0] = 1
        ctypes.cast(pid, ctypes.POINTER(ctypes.c_void_p))[0] = None
        return 1

    api = b._Windows.__new__(b._Windows)  # __init__ would bind WinDLL: NEVER call it.
    api.k = SimpleNamespace(GetQueuedCompletionStatus=completion)
    owner = b.JobOwner.__new__(b.JobOwner)  # no Job allocation / file / drainer thread
    owner._api, owner._port = api, 17
    owner._condition = threading.Condition()
    owner._closed, owner._error, owner._zero_seen = False, None, False
    owner._recent = deque(maxlen=256)
    owner._count, owner._bytes = 0, 0
    owner._sha, owner._stream = hashlib.sha256(), io.BytesIO()
    assert owner._drain_once(0) is True
    rows = owner.poll(timeout_ms=0)
    assert len(rows) == 1 and owner.poll(timeout_ms=0) == []
    journal = owner._stream.getvalue()
    assert json.loads(journal) == rows[0]
    assert owner._count == 1 and owner._bytes == len(journal) and owner._zero_seen
    assert owner._sha.hexdigest() == hashlib.sha256(journal).hexdigest()
    assert calls == [{"port": 17, "timeout": 0}]
    return rows[0]


def protocol_observations(b, host):
    row = converted_completion(b)
    cases = [{"name": "actual-converted-poll-row", "value": row, "expected": True},
             {"name": "explicit-integer-null-pointer", "value": dict(row, pid=0), "expected": True}]
    for field in ("message", "key", "pid"):
        cases.append({"name": "missing-" + field, "value": {k: v for k, v in row.items() if k != field}, "expected": False})
    for field, values in (("message", (True, False, 4.0, "ACTIVE_PROCESS_ZERO")),
                          ("key", (True, False, 1.0, 2)),
                          ("pid", (True, False, 0.0, -1, "0", 2**64))):
        for value in values:
            cases.append({"name": field + "-" + type(value).__name__ + "-" + repr(value),
                          "value": dict(row, **{field: value}), "expected": False})
    # Preserve the old question explicitly; it is NOT the producer's output.
    cases.append({"name": "legacy-incomplete-probe", "value": {"message": b.ACTIVE_PROCESS_ZERO}, "expected": False})
    for case in cases:
        case["observed"] = host.zero_event(case["value"])
    return {"producer": "_Windows.next_completion -> JobOwner._drain_once -> JobOwner.poll",
            "os_backend": "mocked GetQueuedCompletionStatus out-parameters only",
            "actual_row": row, "cases": cases,
            "successful": all(c["observed"] is c["expected"] for c in cases)}


class CompletionProtocolTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if PRODUCT_ROOT is None:
            raise unittest.SkipTest("source verifier must supply the actual product root")

    def test_actual_conversion_drain_poll_and_journal(self):
        with modules(PRODUCT_ROOT) as (b, _):
            row = converted_completion(b)
            self.assertEqual(row["message"], 4)
            self.assertEqual(row["key"], 1)
            self.assertIsNone(row["pid"])
            self.assertTrue({"sequence", "at", "dequeue_monotonic"} <= row.keys())

    def test_actual_consumer_accepts_producer_and_rejects_malformed_fields(self):
        with modules(PRODUCT_ROOT) as (b, host):
            for case in protocol_observations(b, host)["cases"]:
                with self.subTest(name=case["name"], value=case["value"]):
                    self.assertIs(case["observed"], case["expected"])
