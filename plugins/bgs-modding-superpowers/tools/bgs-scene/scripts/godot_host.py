"""Internal persistent manager. No listener, session adoption or worker commands.

The manager lives OUTSIDE its newly created Job. The original root HANDLE and
Job/IOCP are retained until actual ACTIVE_PROCESS_ZERO, not merely root exit.
"""
import argparse
from contextlib import ExitStack
import ctypes
from ctypes import wintypes
import os
from pathlib import Path
import time

from godot_managed import (LockedExecutable, MAX_JSON, MAX_NATIVE, NATIVE_LAUNCH_FAILURE_FILES, capture_subset,
                           decode_json, guarded, keys, load_registry,
                           native_argv, ordinary_path, pin_bytes, publish_json, qualified_dispatch_timeout,
                           read_descriptor, require, resolve_admission, stable_json, validate_request, witness_output_path)

# Startup failure disposition, not a session lifetime/idle expiry. Only the Job
# originally created by this manager is ever passed to terminate_owned.
STARTUP_FAILURE_EXIT_CODE = 70


def budget_expired(execution, elapsed_seconds):
    budget = execution["budget_ms"]
    return budget is not None and elapsed_seconds * 1000 >= budget


def retained_state(process):
    observation = process.retained_observation()
    return {"identity": observation["identity"], "signaled": observation["signaled"],
            "exit_code": observation["exit_code"],
            "authority": "original continuously retained root HANDLE"}


def zero_event(event):
    # B preserves the actual DWORD Job message, not an invented label.
    # next_completion always includes message/key/pid; _drain_once adds journal
    # metadata. Python bool/float equality is not DWORD/pointer qualification.
    return (type(event) is dict and {"message", "key", "pid"} <= event.keys() and
            type(event["message"]) is int and event["message"] == 4 and
            type(event["key"]) is int and event["key"] == 1 and
            (event["pid"] is None or
              (type(event["pid"]) is int and 0 <= event["pid"] < 2**64)))


def startup_failure(root_state, native):
    records = native.get("records", {}) if type(native) is dict else {}
    records = records if type(records) is dict else {}
    failure_files = [name for name in NATIVE_LAUNCH_FAILURE_FILES if name in records]
    root_nonzero = (root_state["signaled"] is True and type(root_state["exit_code"]) is int and
                    root_state["exit_code"] != 0)
    if not root_nonzero and not failure_files:
        return None
    readable = any(type(records[name]) is dict and records[name].get("state") == "observed" for name in failure_files)
    return {"kind": "startup_failure", "trigger": "native_root_nonzero" if root_nonzero else "native_launch_failed_file",
            "root_exit_code": root_state["exit_code"] if root_nonzero else None,
            "failure_files": failure_files, "receipt_state": "observed" if readable else "unavailable",
            "scope": "native root/launch failure; missing or unpublishable child receipt is not retained exit proof"}


def supervise(job, root, execution, publish, *, clock=time.monotonic, started_at=None, observe=None):
    """Pure injectable supervision algorithm; JobOwner itself journals real events.

    Empty waits never enter an unbounded in-memory journal or a lifetime cap.
    An explicitly finite budget measures elapsed TOTAL monotonic time once;
    worker requests do not reset it. Forced cleanup remains forced after ZERO.
    """
    begun = clock() if started_at is None else started_at
    forced = False
    event_count = 0
    last_event = None
    previous_root = None
    last_phase = "supervising"
    previous_native = None
    failure = None
    cleanup_reason = None
    while True:
        elapsed = clock() - begun
        if not forced and budget_expired(execution, elapsed):
            require(execution["terminate_owned_on_expiry"] is True, "finite expiry lacks owned cleanup consent")
            job.terminate_owned(124)
            forced = True
            cleanup_reason = "execution_budget_expired"
        events = job.poll(timeout_ms=100)
        stats = job.accounting()
        event_count = stats["journal"]["packet_count"]
        if events:
            last_event = events[-1]
        root_state = retained_state(root)
        native = observe() if observe is not None else None
        candidate_failure = startup_failure(root_state, native) if failure is None else None
        if (candidate_failure is not None and cleanup_reason == "execution_budget_expired" and
                not candidate_failure["failure_files"]):
            # A nonzero exit caused by our already-requested budget disposition
            # remains budget expiry, not a newly invented startup fault. A real
            # dedicated launch-failed observation is still preserved separately.
            candidate_failure = None
        # The drainer may have seen ZERO between poll and accounting, or its
        # bounded recent queue may have dropped older packets. B's sticky
        # zero_seen is backed by the continuously written actual journal.
        zero = any(zero_event(event) for event in events) or stats["zero_seen"]
        phase = "job_zero" if zero else "root_exited_descendants_pending" if root_state["signaled"] else "supervising"
        value = {"phase": phase, "last_phase": phase, "previous_phase": last_phase,
                 "root": root_state, "accounting": stats, "event_count": event_count,
                 "last_event": last_event, "job_zero_observed": zero,
                 "forced_termination_requested": forced, "execution": execution,
                  "execution_origin": "launch_request.execution", "elapsed_seconds": elapsed}
        if native is not None:
            value["native"] = native
        if candidate_failure is not None:
            failure = candidate_failure
            # Publish the actual failure BEFORE requesting disposition. Do not
            # report natural completion while a created, unresumed child remains.
            publish(dict(value, phase="startup_failure", last_phase="startup_failure", failure=failure,
                         retained_child_exit={"state": "unavailable", "reason": "native startup failure"}))
            if not forced:
                job.terminate_owned(STARTUP_FAILURE_EXIT_CODE)
                forced = True
            cleanup_reason = "startup_failure"
        value["forced_termination_requested"] = forced
        value["cleanup_reason"] = cleanup_reason
        value["failure"] = failure
        if failure is not None:
            value["phase"] = "startup_failure_job_zero" if zero else "startup_failure_cleanup"
            value["last_phase"] = value["phase"]
            value["retained_child_exit"] = {"state": "unavailable",
                "reason": "owned Job cleanup is not a native retained-child exit readback"}
        if events or root_state != previous_root or native != previous_native or forced:
            publish(value)
        previous_root = root_state
        previous_native = native
        last_phase = value["phase"]
        if zero and stats["active"] == 0 and root_state["signaled"]:
            value["completion"] = "forced_job_zero" if forced else "natural_job_zero"
            return value


def current_identity():
    """Own process creation identity, not an attempt to adopt somebody's PID."""
    require(os.name == "nt", "manager requires Windows")
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.GetCurrentProcess.argtypes = []
    kernel.GetCurrentProcess.restype = wintypes.HANDLE
    kernel.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR,
                                                 ctypes.POINTER(wintypes.DWORD)]
    kernel.QueryFullProcessImageNameW.restype = wintypes.BOOL
    kernel.GetProcessTimes.argtypes = [wintypes.HANDLE, *([ctypes.POINTER(wintypes.FILETIME)] * 4)]
    kernel.GetProcessTimes.restype = wintypes.BOOL
    times = [wintypes.FILETIME() for _ in range(4)]
    current = kernel.GetCurrentProcess()
    require(kernel.GetProcessTimes(current, *(ctypes.byref(t) for t in times)),
            "manager: own creation identity unavailable")
    size = wintypes.DWORD(32768)
    image = ctypes.create_unicode_buffer(size.value)
    require(kernel.QueryFullProcessImageNameW(current, 0, image, ctypes.byref(size)) and
            0 < size.value < 32768, "manager: own actual image identity unavailable")
    return {"pid": os.getpid(), "creation_time": (times[0].dwHighDateTime << 32) | times[0].dwLowDateTime,
            "image": image.value}


def admission_context(instance, session_id, identity):
    """Shared B ACK gate + C's actual request/SOURCE binding before any Job/root.

    Returns request, owner, manifest and the exact validated dispatch/ACK proof.
    No ACK schema, HANDLE flags or identity matching is duplicated here.
    """
    from godot_win32 import validated_witness_admission
    instance = guarded(instance, "directory")
    admission = stable_json(instance / "admission.json", MAX_JSON)
    require(type(admission) is dict, "manager: dispatch admission object required")
    context = admission.get("context")
    keys(context, {"schema", "session_id", "instance_root", "request_pin", "owner_pin"}, "admission context")
    require(context["schema"] == "bgs-scene-managed-dispatch-context/v1" and
            context["session_id"] == session_id and Path(context["instance_root"]) == instance,
            "manager: admission context mismatch")
    for field, leaf in (("request_pin", "request.json"), ("owner_pin", "owner.json")):
        require(Path(context[field]["path"]) == instance / leaf, "manager: admission pin path mismatch")
    request_raw = read_descriptor(context["request_pin"], MAX_JSON)
    owner_raw = read_descriptor(context["owner_pin"], 1024 * 1024)
    expected_context = {"schema": "bgs-scene-managed-dispatch-context/v1", "session_id": session_id,
        "instance_root": str(instance),
        "request_pin": dict(path=str(instance / "request.json"), **pin_bytes(request_raw)),
        "owner_pin": dict(path=str(instance / "owner.json"), **pin_bytes(owner_raw))}
    ack = validated_witness_admission(admission, identity, context=expected_context)
    witness_output_path(admission, instance)  # C's owned instance boundary, not another ACK validator.
    request = validate_request(decode_json(request_raw), load_registry())
    owner = decode_json(owner_raw)
    keys(owner, {"schema", "session_id", "instance_root", "request_pin", "startup_pin", "native_pin",
                  "staged", "manifest_pin", "msaa_samples", "execution_origin", "admission"}, "owner")
    require(owner["admission"] == resolve_admission(request), "manager: effective admission policy mismatch")
    qualified_dispatch_timeout(admission, owner["admission"])
    require(owner["schema"] == "bgs-scene-managed-owner/v1" and owner["session_id"] == session_id and
            Path(owner["instance_root"]) == instance and Path(request["instance_root"]) == instance and
            request["session_id"] == session_id and owner["request_pin"] == context["request_pin"],
            "manager: owner/request binding mismatch")
    require(Path(owner["manifest_pin"]["path"]) == instance / "manifest.json", "manager: manifest path")
    manifest = decode_json(read_descriptor(owner["manifest_pin"], 1024 * 1024))
    require(type(manifest) is dict and manifest.get("schema") == "bgs-scene-godot-managed-stage/v1" and
            Path(manifest["instance_root"]) == instance, "manager: staged manifest schema/instance")
    require(manifest["source_pins"] == owner["staged"]["source_pins"] and
            manifest["project"] == owner["staged"]["project"] and
            manifest["python_root"] == owner["staged"]["python_root"], "manager: staged manifest mismatch")
    require(Path(manifest["python_root"]) == instance / "scripts" and
            Path(manifest["project"]) == instance / "godot" and
            Path(__file__).resolve() == instance / "scripts" / "godot_host.py",
            "manager: must execute the frozen staged host")
    seen = set()
    for row in manifest["source_pins"]:
        keys(row, {"source", "path", "bytes", "sha256"}, "SOURCE pin")
        relative = Path(row["path"])
        require(row["source"] == row["path"] and not relative.is_absolute() and
                ".." not in relative.parts and row["path"] not in seen,
                "manager: invalid/duplicate staged SOURCE path")
        path = ordinary_path(instance / relative)
        require(path.is_relative_to(instance), "manager: SOURCE path escaped instance")
        read_descriptor({k: row[k] for k in ("bytes", "sha256")} | {"path": str(path)}, 256 * 1024)
        seen.add(row["path"])
    require({"scripts/godot_host.py", "scripts/godot_managed.py", "scripts/godot_sources.py",
             "scripts/godot_win32.py", "scripts/godot_witness.py", "scripts/godot_session.py",
             "scripts/godot_runtime_profiles.json", "godot/scene_worker.gd", "godot/project.godot"} <= seen,
            "manager: host/client/registry/worker SOURCE incomplete")
    # Reuse D's scanner against the frozen producer/consumer files. In particular,
    # a removed worker DEPENDENCIES entry cannot be accepted just because a
    # self-authored manifest also omitted it. No allocation or restaging here.
    from godot_sources import source_closure
    # D retains the full product allowlist's declared edges in its manifest;
    # scene_import is not reachable in a worker-only stage. Select edges whose
    # declaring source is actually staged, preserving every target obligation.
    declared = {name: edges for name, edges in manifest["declared_dependencies"].items() if name in manifest["pins"]}
    closed = source_closure(instance, tuple(manifest["pins"]), allowed=tuple(manifest["pins"]),
                            declared_dependencies=declared, declared_dynamic_loads={},
                            expected_source_pins=manifest["pins"])
    require(closed["pins"] == manifest["pins"] and set(manifest["pins"]) == seen,
            "manager: frozen SOURCE closure/pin mismatch")
    require(Path(owner["startup_pin"]["path"]) == instance / "startup.json" and
            Path(owner["native_pin"]["path"]) == instance / "native" / "worker.exe",
            "manager: startup/native paths mismatch")
    startup = decode_json(read_descriptor(owner["startup_pin"], MAX_JSON))
    expected_startup = {"schema": "bgs-scene-godot-session/v1", "session_id": session_id,
                        "scene": request["scene"], "capture_config": request["capture_config"],
                        "expected_device_name": request["device"]["adapter"]["name"],
                        "work_root": str(instance), "output": str(instance / "worker"),
                        "package_limits": request["package_limits"], "control_limits": request["control_limits"]}
    require(startup == expected_startup, "manager: original nine-field startup mismatch")
    require(not os.path.lexists(instance / "worker") and not os.path.lexists(instance / "final.json"),
            "manager: old worker/final cannot be restarted/adopted")
    require({k: owner["native_pin"][k] for k in ("bytes", "sha256")} ==
            {k: request["native"][k] for k in ("bytes", "sha256")}, "manager: native copy pin mismatch")
    read_descriptor(request["scene"], 64 * 1024 * 1024)
    capture = decode_json(read_descriptor(request["capture_config"], MAX_JSON))
    require(capture_subset(capture, request["device"]["kind"]) == owner["msaa_samples"], "manager: capture/MSAA mismatch")
    return request, owner, manifest, {"dispatch": admission, "ack": ack}


def native_observation(instance):
    records = {}
    phase = "no_native_record"
    for name in ("home/environment-created.json", "home/environment-exited.json", "home/environment-probe.json",
                 "home/admission.json", "home/child-created.json", "home/child-exited.json",
                 *NATIVE_LAUNCH_FAILURE_FILES, "logs/native-result.json"):
        path = instance / name
        if not os.path.lexists(path):
            continue
        try:
            records[name] = {"state": "observed", "record": stable_json(path)}
            phase = name
        except (OSError, ValueError):
            records[name] = {"state": "unavailable_or_changing"}
    return {"records": records, "last_file_phase": phase,
            "scope": "actual native file observations, not liveness; retained child is not inferred from root/ready/closed"}


def run(instance, session_id):
    from godot_win32 import JobOwner
    identity = current_identity()
    instance = guarded(instance, "directory")
    # A malformed admission never acquires a Job or reaches any native spawn.
    request, owner, manifest, proof = admission_context(instance, session_id, identity)
    dispatch = proof["dispatch"]
    witness_output = witness_output_path(dispatch, instance)
    base = {"schema": "bgs-scene-managed-manager/v1", "session_id": session_id,
            "manager": identity, "instance_root": str(instance), "owner_request_verified": True,
            "admission": owner["admission"],
            "admission_timeout": dispatch["admission_timeout"],
            "witness_admission": dispatch["witness_admission"], "witness_context": dispatch["witness_context"],
            "witness_ack": proof["ack"],
            "witness_admission_scope": "shared validator verified this manager's pre-release ACK; not worker readiness or OS exit proof",
            "scope": "manager retained root / owned Job; witness and native child are separate layers"}
    state_path = instance / "manager-status.json"
    job = root = None
    final_written = False
    last_observed_root = None
    with ExitStack() as resources:
        # Holding SOURCE file handles prevents writes/deletes during execution on
        # Windows; descriptor checks still bind exact original bytes, not JSON.
        for row in manifest["source_pins"]:
            pin = {k: row[k] for k in ("bytes", "sha256")} | {"path": str(instance / row["path"])}
            resources.enter_context(LockedExecutable(pin, cap=256 * 1024, pe=False))
        resources.enter_context(LockedExecutable(request["runtime"]["executable"],
            cap=request["runtime"]["executable"]["bytes"], gui=True))
        resources.enter_context(LockedExecutable(owner["native_pin"], cap=MAX_NATIVE))
        argv = native_argv(request, owner["native_pin"]["path"], owner["staged"]["project"],
                           owner["startup_pin"], owner["msaa_samples"])
        publish_json(state_path, dict(base, phase="admitted", native_argv=argv), exclusive=True)
        try:
            job = JobOwner(instance / "logs" / "job.jsonl")
            stdin = resources.enter_context(open(os.devnull, "rb"))
            stdout = resources.enter_context((instance / "logs" / "native-stdout.log").open("xb"))
            stderr = resources.enter_context((instance / "logs" / "native-stderr.log").open("xb"))
            begun = time.monotonic()
            root = job.spawn(argv, cwd=str(instance), stdin=stdin, stdout=stdout, stderr=stderr)

            def publish(value):
                nonlocal last_observed_root
                last_observed_root = value["root"]
                publish_json(state_path, dict(base, **value), exclusive=False)

            final = supervise(job, root, request["execution"], publish, started_at=begun,
                              observe=lambda: native_observation(instance))
            final = dict(base, **final,
                         witness={"state": "independent_pending", "path": str(witness_output)})
            publish_json(instance / "final.json", final, exclusive=True)
            final_written = True
            return 0 if final["completion"] == "natural_job_zero" and final["root"]["exit_code"] == 0 and final.get("failure") is None else 1
        except BaseException as error:
            if not final_written:
                # Never repeat the failing process observation while recording an
                # error. A prior sample is historical, not a terminal readback.
                publish_json(instance / "final.json", dict(base, phase="manager_error", completion="unknown",
                    error=type(error).__name__, winerror=getattr(error, "winerror", None),
                    root=None, last_observed_root=last_observed_root,
                    job_zero_observed=False, kill_on_close_requested=job is not None,
                    native=native_observation(instance),
                    failure_scope="abnormal manager exit; owned Job handle close requests cleanup, not natural ZERO proof"), exclusive=True)
            raise
        finally:
            if job is not None:
                job.close()
            if root is not None:
                root.close()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--instance", required=True)
    parser.add_argument("--session-id", required=True)
    args = parser.parse_args(argv)
    return run(args.instance, args.session_id)


if __name__ == "__main__":
    raise SystemExit(main())
