"""Mock-only ownership tests. No Windows process/Job is created by this suite."""
import copy
import importlib
import json
import os
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))
win = importlib.import_module("godot_win32")
witness = importlib.import_module("godot_witness")


class ManualThread:
    def __init__(self, **kwargs):
        self.target = kwargs["target"]

    def start(self):
        pass

    def join(self, timeout=None):
        pass

    def is_alive(self):
        return False


class FakeWindows:
    def __init__(self):
        self.calls = []
        self.closed = []
        self.events = []
        self.signaled = set()
        self.identities = {}
        self.codes = {}
        self.next_handle = 10
        self.member = True
        self.assign_error = False
        self.create_error_at = None
        self.creates = 0
        self.resume_error_at = None
        self.active = 0
        self.clock = 0.0
        self.auto_ack = True
        self.observer_argv = None
        self.on_observer_wait = None
        self.ack_mutator = None

    def create_job(self):
        self.calls.append(("job", "unnamed", "kill-on-close", "no-breakaway"))
        return 1, 2

    def create_suspended(self, argv, *, cwd, stdin, stdout, stderr,
                         environment=None, inherited_handles=()):
        self.creates += 1
        self.calls.append(("create", tuple(argv), tuple(inherited_handles)))
        if self.creates == self.create_error_at:
            raise OSError("injected create failure")
        handle = self.next_handle
        self.next_handle += 2
        self.identities[handle] = {"pid": handle + 100, "creation_time": 900 + handle,
                                   "image": str(Path(cwd) / "python.exe")}
        self.codes[handle] = 0
        if handle == 12:
            self.observer_argv = list(argv)
        return win.OwnedProcess(handle, handle + 100, handle + 1, api=self)

    def identity(self, handle):
        self.calls.append(("identity", handle))
        return dict(self.identities[handle])

    def current_identity(self):
        self.calls.append(("current-identity", 12))
        return dict(self.identities[12])

    def write_ack(self):
        # Use the REAL product witness producer on the real pinned context
        # supplied by dispatch, substituting only OS observations.
        def argument(flag):
            return self.observer_argv[self.observer_argv.index(flag) + 1]

        source = {"path": argument("--context-path"), "bytes": int(argument("--context-bytes")),
                  "sha256": argument("--context-sha256")}
        expected = {"pid": int(argument("--target-pid")),
                    "creation_time": int(argument("--target-creation")),
                    "image": argument("--target-image")}
        path = Path(argument("--admission-output"))
        witness.admit_inherited_handle(self, int(argument("--target-handle")), expected,
                                       context_source=source, admission_path=path)
        if self.ack_mutator is not None:
            row = json.loads(path.read_bytes())
            self.ack_mutator(row)
            # Deliberate adversarial file corruption, not the normal producer.
            path.write_text(json.dumps(row), encoding="utf-8")

    def resume(self, thread):
        self.calls.append(("resume", thread))
        if thread == self.resume_error_at:
            raise OSError("injected resume failure")
        if thread == 13 and self.auto_ack:
            self.write_ack()

    def assign(self, job, handle):
        self.calls.append(("assign", job, handle))
        if self.assign_error:
            raise OSError("injected assignment failure")

    def in_job(self, handle, job):
        self.calls.append(("member", job, handle))
        return self.member

    def wait(self, handle, timeout_ms):
        self.calls.append(("wait", handle, timeout_ms))
        if handle == 12 and timeout_ms:
            self.clock += timeout_ms / 1000
            if self.on_observer_wait is not None:
                self.on_observer_wait()
        return handle in self.signaled

    def exit_code(self, handle):
        self.calls.append(("code", handle))
        return self.codes[handle]

    def close(self, handle):
        self.calls.append(("close", handle))
        self.closed.append(handle)

    def terminate_process(self, handle, code):
        self.calls.append(("terminate-process", handle, code))
        self.signaled.add(handle)

    def terminate_job(self, job, code):
        self.calls.append(("terminate-job", job, code))

    def duplicate_query(self, handle):
        self.calls.append(("duplicate-query", handle, win.QUERY_SYNCHRONIZE))
        self.identities[80] = dict(self.identities[handle])
        return 80

    def set_inherit(self, handle, inherit):
        self.calls.append(("inherit", handle, inherit))

    def next_completion(self, port, timeout_ms):
        return self.events.pop(0) if self.events else None

    def accounting(self, job):
        return {"user": 0, "kernel": 0, "period_user": 0, "period_kernel": 0,
                "faults": 0, "total": 2, "active": self.active, "terminated": 0}

    def active_pids(self, job):
        return [123] if self.active else []


class OwnershipTests(unittest.TestCase):
    def setUp(self):
        root = os.environ.get("BGS_SCENE_TEST_ROOT")
        if not root or not Path(root).is_absolute() or not Path(root).is_dir():
            self.fail("BGS_SCENE_TEST_ROOT must name the explicit owned test directory")
        self.temp = tempfile.TemporaryDirectory(prefix="win32-unit-", dir=root)
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.api = FakeWindows()
        self.api_patch = patch.object(win, "_api", return_value=self.api)
        self.api_patch.start()
        self.addCleanup(self.api_patch.stop)
        self.thread_patch = patch.object(win.threading, "Thread", ManualThread)
        self.thread_patch.start()
        self.addCleanup(self.thread_patch.stop)
        self.clock_patch = patch.object(win.time, "monotonic", side_effect=lambda: self.api.clock)
        self.clock_patch.start()
        self.addCleanup(self.clock_patch.stop)

    def owner(self):
        result = win.JobOwner(self.root / "events.jsonl")
        self.addCleanup(result.close)
        return result

    def test_owned_handle_wait_exit_259_and_close_once(self):
        p = self.api.create_suspended(["python"], cwd=self.root, stdin=None,
                                      stdout=None, stderr=None)
        self.assertEqual(p.identity()["pid"], p.pid)
        self.assertIsNone(p.exit_code())
        self.api.signaled.add(10)
        self.api.codes[10] = 259
        self.assertTrue(p.wait())
        self.assertEqual(p.exit_code(), 259)
        with self.assertRaises(TypeError):
            copy.copy(p)
        with self.assertRaises(TypeError):
            copy.deepcopy(p)
        p.close()
        p.close()
        self.assertEqual(self.api.closed.count(10), 1)
        self.assertEqual(self.api.closed.count(11), 1)
        with self.assertRaises(RuntimeError):
            p.identity()

    def test_specific_job_membership_precedes_resume(self):
        job = self.owner()
        p = job.spawn(["native"], cwd=self.root, stdin=None, stdout=None, stderr=None)
        self.addCleanup(p.close)
        names = [call[0] for call in self.api.calls]
        self.assertLess(names.index("assign"), names.index("member"))
        self.assertLess(names.index("member"), names.index("resume"))
        self.assertIn(("member", 1, 10), self.api.calls)

    def test_assignment_or_membership_failure_never_resumes(self):
        job = self.owner()
        for assignment_fails in (True, False):
            self.api.calls.clear()
            self.api.assign_error = assignment_fails
            self.api.member = False
            with self.assertRaises((OSError, RuntimeError)):
                job.spawn(["native"], cwd=self.root, stdin=None, stdout=None, stderr=None)
            self.assertFalse(any(c[0] == "resume" for c in self.api.calls))
            killed = [c for c in self.api.calls if c[0] == "terminate-process"]
            self.assertEqual(len(killed), 1)
            self.assertFalse(any(c[0] == "terminate-job" for c in self.api.calls))

    def test_idle_is_not_an_event_and_empty_journal_survives(self):
        job = self.owner()
        for _ in range(20):
            job._drain_once(0)
        self.assertEqual(job.poll(0), [])
        facts = job.accounting()
        self.assertEqual(facts["journal"]["packet_count"], 0)
        self.assertEqual((self.root / "events.jsonl").read_bytes(), b"")
        self.assertEqual(facts["journal"]["sha256"],
                         "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")

    def test_continuous_journal_has_no_lifetime_packet_cap(self):
        job = self.owner()
        for i in range(900):
            self.api.events.append({"message": 6, "key": 1, "pid": i + 1})
            job._drain_once(0)
        rows = [json.loads(x) for x in (self.root / "events.jsonl").read_text().splitlines()]
        self.assertEqual(len(rows), 900)
        self.assertEqual([r["sequence"] for r in rows], list(range(900)))
        self.assertLessEqual(len(job.poll(0)), 256)
        self.assertEqual(job.accounting()["journal"]["packet_count"], 900)

    def test_root_exit_does_not_synthesize_job_zero(self):
        job = self.owner()
        self.api.active = 1
        self.api.events.append({"message": 7, "key": 1, "pid": 110})
        job._drain_once(0)
        self.assertEqual(job.accounting()["active"], 1)
        self.assertFalse(job.accounting()["zero_seen"])
        job.terminate_owned(123)
        self.api.events.append({"message": 4, "key": 1, "pid": None})
        job._drain_once(0)
        self.assertTrue(job.accounting()["zero_seen"])
        self.assertTrue(job.accounting()["forced_cleanup"])
        self.api.active = 0

    def test_wrong_iocp_key_is_not_accepted(self):
        job = self.owner()
        self.api.events.append({"message": 6, "key": 9, "pid": 1})
        with self.assertRaises(RuntimeError):
            job._drain_once(0)

    def test_stop_drains_real_queued_tail_before_releasing_port(self):
        job = self.owner()
        self.api.events.extend([{"message": 6, "key": 1, "pid": 77},
                                {"message": 4, "key": 1, "pid": None}])
        job._stop.set()
        job._thread.target()
        self.assertEqual([row["message"] for row in job.poll(0)], [6, 4])
        self.assertTrue(job.accounting()["zero_seen"])

    def test_drain_error_is_not_reported_as_successful_idle(self):
        job = self.owner()
        self.api.events.append({"message": 6, "key": 99, "pid": 77})
        job._thread.target()
        with self.assertRaises(RuntimeError):
            job.poll(0)
        with self.assertRaises(RuntimeError):
            job.accounting()
        with self.assertRaises(RuntimeError):
            job.close()
        self.assertEqual(self.api.closed.count(1), 1)
        self.assertEqual(self.api.closed.count(2), 1)

    def test_drain_thread_start_failure_releases_new_job_and_port(self):
        with patch.object(ManualThread, "start", side_effect=RuntimeError("injected thread failure")):
            with self.assertRaises(RuntimeError):
                win.JobOwner(self.root / "failed-events.jsonl")
        self.assertEqual(self.api.closed.count(1), 1)
        self.assertEqual(self.api.closed.count(2), 1)

    def dispatch(self, **kwargs):
        return win.dispatch_manager(["python", "manager.py"], ["python", "witness.py"],
                                    cwd=self.root, log_root=self.root,
                                    admission_path=self.root / "admission.json",
                                    context={"session_id": "unit", "request_pin": {"sha256": "a" * 64}},
                                    **kwargs)

    def test_admission_complete_before_manager_resume(self):
        resume = self.api.resume

        def inspect(thread):
            if thread == 11:
                admission = json.loads((self.root / "admission.json").read_bytes())
                self.assertEqual(admission["manager"]["pid"], 110)
                self.assertEqual(admission["witness"]["pid"], 112)
                self.assertEqual(admission["binding"]["access_mask"], 0x101000)
                ack = win.validated_witness_admission(admission, admission["manager"],
                                                      context=admission["context"])
                self.assertEqual(ack["witness"]["creation_time"], 912)
                self.assertIn(("inherit", 80, False), self.api.calls)
            resume(thread)

        self.api.resume = inspect
        result = self.dispatch()
        self.assertEqual(result["state"], "DISPATCHED")
        creates = [c for c in self.api.calls if c[0] == "create"]
        self.assertEqual(creates[0][2], ())
        self.assertEqual(creates[1][2], (80,))
        self.assertIn("--target-creation", creates[1][1])
        self.assertIn("--target-image", creates[1][1])
        self.assertEqual(result["admission_timeout"], {"effective_ms": 30000, "origin": "default"})
        for path in result["logs"].values():
            self.assertEqual(Path(path).read_bytes(), b"")
        self.assertNotIn(("terminate-process", 10, win.ABORTED_BEFORE_RESUME), self.api.calls)
        for handle in (10, 11, 12, 13, 80):
            self.assertEqual(self.api.closed.count(handle), 1)

    def test_witness_creation_failure_blocks_manager(self):
        self.api.create_error_at = 2
        with self.assertRaises(OSError):
            self.dispatch()
        self.assertFalse((self.root / "admission.json").exists())
        self.assertNotIn(("resume", 11), self.api.calls)
        self.assertIn(("terminate-process", 10, win.ABORTED_BEFORE_RESUME), self.api.calls)

    def test_delayed_witness_init_failure_without_ack_never_releases_manager(self):
        self.api.auto_ack = False
        original_wait = self.api.wait

        def delayed_failure(handle, timeout_ms):
            if handle == 12 and timeout_ms > 0:
                self.api.signaled.add(12)
                self.api.codes[12] = 1
            return original_wait(handle, timeout_ms)

        self.api.wait = delayed_failure
        with self.assertRaises((RuntimeError, TimeoutError)):
            self.dispatch()
        self.assertNotIn(("resume", 11), self.api.calls)
        self.assertFalse((self.root / "admission.json").exists())
        self.assertTrue({10, 12}.issubset(self.api.signaled))

    def test_ack_timeout_cleans_original_manager_and_running_witness(self):
        self.api.auto_ack = False
        with self.assertRaises(TimeoutError):
            self.dispatch(admission_timeout_ms=7, admission_timeout_origin="request")
        self.assertNotIn(("resume", 11), self.api.calls)
        self.assertFalse((self.root / "admission.json").exists())
        for handle in (10, 12):
            self.assertIn(("terminate-process", handle, win.ABORTED_BEFORE_RESUME), self.api.calls)
            self.assertIn(handle, self.api.signaled)
            self.assertEqual(self.api.closed.count(handle), 1)
        self.assertAlmostEqual(self.api.clock, 0.007)
        self.assertFalse(any(call[0] in ("open", "terminate-job") for call in self.api.calls))

    def test_delayed_actual_producer_ack_precedes_manager_resume(self):
        self.api.auto_ack = False
        self.api.on_observer_wait = self.api.write_ack
        result = self.dispatch(admission_timeout_ms=80, admission_timeout_origin="request")
        self.assertEqual(result["admission_timeout"], {"effective_ms": 80, "origin": "request"})
        self.assertGreater(self.api.clock, 0)
        self.assertIn(("resume", 11), self.api.calls)
        self.assertEqual(win.validated_witness_admission(result, result["manager"],
                         context=result["context"])["state"], "ADMITTED")

    def test_ack_at_expired_deadline_is_not_admission(self):
        self.api.auto_ack = False
        self.api.on_observer_wait = self.api.write_ack
        with self.assertRaises(TimeoutError):
            self.dispatch(admission_timeout_ms=7)
        self.assertTrue((self.root / "witness-admission.json").exists())
        self.assertFalse((self.root / "admission.json").exists())
        self.assertNotIn(("resume", 11), self.api.calls)
        self.assertTrue({10, 12}.issubset(self.api.signaled))

    def test_invalid_admission_budget_refused_before_creation(self):
        for value in (0, -1, True, None, 2.5):
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.dispatch(admission_timeout_ms=value)
        self.assertEqual(self.api.creates, 0)
        self.assertEqual(list(self.root.iterdir()), [])

    def test_bad_actual_ack_never_releases_manager(self):
        def mutate(row):
            row["context"]["request_pin"]["sha256"] = "b" * 64

        self.api.ack_mutator = mutate
        with self.assertRaises(ValueError):
            self.dispatch(admission_timeout_ms=7)
        self.assertNotIn(("resume", 11), self.api.calls)
        self.assertTrue({10, 12}.issubset(self.api.signaled))

    def test_shared_validator_rejects_ack_pin_tampering(self):
        result = self.dispatch()
        path = Path(result["witness_admission"]["path"])
        path.write_bytes(path.read_bytes() + b" ")
        with self.assertRaisesRegex(ValueError, "pin mismatch"):
            win.validated_witness_admission(result, result["manager"], context=result["context"])

    def test_shared_validator_rejects_changed_current_manager_and_context(self):
        result = self.dispatch()
        wrong_manager = dict(result["manager"], creation_time=999)
        for manager, context in ((wrong_manager, result["context"]),
                                 (result["manager"], {"session_id": "other"})):
            with self.subTest(manager=manager, context=context), self.assertRaises(ValueError):
                win.validated_witness_admission(result, manager, context=context)

    def test_shared_validator_rejects_wrong_actual_witness_or_permission_types(self):
        result = self.dispatch()
        path = Path(result["witness_admission"]["path"])
        actual = json.loads(path.read_bytes())
        for change in ("witness", "binding"):
            row = copy.deepcopy(actual)
            if change == "witness":
                row["witness"]["creation_time"] += 1
            else:
                row["binding"]["target_inheritance_disabled"] = 1
            path.write_text(json.dumps(row), encoding="utf-8")
            result["witness_admission"] = win._file_descriptor(path)
            with self.subTest(change=change), self.assertRaises(ValueError):
                win.validated_witness_admission(result, result["manager"], context=result["context"])

    def test_witness_disables_inheritance_and_validates_handle_before_ack(self):
        producer = witness.admit_inherited_handle

        def inspect(api, handle, expected, **kwargs):
            self.assertFalse(Path(kwargs["admission_path"]).exists())
            result = producer(api, handle, expected, **kwargs)
            identity_index = max(i for i, call in enumerate(api.calls) if call == ("identity", 80))
            inherit_index = max(i for i, call in enumerate(api.calls) if call == ("inherit", 80, False))
            self.assertLess(inherit_index, identity_index)
            self.assertEqual(result["witness"], api.identities[12])
            with self.assertRaises(FileExistsError):
                producer(api, handle, expected, **kwargs)
            return result

        with patch.object(witness, "admit_inherited_handle", side_effect=inspect):
            self.dispatch()

    def test_exclusive_publication_failure_does_not_resume_manager(self):
        original_publish = win.publish_new_json

        def injected(path, value):
            if Path(path).name == "admission.json":
                raise OSError("injected admission failure")
            return original_publish(path, value)

        with patch.object(win, "publish_new_json", side_effect=injected):
            with self.assertRaises(OSError):
                self.dispatch()
        self.assertNotIn(("resume", 11), self.api.calls)
        self.assertIn(("terminate-process", 10, win.ABORTED_BEFORE_RESUME), self.api.calls)
        self.assertIn(("terminate-process", 12, win.ABORTED_BEFORE_RESUME), self.api.calls)

    def test_witness_resume_failure_aborts_both_original_suspended_objects(self):
        self.api.resume_error_at = 13
        with self.assertRaises(OSError):
            self.dispatch()
        self.assertNotIn(("resume", 11), self.api.calls)
        self.assertFalse((self.root / "admission.json").exists())
        for handle in (10, 12):
            self.assertIn(("terminate-process", handle, win.ABORTED_BEFORE_RESUME), self.api.calls)
            self.assertEqual(self.api.closed.count(handle), 1)

    def test_manager_resume_failure_reports_error_not_a_success_receipt(self):
        self.api.resume_error_at = 11
        with self.assertRaises(OSError):
            self.dispatch()
        self.assertTrue((self.root / "admission.json").exists())
        self.assertIn(("terminate-process", 10, win.ABORTED_BEFORE_RESUME), self.api.calls)

    def test_preexisting_outputs_rejected_before_creation(self):
        (self.root / "admission.json").write_text("preserved")
        with self.assertRaises(FileExistsError):
            self.dispatch()
        self.assertEqual(self.api.creates, 0)
        self.assertEqual((self.root / "admission.json").read_text(), "preserved")

    def test_witness_uses_inherited_handle_only_and_accepts_real_nonzero_exit(self):
        p = self.api.create_suspended(["python"], cwd=self.root, stdin=None,
                                      stdout=None, stderr=None)
        expected = p.identity()
        self.api.signaled.add(10)
        self.api.codes[10] = 71
        result = witness.observe_handle(self.api, 10, expected)
        self.assertTrue(result["target_exit_verified"])
        self.assertEqual(result["exit_code"], 71)
        self.assertFalse(result["terminated_anything"])
        self.assertNotIn("open", [c[0] for c in self.api.calls])
        p.close()

    def test_witness_identity_mismatch_refused_before_wait(self):
        self.api.identities[80] = {"pid": 100, "creation_time": 123, "image": "wrong"}
        with self.assertRaises(RuntimeError):
            witness.observe_handle(self.api, 80, {"pid": 100, "creation_time": 124, "image": "wrong"})
        self.assertFalse(any(c[0] == "wait" for c in self.api.calls))

    def native_backend(self):
        # No WinDLL constructor, no real HANDLE: every kernel call is a mock.
        backend = object.__new__(win._Windows)
        backend.k = Mock()
        backend.k.CloseHandle.return_value = True
        backend.k.GetCurrentProcess.return_value = -1
        return backend

    def test_native_job_is_unnamed_kill_on_close_without_breakaway(self):
        backend = self.native_backend()
        backend.k.CreateJobObjectW.return_value = 501
        backend.k.CreateIoCompletionPort.return_value = 502
        configurations = []

        def configure(job, kind, pointer, size):
            if kind == 9:
                value = win.c.cast(pointer, win.c.POINTER(win._Extended)).contents
                configurations.append((job, kind, value.basic.flags))
            else:
                value = win.c.cast(pointer, win.c.POINTER(win._Association)).contents
                configurations.append((job, kind, value.key, value.port))
            return True

        backend.k.SetInformationJobObject.side_effect = configure
        self.assertEqual(backend.create_job(), (501, 502))
        backend.k.CreateJobObjectW.assert_called_once_with(None, None)
        self.assertEqual(configurations, [(501, 9, 0x2000), (501, 7, 1, 502)])

    def test_native_query_duplicate_reduces_access_not_same_access(self):
        backend = self.native_backend()

        def duplicate(source, handle, target, output, access, inherit, options):
            self.assertEqual((handle, access, inherit, options), (10, 0x101000, True, 0))
            win.c.cast(output, win.c.POINTER(win.w.HANDLE))[0] = 80
            return True

        backend.k.DuplicateHandle.side_effect = duplicate
        self.assertEqual(backend.duplicate_query(10), 80)

    def test_native_structure_layouts_match_windows_amd64(self):
        if win.c.sizeof(win.c.c_void_p) != 8 or os.name != "nt":
            self.skipTest("layout assertion is for the qualified Windows AMD64 host")
        self.assertEqual([win.c.sizeof(item) for item in
                          (win._Basic, win._Extended, win._Accounting, win._Association,
                           win._Startup, win._StartupEx, win._ProcessInfo)],
                         [64, 144, 48, 16, 104, 112, 24])

    def test_native_create_inherits_only_allowlist_and_returns_original_handles(self):
        backend = self.native_backend()
        handles_seen = []
        flags_seen = []

        def initialize(storage, count, flags, size):
            win.c.cast(size, win.c.POINTER(win.c.c_size_t))[0] = 64
            return storage is not None

        def update(storage, flags, key, values, size, old, returned):
            count = size // win.c.sizeof(win.w.HANDLE)
            handles_seen.extend(win.c.cast(values, win.c.POINTER(win.w.HANDLE))[:count])
            self.assertEqual(key, 0x20002)
            return True

        def duplicate(source, handle, target, output, access, inherit, options):
            self.assertEqual((access, inherit, options), (0, True, 2))
            win.c.cast(output, win.c.POINTER(win.w.HANDLE))[0] = handle + 100
            return True

        def create(app, command, psa, tsa, inherit, flags, env, cwd, startup, info):
            flags_seen.append(flags)
            self.assertTrue(inherit)
            value = win.c.cast(info, win.c.POINTER(win._ProcessInfo)).contents
            value.process, value.thread, value.pid = 601, 602, 701
            return True

        backend.k.InitializeProcThreadAttributeList.side_effect = initialize
        backend.k.UpdateProcThreadAttribute.side_effect = update
        backend.k.DuplicateHandle.side_effect = duplicate
        backend.k.CreateProcessW.side_effect = create
        streams = [SimpleNamespace(fileno=lambda fd=fd: fd) for fd in (31, 32, 33)]
        with patch("msvcrt.get_osfhandle", side_effect=lambda fd: fd):
            child = backend.create_suspended(["python", "a b.py"], cwd=self.root,
                                             stdin=streams[0], stdout=streams[1], stderr=streams[2],
                                             inherited_handles=(80,))
        self.assertEqual(handles_seen, [131, 132, 133, 80])
        self.assertEqual(flags_seen, [0x08080404])
        self.assertEqual(child.pid, 701)
        self.assertEqual(child._handle, 601)
        self.assertEqual(child._thread, 602)
        self.assertEqual([call.args[0] for call in backend.k.CloseHandle.call_args_list], [133, 132, 131])
        child.close()

    def test_witness_main_publishes_failure_and_closes_inherited_handle(self):
        self.api.identities[80] = {"pid": 100, "creation_time": 123, "image": "python.exe"}
        output = self.root / "witness.json"
        context_path = self.root / "witness-context.json"
        win.publish_new_json(context_path, {"schema": "bgs-scene-managed-witness-context/v1",
                                           "manager": self.api.identities[80], "context": {"session_id": "unit"}})
        source = win._file_descriptor(context_path)
        with patch.object(witness, "_api", return_value=self.api):
            code = witness.main(["--target-handle", "80", "--target-pid", "100",
                                 "--target-creation", "124", "--target-image", "python.exe",
                                 "--output", str(output), "--context-path", str(context_path),
                                 "--context-bytes", str(source["bytes"]), "--context-sha256", source["sha256"],
                                 "--admission-output", str(self.root / "witness-admission.json")])
        self.assertEqual(code, 1)
        result = json.loads(output.read_bytes())
        self.assertFalse(result["target_exit_verified"])
        self.assertIsNone(result["exit_code"])
        self.assertEqual(self.api.closed.count(80), 1)
        self.assertFalse((self.root / "witness-admission.json").exists())

    def test_witness_main_actual_ack_is_published_before_exit_wait(self):
        manager = {"pid": 100, "creation_time": 123, "image": "python.exe"}
        self.api.identities[80] = manager
        self.api.identities[12] = {"pid": 112, "creation_time": 912, "image": "python.exe"}
        self.api.signaled.add(80)
        self.api.codes[80] = 71
        output = self.root / "witness.json"
        ack_path = self.root / "witness-admission.json"
        context_path = self.root / "witness-context.json"
        context = {"session_id": "unit", "request_pin": {"sha256": "a" * 64}}
        win.publish_new_json(context_path, {"schema": "bgs-scene-managed-witness-context/v1",
                                           "manager": manager, "context": context})
        source = win._file_descriptor(context_path)
        original_wait = self.api.wait

        def inspect_wait(handle, timeout_ms):
            if handle == 80 and timeout_ms == win.INFINITE:
                ack = json.loads(ack_path.read_bytes())
                self.assertEqual(ack["manager"], manager)
                self.assertEqual(ack["witness"], self.api.identities[12])
                self.assertEqual(ack["context"], context)
                self.assertIn(("inherit", 80, False), self.api.calls)
            return original_wait(handle, timeout_ms)

        self.api.wait = inspect_wait
        with patch.object(witness, "_api", return_value=self.api):
            code = witness.main(["--target-handle", "80", "--target-pid", "100",
                                 "--target-creation", "123", "--target-image", "python.exe",
                                 "--output", str(output), "--context-path", str(context_path),
                                 "--context-bytes", str(source["bytes"]), "--context-sha256", source["sha256"],
                                 "--admission-output", str(ack_path)])
        self.assertEqual(code, 0)
        result = json.loads(output.read_bytes())
        self.assertTrue(result["target_exit_verified"])
        self.assertEqual(result["exit_code"], 71)
        self.assertEqual(self.api.closed.count(80), 1)

    def test_complete_json_publication_refuses_overwrite(self):
        path = self.root / "complete.json"
        win.publish_new_json(path, {"value": [1, 2]})
        original = path.read_bytes()
        with self.assertRaises(FileExistsError):
            win.publish_new_json(path, {"value": [3]})
        self.assertEqual(path.read_bytes(), original)
        self.assertFalse(list(self.root.glob("*.writing")))


class RetainedIdentityTests(unittest.TestCase):
    """Exercise the real ctypes wrapper with the OS call boundary substituted.

    Unlike FakeWindows.identity, these mocks write the actual DWORD/FILETIME
    outputs consumed by _Windows.identity. No WinDLL or real HANDLE is used.
    """

    def setUp(self):
        self.backend = object.__new__(win._Windows)
        self.kernel = self.backend.k = Mock(spec=["GetProcessId", "GetProcessTimes",
            "QueryFullProcessImageNameW", "WaitForSingleObject", "GetExitCodeProcess", "CloseHandle"])
        self.state = {"pid": 101, "creation_time": 134394385675115979,
                      "image": "qualified-runtime.exe", "signaled": False,
                      "exit_code": 0, "image_error": None, "coordinate_error": None,
                      "times_error": None, "wait_error": None, "exit_error": None,
                      "exit_during_image": False}
        self.last_error = 0
        self.trace = []

        def error_factory(code):
            error = OSError(code, "mock Win32 observation failure")
            error.winerror = code
            return error

        patcher = patch.object(win.c, "get_last_error", side_effect=lambda: self.last_error)
        patcher.start()
        self.addCleanup(patcher.stop)
        patcher = patch.object(win.c, "WinError", side_effect=error_factory)
        patcher.start()
        self.addCleanup(patcher.stop)

        def pid(handle):
            self.trace.append(("GetProcessId", handle))
            self.last_error = self.state["coordinate_error"] or 0
            return 0 if self.state["coordinate_error"] else self.state["pid"]

        def times(handle, creation, exit_time, kernel, user):
            self.trace.append(("GetProcessTimes", handle))
            self.last_error = self.state["times_error"] or 0
            value = win.c.cast(creation, win.c.POINTER(win.w.FILETIME)).contents
            value.dwLowDateTime = self.state["creation_time"] & 0xFFFFFFFF
            value.dwHighDateTime = self.state["creation_time"] >> 32
            return not self.state["times_error"]

        def image(handle, flags, buffer, size):
            self.trace.append(("QueryFullProcessImageNameW", handle))
            if self.state["exit_during_image"]:
                self.state["signaled"] = True
            self.last_error = self.state["image_error"] or 0
            if self.state["image_error"]:
                return False
            buffer.value = self.state["image"]
            win.c.cast(size, win.c.POINTER(win.w.DWORD))[0] = len(self.state["image"])
            return True

        def wait(handle, timeout):
            self.trace.append(("WaitForSingleObject", handle, timeout))
            self.last_error = self.state["wait_error"] or 0
            if self.state["wait_error"]:
                return win.INFINITE
            return 0 if self.state["signaled"] else 258

        def code(handle, output):
            self.trace.append(("GetExitCodeProcess", handle))
            self.last_error = self.state["exit_error"] or 0
            win.c.cast(output, win.c.POINTER(win.w.DWORD))[0] = self.state["exit_code"]
            return not self.state["exit_error"]

        self.kernel.GetProcessId.side_effect = pid
        self.kernel.GetProcessTimes.side_effect = times
        self.kernel.QueryFullProcessImageNameW.side_effect = image
        self.kernel.WaitForSingleObject.side_effect = wait
        self.kernel.GetExitCodeProcess.side_effect = code
        self.kernel.CloseHandle.return_value = True
        self.process = win.OwnedProcess(601, self.state["pid"], api=self.backend)
        self.addCleanup(self.process.close)

    def capture(self):
        value = self.process.identity()
        self.assertEqual(set(value), {"pid", "creation_time", "image"})
        return value

    def test_signaled_root_retains_captured_image_when_query_is_unavailable(self):
        original = self.capture()
        self.state.update(signaled=True, image_error=31)
        self.trace.clear()
        self.assertTrue(self.process.wait())
        self.assertEqual(self.process.identity(), original)
        self.assertEqual(self.process.exit_code(), 0)
        names = [row[0] for row in self.trace]
        for name in ("WaitForSingleObject", "GetProcessId", "GetProcessTimes", "GetExitCodeProcess"):
            self.assertIn(name, names)
        self.assertTrue(all(row[1] == 601 for row in self.trace))
        self.assertNotIn("QueryFullProcessImageNameW", names)

    def test_alive_image_query_failure_is_not_silently_accepted(self):
        self.capture()
        self.state["image_error"] = 31
        with self.assertRaises(OSError) as caught:
            self.process.identity()
        self.assertEqual(caught.exception.winerror, 31)
        self.assertNotIn("GetExitCodeProcess", [row[0] for row in self.trace])

    def test_exit_race_during_image_failure_requires_fresh_coordinates_and_exit(self):
        original = self.capture()
        self.trace.clear()
        self.state.update(image_error=31, exit_during_image=True, exit_code=124)
        self.assertEqual(self.process.identity(), original)
        self.assertEqual(self.process.exit_code(), 124)
        names = [row[0] for row in self.trace]
        failed_image = names.index("QueryFullProcessImageNameW")
        for name in ("WaitForSingleObject", "GetProcessId", "GetProcessTimes", "GetExitCodeProcess"):
            self.assertIn(name, names[failed_image + 1:])

    def test_terminal_observation_names_historical_image_and_actual_exit_code(self):
        self.capture()
        for code in (0, 71, 124, 259, 0xE001):
            with self.subTest(code=code):
                self.state.update(signaled=True, image_error=31, exit_code=code)
                value = self.process.identity_observation()
                self.assertTrue(value["signaled"])
                self.assertEqual(value["exit_code"], code)
                self.assertEqual(value["image_source"], "initial_successful_query_on_retained_handle")
                self.assertFalse(value["image_queried_this_observation"])
                self.assertEqual(self.process.exit_code(), code)

    def test_alive_observation_still_requires_actual_matching_image(self):
        self.capture()
        value = self.process.identity_observation()
        self.assertFalse(value["signaled"])
        self.assertIsNone(value["exit_code"])
        self.assertTrue(value["image_queried_this_observation"])
        self.state["image"] = "different-runtime.exe"
        with self.assertRaises(RuntimeError):
            self.process.identity()

    def test_image_unavailable_without_original_capture_cannot_be_invented(self):
        for signaled in (False, True):
            self.state.update(signaled=signaled, image_error=31)
            with self.subTest(signaled=signaled), self.assertRaises(OSError):
                self.process.identity()

    def test_retained_pid_and_creation_mismatch_refused_even_after_signal(self):
        original = self.capture()
        self.state.update(signaled=True, image_error=31)
        for field in ("pid", "creation_time"):
            self.state[field] = original[field] + 1
            with self.subTest(field=field), self.assertRaises(RuntimeError):
                self.process.identity()
            self.state[field] = original[field]

    def test_exit_race_does_not_hide_changed_creation_coordinates(self):
        self.capture()
        original_image = self.kernel.QueryFullProcessImageNameW.side_effect

        def race(*args):
            self.state["creation_time"] += 1
            return original_image(*args)

        self.kernel.QueryFullProcessImageNameW.side_effect = race
        self.state.update(image_error=31, exit_during_image=True)
        with self.assertRaises(RuntimeError):
            self.process.identity()

    def test_terminal_coordinate_wait_and_exit_query_failures_remain_errors(self):
        self.capture()
        self.state.update(signaled=True, image_error=31)
        for field in ("coordinate_error", "times_error", "wait_error", "exit_error"):
            self.state[field] = 6
            with self.subTest(field=field), self.assertRaises(OSError) as caught:
                self.process.identity()
            self.assertEqual(caught.exception.winerror, 6)
            self.state[field] = None

    def test_caller_cannot_mutate_original_image_capture(self):
        value = self.capture()
        original_image = value["image"]
        value["image"] = "caller-invented.exe"
        self.state.update(signaled=True, image_error=31)
        self.assertEqual(self.process.identity()["image"], original_image)

    def test_close_retires_image_capture_and_closed_wrapper_cannot_query(self):
        self.capture()
        self.process.close()
        self.trace.clear()
        with self.assertRaises(RuntimeError):
            self.process.identity()
        self.assertEqual(self.trace, [])
        # Even the same numeric value cannot borrow the retired image. This is
        # only a mock wrapper, not an OS reopen or process creation operation.
        self.state.update(signaled=True, image_error=31)
        replacement = win.OwnedProcess(601, self.state["pid"], api=self.backend)
        with self.assertRaises(OSError):
            replacement.identity()
        replacement.close()

    def test_witness_observe_contract_keeps_three_field_identity_after_root_exit(self):
        original = self.capture()
        self.state.update(signaled=True, image_error=31, exit_code=71)
        value = witness.observe_handle(self.backend, 601, original)
        self.assertEqual(value["target"], original)
        self.assertTrue(value["target_exit_verified"])
        self.assertEqual(value["exit_code"], 71)
        self.assertFalse(value["terminated_anything"])

    def test_actual_host_retained_state_survives_exited_root_image_unavailability(self):
        host = importlib.import_module("godot_host")
        original = self.capture()
        self.state.update(signaled=True, image_error=31, exit_code=0)
        value = host.retained_state(self.process)
        self.assertEqual(value["identity"], original)
        self.assertTrue(value["signaled"])
        self.assertEqual(value["exit_code"], 0)

    def test_actual_host_teardown_winerror5_before_signal_does_not_mask_exit(self):
        host = importlib.import_module("godot_host")
        original = self.capture()
        self.trace.clear()
        self.state.update(signaled=False, image_error=5)
        job = Mock(spec=["poll", "accounting", "terminate_owned"])

        def poll(*, timeout_ms):
            if job.poll.call_count == 1:
                self.assertFalse(self.state["signaled"])
                return [{"message": 7, "key": 1, "pid": 999}]
            self.state["signaled"] = True
            return [{"message": 4, "key": 1, "pid": None}]

        def accounting():
            zero = self.state["signaled"]
            return {"active": 0 if zero else 1, "zero_seen": zero,
                    "journal": {"packet_count": job.poll.call_count}}

        job.poll.side_effect = poll
        job.accounting.side_effect = accounting
        states = []
        final = host.supervise(job, self.process, {"budget_ms": None, "terminate_owned_on_expiry": False},
                               states.append, clock=lambda: 0)
        self.assertEqual(states[0]["root"]["identity"], original)
        self.assertFalse(states[0]["root"]["signaled"])
        self.assertIsNone(states[0]["root"]["exit_code"])
        self.assertFalse(states[0]["job_zero_observed"])
        self.assertEqual(final["root"]["identity"], original)
        self.assertTrue(final["root"]["signaled"])
        self.assertEqual(final["root"]["exit_code"], 0)
        self.assertEqual(final["completion"], "natural_job_zero")
        self.assertEqual(self.trace, [("GetProcessId", 601), ("GetProcessTimes", 601),
                                      ("WaitForSingleObject", 601, 0),
                                      ("GetProcessId", 601), ("GetProcessTimes", 601),
                                      ("WaitForSingleObject", 601, 0), ("GetExitCodeProcess", 601)])
        job.terminate_owned.assert_not_called()

    def test_actual_host_retained_requires_original_identity(self):
        host = importlib.import_module("godot_host")
        self.trace.clear()
        with self.assertRaisesRegex(RuntimeError, "initial.*identity"):
            host.retained_state(self.process)
        self.assertNotIn("QueryFullProcessImageNameW", [row[0] for row in self.trace])

    def test_actual_host_retained_rejects_pid_or_creation_filetime_drift(self):
        host = importlib.import_module("godot_host")
        original = self.capture()
        for signaled in (False, True):
            self.state.update(signaled=signaled, image_error=5)
            for field in ("pid", "creation_time"):
                with self.subTest(signaled=signaled, field=field):
                    self.trace.clear()
                    self.state[field] = original[field] + 1
                    with self.assertRaisesRegex(RuntimeError, "PID/creation.*mismatch"):
                        host.retained_state(self.process)
                    self.assertNotIn("QueryFullProcessImageNameW", [row[0] for row in self.trace])
                    self.assertNotIn("GetExitCodeProcess", [row[0] for row in self.trace])
                    self.state[field] = original[field]

    def test_actual_host_wait_coordinate_and_exit_code_access_failures_remain_errors(self):
        host = importlib.import_module("godot_host")
        self.capture()
        self.state.update(signaled=True, image_error=5)
        for field in ("coordinate_error", "times_error", "wait_error", "exit_error"):
            with self.subTest(field=field):
                self.state[field] = 5
                with self.assertRaises(OSError) as caught:
                    host.retained_state(self.process)
                self.assertEqual(caught.exception.winerror, 5)
                self.state[field] = None

    def test_actual_host_root_exit_still_waits_for_descendant_job_zero(self):
        host = importlib.import_module("godot_host")
        self.capture()
        state = {"polls": 0}
        job = Mock(spec=["poll", "accounting", "terminate_owned"])

        def poll(*, timeout_ms):
            self.assertEqual(timeout_ms, 100)
            state["polls"] += 1
            self.state.update(signaled=True, image_error=31)
            return [{"message": 7 if state["polls"] == 1 else 4, "key": 1,
                     "pid": self.state["pid"] if state["polls"] == 1 else None}]

        def accounting():
            zero = state["polls"] == 2
            return {"active": 0 if zero else 1, "zero_seen": zero, "forced_cleanup": False,
                    "journal": {"packet_count": state["polls"]}}

        job.poll.side_effect = poll
        job.accounting.side_effect = accounting
        states = []
        value = host.supervise(job, self.process, {"budget_ms": None, "terminate_owned_on_expiry": False},
                               states.append, clock=lambda: 0.0)
        self.assertEqual(state["polls"], 2)
        self.assertEqual(states[0]["phase"], "root_exited_descendants_pending")
        self.assertFalse(states[0]["job_zero_observed"])
        self.assertEqual(value["completion"], "natural_job_zero")
        self.assertEqual(value["root"]["exit_code"], 0)
        job.terminate_owned.assert_not_called()

    def test_actual_host_forced_root_exit_code_and_classification_are_unchanged(self):
        host = importlib.import_module("godot_host")
        self.capture()
        job = Mock(spec=["poll", "accounting", "terminate_owned"])

        def terminate(code):
            self.assertEqual(code, 124)
            self.state.update(signaled=True, image_error=31, exit_code=code)

        job.terminate_owned.side_effect = terminate
        job.poll.return_value = [{"message": 4, "key": 1, "pid": None}]
        job.accounting.return_value = {"active": 0, "zero_seen": True, "forced_cleanup": True,
                                       "journal": {"packet_count": 3}}
        value = host.supervise(job, self.process, {"budget_ms": 200, "terminate_owned_on_expiry": True},
                               lambda _: None, clock=lambda: 1.0, started_at=0.0)
        self.assertEqual(value["completion"], "forced_job_zero")
        self.assertEqual(value["cleanup_reason"], "execution_budget_expired")
        self.assertEqual(value["root"]["exit_code"], 124)
        job.terminate_owned.assert_called_once_with(124)


if __name__ == "__main__":
    unittest.main()
