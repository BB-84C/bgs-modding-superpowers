"""Opt-in Windows lifecycle actors; never a renderer or feature-acceptance stub.

Every actor has a caller-owned root, nonce, hidden stdio, and a hard lifetime.
Importing this file does not bind Win32, create directories, or launch anything.
"""
from __future__ import annotations

import argparse
from contextlib import contextmanager
import ctypes
import importlib.util
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import time
from unittest import mock


def overlaps(a, b):
    return a == b or a.is_relative_to(b) or b.is_relative_to(a)


def validate_root(root, permission, product_root, *, owned_child=False):
    """Read-only preflight, deliberately BEFORE any mkdir, write, or Win32 bind."""
    if os.name != "nt":
        raise ValueError("Windows-only live mechanism test")
    root, product = Path(root), Path(product_root)
    if not root.is_absolute() or ".." in root.parts or root != root.resolve():
        raise ValueError("ordinary absolute owned root required")
    if permission != "lifecycle-live:" + str(root):
        raise ValueError("permission must bind the exact owned root")
    if len(root.parts) < 5 or not root.is_dir():
        raise ValueError("existing deep owned root required")
    folded = [part.casefold() for part in root.parts]
    if not any(folded[i:i + 2] == [".opencode", "artifacts"] for i in range(len(folded) - 1)):
        raise ValueError("owned root must be under workspace .opencode/artifacts")
    forbidden = {".git", "data", "stock game", "savegame", "steamapps", "onedrive", "dropbox", "my drive"}
    if forbidden.intersection(folded) or overlaps(root, product.resolve()):
        raise ValueError("source, game, cloud, or source-ancestor root refused")
    protected = []
    for key in ("OneDrive", "OneDriveConsumer", "OneDriveCommercial", "TEMP", "TMP", "TMPDIR"):
        if os.environ.get(key):
            candidate = Path(os.environ[key]).resolve()
            if owned_child and key in ("TEMP", "TMP", "TMPDIR") and candidate == root / "tmp":
                continue
            protected.append(candidate)
    if os.environ.get("LOCALAPPDATA"):
        protected.append(Path(os.environ["LOCALAPPDATA"]) / "Temp")
    if any(overlaps(root, p) for p in protected):
        raise ValueError("shared temp/cloud overlap refused")
    for path in (*reversed(root.parents), root):
        info = path.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
            raise ValueError("reparse component refused")
    return root


def read_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def publish(path, value):
    with Path(path).open("x", encoding="utf-8") as stream:
        json.dump(value, stream, sort_keys=True)


def until(predicate, seconds=8):
    """Test-side bounded observation; always paired with retained-handle cleanup."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.02)
    raise AssertionError("bounded lifecycle observation did not reach its declared state")


def json_when_ready(path):
    if not Path(path).exists():
        return None
    try:
        return read_json(path)
    except json.JSONDecodeError:
        return None


class Windows:
    """Independent observations. PID opens are QUERY/SYNCHRONIZE ONLY, never kills."""
    def __init__(self):
        if os.name != "nt":
            raise RuntimeError("Win32 gate must precede native binding")
        from ctypes import wintypes as w
        self.w = w
        self.k = ctypes.WinDLL("kernel32", use_last_error=True)
        signatures = {
            "GetCurrentProcess": (w.HANDLE, []),
            "GetProcessId": (w.DWORD, [w.HANDLE]),
            "GetProcessTimes": (w.BOOL, [w.HANDLE, ctypes.POINTER(w.FILETIME), ctypes.POINTER(w.FILETIME), ctypes.POINTER(w.FILETIME), ctypes.POINTER(w.FILETIME)]),
            "QueryFullProcessImageNameW": (w.BOOL, [w.HANDLE, w.DWORD, w.LPWSTR, ctypes.POINTER(w.DWORD)]),
            "WaitForSingleObject": (w.DWORD, [w.HANDLE, w.DWORD]),
            "GetExitCodeProcess": (w.BOOL, [w.HANDLE, ctypes.POINTER(w.DWORD)]),
            "OpenProcess": (w.HANDLE, [w.DWORD, w.BOOL, w.DWORD]),
            "CloseHandle": (w.BOOL, [w.HANDLE]),
            "DuplicateHandle": (w.BOOL, [w.HANDLE, w.HANDLE, w.HANDLE, ctypes.POINTER(w.HANDLE), w.DWORD, w.BOOL, w.DWORD]),
            "TerminateProcess": (w.BOOL, [w.HANDLE, w.UINT]),
            "IsProcessInJob": (w.BOOL, [w.HANDLE, w.HANDLE, ctypes.POINTER(w.BOOL)]),
        }
        for name, (result, args) in signatures.items():
            fn = getattr(self.k, name)
            fn.restype, fn.argtypes = result, args

    def identity(self, handle):
        value = self.kernel_identity(handle)
        return dict(value, image=self.image_name(handle))

    def kernel_identity(self, handle):
        created, exited, kernel, user = (self.w.FILETIME() for _ in range(4))
        if not self.k.GetProcessTimes(handle, ctypes.byref(created), ctypes.byref(exited), ctypes.byref(kernel), ctypes.byref(user)):
            raise ctypes.WinError(ctypes.get_last_error())
        pid = self.k.GetProcessId(handle)
        if not pid:
            raise ctypes.WinError(ctypes.get_last_error())
        return {"pid": int(pid), "creation_time": (created.dwHighDateTime << 32) | created.dwLowDateTime}

    def image_name(self, handle):
        size = self.w.DWORD(32768)
        image = ctypes.create_unicode_buffer(size.value)
        if not self.k.QueryFullProcessImageNameW(handle, 0, image, ctypes.byref(size)):
            raise ctypes.WinError(ctypes.get_last_error())
        return image.value

    def observation(self, handle, expected):
        """Same retained HANDLE facts; image is an explicit alive-time snapshot.

        Never reopen a saved PID for cleanup. An active image-query failure still
        fails; only observed termination permits the earlier image snapshot.
        """
        if (type(expected) is not dict or set(expected) != {"pid", "creation_time", "image"}
                or type(expected["pid"]) is not int or type(expected["creation_time"]) is not int
                or not isinstance(expected["image"], str) or not expected["image"]):
            raise AssertionError("retained observation requires the original alive identity snapshot")
        kernel = self.kernel_identity(handle)
        if kernel != {key: expected[key] for key in ("pid", "creation_time")}:
            raise AssertionError("retained HANDLE PID/creation identity mismatch")
        signaled = self.signaled(handle)
        image_source = "alive_snapshot"
        if not signaled:
            try:
                image = self.image_name(handle)
            except OSError:
                signaled = self.signaled(handle)
                if not signaled:
                    raise
            else:
                if image != expected["image"]:
                    raise AssertionError("active retained HANDLE image mismatch")
                image_source = "alive_query"
                signaled = self.signaled(handle)
        code = None
        if signaled:
            value = self.w.DWORD()
            if not self.k.GetExitCodeProcess(handle, ctypes.byref(value)):
                raise ctypes.WinError(ctypes.get_last_error())
            code = int(value.value)
        return {"identity": dict(expected, **kernel), "signaled": signaled, "exit_code": code,
                "image_source": image_source, "authority": "retained HANDLE PID/creation/Wait/exit; image snapshot captured alive"}

    def signaled(self, handle):
        result = self.k.WaitForSingleObject(handle, 0)
        if result not in (0, 258):
            raise ctypes.WinError(ctypes.get_last_error())
        return result == 0

    @contextmanager
    def observe(self, identity):
        handle = self.k.OpenProcess(0x101000, False, identity["pid"])
        if not handle:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            self.observation(handle, identity)
            yield handle
        finally:
            self.k.CloseHandle(handle)

    def in_job(self, process, job):
        result = self.w.BOOL()
        if not self.k.IsProcessInJob(process, job, ctypes.byref(result)):
            raise ctypes.WinError(ctypes.get_last_error())
        return bool(result.value)

    def kill_retained(self, handle, identity, code=93):
        # No PID-to-kill conversion: only the original/duplicated creation HANDLE.
        before = self.observation(handle, identity)
        requested = not before["signaled"]
        if requested:
            if not self.k.TerminateProcess(handle, code):
                raise ctypes.WinError(ctypes.get_last_error())
        until(lambda: self.signaled(handle))
        result = self.observation(handle, identity)
        result["cleanup_requested"] = requested
        return result


class _Call:
    def __init__(self, function, callback):
        object.__setattr__(self, "function", function)
        object.__setattr__(self, "callback", callback)

    def __getattr__(self, name):
        return getattr(self.function, name)

    def __setattr__(self, name, value):
        setattr(self.function, name, value)

    def __call__(self, *args):
        return self.callback(self.function, args)


class ApiTap:
    """Test instrumentation of actual ctypes calls, not a fake Job implementation.

    Retains an independent duplicate at actual CreateProcessW return. This also
    makes assertion/failure cleanup possible when dispatch never returns a receipt.
    A changed/non-ctypes backend MUST fail coverage, not silently pass injection.
    """
    def __init__(self, windows, fail_assignment=False):
        self.os = windows
        self.fail_assignment = fail_assignment
        self.assignment_calls = 0
        self.jobs = []
        self.created = []
        self.creation_flags = []
        self.cleanup_records = []
        from ctypes import wintypes as w

        class PI(ctypes.Structure):
            _fields_ = [("process", w.HANDLE), ("thread", w.HANDLE), ("pid", w.DWORD), ("tid", w.DWORD)]
        self.PI = PI

    def call(self, name, function, args):
        if name == "AssignProcessToJobObject":
            self.assignment_calls += 1
            if self.fail_assignment:
                ctypes.set_last_error(5)
                return 0
        result = function(*args)
        if result and name == "CreateJobObjectW":
            self.jobs.append(result)
        if result and name == "CreateProcessW":
            self.creation_flags.append(int(args[5]))
            pi = ctypes.cast(args[-1], ctypes.POINTER(self.PI)).contents
            duplicate = self.os.w.HANDLE()
            current = self.os.k.GetCurrentProcess()
            if not self.os.k.DuplicateHandle(current, pi.process, current, ctypes.byref(duplicate), 0, False, 2):
                raise ctypes.WinError(ctypes.get_last_error())
            self.created.append((duplicate.value, self.os.identity(duplicate)))
        return result

    @contextmanager
    def active(self):
        real_loader = ctypes.WinDLL
        tap = self

        class DLL:
            def __init__(self, native):
                self.native = native
                self.functions = {}

            def __getattr__(self, name):
                if name not in self.functions:
                    fn = getattr(self.native, name)
                    self.functions[name] = _Call(fn, lambda f, a: tap.call(name, f, a))
                return self.functions[name]

        def loader(name, *args, **kwargs):
            dll = real_loader(name, *args, **kwargs)
            return DLL(dll) if "kernel32" in str(name).casefold() else dll

        with mock.patch.object(ctypes, "WinDLL", loader), mock.patch.object(ctypes.windll, "kernel32", DLL(real_loader("kernel32", use_last_error=True))):
            yield self

    def cleanup(self):
        failures = []
        for handle, identity in self.created:
            try:
                self.cleanup_records.append(self.os.kill_retained(handle, identity))
            except Exception as error:
                failures.append(str(error))
            finally:
                self.os.k.CloseHandle(handle)
        self.created.clear()
        if failures:
            raise AssertionError("owned retained cleanup failed: " + repr(failures))


def load_product(product_root, name):
    path = Path(product_root) / "scripts" / (name + ".py")
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


def shape_request(root, product_root, registry):
    """Protocol-only input using the producer's registry, NOT runnable assets."""
    profile, qualified = next(iter(registry["profiles"].items()))

    def pin(leaf):
        return {"path": str(root / leaf), "bytes": 1, "sha256": "0" * 64}

    return {
        "schema": "bgs-scene-managed-launch/v1", "session_id": "fixture-protocol",
        "work_root": str(root), "instance_root": str(root / "instance"),
        "product_root": str(product_root), "native": pin("not-a-native.exe"),
        "scene": pin("not-a-scene.json"), "capture_config": pin("not-a-capture.json"),
        "runtime": {"profile": profile, "executable": {"path": str(root / "not-a-runtime.exe"), **qualified["executable"]}},
        "device": {"kind": "hardware", "adapter": {"order": "high_performance", "index": 0,
            "luid_high": 0, "luid_low": 0, "vendor_id": 0, "device_id": 0,
            "subsystem_id": 0, "revision": 0, "name": "protocol-only", "flags": 0}},
        "package_limits": {}, "control_limits": {},
        "execution": {"budget_ms": None, "terminate_owned_on_expiry": False},
    }


def idle_root_admitted(job, process):
    # A controlled root can have additional real descendants (live05 recorded
    # TWO NEW_PROCESS events). The invariant is named-root membership/liveness,
    # not a singleton population or an invented active-count expectation.
    stats = job.accounting()
    return (type(stats.get("active")) is int and stats["active"] > 0
            and process.pid in stats.get("active_pids", []) and not stats["zero_seen"]
            and not process.wait(timeout_ms=0))


def negative_witness_argv(b, case_root, identity, target_handle, expected_creation, *, context):
    """Reuse B's actual context writer + observer argv builder, not its OS backend.

    Stop at the fake observer creation boundary, after B publishes/pins context.
    No witness ACK is fabricated. Each caller supplies a NEW owned case directory.
    """
    case_root = Path(case_root)
    captured = []

    class CapturedObserver(Exception):
        pass

    class Process:
        _suspended = True

        def identity(self):
            return dict(identity)

        def _live_handle(self):
            return 101

        def wait(self, timeout_ms=0):
            return True  # fake construction object; no actual HANDLE observation

        def close(self):
            pass

    class API:
        def create_suspended(self, argv, **kwargs):
            if not hasattr(self, "manager_created"):
                self.manager_created = True
                return Process()
            captured.extend(argv)
            raise CapturedObserver()

        def duplicate_query(self, handle):
            assert handle == 101
            return target_handle

        def identity(self, handle):
            assert handle == target_handle
            return dict(identity)

        def close(self, handle):
            assert handle == target_handle

    with mock.patch.object(b, "_api", return_value=API()):
        try:
            b.dispatch_manager([identity["image"]],
                [sys.executable, "-B", str(Path(b.__file__).with_name("godot_witness.py"))],
                cwd=case_root, log_root=case_root,
                admission_path=case_root / "dispatch-admission.json", context=context)
        except CapturedObserver:
            pass
        else:
            raise AssertionError("construction must stop before observer creation")
    if not captured:
        raise AssertionError("actual B observer argv was not reached")
    # The sole deliberate identity corruption in the stale-creation negative.
    captured[captured.index("--target-creation") + 1] = str(expected_creation)
    return captured


def actor_main():
    parser = argparse.ArgumentParser()
    parser.add_argument("role", choices=("leaf", "tree", "manager"))
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--product-root", type=Path, required=True)
    parser.add_argument("--nonce", required=True)
    parser.add_argument("--permission", required=True)
    parser.add_argument("--prefix", default="actor")
    args = parser.parse_args()
    # Child TEMP is intentionally inside the case; parent preflight already rejected
    # shared temp. Here verify the nonce and tree before any binding or write.
    if os.name != "nt" or not args.root.is_absolute() or args.root != args.root.resolve():
        parser.error("ordinary Windows test root required")
    if read_json(args.root / "owner.json") != {"nonce": args.nonce}:
        parser.error("fixture ownership mismatch")
    validate_root(args.root, args.permission, args.product_root, owned_child=True)
    if not args.prefix.isascii() or not args.prefix.replace("-", "").isalnum():
        parser.error("prefix must be a simple leaf name")
    windows = Windows()
    identity = windows.identity(windows.k.GetCurrentProcess())
    publish(args.root / (args.prefix + "-started.json"), identity)
    deadline = time.monotonic() + 25

    def argv(role, prefix):
        return [sys.executable, "-B", str(Path(__file__).resolve()), role, "--root", str(args.root), "--product-root", str(args.product_root), "--nonce", args.nonce, "--permission", args.permission, "--prefix", prefix]

    if args.role == "tree":
        with (args.root / "tree-child.log").open("xb") as log:
            child = subprocess.Popen(argv("leaf", "grandchild"), cwd=args.root, stdin=subprocess.DEVNULL, stdout=log, stderr=log, creationflags=subprocess.CREATE_NO_WINDOW)
            until(lambda: json_when_ready(args.root / "grandchild-started.json"))
            until(lambda: (args.root / "root-exit").exists())
            # Do not wait for the child: deliberately leave it alive when root exits.
            # Root's real process exit closes its handles. Do not manually close
            # Popen's live handle and then let its destructor poll that closed ID.
        return
    if args.role == "manager":
        sys.path.insert(0, str(args.product_root / "scripts"))
        from godot_win32 import JobOwner
        job = JobOwner(args.root / "manager-job.jsonl")
        try:
            with (args.root / "manager-child.log").open("xb") as log:
                child = job.spawn(argv("tree", "root"), cwd=args.root, stdin=subprocess.DEVNULL, stdout=log, stderr=log)
                try:
                    while time.monotonic() < deadline and not (args.root / "release").exists():
                        job.poll(timeout_ms=50)
                    job.terminate_owned(94)
                    until(lambda: job.accounting()["active"] == 0)
                    publish(args.root / "manager-final.json", job.accounting())
                finally:
                    child.close()
        finally:
            job.close()
        return
    while time.monotonic() < deadline and not (args.root / "release").exists():
        time.sleep(0.02)


if __name__ == "__main__":
    actor_main()
