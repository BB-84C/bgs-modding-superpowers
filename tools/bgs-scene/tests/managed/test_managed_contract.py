"""Pure managed-entry contracts; never creates an OS process, Job or GPU.

Run with BGS_MANAGED_TEST_ROOT pointing at an existing owned test-artifact root.
Every writable fixture belongs to TemporaryDirectory beneath that root.
"""
import copy
import ctypes
import hashlib
import importlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))
try:
    managed = importlib.import_module("godot_managed")
    host = importlib.import_module("godot_host")
except ModuleNotFoundError as error:
    if error.name not in ("godot_managed", "godot_host"):
        raise
    managed = host = None


class ManagedContract(unittest.TestCase):
    def setUp(self):
        self.assertIsNotNone(managed, "managed launch contract implementation is missing")
        self.assertIsNotNone(host, "persistent manager implementation is missing")
        root = Path(os.environ["BGS_MANAGED_TEST_ROOT"])
        self.assertTrue(root.is_absolute() and root.is_dir() and len(root.parts) > 2)
        self.temp = tempfile.TemporaryDirectory(dir=root, prefix="contract-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.product = self.root / "product"
        self.product.mkdir()
        self.work = self.root / "work"
        self.work.mkdir()
        self.inputs = self.root / "inputs"
        self.inputs.mkdir()
        self.registry = managed.load_registry()
        self.unit_evidence = []
        self.profile = next(iter(self.registry["profiles"]))
        self.runtime_pin = self.registry["profiles"][self.profile]["executable"]

    def descriptor(self, name, raw=b"fixture"):
        path = self.inputs / name
        path.write_bytes(raw)
        return {"path": str(path), "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}

    def request(self):
        return {"schema": "bgs-scene-managed-launch/v1", "session_id": "unit-session",
                "work_root": str(self.work), "instance_root": str(self.work / "instance"),
                "product_root": str(self.product), "native": self.descriptor("native.exe"),
                "runtime": {"profile": self.profile,
                            "executable": dict(self.runtime_pin, path=str(self.inputs / "godot.exe"))},
                "scene": self.descriptor("scene.json", b'{}'),
                "capture_config": self.descriptor("capture.json", json.dumps({
                    "schema": "bgs-scene-capture-settings/v1", "device": {"kind": "hardware"},
                    "antialiasing": {"msaa_samples": 4}}).encode()),
                "device": {"kind": "hardware", "adapter": {
                    "order": "high_performance", "index": 2, "luid_high": -1, "luid_low": 12,
                    "vendor_id": 4318, "device_id": 1, "subsystem_id": 2, "revision": 3,
                    "name": "explicit inventory adapter", "flags": 0}},
                "package_limits": {}, "control_limits": {},
                "execution": {"budget_ms": None, "terminate_owned_on_expiry": False}}

    def test_registry_is_explicit_qualified_gui_baseline(self):
        self.assertEqual(self.profile, "godot-4.7.2-win64-d3d12/v1")
        self.assertEqual(self.runtime_pin, {"bytes": 180858888,
            "sha256": "ab1824f85bfd8e0e4128182c000c4003a3e042245b2967848d089b2a04b22424"})

    def test_exact_request_and_nested_keys(self):
        good = self.request()
        managed.validate_request(good, self.registry)
        for mutate in (lambda r: r.update(extra=True), lambda r: r["device"].update(extra=1),
                       lambda r: r["native"].update(extra=1), lambda r: r["runtime"].update(extra=1),
                       lambda r: r["device"]["adapter"].update(uuid="not-a-contract-field"),
                       lambda r: r["package_limits"].update(unknown_limit=1),
                       lambda r: r["control_limits"].update(poll_ms=1001)):
            bad = copy.deepcopy(good)
            mutate(bad)
            with self.assertRaises(ValueError):
                managed.validate_request(bad, self.registry)

    def test_budget_no_deadline_and_explicit_owned_expiry(self):
        self.assertFalse(host.budget_expired({"budget_ms": None, "terminate_owned_on_expiry": False}, 1e9))
        request = self.request()
        request["execution"] = {"budget_ms": 9_000_000, "terminate_owned_on_expiry": True}
        managed.validate_request(request, self.registry)  # no historical 40-minute cap
        self.assertTrue(host.budget_expired(request["execution"], 9000))
        for budget, terminate in ((0, True), (True, True), (1.0, True), (-1, True),
                                  (1, False), (None, True), (None, 0)):
            request["execution"] = {"budget_ms": budget, "terminate_owned_on_expiry": terminate}
            with self.assertRaises(ValueError):
                managed.validate_request(request, self.registry)

    def test_unknown_profile_or_wrong_gui_pin_rejected(self):
        for field, value in (("profile", "godot-latest"), ("executable", {"path": str(self.root / "x"),
                             "bytes": 1, "sha256": "a" * 64})):
            request = self.request()
            request["runtime"][field] = value
            with self.assertRaises(ValueError):
                managed.validate_request(request, self.registry)

    def test_adapter_is_explicit_and_typed(self):
        good = self.request()
        for key, bad_value in (("index", True), ("index", 1.0), ("luid_low", -1),
                                ("luid_high", 2**31), ("flags", 1), ("order", "GPU0")):
            request = copy.deepcopy(good)
            request["device"]["adapter"][key] = bad_value
            with self.assertRaises(ValueError):
                managed.validate_request(request, self.registry)

    def test_capture_requires_kind_and_msaa_and_semantic_integral_number(self):
        value = {"schema": "bgs-scene-capture-settings/v1", "device": {"kind": "hardware"},
                 "antialiasing": {"msaa_samples": 4.0}}
        self.assertEqual(managed.capture_subset(value, "hardware"), 4)
        for bad in ({"schema": value["schema"]}, dict(value, device={"kind": "software-regression"}),
                    dict(value, antialiasing={"msaa_samples": True}),
                    dict(value, antialiasing={"msaa_samples": 3})):
            with self.assertRaises(ValueError):
                managed.capture_subset(bad, "hardware")

    def test_descriptor_hash_checks_original_bytes_not_semantic_json(self):
        descriptor = self.descriptor("pin.json", b'{"n":1}')
        self.assertEqual(managed.read_descriptor(descriptor, 65536), b'{"n":1}')
        Path(descriptor["path"]).write_bytes(b'{"n":1.0}')
        with self.assertRaises(ValueError):
            managed.read_descriptor(descriptor, 65536)

    def test_duplicate_json_keys_rejected(self):
        with self.assertRaises(ValueError):
            managed.decode_json(b'{"a":1,"a":1}')

    def test_existing_instance_and_input_overlap_fail_without_allocation(self):
        request = self.request()
        managed.validate_paths(request)
        Path(request["instance_root"]).mkdir()
        with self.assertRaises(ValueError):
            managed.validate_paths(request)
        request["instance_root"] = str(self.product / "instance")
        with self.assertRaises(ValueError):
            managed.validate_paths(request)
        self.assertFalse((self.product / "instance").exists())

    def test_native_argv_closed_and_uses_actual_tuple(self):
        request = self.request()
        argv = managed.native_argv(request, self.root / "staged.exe", self.root / "project",
                                   {"path": str(self.root / "startup.json"), "bytes": 123,
                                    "sha256": "c" * 64}, 4)
        self.assertEqual(len(argv[1:]) % 2, 0)
        args = dict(zip(argv[1::2], argv[2::2]))
        self.assertEqual(args["--adapter-index"], "2")
        self.assertEqual(args["--luid-high"], "-1")
        self.assertEqual(args["--required-msaa"], "4")
        self.assertEqual(args["--mode"], "run")
        self.assertNotIn("--shell", args)
        self.assertEqual(set(args), {"--mode", "--owned-root", "--out", "--home", "--godot",
            "--godot-bytes", "--godot-sha256", "--godot-profile", "--project", "--session",
            "--session-bytes", "--session-sha256", "--device-kind", "--expected-device-name",
            "--required-msaa", "--adapter-order", "--adapter-index", "--luid-high", "--luid-low",
            "--vendor-id", "--device-id", "--subsystem-id", "--revision"})

    def test_stream_copy_readback_and_native_limit(self):
        descriptor = self.descriptor("copy-source.exe", b"MZ" + b"x" * 10000)
        target = self.root / "copy.exe"
        with open(descriptor["path"], "rb") as stream:
            managed.copy_native(stream, descriptor, target)
        self.assertEqual(target.read_bytes(), Path(descriptor["path"]).read_bytes())
        with open(descriptor["path"], "rb") as stream:
            with self.assertRaises(FileExistsError):
                managed.copy_native(stream, descriptor, target)

    def test_no_root_exit_shortcut_and_actual_zero_required(self):
        root = FakeProcess()
        # Actual B producer uses DWORD messages and an IOCP ownership key.
        job = FakeJob([[{"message": 7, "key": 1, "pid": 10}],
                       [{"message": 4, "key": 1, "pid": None}]])
        published = []
        final = host.supervise(job, root, {"budget_ms": None, "terminate_owned_on_expiry": False},
                               published.append, clock=lambda: 0)
        self.assertEqual(job.polls, 2)
        self.assertTrue(final["job_zero_observed"])
        self.assertEqual(final["completion"], "natural_job_zero")
        self.assertEqual(final["root"]["exit_code"], 0)
        self.assertEqual(len(published), 2)

    def test_expiry_is_forced_not_natural(self):
        job = FakeJob([[{"message": 4, "key": 1, "pid": None}]])
        times = iter([0, 2, 2])
        final = host.supervise(job, FakeProcess(), {"budget_ms": 1, "terminate_owned_on_expiry": True},
                               lambda _: None, clock=lambda: next(times))
        self.assertEqual(job.terminations, [124])
        self.assertEqual(final["completion"], "forced_job_zero")

    def test_stable_read_and_publication_refuse_overwrite(self):
        path = self.root / "record.json"
        managed.publish_json(path, {"n": 1}, exclusive=True)
        self.assertEqual(managed.stable_json(path), {"n": 1})
        with self.assertRaises(FileExistsError):
            managed.publish_json(path, {"n": 2}, exclusive=True)

    def prepare_dispatch(self, admission_timeout=None):
        """Real D source staging + mocked OS boundary, not a launch acceptance.

        Descriptor lock and dispatch are mock-only: no executable is opened as
        an image, and none of these fabricated process identities is OS proof.
        """
        import godot_win32
        import godot_sources
        request = self.request()
        request["product_root"] = str(SCRIPTS.parent)
        if admission_timeout is not None:
            request["admission"] = {"witness_timeout_ms": admission_timeout}
        path = self.inputs / "launch.json"
        path.write_bytes(managed.encoded(request))
        manager = {"pid": 100, "creation_time": 1000, "image": "unit-only"}

        real_dispatch = godot_win32.dispatch_manager

        def dispatch(*args, **kwargs):
            # Actual B dispatcher + actual witness ACK producer/validator. Only
            # OS operations and monotonic progress are substituted, never ACKs.
            api = DispatchBackend(manager)
            self.dispatch_inputs = (args, kwargs)
            self.dispatch_backend = api
            with patch.object(godot_win32, "_api", return_value=api), \
                 patch.object(godot_win32.time, "monotonic", side_effect=lambda: api.now):
                return real_dispatch(*args, **kwargs)

        # Use a real context-manager file so the mock cannot leak fixture fds.
        def mock_lock(pin, **_):
            return open(request["native"]["path"], "rb")

        with patch.object(managed, "windows_host", return_value=True), \
             patch.object(managed, "LockedExecutable", side_effect=mock_lock), \
             patch.object(godot_win32, "dispatch_manager", side_effect=dispatch) as dispatch_mock, \
             patch.object(godot_sources, "stage_product", wraps=godot_sources.stage_product) as stage:
            result = managed.start(path)
        self.assertEqual(dispatch_mock.call_count, 1)
        self.assertEqual(stage.call_count, 1)
        return request, result, manager

    def test_start_dispatches_frozen_actual_sources_and_does_not_wait_ready(self):
        request, result, identity = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        self.assertEqual(result["status"], "DISPATCHED")
        self.assertFalse((instance / "worker").exists())
        self.assertFalse((instance / "home").exists())  # native requires NEW_HOME
        self.assertFalse((instance / "worker" / "ready.json").exists())
        self.assertEqual((instance / "scripts" / "godot_host.py").read_bytes(), (SCRIPTS / "godot_host.py").read_bytes())
        with patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")):
            admitted, owner, manifest, proof = host.admission_context(instance, request["session_id"], identity)
        self.assertEqual(admitted, request)
        self.assertIn("scripts/godot_runtime_profiles.json", manifest["pins"])
        self.assertEqual(owner["startup_pin"]["bytes"], (instance / "startup.json").stat().st_size)
        self.assertEqual(proof["ack"], managed.stable_json(result["dispatch"]["witness_admission"]["path"]))
        self.assertEqual(result["dispatch"]["admission_timeout"], {"effective_ms": 30000, "origin": "default"})
        self.assertEqual(result["witness_admission"], result["dispatch"]["witness_admission"])
        self.remember_stage(instance, "actual-stage-valid-ack")

    def test_wrong_pid_creation_request_source_or_witness_never_creates_job(self):
        import godot_win32
        request, result, identity = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        admission_path = instance / "admission.json"
        baseline = admission_path.read_bytes()
        modifications = [
            lambda a: a["manager"].update(pid=999),
            lambda a: a["manager"].update(creation_time=999),
            lambda a: a.pop("witness"),
            lambda a: a["binding"].update(same_preopened_handle=False),
            lambda a: a["context"]["request_pin"].update(sha256="f" * 64),
            lambda a: a["context"]["owner_pin"].update(sha256="f" * 64),
        ]
        for modification in modifications:
            value = managed.decode_json(baseline)
            modification(value)
            admission_path.write_bytes(managed.encoded(value))
            with patch.object(host, "current_identity", return_value=identity), \
                 patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")), \
                 patch.object(godot_win32, "JobOwner") as job:
                with self.assertRaises(ValueError):
                    host.run(instance, request["session_id"])
                job.assert_not_called()
        admission_path.write_bytes(baseline)
        (instance / "scripts" / "godot_session.py").write_bytes(b"modified SOURCE")
        with patch.object(host, "current_identity", return_value=identity), \
             patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")), \
             patch.object(godot_win32, "JobOwner") as job:
            with self.assertRaises(ValueError):
                host.run(instance, request["session_id"])
            job.assert_not_called()

    def test_empty_iocp_waits_not_deadline_or_zero_proof(self):
        job = FakeJob([[], [], [{"message": 4, "key": 1, "pid": None}]])
        published = []
        final = host.supervise(job, FakeProcess(), {"budget_ms": None, "terminate_owned_on_expiry": False},
                               published.append, clock=lambda: 999999)
        self.assertEqual(job.polls, 3)
        self.assertEqual(final["event_count"], 1)
        self.assertEqual(len(published), 2)  # first state + actual ZERO, not empty waits
        self.assertFalse(job.terminations)

    def test_package_source_failure_precedes_staging_and_instance_allocation(self):
        import godot_sources
        import godot_win32
        request = self.request()
        request["scene"]["sha256"] = "e" * 64
        path = self.inputs / "bad-launch.json"
        path.write_bytes(managed.encoded(request))
        with patch.object(managed, "windows_host", return_value=True), \
             patch.object(godot_sources, "stage_product") as stage, \
             patch.object(godot_win32, "dispatch_manager") as dispatch:
            with self.assertRaises(ValueError):
                managed.start(path)
            stage.assert_not_called()
            dispatch.assert_not_called()
        self.assertFalse(Path(request["instance_root"]).exists())

    def test_read_only_game_marker_refuses_output_before_allocation(self):
        request = self.request()
        (self.work / "Fallout4.exe").write_bytes(b"marker only")
        with self.assertRaises(ValueError):
            managed.validate_paths(request)
        self.assertFalse(Path(request["instance_root"]).exists())

    def test_status_does_not_promote_ready_or_closed_to_os_proof(self):
        request, _, _ = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        worker = instance / "worker"
        worker.mkdir()
        # Intentionally metadata-only fixture. No worker ever ran.
        (worker / "ready.json").write_text('{"schema":"bgs-scene-godot-ready/v1"}', encoding="utf-8")
        (worker / "closed.json").write_text('{"schema":"bgs-scene-godot-closed/v1"}', encoding="utf-8")
        with patch.object(managed, "observe_process", return_value={"state": "identity_mismatch"}):
            result = managed.status(instance, request["session_id"])
        self.assertNotIn("ready", result)
        self.assertNotIn("closed", result)
        self.assertEqual(result["manager_os_observation"]["state"], "identity_mismatch")
        self.assertEqual(result["files"]["final.json"]["state"], "absent")
        with self.assertRaises(ValueError):
            managed.status(instance, "wrong-session")

    def test_changed_native_progress_is_published_even_without_new_iocp_packet(self):
        job = FakeJob([[], [], [{"message": 4, "key": 1, "pid": None}]])
        phases = iter([{"last_file_phase": "environment-created"}, {"last_file_phase": "child-created"},
                       {"last_file_phase": "child-exited"}])
        published = []
        host.supervise(job, FakeProcess(), {"budget_ms": None, "terminate_owned_on_expiry": False},
                       published.append, clock=lambda: 0, observe=lambda: next(phases))
        self.assertEqual(len(published), 3)
        self.assertEqual(published[1]["native"]["last_file_phase"], "child-created")

    def test_actual_consumer_dependency_cannot_be_omitted_from_resealed_manifest(self):
        request, _, identity = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        manifest_path = instance / "manifest.json"
        manifest = managed.stable_json(manifest_path)
        omitted = "godot/scene_control.gd"  # real preload and DEPENDENCIES member of actual worker
        self.assertIn(omitted, manifest["pins"])
        manifest["pins"].pop(omitted)
        manifest["source_pins"] = [p for p in manifest["source_pins"] if p["source"] != omitted]
        manifest_path.write_bytes(managed.encoded(manifest))
        owner_path = instance / "owner.json"
        owner = managed.stable_json(owner_path)
        owner["manifest_pin"] = dict(path=str(manifest_path), **managed.pin_bytes(manifest_path.read_bytes()))
        owner["staged"]["source_pins"] = manifest["source_pins"]
        owner_path.write_bytes(managed.encoded(owner))
        admission_path = instance / "admission.json"
        admission = managed.stable_json(admission_path)
        admission["context"]["owner_pin"] = dict(path=str(owner_path), **managed.pin_bytes(owner_path.read_bytes()))
        self.redispatch_context(admission["context"])
        with patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")):
            with self.assertRaisesRegex(ValueError, "unrostered"):
                host.admission_context(instance, request["session_id"], identity)

    def redispatch_context(self, context):
        """Recreate a real ACK after an owned fixture mutation, not a fake ack."""
        import godot_win32
        args, kwargs = self.dispatch_inputs
        admission_path = Path(kwargs["admission_path"])
        original = managed.stable_json(admission_path)
        paths = [admission_path, *(Path(p) for p in original["logs"].values()),
                 Path(original["witness_context"]["path"]), Path(original["witness_admission"]["path"])]
        for path in paths:
            self.assertTrue(path.is_relative_to(self.root))
            path.unlink()  # Only this test's explicitly inventoried small files.
        api = DispatchBackend(original["manager"])
        with patch.object(godot_win32, "_api", return_value=api), \
             patch.object(godot_win32.time, "monotonic", side_effect=lambda: api.now):
            return godot_win32.dispatch_manager(*args, **dict(kwargs, context=context))

    def remember_stage(self, instance, name):
        files = {}
        manifest = managed.stable_json(instance / "manifest.json")
        for relative in ("manifest.json", "request.json", "startup.json", "owner.json", "admission.json",
                         "dispatch.json", "logs/witness-context.json", "logs/witness-admission.json"):
            files[relative] = (instance / relative).read_bytes()
        for row in manifest["source_pins"]:
            raw = (instance / row["path"]).read_bytes()
            self.assertEqual(managed.pin_bytes(raw), {key: row[key] for key in ("bytes", "sha256")})
            files[row["path"]] = raw
        self.unit_evidence.append({"name": name, "instance": str(instance), "files": files})

    def test_zero_predicate_consumes_actual_b_producer_and_rejects_malformed(self):
        import godot_win32 as win32

        def complete(_port, message, key, pid, _timeout):
            message._obj.value = win32.ACTIVE_PROCESS_ZERO
            key._obj.value = 1
            pid._obj.value = None
            return True

        # Invoke the ACTUAL B conversion function with only its kernel call
        # mocked. No WinDLL binding, Job, HANDLE, thread or process is created.
        api = win32._Windows.__new__(win32._Windows)
        api.k = SimpleNamespace(GetQueuedCompletionStatus=complete)
        row = api.next_completion(None, 0)
        self.assertEqual(set(row), {"message", "key", "pid"})
        self.assertIs(type(row["message"]), int)
        self.assertTrue(host.zero_event(row))
        journal_row = dict(row, sequence=0, at=1.0, dequeue_monotonic=1.0)
        self.assertTrue(host.zero_event(journal_row))
        malformed = [None, [], {}, {"message": row["message"]},
                     {k: v for k, v in row.items() if k != "pid"},
                     dict(row, message=True), dict(row, message=float(row["message"])),
                     dict(row, message="ACTIVE_PROCESS_ZERO"), dict(row, key=True),
                     dict(row, key=1.0), dict(row, key=2), dict(row, pid=True),
                     dict(row, pid=-1), dict(row, pid="0")]
        for value in malformed:
            with self.subTest(value=value):
                self.assertFalse(host.zero_event(value))

    def owned_product_copy(self, *, omitted):
        import godot_sources
        product = self.root / "bgs-scene"
        product.mkdir()
        # Copy actual producer/consumer bytes, not a self-authored replacement
        # roster/worker. Only this test's owned copy has a missing file.
        for name in godot_sources.PRODUCT_ALLOWED:
            if name == omitted:
                continue
            destination = product / name
            destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_bytes((SCRIPTS.parent / name).read_bytes())
        return product

    def check_missing_source_no_effects(self, omitted, error_pattern):
        import godot_sources
        import godot_win32
        request = self.request()
        request["product_root"] = str(self.owned_product_copy(omitted=omitted))
        launch = self.inputs / "missing-source-launch.json"
        launch.write_bytes(managed.encoded(request))
        before = {str(p.relative_to(self.root)): p.read_bytes() for p in self.root.rglob("*") if p.is_file()}
        results = []
        real_stage = godot_sources.stage_product

        def stage(*args, **kwargs):
            value = real_stage(*args, **kwargs)
            results.append(value)
            return value

        def lock(_pin, **_):
            return open(request["native"]["path"], "rb")

        with patch.object(managed, "windows_host", return_value=True), \
             patch.object(managed, "LockedExecutable", side_effect=lock), \
             patch.object(managed, "copy_native") as copy_native, \
             patch.object(godot_sources, "stage_product", side_effect=stage), \
             patch.object(godot_win32, "dispatch_manager") as dispatch:
            with self.assertRaisesRegex(ValueError, error_pattern):
                managed.start(launch)
            dispatch.assert_not_called()
            copy_native.assert_not_called()
        self.assertFalse(Path(request["instance_root"]).exists())
        self.assertEqual(list(self.work.iterdir()), [])
        after = {str(p.relative_to(self.root)): p.read_bytes() for p in self.root.rglob("*") if p.is_file()}
        self.assertEqual(before, after)
        return results

    def test_missing_planned_host_source_names_actual_d_pending_and_allocates_nothing(self):
        results = self.check_missing_source_no_effects("scripts/godot_host.py", r"source_integration_pending.*scripts/godot_host\.py")
        self.assertEqual(len(results), 1)
        self.assertIs(results[0]["allocated"], False)
        self.assertEqual(results[0]["integration_pending"], ["scripts/godot_host.py"])

    def test_missing_actual_worker_consumer_file_allocates_nothing(self):
        self.check_missing_source_no_effects("godot/scene_control.gd", r"scene_control\.gd")

    def test_true_stage_with_missing_manifest_has_named_failure_before_path_use(self):
        import godot_sources
        import godot_win32
        request = self.request()
        path = self.inputs / "missing-manifest-launch.json"
        path.write_bytes(managed.encoded(request))

        def lock(_pin, **_):
            return open(request["native"]["path"], "rb")

        with patch.object(managed, "windows_host", return_value=True), \
             patch.object(managed, "LockedExecutable", side_effect=lock), \
             patch.object(godot_sources, "stage_product", return_value={"allocated": True, "manifest": None}), \
             patch.object(godot_win32, "dispatch_manager") as dispatch:
            with self.assertRaisesRegex(ValueError, r"source_stage_contract.*manifest"):
                managed.start(path)
            dispatch.assert_not_called()
        self.assertFalse(Path(request["instance_root"]).exists())

    def test_witness_file_uses_actual_b_dispatch_output_path(self):
        request, receipt, _ = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        witness_path = Path(receipt["dispatch"]["witness_output"])
        self.assertEqual(witness_path.parent, instance / "logs")
        managed.publish_json(witness_path, {"state": "unit-file-only-not-exit-proof"}, exclusive=True)
        with patch.object(managed, "observe_process", return_value={"state": "unknown"}):
            status = managed.status(instance, request["session_id"])
        relative = witness_path.relative_to(instance).as_posix()
        self.assertIn(relative, status["files"])
        self.assertEqual(status["files"][relative]["state"], "observed")
        self.assertEqual(managed.witness_output_path(receipt["dispatch"], instance), witness_path)

    def test_optional_admission_timeout_is_prelaunch_only_and_has_origin(self):
        request = self.request()
        managed.validate_request(request, self.registry)
        self.assertEqual(managed.resolve_admission(request), {
            "witness_timeout_ms": 30000, "origin": "default"})
        request["admission"] = {"witness_timeout_ms": 4321}
        managed.validate_request(request, self.registry)
        self.assertEqual(managed.resolve_admission(request), {
            "witness_timeout_ms": 4321, "origin": "launch_request.admission.witness_timeout_ms"})
        self.assertEqual(request["execution"], {"budget_ms": None, "terminate_owned_on_expiry": False})
        for bad in ({}, None, {"witness_timeout_ms": 0}, {"witness_timeout_ms": True},
                    {"witness_timeout_ms": 3.0}, {"witness_timeout_ms": 1, "extra": 1}):
            request["admission"] = bad
            with self.subTest(admission=bad), self.assertRaises(ValueError):
                managed.validate_request(request, self.registry)

    def test_start_forwards_effective_admission_without_running_ack_handshake(self):
        import godot_win32

        class Forwarded(Exception):
            pass

        for index, timeout in enumerate((None, 4567)):
            request = self.request()
            request["product_root"] = str(SCRIPTS.parent)
            request["instance_root"] = str(self.work / ("forward-" + str(index)))
            if timeout is not None:
                request["admission"] = {"witness_timeout_ms": timeout}
            launch = self.inputs / ("forward-" + str(index) + ".json")
            launch.write_bytes(managed.encoded(request))

            def lock(_pin, **_):
                return open(request["native"]["path"], "rb")

            with patch.object(managed, "windows_host", return_value=True), \
                 patch.object(managed, "LockedExecutable", side_effect=lock), \
                 patch.object(godot_win32, "dispatch_manager", side_effect=Forwarded) as dispatch:
                with self.assertRaises(Forwarded):
                    managed.start(launch)
            self.assertEqual(dispatch.call_args.kwargs["admission_timeout_ms"], 30000 if timeout is None else timeout)
            self.assertEqual(dispatch.call_args.kwargs["admission_timeout_origin"], managed.resolve_admission(request)["origin"])
            owner = managed.stable_json(Path(request["instance_root"]) / "owner.json")
            self.assertEqual(owner["admission"], managed.resolve_admission(request))

    def exercise_startup_failure(self, leaf, launch_error, *, receipt_readable=True, root_exit=1):
        instance = self.work / "failure-observation"
        (instance / "home").mkdir(parents=True)
        (instance / "logs").mkdir()
        if leaf is not None:
            # Actual A spawn_and_wait failure fields, not a successful child
            # receipt. Only the dedicated failure leaf is written in this test.
            value = {"created_child_pid": 20, "created_suspended": True, "child_resumed": False,
                     "child_exit_verified": False, "retained_exit_readback_attempted": False,
                     "external_manager_disposition_required": True, "launch_error": launch_error}
            path = instance / "home" / leaf
            if receipt_readable:
                managed.publish_json(path, value, exclusive=True)
            else:
                path.write_bytes(b"partial failure publication")
        root = FakeProcess()
        root.exit_code = Mock(return_value=root_exit)
        root.terminate = Mock(side_effect=AssertionError("root termination is not the owned-Job API"))
        foreign = Mock()
        published = []
        job = FakeJob([[{"message": 7, "key": 1, "pid": 10}],
                       [{"message": 4, "key": 1, "pid": None}]])
        original_terminate = job.terminate_owned

        def terminate_owned(code):
            self.assertEqual(published[-1]["phase"], "startup_failure")
            self.assertFalse(published[-1]["forced_termination_requested"])
            original_terminate(code)

        job.terminate_owned = terminate_owned
        execution = {"budget_ms": None, "terminate_owned_on_expiry": False}
        final = host.supervise(job, root, execution, published.append, clock=lambda: 0,
                               observe=lambda: host.native_observation(instance))
        self.assertEqual(job.terminations, [70])
        self.assertEqual(job.polls, 2)  # continues draining after cleanup; root exit is not completion
        self.assertEqual(final["completion"], "forced_job_zero")
        self.assertEqual(final["phase"], "startup_failure_job_zero")
        self.assertEqual(final["failure"]["kind"], "startup_failure")
        self.assertEqual(final["retained_child_exit"]["state"], "unavailable")
        self.assertEqual(final["execution"], execution)
        foreign.assert_not_called()
        root.terminate.assert_not_called()
        return final, instance

    def test_postcreate_receipt_write_failure_cleans_owned_job_without_budget(self):
        self.exercise_startup_failure("environment-launch-failed.json", "Created receipt publication failed")

    def test_resume_failure_cleans_owned_job_without_budget(self):
        self.exercise_startup_failure("child-launch-failed.json", "Unexpected primary-thread suspension count")

    def test_unpublishable_failure_receipt_nonzero_root_still_cleans_owned_job(self):
        final, _ = self.exercise_startup_failure(None, "failure receipt could not be published")
        self.assertEqual(final["failure"]["receipt_state"], "unavailable")
        self.assertEqual(final["root"]["exit_code"], 1)

    def test_partial_failure_receipt_is_observed_without_claiming_child_exit(self):
        final, _ = self.exercise_startup_failure("child-launch-failed.json", "Resume failed", receipt_readable=False)
        self.assertEqual(final["failure"]["receipt_state"], "unavailable")
        self.assertIn("home/child-launch-failed.json", final["failure"]["failure_files"])

    def test_failure_receipt_triggers_cleanup_even_before_root_exits(self):
        job = FakeJob([[{"message": 6, "key": 1, "pid": 20}],
                       [{"message": 4, "key": 1, "pid": None}]])
        root = FakeProcess()
        root.wait = Mock(side_effect=[False, True])
        root.exit_code = Mock(return_value=1)
        observed = {"records": {"home/child-launch-failed.json": {"state": "observed", "record": {
            "child_resumed": False, "child_exit_verified": False, "launch_error": "Resume failed"}}}}
        final = host.supervise(job, root, {"budget_ms": None, "terminate_owned_on_expiry": False},
                               lambda _: None, clock=lambda: 0, observe=lambda: observed)
        self.assertEqual(job.terminations, [70])
        self.assertEqual(final["completion"], "forced_job_zero")
        self.assertEqual(final["failure"]["kind"], "startup_failure")

    def test_public_status_includes_actual_failure_filenames_not_os_exit(self):
        request = self.request()
        instance = Path(request["instance_root"])
        (instance / "home").mkdir(parents=True)
        (instance / "request.json").write_bytes(managed.encoded(request))
        for name in ("environment-launch-failed.json", "child-launch-failed.json"):
            managed.publish_json(instance / "home" / name, {"launch_error": "unit failure only"}, exclusive=True)
        with patch.object(managed, "observe_process", return_value={"state": "unknown"}):
            observed = managed.status(instance, request["session_id"])
        for name in ("environment-launch-failed.json", "child-launch-failed.json"):
            self.assertEqual(observed["files"]["home/" + name]["state"], "observed")
        self.assertEqual(observed["files"]["final.json"]["state"], "absent")
        self.assertEqual(observed["manager_os_observation"]["state"], "unknown")

    def test_root_zero_live_descendants_created_receipt_is_not_startup_failure(self):
        job = FakeJob([[{"message": 7, "key": 1, "pid": 10}], [],
                       [{"message": 4, "key": 1, "pid": None}]])
        native = {"records": {"home/child-created.json": {"state": "observed", "record": {
            "created_suspended": True, "child_resumed": False, "child_exit_verified": False}}}}
        states = []
        final = host.supervise(job, FakeProcess(), {"budget_ms": None, "terminate_owned_on_expiry": False},
                               states.append, clock=lambda: 1e9, observe=lambda: native)
        self.assertEqual(job.polls, 3)
        self.assertEqual(job.terminations, [])
        self.assertEqual(states[0]["phase"], "root_exited_descendants_pending")
        self.assertIsNone(final["failure"])
        self.assertEqual(final["completion"], "natural_job_zero")

    def test_current_manager_identity_includes_actual_queried_image(self):
        kernel = Mock()
        kernel.GetCurrentProcess.return_value = 9  # mock pseudo HANDLE only

        def times(_handle, creation, _exit, _kernel, _user):
            creation._obj.dwHighDateTime = 1
            creation._obj.dwLowDateTime = 2
            return True

        def image(_handle, _flags, buffer, size):
            buffer.value = str(self.inputs / "queried-manager-image.exe")
            size._obj.value = len(buffer.value)
            return True

        kernel.GetProcessTimes.side_effect = times
        kernel.QueryFullProcessImageNameW.side_effect = image
        with patch.object(host.ctypes, "WinDLL", return_value=kernel), patch.object(host.os, "getpid", return_value=100):
            identity = host.current_identity()
        self.assertEqual(identity, {"pid": 100, "creation_time": (1 << 32) | 2,
                                  "image": str(self.inputs / "queried-manager-image.exe")})
        kernel.QueryFullProcessImageNameW.assert_called_once()

    def test_manager_calls_shared_validator_with_actual_identity_and_passed_context(self):
        import godot_win32
        request, receipt, identity = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        with patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")), \
             patch.object(godot_win32, "validated_witness_admission", wraps=godot_win32.validated_witness_admission) as validator:
            _, _, _, proof = host.admission_context(instance, request["session_id"], identity)
        validator.assert_called_once()
        self.assertEqual(validator.call_args.args[1], identity)
        self.assertEqual(validator.call_args.kwargs["context"], receipt["dispatch"]["context"])
        self.assertEqual(proof["dispatch"]["witness_admission"], receipt["dispatch"]["witness_admission"])
        self.assertEqual(proof["ack"]["state"], "ADMITTED")

    def test_actual_b_explicit_timeout_and_origin_survive_c_receipts(self):
        request, receipt, identity = self.prepare_dispatch(admission_timeout=789)
        expected = {"effective_ms": 789, "origin": "launch_request.admission.witness_timeout_ms"}
        self.assertEqual(receipt["dispatch"]["admission_timeout"], expected)
        self.assertEqual(receipt["admission_timeout"], expected)
        instance = Path(request["instance_root"])
        with patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")):
            _, owner, _, proof = host.admission_context(instance, request["session_id"], identity)
        self.assertEqual(owner["admission"]["witness_timeout_ms"], 789)
        self.assertEqual(proof["dispatch"]["admission_timeout"], expected)

    def test_status_keeps_actual_ack_descriptor_without_ready_or_exit_claim(self):
        request, receipt, _ = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        with patch.object(managed, "observe_process", return_value={"state": "unknown"}):
            status = managed.status(instance, request["session_id"])
        self.assertEqual(status["witness_admission"], receipt["dispatch"]["witness_admission"])
        self.assertEqual(status["witness_context"], receipt["dispatch"]["witness_context"])
        self.assertEqual(status["files"]["logs/witness-admission.json"]["value"]["state"], "ADMITTED")
        self.assertEqual(status["files"]["worker/ready.json"]["state"], "absent")
        self.assertEqual(status["files"]["logs/witness.json"]["state"], "absent")
        self.assertNotIn("ready", status)
        self.assertNotIn("closed", status)
        self.assertEqual(status["manager_os_observation"]["state"], "unknown")

    def test_ack_proof_is_kept_in_manager_start_and_error_receipts_before_job(self):
        import godot_win32
        request, receipt, identity = self.prepare_dispatch()
        instance = Path(request["instance_root"])

        class StopBeforeJob(Exception):
            pass

        def lock(_pin, **_):
            return open(request["native"]["path"], "rb")

        with patch.object(host, "current_identity", return_value=identity), \
             patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")), \
             patch.object(host, "LockedExecutable", side_effect=lock), \
             patch.object(godot_win32, "validated_witness_admission", wraps=godot_win32.validated_witness_admission) as validator, \
             patch.object(godot_win32, "JobOwner", side_effect=StopBeforeJob):
            with self.assertRaises(StopBeforeJob):
                host.run(instance, request["session_id"])
            validator.assert_called_once()
        for name in ("manager-status.json", "final.json"):
            record = managed.stable_json(instance / name)
            self.assertEqual(record["witness_admission"], receipt["dispatch"]["witness_admission"])
            self.assertEqual(record["witness_context"], receipt["dispatch"]["witness_context"])
            self.assertEqual(record["witness_ack"]["state"], "ADMITTED")
            self.assertIn("not worker readiness or OS exit proof", record["witness_admission_scope"])
        final = managed.stable_json(instance / "final.json")
        self.assertEqual(final["completion"], "unknown")
        self.assertIsNone(final["root"])
        self.assertFalse(final["kill_on_close_requested"])
        self.assertFalse((instance / "worker").exists())

    def test_old_context_missing_ack_and_refused_pin_reject_before_job(self):
        import godot_win32
        request, receipt, identity = self.prepare_dispatch()
        instance = Path(request["instance_root"])
        path = instance / "admission.json"
        ack_path = Path(receipt["dispatch"]["witness_admission"]["path"])
        original_admission = path.read_bytes()
        original_ack = ack_path.read_bytes()
        for kind in ("old_context", "missing_ack", "refused_pin"):
            value = managed.decode_json(original_admission)
            ack_path.write_bytes(original_ack)
            if kind == "old_context":
                ack = managed.decode_json(original_ack)
                ack["context"]["session_id"] = "old-session"
                raw = managed.encoded(ack)
                ack_path.write_bytes(raw)
                value["witness_admission"] = dict(path=str(ack_path), **managed.pin_bytes(raw))
            elif kind == "missing_ack":
                ack_path.unlink()
            else:
                value["witness_admission"]["sha256"] = "f" * 64
            path.write_bytes(managed.encoded(value))
            before = {str(p.relative_to(instance)): p.read_bytes() for p in instance.rglob("*") if p.is_file()}
            expected = FileNotFoundError if kind == "missing_ack" else ValueError
            with self.subTest(kind=kind), patch.object(host, "current_identity", return_value=identity), \
                 patch.object(host, "__file__", str(instance / "scripts" / "godot_host.py")), \
                 patch.object(host, "LockedExecutable", side_effect=AssertionError("unvalidated ACK reached executable locks")), \
                 patch.object(godot_win32, "JobOwner", side_effect=AssertionError("unvalidated ACK reached Job creation")) as job:
                with self.assertRaises(expected):
                    host.run(instance, request["session_id"])
                job.assert_not_called()
            after = {str(p.relative_to(instance)): p.read_bytes() for p in instance.rglob("*") if p.is_file()}
            self.assertEqual(before, after)

    def test_real_dispatch_failed_init_or_no_ack_never_releases_manager(self):
        import godot_win32
        for behavior, expected in (("failed_init", RuntimeError), ("no_ack", TimeoutError)):
            folder = self.work / behavior
            folder.mkdir()
            logs = folder / "logs"
            logs.mkdir()
            api = DispatchBackend({"pid": 100, "creation_time": 1000, "image": "unit-only"}, behavior=behavior)
            with patch.object(godot_win32, "_api", return_value=api), \
                 patch.object(godot_win32.time, "monotonic", side_effect=lambda: api.now):
                with self.assertRaises(expected):
                    godot_win32.dispatch_manager([sys.executable, "manager"], [sys.executable, "witness"],
                        cwd=str(folder), log_root=str(logs), admission_path=str(folder / "admission.json"),
                        context={"case": behavior}, admission_timeout_ms=100, admission_timeout_origin="unit")
            self.assertFalse(api.created[0].resumed)
            self.assertTrue(all(not process.alive for process in api.created))
            self.assertFalse((folder / "admission.json").exists())
            self.assertFalse((logs / "witness-admission.json").exists())
            if behavior == "failed_init":
                self.assertEqual(api.init_errors, ["RuntimeError"])
    def test_dedicated_failure_receipt_root_zero_cannot_become_natural_pass(self):
        self.exercise_startup_failure("child-launch-failed.json", "Resume failed", root_exit=0)

    def test_budget_expiry_root_exit_is_not_reclassified_as_startup_failure(self):
        job = FakeJob([[{"message": 4, "key": 1, "pid": None}]])
        root = FakeProcess()
        root.exit_code = Mock(return_value=124)
        times = iter([0, 2])
        final = host.supervise(job, root, {"budget_ms": 1, "terminate_owned_on_expiry": True},
                               lambda _: None, clock=lambda: next(times))
        self.assertEqual(job.terminations, [124])
        self.assertEqual(final["completion"], "forced_job_zero")
        self.assertEqual(final["cleanup_reason"], "execution_budget_expired")
        self.assertIsNone(final["failure"])


class DispatchBackend:
    """Only OS backend substitution; product B/witness author and validate ACKs."""
    def __init__(self, manager, behavior="valid"):
        self.manager = manager
        self.witness = {"pid": 101, "creation_time": 1001, "image": "unit-only"}
        self.behavior = behavior
        self.created = []
        self.now = 0.0
        self.in_witness = False
        self.init_errors = []
        self.terminated = []

    def create_suspended(self, argv, **kwargs):
        process = DispatchProcess(self, len(self.created), argv)
        self.created.append(process)
        return process

    def duplicate_query(self, handle):
        assert handle == 1000
        return 5  # A model value never passed to Win32.

    def identity(self, handle):
        assert handle == 5
        if self.in_witness and self.behavior == "failed_init":
            return dict(self.manager, creation_time=self.manager["creation_time"] + 1)
        return dict(self.manager)

    def current_identity(self):
        assert self.in_witness
        return dict(self.witness)

    def set_inherit(self, handle, inherit):
        assert handle == 5 and inherit is False

    def close(self, handle):
        assert handle == 5

    def terminate_process(self, handle, code):
        matches = [p for p in self.created if p.handle == handle]
        assert len(matches) == 1, "only this dispatch's created objects may be disposed"
        matches[0].alive = False
        self.terminated.append((handle, code))


class DispatchProcess:
    def __init__(self, api, index, argv):
        self._api = api
        self.index = index
        self.argv = argv
        self.handle = 1000 + index
        self._suspended = True
        self.resumed = False
        self.alive = True
        self.init_failure_pending = False

    def identity(self):
        return dict(self._api.manager if self.index == 0 else self._api.witness)

    def _live_handle(self):
        return self.handle

    def _resume(self):
        self._suspended = False
        self.resumed = True
        if self.index == 0 or self._api.behavior == "no_ack":
            return
        import godot_witness
        first = self.argv.index("--target-handle")
        flags = dict(zip(self.argv[first::2], self.argv[first + 1::2]))
        expected = {"pid": int(flags["--target-pid"]), "creation_time": int(flags["--target-creation"]),
                    "image": flags["--target-image"]}
        self._api.in_witness = True
        try:
            godot_witness.admit_inherited_handle(self._api, int(flags["--target-handle"]), expected,
                context_source={"path": flags["--context-path"], "bytes": int(flags["--context-bytes"]),
                                "sha256": flags["--context-sha256"]},
                admission_path=Path(flags["--admission-output"]))
        except (RuntimeError, ValueError) as error:
            # Model a child init error, not ResumeThread failure. First wait(0)
            # still sees it alive; the subsequent model wait observes its exit.
            self.init_failure_pending = True
            self._api.init_errors.append(type(error).__name__)
        finally:
            self._api.in_witness = False

    def wait(self, timeout_ms=0):
        if timeout_ms:
            self._api.now += timeout_ms / 1000
            if self.init_failure_pending:
                self.alive = False
        return not self.alive

    def close(self):
        pass  # Model resource release only; there is no real process or HANDLE.


class FakeProcess:
    def identity(self):
        return {"pid": 10, "creation_time": 123}

    def retained_observation(self):
        signaled = self.wait(timeout_ms=0)
        return {"identity": self.identity(), "signaled": signaled,
                "exit_code": self.exit_code() if signaled else None}

    def wait(self, timeout_ms=0):
        return True

    def exit_code(self):
        return 0


class FakeJob:
    def __init__(self, events):
        self.events = iter(events)
        self.polls = 0
        self.terminations = []
        self.packet_count = 0
        self.zero_seen = False

    def poll(self, timeout_ms=100):
        self.polls += 1
        events = next(self.events)
        self.packet_count += len(events)
        self.zero_seen |= any(host.zero_event(event) for event in events)
        return events

    def accounting(self):
        return {"active": 0 if self.zero_seen else 1, "zero_seen": self.zero_seen,
                "journal": {"packet_count": self.packet_count}}

    def terminate_owned(self, code):
        self.terminations.append(code)


if __name__ == "__main__":
    unittest.main()
