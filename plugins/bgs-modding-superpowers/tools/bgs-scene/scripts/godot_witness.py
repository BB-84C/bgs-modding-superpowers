"""Independent query-only witness for one inherited, continuously held HANDLE."""
import argparse
import time

from godot_win32 import (INFINITE, _api, _exact_json, _identity_record, _new_path,
                         _pinned_json, _WITNESS_BINDING, publish_new_json)


def admit_inherited_handle(api, handle, expected, *, context_source, admission_path):
    """Child-produced acknowledgement, after verifying the actual inherited object."""
    api.set_inherit(handle, False)
    target = _identity_record(api.identity(handle))
    _identity_record(expected)
    if not _exact_json(target, expected):
        raise RuntimeError("inherited target identity mismatch before admission")
    source = _pinned_json(context_source)
    if (not isinstance(source, dict) or set(source) != {"schema", "manager", "context"}
            or source["schema"] != "bgs-scene-managed-witness-context/v1"
            or not _exact_json(source["manager"], target)):
        raise ValueError("witness context is not bound to inherited target")
    observer = _identity_record(api.current_identity())
    ack = {"schema": "bgs-scene-managed-witness-admission/v1", "state": "ADMITTED",
           "manager": target, "witness": observer, "context": source["context"],
           "context_source": context_source, "binding": dict(_WITNESS_BINDING)}
    publish_new_json(admission_path, ack)
    return ack


def observe_handle(api, handle, expected):
    if api.identity(handle) != expected:
        raise RuntimeError("inherited target identity mismatch")
    if not api.wait(handle, INFINITE):
        raise RuntimeError("infinite target wait unexpectedly timed out")
    return {"schema": "bgs-scene-managed-witness/v1", "state": "exited",
            "target": expected, "target_exit_verified": True,
            "exit_code": api.exit_code(handle), "terminated_anything": False,
            "authority": "same-preopened-inherited-query-synchronize-handle",
            "observed_at": time.time()}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target-handle", type=int, required=True)
    parser.add_argument("--target-pid", type=int, required=True)
    parser.add_argument("--target-creation", type=int, required=True)
    parser.add_argument("--target-image", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--context-path", required=True)
    parser.add_argument("--context-bytes", type=int, required=True)
    parser.add_argument("--context-sha256", required=True)
    parser.add_argument("--admission-output", required=True)
    args = parser.parse_args(argv)
    if args.target_handle <= 0 or args.target_pid <= 0 or args.target_creation <= 0:
        parser.error("positive inherited HANDLE/PID/creation required")
    api = _api()
    expected = {"pid": args.target_pid, "creation_time": args.target_creation,
                "image": args.target_image}
    try:
        output = _new_path(args.output)
        admission_path = _new_path(args.admission_output)
        if admission_path != output.with_name("witness-admission.json"):
            raise ValueError("witness admission output must be the bound log leaf")
        context_source = {"path": args.context_path, "bytes": args.context_bytes,
                          "sha256": args.context_sha256}
        if args.context_path != str(output.with_name("witness-context.json")):
            raise ValueError("witness context must be the bound log leaf")
        try:
            admit_inherited_handle(api, args.target_handle, expected, context_source=context_source,
                                   admission_path=admission_path)
            result = observe_handle(api, args.target_handle, expected)
        except Exception as error:
            result = {"schema": "bgs-scene-managed-witness/v1", "state": "observation_failed",
                      "target": expected, "target_exit_verified": False, "exit_code": None,
                      "terminated_anything": False, "authority": "inherited-handle-observation-failed",
                      "observed_at": time.time(),
                      "error": {"type": type(error).__name__, "message": str(error)}}
        publish_new_json(output, result)
        return 0 if result["target_exit_verified"] else 1
    finally:
        api.close(args.target_handle)


if __name__ == "__main__":
    raise SystemExit(main())
