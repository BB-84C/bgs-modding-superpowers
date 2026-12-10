"""Pure regressions for real live05 API ordering; all Win32 effects are replaced."""
import ast
import ctypes
from ctypes import wintypes as w
import importlib.util
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest import mock

PRODUCT_ROOT = None
IDLE_RECEIPT = None
IDLE_EVENTS = None


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Kernel:
    def __init__(self, *, exited=False, image_error=False, creation=7001, exit_code=93):
        self.exited, self.image_error = exited, image_error
        self.creation, self.code = creation, exit_code
        self.image_calls, self.terminations, self.closed = 0, [], []

    def GetProcessTimes(self, handle, created, exited, kernel, user):
        value = ctypes.cast(created, ctypes.POINTER(w.FILETIME)).contents
        value.dwLowDateTime = self.creation & 0xffffffff
        value.dwHighDateTime = self.creation >> 32
        return 1

    def GetProcessId(self, handle):
        return 41

    def QueryFullProcessImageNameW(self, handle, flags, buffer, size):
        self.image_calls += 1
        if self.image_error or self.exited:
            raise OSError(31, "pure live05 image query failure")
        buffer.value = "alive-image-snapshot"
        return 1

    def WaitForSingleObject(self, handle, timeout):
        return 0 if self.exited else 258

    def GetExitCodeProcess(self, handle, code):
        ctypes.cast(code, ctypes.POINTER(w.DWORD))[0] = self.code
        return 1

    def TerminateProcess(self, handle, code):
        self.terminations.append((handle, code))
        self.exited, self.code = True, code
        return 1

    def CloseHandle(self, handle):
        self.closed.append(handle)
        return 1


class LifecycleObservationTests(unittest.TestCase):
    def setUp(self):
        if PRODUCT_ROOT is None:
            self.skipTest("explicit SOURCE verifier required")
        self.f = load("e_observation_fixture", Path(PRODUCT_ROOT) / "tests/managed/fixtures/lifecycle_fixture.py")
        self.expected = {"pid": 41, "creation_time": 7001, "image": "alive-image-snapshot"}

    def windows(self, **kwargs):
        value = self.f.Windows.__new__(self.f.Windows)
        value.w, value.k = w, Kernel(**kwargs)
        return value

    def test_already_signaled_cleanup_uses_kernel_identity_and_real_exit_not_image_query(self):
        windows = self.windows(exited=True)
        result = windows.kill_retained(17, self.expected)
        self.assertEqual(windows.k.image_calls, 0)
        self.assertEqual(windows.k.terminations, [])
        self.assertTrue(result["signaled"])
        self.assertEqual(result["exit_code"], 93)
        self.assertEqual(result["identity"], self.expected)
        self.assertEqual(result["image_source"], "alive_snapshot")

    def test_active_image_query_error_still_refuses_cleanup(self):
        windows = self.windows(image_error=True)
        with self.assertRaises(OSError):
            windows.kill_retained(17, self.expected)
        self.assertEqual(windows.k.terminations, [])

    def test_creation_mismatch_refuses_even_already_signaled_handle(self):
        windows = self.windows(exited=True, creation=7002)
        with self.assertRaises(AssertionError):
            windows.kill_retained(17, self.expected)
        self.assertEqual(windows.k.terminations, [])

    def test_active_owned_cleanup_records_actual_post_terminate_exit(self):
        windows = self.windows()
        result = windows.kill_retained(17, self.expected, code=91)
        self.assertEqual(windows.k.terminations, [(17, 91)])
        self.assertEqual(result["exit_code"], 91)
        self.assertTrue(result["signaled"])

    def test_signaled_exit_259_is_exit_not_still_active(self):
        windows = self.windows(exited=True, exit_code=259)
        result = windows.kill_retained(17, self.expected)
        self.assertEqual(result["exit_code"], 259)
        self.assertTrue(result["signaled"])

    def test_tap_cleanup_only_uses_this_taps_original_duplicates(self):
        windows = self.windows(exited=True)
        tap = self.f.ApiTap(windows)
        tap.created = [(17, dict(self.expected))]
        tap.cleanup()
        self.assertEqual(windows.k.closed, [17])
        self.assertEqual(windows.k.terminations, [])
        self.assertEqual(tap.created, [])

    def test_confirm_observed_exits_retains_terminal_receipt_after_signal(self):
        module = load("e_observation_live", Path(PRODUCT_ROOT) / "tests/managed/test_lifecycle_live.py")
        case = module.LifecycleLiveTests("test_root_and_grandchild_are_members_of_the_exact_same_job")
        case.windows = self.windows(exited=True)
        case.observations = [(17, dict(self.expected))]
        case.evidence = mock.Mock()
        case.confirm_observed_exits()
        record = case.evidence.call_args.args[1]
        self.assertEqual(record["exits"][0]["exit_code"], 93)
        self.assertEqual(record["failures"], [])

    def idle_predicate(self, stats, pid, signaled=False):
        tree = ast.parse((Path(PRODUCT_ROOT) / "tests/managed/test_lifecycle_live.py").read_bytes())
        method = next(n for n in ast.walk(tree) if isinstance(n, ast.FunctionDef) and n.name == "test_empty_polls_without_execution_budget_cannot_idle_expire_or_write_packets")
        call = next(n for n in ast.walk(method) if isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute) and n.func.attr == "until")
        predicate = eval(compile(ast.Expression(call.args[0]), "<actual-idle-admission-predicate>", "eval"),
                         {"job": SimpleNamespace(accounting=lambda: stats),
                          "process": SimpleNamespace(pid=pid, wait=lambda timeout_ms=0: signaled), "f": self.f})
        return predicate()

    def test_actual_idle_population_does_not_require_singleton_job(self):
        self.assertIsNotNone(IDLE_RECEIPT)
        pids = [row["pid"] for row in IDLE_EVENTS if row["message"] == 6]
        self.assertEqual(len(pids), 2)
        self.assertTrue(self.idle_predicate({"active": len(pids), "active_pids": pids, "zero_seen": False}, IDLE_RECEIPT["pid"]))

    def test_idle_admission_rejects_missing_root_zero_or_signaled_root(self):
        pid = IDLE_RECEIPT["pid"]
        for stats, signaled in (({"active": 0, "active_pids": [], "zero_seen": True}, False),
                                ({"active": 1, "active_pids": [pid + 1], "zero_seen": False}, False),
                                ({"active": 1, "active_pids": [pid], "zero_seen": False}, True)):
            with self.subTest(stats=stats, signaled=signaled):
                self.assertFalse(self.idle_predicate(stats, pid, signaled))
