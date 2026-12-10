"""SOURCE-only by default. Explicit CLI opts into actual Windows mechanism tests.

Main must provide --run-live --owned-root EXISTING_EMPTY_DIR --permission
"lifecycle-live:EXISTING_EMPTY_DIR". No discovery environment variable enables it.
No Godot acceptance is claimed by these Python fixture actors.
"""
from __future__ import annotations

import argparse
from contextlib import ExitStack, redirect_stdout
import ctypes
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock
import uuid


HERE = Path(__file__).resolve().parent
PRODUCT = HERE.parent.parent
if PRODUCT.name != "bgs-scene" or PRODUCT == Path(PRODUCT.anchor) or PRODUCT / "tests" / "managed" != HERE:
    raise RuntimeError("test source is not inside the expected product tree")
FIXTURE = HERE / "fixtures" / "lifecycle_fixture.py"
spec = importlib.util.spec_from_file_location("managed_live_fixture", FIXTURE)
f = importlib.util.module_from_spec(spec)
spec.loader.exec_module(f)
LIVE = None  # Only __main__ argument parsing may enable execution.


@unittest.skipUnless(os.name == "nt", "Windows live Job/HANDLE mechanism only")
class LifecycleLiveTests(unittest.TestCase):
    def setUp(self):
        if LIVE is None:
            self.skipTest("live execution disabled: explicit --run-live, --owned-root and root-bound --permission required")
        # Repeat the permission/path preflight before EACH case's first file side effect.
        parent = f.validate_root(LIVE.owned_root, LIVE.permission, PRODUCT)
        self.stack = ExitStack()
        self.addCleanup(self.stack.close)
        self.root = Path(self.stack.enter_context(tempfile.TemporaryDirectory(prefix="case-", dir=parent)))
        # Registered immediately after TemporaryDirectory, so raw records are
        # archived AFTER owned-process cleanup, BEFORE deleting the case tree.
        self.stack.callback(self.archive_case)
        self.observations = []
        self.stack.callback(self.confirm_observed_exits)
        self.nonce = uuid.uuid4().hex
        f.publish(self.root / "owner.json", {"nonce": self.nonce})
        (self.root / "tmp").mkdir()
        self.environment = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", TEMP=str(self.root / "tmp"), TMP=str(self.root / "tmp"), TMPDIR=str(self.root / "tmp"))
        self.windows = f.Windows()
        self.tap = f.ApiTap(self.windows)
        self.stack.callback(self.cleanup_created)
        self.stack.enter_context(self.tap.active())
        sys.path.insert(0, str(PRODUCT / "scripts"))
        self.stack.callback(sys.path.remove, str(PRODUCT / "scripts"))
        self.b = f.load_product(PRODUCT, "godot_win32")
        self.log = self.stack.enter_context((self.root / "stdio.log").open("xb"))

    def actor(self, role="leaf", prefix="actor"):
        return [sys.executable, "-B", str(FIXTURE), role, "--root", str(self.root), "--product-root", str(PRODUCT), "--nonce", self.nonce, "--permission", "lifecycle-live:" + str(self.root), "--prefix", prefix]

    def archive_case(self):
        destination = Path(LIVE.owned_root) / (self.id().split(".")[-1] + "-raw")
        destination.mkdir()
        manifest = []
        for source in sorted(self.root.rglob("*")):
            info = source.lstat()
            if source.is_symlink() or getattr(info, "st_file_attributes", 0) & 0x400:
                raise AssertionError("fixture produced an unexpected reparse artifact")
            if not source.is_file():
                continue
            self.assertLessEqual(info.st_size, 1024 * 1024, "unexpected large mechanism artifact")
            relative = source.relative_to(self.root)
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            raw = source.read_bytes()
            with target.open("xb") as stream:
                stream.write(raw)
            manifest.append({"path": relative.as_posix(), "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()})
        f.publish(destination / "artifact-manifest.json", manifest)

    def spawn(self, job, role="leaf", prefix="actor"):
        process = job.spawn(self.actor(role, prefix), cwd=self.root, stdin=subprocess.DEVNULL, stdout=self.log, stderr=self.log, environment=self.environment)
        self.stack.callback(process.close)
        return process

    def job(self):
        job = self.b.JobOwner(self.root / "job.jsonl")
        self.stack.callback(job.close)
        return job

    def receipt(self, name):
        value = f.until(lambda: f.json_when_ready(self.root / name))
        if name.endswith("-started.json"):
            handle = self.windows.k.OpenProcess(0x101000, False, value["pid"])
            self.assertTrue(handle, "retain query-only observation while fixture is alive")
            try:
                self.assertEqual(self.windows.identity(handle), value)
            except BaseException:
                self.windows.k.CloseHandle(handle)
                raise
            self.observations.append((handle, value))
        return value

    def confirm_observed_exits(self):
        # Runs after Job close / original-handle cleanup, before archival/removal.
        # These are independent readonly observations; never cleanup authority.
        failures = []
        exits = []
        for handle, identity in self.observations:
            try:
                f.until(lambda: self.windows.signaled(handle))
                exits.append(self.windows.observation(handle, identity))
            except Exception as error:
                failures.append({"identity": identity, "error": str(error)})
            finally:
                self.windows.k.CloseHandle(handle)
        self.evidence("observed-exits", {"identities": [identity for _, identity in self.observations], "exits": exits, "failures": failures})
        self.assertEqual(failures, [], "owned fixture residue: inspect retained observation receipts")

    def cleanup_created(self):
        try:
            self.tap.cleanup()
        finally:
            self.evidence("created-cleanup", {"exits": self.tap.cleanup_records})

    def evidence(self, name, value):
        # Evidence survives TemporaryDirectory teardown, but remains under the
        # explicitly admitted caller root. No per-run absolute paths in source.
        f.publish(Path(LIVE.owned_root) / (self.id().split(".")[-1] + "-" + name + ".json"), value)

    def test_root_and_grandchild_are_members_of_the_exact_same_job(self):
        job = self.job()
        root = self.spawn(job, "tree", "root")
        root_id = self.receipt("root-started.json")
        grandchild = self.receipt("grandchild-started.json")
        self.assertEqual(root.identity(), root_id)
        self.assertEqual(len(self.tap.jobs), 1, "actual CreateJobObjectW must be observed")
        self.assertTrue(self.tap.creation_flags)
        self.assertTrue(all(flags & 0x08000000 and flags & 4 and not flags & 0x01000000 for flags in self.tap.creation_flags), "hidden, suspended, non-breakaway creation required")
        # IsProcessInJob(NULL) only proves ANY Job membership. Use the exact
        # CreateJobObjectW handle here, independent of product metadata.
        with self.windows.observe(root_id) as root_handle:
            self.assertTrue(self.windows.in_job(root_handle, self.tap.jobs[0]))
        with self.windows.observe(grandchild) as handle:
            self.assertTrue(self.windows.in_job(handle, self.tap.jobs[0]))
            f.publish(self.root / "root-exit", {})
            f.until(lambda: root.wait(timeout_ms=0))
            self.assertEqual(root.exit_code(), 0)
            snapshot = job.accounting()
            self.assertGreater(snapshot["active"], 0)
            self.assertIn(grandchild["pid"], snapshot["active_pids"])
            self.assertFalse(snapshot["zero_seen"], "root exit must not synthesize JobZERO")
            self.assertFalse(self.windows.signaled(handle))
            self.evidence("root-exit-with-live-descendant", snapshot)
            f.publish(self.root / "release", {})
            f.until(lambda: self.windows.signaled(handle))
        f.until(lambda: job.accounting()["zero_seen"])
        final = job.accounting()
        self.assertEqual(final["active"], 0)
        self.assertFalse(final["forced_cleanup"])
        self.evidence("natural-final", final)

    def test_assignment_failure_never_resumes_marker_workload(self):
        job = self.job()
        self.tap.fail_assignment = True
        with self.assertRaises(Exception):
            self.spawn(job)
        self.assertGreater(self.tap.assignment_calls, 0, "fault injection must hit actual AssignProcessToJobObject")
        self.assertTrue(self.tap.created, "must exercise suspended creation, not earlier input rejection")
        for handle, _ in self.tap.created:
            f.until(lambda: self.windows.signaled(handle))
        self.assertFalse((self.root / "actor-started.json").exists())
        self.assertEqual(job.accounting()["active"], 0)
        self.evidence("failed-before-resume", {"assignment_calls": self.tap.assignment_calls, "created": [identity for _, identity in self.tap.created], "marker_exists": False})

    def dispatch(self, witness=None, admission=None):
        log_root = self.root / "dispatch"
        log_root.mkdir()
        return self.b.dispatch_manager(self.actor("manager", "manager"), witness or [sys.executable, "-B", str(PRODUCT / "scripts" / "godot_witness.py")], cwd=self.root, log_root=log_root, admission_path=admission or self.root / "admission.json", context={"test_nonce": self.nonce, "work_root": str(self.root)})

    def test_witness_creation_failure_never_resumes_manager(self):
        with self.assertRaises(Exception):
            self.dispatch([str(self.root / "nonexistent-witness.exe")])
        self.assertTrue(self.tap.created, "must reach suspended manager creation")
        for handle, _ in self.tap.created:
            f.until(lambda: self.windows.signaled(handle))
        self.assertFalse((self.root / "manager-started.json").exists())
        self.assertFalse((self.root / "root-started.json").exists())
        self.evidence("no-workload", {"created": [identity for _, identity in self.tap.created], "manager_marker": False})

    def test_existing_admission_cannot_resume_manager_or_overwrite_evidence(self):
        admission = self.root / "admission.json"
        f.publish(admission, {"sentinel": self.nonce})
        before = admission.read_bytes()
        with self.assertRaises(Exception):
            self.dispatch(admission=admission)
        for handle, _ in self.tap.created:
            f.until(lambda: self.windows.signaled(handle))
        self.assertEqual(admission.read_bytes(), before)
        self.assertFalse((self.root / "manager-started.json").exists())
        self.evidence("admission-refused", {"sha256": hashlib.sha256(before).hexdigest(), "manager_marker": False})

    def test_admission_publication_failure_after_witness_creation_still_never_resumes_manager(self):
        actual_publish = self.b.publish_new_json
        admission = self.root / "admission.json"

        def reject_admission(path, value):
            if Path(path) == admission:
                raise PermissionError("test injected admission publication failure")
            return actual_publish(path, value)

        with mock.patch.object(self.b, "publish_new_json", side_effect=reject_admission):
            with self.assertRaises(PermissionError):
                self.dispatch(admission=admission)
        self.assertEqual(len(self.tap.created), 2, "must exercise actual suspended manager AND witness")
        for handle, _ in self.tap.created:
            f.until(lambda: self.windows.signaled(handle))
        self.assertFalse(admission.exists())
        self.assertFalse((self.root / "manager-started.json").exists())
        self.evidence("post-creation-publication-refused", {"created": [identity for _, identity in self.tap.created], "manager_marker": False})

    def foreign_control(self):
        control = subprocess.Popen(self.actor(prefix="control"), cwd=self.root, stdin=subprocess.DEVNULL, stdout=self.log, stderr=self.log, env=self.environment, creationflags=subprocess.CREATE_NO_WINDOW)
        identity = self.windows.identity(int(control._handle))

        def cleanup():
            try:
                result = self.windows.kill_retained(int(control._handle), identity)
                control.wait(timeout=5)
                self.evidence("control-cleanup", result)
            finally:
                control._handle.Close()
        self.stack.callback(cleanup)
        self.assertEqual(self.receipt("control-started.json"), identity)
        return control, identity

    def test_manager_crash_kills_only_its_job_and_original_handle_witness_reports_failure(self):
        control, control_id = self.foreign_control()
        dispatch = self.dispatch()
        self.assertEqual(dispatch["state"], "DISPATCHED")
        self.assertEqual(f.read_json(self.root / "admission.json"), dispatch)
        self.assertTrue(dispatch["binding"]["same_preopened_handle"])
        self.assertFalse(dispatch["binding"]["termination_permitted"])
        self.assertEqual(dispatch["binding"]["access_mask"], 0x101000)
        self.assertEqual(self.receipt("manager-started.json"), dispatch["manager"])
        grandchild = self.receipt("grandchild-started.json")
        # This handle is the duplicate captured at CreateProcessW return, NOT
        # OpenProcess(savedPID). Only this created manager may be terminated.
        matches = [(h, i) for h, i in self.tap.created if i == dispatch["manager"]]
        self.assertEqual(len(matches), 1, "actual manager creation HANDLE required")
        with self.windows.observe(grandchild) as child:
            self.assertFalse(self.windows.signaled(child))
            self.windows.kill_retained(*matches[0], code=91)
            f.until(lambda: self.windows.signaled(child))
        witness = f.until(lambda: f.json_when_ready(Path(dispatch["witness_output"])))
        self.assertEqual(witness["state"], "exited")
        self.assertTrue(witness["target_exit_verified"])
        self.assertEqual(witness["target"], dispatch["manager"])
        self.assertEqual(witness["exit_code"], 91, "forced/crash exit cannot become natural child0")
        self.assertFalse(witness["terminated_anything"])
        self.assertFalse((self.root / "manager-final.json").exists())
        self.assertIsNone(control.poll(), "foreign-to-Job control must remain running")
        self.assertEqual(self.windows.identity(int(control._handle)), control_id)
        for handle, identity in self.tap.created:
            if identity == dispatch["witness"]:
                f.until(lambda: self.windows.signaled(handle))
        self.evidence("crash-witness", {"dispatch": dispatch, "witness": witness, "control_still_alive": control_id, "descendant_exited": grandchild})

    def test_fake_closed_handle_and_stale_creation_do_not_reopen_saved_pid(self):
        control, identity = self.foreign_control()
        for index, creation in enumerate((identity["creation_time"], identity["creation_time"] + 1)):
            case_root = self.root / ("bad-witness-" + str(index))
            case_root.mkdir()
            output = case_root / "witness.json"
            admission_output = case_root / "witness-admission.json"
            inherited = self.windows.w.HANDLE()
            startup = subprocess.STARTUPINFO()
            if index == 1:
                current = self.windows.k.GetCurrentProcess()
                self.assertTrue(self.windows.k.DuplicateHandle(current, int(control._handle), current, ctypes.byref(inherited), 0x101000, True, 0))
                startup.lpAttributeList = {"handle_list": [inherited.value]}
            # First: non-inherited fictitious handle with otherwise correct live
            # saved PID. Second: REAL inherited query HANDLE with stale creation.
            target = inherited.value if index == 1 else 0x7ffffffe
            argv = f.negative_witness_argv(self.b, case_root, identity, target, creation,
                context={"test_nonce": self.nonce, "work_root": str(self.root)})
            try:
                child = subprocess.Popen(argv, cwd=self.root, env=self.environment, stdin=subprocess.DEVNULL, stdout=self.log, stderr=self.log, startupinfo=startup, close_fds=True, creationflags=subprocess.CREATE_NO_WINDOW)
            finally:
                if inherited.value:
                    self.windows.k.CloseHandle(inherited)
            child_id = self.windows.identity(int(child._handle))
            try:
                f.until(lambda: self.windows.signaled(int(child._handle)))
                self.assertEqual(child.wait(timeout=1), 1, "argparse exit2 is not HANDLE-validation evidence")
                # Both negatives MUST publish the actual inherited-validation
                # failure receipt. Missing arguments/no receipt can never pass.
                result = f.read_json(output)
                self.assertEqual(result["state"], "observation_failed")
                self.assertEqual(result["authority"], "inherited-handle-observation-failed")
                self.assertEqual(result["target"], dict(identity, creation_time=creation))
                self.assertFalse(result["target_exit_verified"])
                self.assertIsNone(result["exit_code"])
                self.assertFalse(result["terminated_anything"])
                self.assertEqual(result["error"]["type"], "OSError" if index == 0 else "RuntimeError")
                self.assertFalse(admission_output.exists(), "rejected identity must not produce witness ACK")
                self.assertIsNone(control.poll())
                self.evidence("invalid-witness-" + str(index), result)
            finally:
                try:
                    result = self.windows.kill_retained(int(child._handle), child_id)
                    child.wait(timeout=1)
                    self.evidence("witness-cleanup-" + str(index), result)
                finally:
                    child._handle.Close()

    def host(self):
        return f.load_product(PRODUCT, "godot_host")

    def bounded_clock(self):
        begun = time.monotonic()

        def clock():
            if time.monotonic() - begun > 8:
                raise TimeoutError("test harness deadline; owned Job cleanup required")
            return time.monotonic()
        return clock

    def test_host_no_budget_survives_large_elapsed_and_root_exit_until_actual_job_zero(self):
        job = self.job()
        process = self.spawn(job, "tree", "root")
        self.receipt("grandchild-started.json")
        f.publish(self.root / "root-exit", {})
        f.until(lambda: process.wait(timeout_ms=0))
        states = []

        def publish(state):
            states.append(state)
            if state["phase"] == "root_exited_descendants_pending":
                self.assertGreater(state["accounting"]["active"], 0)
                self.assertFalse(state["forced_termination_requested"])
                f.publish(self.root / "release", {}) if not (self.root / "release").exists() else None

        bounded = self.bounded_clock()
        calls = 0

        def large_elapsed_clock():
            nonlocal calls
            bounded()
            calls += 1
            return calls * 86400.0  # injected duration, NOT a real-day longevity claim

        final = self.host().supervise(job, process, {"budget_ms": None, "terminate_owned_on_expiry": False}, publish, clock=large_elapsed_clock)
        self.assertTrue(any(s["phase"] == "root_exited_descendants_pending" for s in states))
        self.assertEqual(final["completion"], "natural_job_zero")
        self.assertTrue(final["job_zero_observed"])
        self.assertFalse(final["forced_termination_requested"])
        self.evidence("host-unbudgeted", {"states": states, "final": final, "clock": "injected large elapsed; real Job/HANDLE"})

    def test_host_finite_budget_without_cleanup_permission_leaves_owned_and_control_alive(self):
        control, _ = self.foreign_control()
        job = self.job()
        process = self.spawn(job)
        self.receipt("actor-started.json")
        with self.assertRaises(ValueError):
            self.host().supervise(job, process, {"budget_ms": 1, "terminate_owned_on_expiry": False}, lambda value: None, clock=self.bounded_clock())
        self.assertFalse(process.wait(timeout_ms=0))
        self.assertFalse(job.accounting()["forced_cleanup"])
        self.assertIsNone(control.poll())
        self.evidence("unauthorized-expiry", job.accounting())
        f.publish(self.root / "release", {})
        f.until(lambda: process.wait(timeout_ms=0))
        f.until(lambda: job.accounting()["zero_seen"])

    def test_host_explicit_budget_cleans_only_owned_job_and_returns_failure_classification(self):
        control, identity = self.foreign_control()
        job = self.job()
        process = self.spawn(job)
        self.receipt("actor-started.json")
        states = []
        final = self.host().supervise(job, process, {"budget_ms": 200, "terminate_owned_on_expiry": True}, states.append, clock=self.bounded_clock())
        self.assertEqual(final["completion"], "forced_job_zero")
        self.assertTrue(final["forced_termination_requested"])
        self.assertTrue(final["accounting"]["forced_cleanup"])
        self.assertTrue(final["job_zero_observed"])
        self.assertEqual(final["root"]["exit_code"], 124)
        self.assertIsNone(control.poll())
        self.assertEqual(self.windows.identity(int(control._handle)), identity)
        self.evidence("host-budget-failure-not-natural", {"states": states, "final": final, "control": identity})

    def test_start_rejects_unauthorized_budget_before_any_allocation_or_workload(self):
        managed = f.load_product(PRODUCT, "godot_managed")
        registry = managed.load_registry()
        request = f.shape_request(self.root, PRODUCT, registry)
        # Positive controls discriminate the execution rule from unrelated shape
        # errors. These descriptors are explicitly NOT runnable Godot fixtures.
        managed.validate_request(request, registry)
        request["execution"] = {"budget_ms": 10, "terminate_owned_on_expiry": True}
        managed.validate_request(request, registry)
        request["execution"]["terminate_owned_on_expiry"] = False
        request_path = self.root / "bad-request.json"
        f.publish(request_path, request)
        sources = f.load_product(PRODUCT, "godot_sources")
        output = io.StringIO()
        with mock.patch.object(sources, "stage_product", side_effect=AssertionError("must not stage")) as stage, mock.patch.object(self.b, "dispatch_manager", side_effect=AssertionError("must not dispatch")) as dispatch, redirect_stdout(output):
            code = managed.main(["start", "--request", str(request_path)])
        result = json.loads(output.getvalue())
        self.assertNotEqual(code, 0)
        self.assertEqual(result["status"], "ERROR")
        self.assertEqual(result["error"], "ValueError")
        stage.assert_not_called()
        dispatch.assert_not_called()
        self.assertFalse(Path(request["instance_root"]).exists())
        self.assertEqual(self.tap.created, [])
        self.evidence("cli-start-policy-rejection", result)

    def test_status_stale_identity_and_fake_ready_closed_do_not_become_liveness_or_exit_proof(self):
        control, identity = self.foreign_control()
        managed = f.load_product(PRODUCT, "godot_managed")
        request = f.shape_request(self.root, PRODUCT, managed.load_registry())
        instance = Path(request["instance_root"])
        instance.mkdir()
        (instance / "worker").mkdir()
        f.publish(instance / "request.json", request)
        f.publish(instance / "admission.json", {"manager": dict(identity, creation_time=identity["creation_time"] + 1)})
        for leaf in ("ready", "closed"):
            f.publish(instance / "worker" / (leaf + ".json"), {"pretend": leaf, "session_id": request["session_id"]})
        output = io.StringIO()
        with redirect_stdout(output):
            code = managed.main(["status", "--instance", str(instance), "--session-id", request["session_id"]])
        result = json.loads(output.getvalue())
        self.assertEqual(code, 0)
        self.assertEqual(result["manager_os_observation"]["state"], "identity_mismatch")
        self.assertEqual(result["files"]["worker/ready.json"]["state"], "observed")
        self.assertEqual(result["files"]["worker/closed.json"]["state"], "observed")
        self.assertEqual(result["files"]["final.json"]["state"], "absent")
        self.assertIsNone(control.poll())
        self.assertEqual(self.tap.created, [])
        self.evidence("cli-status-files-not-authority", result)

    def test_empty_polls_without_execution_budget_cannot_idle_expire_or_write_packets(self):
        job = self.job()
        process = self.spawn(job)
        self.receipt("actor-started.json")
        f.until(lambda: f.idle_root_admitted(job, process))
        self.evidence("idle-admission", job.accounting())
        f.until(lambda: job.accounting()["journal"]["packet_count"] >= 1)
        job.poll(timeout_ms=0)
        before = job.accounting()["journal"]
        # Number is a TEST stress count, not a product session lifetime or policy.
        for _ in range(1024):
            job.poll(timeout_ms=0)
        after = job.accounting()
        self.assertFalse(process.wait(timeout_ms=0))
        self.assertIsNone(process.exit_code())
        self.assertFalse(after["zero_seen"])
        self.assertFalse(after["forced_cleanup"])
        self.assertEqual(after["journal"]["packet_count"], before["packet_count"])
        self.assertEqual(after["journal"]["sha256"], before["sha256"])
        self.evidence("idle-observation", {"before": before, "after": after, "empty_poll_stress_count": 1024})
        f.publish(self.root / "release", {})
        f.until(lambda: process.wait(timeout_ms=0))
        f.until(lambda: job.accounting()["zero_seen"])

    def test_explicit_owned_job_termination_is_labeled_and_does_not_kill_control(self):
        control, control_id = self.foreign_control()
        job = self.job()
        process = self.spawn(job)
        self.receipt("actor-started.json")
        job.terminate_owned(92)
        f.until(lambda: process.wait(timeout_ms=0))
        f.until(lambda: job.accounting()["zero_seen"])
        final = job.accounting()
        self.assertEqual(process.exit_code(), 92)
        self.assertTrue(final["forced_cleanup"])
        self.assertEqual(final["active"], 0)
        self.assertIsNone(control.poll())
        self.assertEqual(self.windows.identity(int(control._handle)), control_id)
        self.evidence("forced-not-natural", final)


def main():
    global LIVE
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run-live", action="store_true")
    parser.add_argument("--owned-root", type=Path)
    parser.add_argument("--permission")
    args = parser.parse_args()
    if args.run_live:
        if args.owned_root is None or args.permission is None:
            parser.error("live execution requires an existing empty owned root and bound permission")
        try:
            root = f.validate_root(args.owned_root, args.permission, PRODUCT)
            if any(root.iterdir()):
                raise ValueError("owned root must start empty; do not overwrite a previous run")
        except ValueError as error:
            parser.error(str(error))
        LIVE = args
        # Read-only drive-root inventory before/after all tests; this is not a
        # cleanup sweep. Unexpected entries are a failure, never deleted here.
        drive = Path(root.anchor)
        before = {p.name for p in drive.iterdir()}
    result = unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(LifecycleLiveTests))
    if LIVE is not None:
        after = {p.name for p in drive.iterdir()}
        f.publish(root / "drive-root-audit.json", {"before": sorted(before), "after": sorted(after), "added": sorted(after - before), "removed": sorted(before - after)})
        if after != before:
            raise SystemExit("drive-root changed during live tests; inspect audit, do not auto-delete")
    raise SystemExit(0 if result.wasSuccessful() else 1)


if __name__ == "__main__":
    main()
