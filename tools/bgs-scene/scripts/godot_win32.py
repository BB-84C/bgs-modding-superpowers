"""Windows HANDLE ownership for the managed Godot development entry.

Importing this module has no OS lifecycle effects. Only explicitly created
objects are acted on; PID observations never authorize reopening or killing.
File paths are caller-owned local paths, not an authentication/sandbox claim.
"""
from collections import deque
from contextlib import ExitStack
import ctypes as c
from ctypes import wintypes as w
import hashlib
import json
import math
import os
from pathlib import Path
import stat
import subprocess
import threading
import time
import uuid

QUERY_SYNCHRONIZE = 0x00101000
ABORTED_BEFORE_RESUME = 0xE001
INFINITE = 0xFFFFFFFF
ACTIVE_PROCESS_ZERO = 4
_RECENT_EVENTS = 256
_DEFAULT_ADMISSION_TIMEOUT = object()
_ADMISSION_JSON_LIMIT = 512 * 1024
_WITNESS_BINDING = {
    "access_mask": QUERY_SYNCHRONIZE,
    "same_preopened_handle": True,
    "target_inheritance_disabled": True,
    "termination_permitted": False,
}


def _milliseconds(value):
    if type(value) is not int or not 0 <= value <= INFINITE:
        raise ValueError("timeout_ms must be a DWORD integer")
    return value


def _directory(value):
    path = Path(value)
    if not path.is_absolute() or ".." in path.parts or len(path.parts) < 2:
        raise ValueError("ordinary absolute owned directory required")
    if str(path).startswith(("\\\\", "//")):
        raise ValueError("UNC/device directory refused")
    for part in (*reversed(path.parents), path):
        info = part.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400:
            raise ValueError("reparse directory refused")
        if not stat.S_ISDIR(info.st_mode):
            raise ValueError("directory component required")
    return path


def _new_path(value):
    path = Path(value)
    _directory(path.parent)
    if not path.is_absolute() or path.name in ("", ".", ".."):
        raise ValueError("absolute new leaf required")
    # lstat also detects dangling links. Never resolve away caller path facts.
    try:
        path.lstat()
    except FileNotFoundError:
        return path
    raise FileExistsError(path)


def publish_new_json(path, value):
    """Complete, exclusive local publication. Does not overwrite an old leaf."""
    path = _new_path(path)
    raw = (json.dumps(value, ensure_ascii=True, allow_nan=False, sort_keys=True,
                      indent=2) + "\n").encode("utf-8")
    temporary = path.with_name(path.name + "." + uuid.uuid4().hex + ".writing")
    created = False
    try:
        with temporary.open("xb") as stream:
            created = True
            stream.write(raw)
            stream.flush()
            os.fsync(stream.fileno())
        # Hard-link publication is exclusive on both Windows and POSIX. Readers
        # cannot see a half-written JSON; unsupported filesystems fail closed.
        os.link(temporary, path, follow_symlinks=False)
    finally:
        if created:
            temporary.unlink()


def _canonical_json(value):
    return json.dumps(value, ensure_ascii=True, allow_nan=False, sort_keys=True,
                      separators=(",", ":")).encode("utf-8")


def _exact_json(left, right):
    # Python equality alone treats True == 1 and 1 == 1.0. These admission
    # documents are Python-produced records, not Godot's numeric roundtrip.
    return _canonical_json(left) == _canonical_json(right)


def _identity_record(value):
    if (not isinstance(value, dict) or set(value) != {"pid", "creation_time", "image"}
            or type(value["pid"]) is not int or not 0 < value["pid"] <= 0xFFFFFFFF
            or type(value["creation_time"]) is not int or not 0 < value["creation_time"] < 1 << 64
            or not isinstance(value["image"], str) or not value["image"] or "\0" in value["image"]):
        raise ValueError("invalid actual process identity")
    return value


def _bounded_file(path):
    path = Path(path)
    _directory(path.parent)
    info = path.lstat()
    if (not stat.S_ISREG(info.st_mode) or getattr(info, "st_file_attributes", 0) & 0x400
            or info.st_size > _ADMISSION_JSON_LIMIT):
        raise ValueError("ordinary bounded admission file required")
    with path.open("rb") as stream:
        raw = stream.read(_ADMISSION_JSON_LIMIT + 1)
    if len(raw) != info.st_size or len(raw) > _ADMISSION_JSON_LIMIT:
        raise ValueError("admission file changed or exceeds input bound")
    return raw


def _file_descriptor(path):
    raw = _bounded_file(path)
    return {"path": str(path), "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}


def _pinned_json(descriptor):
    if (not isinstance(descriptor, dict) or set(descriptor) != {"path", "bytes", "sha256"}
            or not isinstance(descriptor["path"], str) or not Path(descriptor["path"]).is_absolute()
            or type(descriptor["bytes"]) is not int or not 0 <= descriptor["bytes"] <= _ADMISSION_JSON_LIMIT
            or not isinstance(descriptor["sha256"], str) or len(descriptor["sha256"]) != 64
            or any(ch not in "0123456789abcdef" for ch in descriptor["sha256"])):
        raise ValueError("invalid admission descriptor")
    raw = _bounded_file(descriptor["path"])
    if len(raw) != descriptor["bytes"] or hashlib.sha256(raw).hexdigest() != descriptor["sha256"]:
        raise ValueError("admission file pin mismatch")

    def pairs(items):
        result = {}
        for key, value in items:
            if key in result:
                raise ValueError("duplicate admission JSON member")
            result[key] = value
        return result

    def nonfinite(_):
        raise ValueError("nonfinite admission JSON number")

    result = json.loads(raw.decode("utf-8"), object_pairs_hook=pairs, parse_constant=nonfinite)
    _canonical_json(result)  # Also reject overflow to nonfinite numeric values.
    return result


def validated_witness_admission(admission, expected_manager, *, context):
    """Read and validate the actual witness ack. Shared by dispatcher and host.

    admission is the full dispatch record; the result is the pinned ack itself.
    This is a managed-local consistency check, not process/file authentication.
    """
    _identity_record(expected_manager)
    if (not isinstance(admission, dict) or admission.get("schema") != "bgs-scene-managed-dispatch/v1"
            or admission.get("state") != "DISPATCHED"):
        raise ValueError("invalid dispatch admission")
    manager = _identity_record(admission.get("manager"))
    observer = _identity_record(admission.get("witness"))
    if (not _exact_json(manager, expected_manager)
            or not _exact_json(admission.get("manager_identity"), manager)
            or not _exact_json(admission.get("witness_identity"), observer)
            or not _exact_json(admission.get("context"), context)):
        raise ValueError("dispatch identity/context binding mismatch")
    if not _exact_json(admission.get("binding"), {
            "target": manager, "access_mask": QUERY_SYNCHRONIZE,
            "same_preopened_handle": True, "termination_permitted": False,
            "inherited_handles": "target-query-synchronize-and-stdio-only"}):
        raise ValueError("dispatch HANDLE binding mismatch")
    output = Path(admission["witness_output"])
    _directory(output.parent)
    if not output.is_absolute() or output.name != "witness.json":
        raise ValueError("invalid witness output binding")
    for key, name in (("witness_admission", "witness-admission.json"),
                      ("witness_context", "witness-context.json")):
        descriptor = admission.get(key)
        if not isinstance(descriptor, dict) or descriptor.get("path") != str(output.with_name(name)):
            raise ValueError("witness admission path binding mismatch")
    source = _pinned_json(admission["witness_context"])
    if not _exact_json(source, {"schema": "bgs-scene-managed-witness-context/v1",
                               "manager": manager, "context": context}):
        raise ValueError("witness context source mismatch")
    ack = _pinned_json(admission["witness_admission"])
    if (not isinstance(ack, dict) or set(ack) != {
            "schema", "state", "manager", "witness", "context", "context_source", "binding"}
            or ack["schema"] != "bgs-scene-managed-witness-admission/v1" or ack["state"] != "ADMITTED"):
        raise ValueError("invalid witness admission ack schema")
    _identity_record(ack["manager"])
    _identity_record(ack["witness"])
    if (not _exact_json(ack["manager"], manager) or not _exact_json(ack["witness"], observer)
            or not _exact_json(ack["context"], context)
            or not _exact_json(ack["context_source"], admission["witness_context"])
            or not _exact_json(ack["binding"], _WITNESS_BINDING)):
        raise ValueError("witness admission identity/context/HANDLE mismatch")
    return ack


class _IO(c.Structure):
    _fields_ = [(n, c.c_ulonglong) for n in
                ("reads", "writes", "other", "read_bytes", "write_bytes", "other_bytes")]


class _Basic(c.Structure):
    _fields_ = [("process_time", c.c_longlong), ("job_time", c.c_longlong),
                ("flags", w.DWORD), ("min_ws", c.c_size_t), ("max_ws", c.c_size_t),
                ("active_limit", w.DWORD), ("affinity", c.c_size_t),
                ("priority", w.DWORD), ("scheduling", w.DWORD)]


class _Extended(c.Structure):
    _fields_ = [("basic", _Basic), ("io", _IO), ("process_memory", c.c_size_t),
                ("job_memory", c.c_size_t), ("peak_process_memory", c.c_size_t),
                ("peak_job_memory", c.c_size_t)]


class _Accounting(c.Structure):
    _fields_ = [(name, c.c_longlong) for name in
                ("user", "kernel", "period_user", "period_kernel")] + [
                    (name, w.DWORD) for name in ("faults", "total", "active", "terminated")]


class _Association(c.Structure):
    _fields_ = [("key", c.c_void_p), ("port", w.HANDLE)]


class _Startup(c.Structure):
    _fields_ = [("cb", w.DWORD), ("reserved", w.LPWSTR), ("desktop", w.LPWSTR),
                ("title", w.LPWSTR)] + [(name, w.DWORD) for name in
                ("x", "y", "width", "height", "chars_x", "chars_y", "fill", "flags")] + [
                    ("show", w.WORD), ("reserved_bytes", w.WORD),
                    ("reserved_data", c.c_void_p), ("stdin", w.HANDLE),
                    ("stdout", w.HANDLE), ("stderr", w.HANDLE)]


class _StartupEx(c.Structure):
    _fields_ = [("startup", _Startup), ("attributes", c.c_void_p)]


class _ProcessInfo(c.Structure):
    _fields_ = [("process", w.HANDLE), ("thread", w.HANDLE),
                ("pid", w.DWORD), ("tid", w.DWORD)]


class _Windows:
    """Thin ctypes calls, separated so unit tests substitute a non-OS backend."""

    def __init__(self):
        if os.name != "nt":
            raise OSError("managed process ownership requires Windows")
        self.k = c.WinDLL("kernel32", use_last_error=True)
        # Only this API owner's currently retained HANDLEs. Values are captured
        # by an actual image query; close() retires them before numeric reuse.
        self._captured_identities = {}
        signatures = {
            "CreateJobObjectW": ([c.c_void_p, w.LPCWSTR], w.HANDLE),
            "SetInformationJobObject": ([w.HANDLE, c.c_int, c.c_void_p, w.DWORD], w.BOOL),
            "QueryInformationJobObject": ([w.HANDLE, c.c_int, c.c_void_p, w.DWORD, c.c_void_p], w.BOOL),
            "AssignProcessToJobObject": ([w.HANDLE, w.HANDLE], w.BOOL),
            "IsProcessInJob": ([w.HANDLE, w.HANDLE, c.POINTER(w.BOOL)], w.BOOL),
            "TerminateJobObject": ([w.HANDLE, w.UINT], w.BOOL),
            "TerminateProcess": ([w.HANDLE, w.UINT], w.BOOL),
            "CloseHandle": ([w.HANDLE], w.BOOL),
            "GetCurrentProcess": ([], w.HANDLE),
            "GetProcessId": ([w.HANDLE], w.DWORD),
            "DuplicateHandle": ([w.HANDLE, w.HANDLE, w.HANDLE, c.POINTER(w.HANDLE),
                                 w.DWORD, w.BOOL, w.DWORD], w.BOOL),
            "SetHandleInformation": ([w.HANDLE, w.DWORD, w.DWORD], w.BOOL),
            "WaitForSingleObject": ([w.HANDLE, w.DWORD], w.DWORD),
            "GetExitCodeProcess": ([w.HANDLE, c.POINTER(w.DWORD)], w.BOOL),
            "ResumeThread": ([w.HANDLE], w.DWORD),
            "QueryFullProcessImageNameW": ([w.HANDLE, w.DWORD, w.LPWSTR, c.POINTER(w.DWORD)], w.BOOL),
            "GetProcessTimes": ([w.HANDLE, *([c.POINTER(w.FILETIME)] * 4)], w.BOOL),
            "CreateIoCompletionPort": ([w.HANDLE, w.HANDLE, c.c_size_t, w.DWORD], w.HANDLE),
            "GetQueuedCompletionStatus": ([w.HANDLE, c.POINTER(w.DWORD),
                                            c.POINTER(c.c_size_t), c.POINTER(c.c_void_p), w.DWORD], w.BOOL),
            "InitializeProcThreadAttributeList": ([c.c_void_p, w.DWORD, w.DWORD,
                                                    c.POINTER(c.c_size_t)], w.BOOL),
            "UpdateProcThreadAttribute": ([c.c_void_p, w.DWORD, c.c_size_t, c.c_void_p,
                                           c.c_size_t, c.c_void_p, c.c_void_p], w.BOOL),
            "DeleteProcThreadAttributeList": ([c.c_void_p], None),
            "CreateProcessW": ([w.LPCWSTR, w.LPWSTR, c.c_void_p, c.c_void_p, w.BOOL,
                                w.DWORD, c.c_void_p, w.LPCWSTR, c.POINTER(_StartupEx),
                                c.POINTER(_ProcessInfo)], w.BOOL),
        }
        for name, (args, result) in signatures.items():
            function = getattr(self.k, name)
            function.argtypes = args
            function.restype = result

    @staticmethod
    def require(ok):
        if not ok:
            raise c.WinError(c.get_last_error())

    def close(self, handle):
        getattr(self, "_captured_identities", {}).pop(self._handle_key(handle), None)
        self.require(self.k.CloseHandle(handle))

    @staticmethod
    def _handle_key(handle):
        return handle.value if isinstance(handle, c.c_void_p) else int(handle)

    def _process_coordinates(self, handle):
        pid = self.k.GetProcessId(handle)
        self.require(pid)
        times = [w.FILETIME() for _ in range(4)]
        self.require(self.k.GetProcessTimes(handle, *(c.byref(t) for t in times)))
        return {"pid": int(pid),
                "creation_time": times[0].dwHighDateTime << 32 | times[0].dwLowDateTime}

    def _process_image(self, handle):
        size = w.DWORD(32768)
        image = c.create_unicode_buffer(size.value)
        self.require(self.k.QueryFullProcessImageNameW(handle, 0, image, c.byref(size)))
        if not 0 < size.value < len(image) or not image.value:
            raise RuntimeError("invalid process image query result")
        return image.value

    @staticmethod
    def _same_coordinates(current, original):
        if any(current[key] != original[key] for key in ("pid", "creation_time")):
            raise RuntimeError("retained HANDLE PID/creation identity mismatch")

    def identity_observation(self, handle, *, refresh_image=True):
        """Fresh HANDLE coordinates/state, with explicitly historical image.

        Owned Job supervision uses refresh_image=False after admission on the
        same HANDLE. Windows can deny the image query during teardown even
        before the process becomes signaled. That path query is not needed to
        revalidate PID, creation time, wait or exit on the retained object.
        Initial admission and other live identity queries remain strict.
        """
        if not hasattr(self, "_captured_identities"):
            self._captured_identities = {}
        key = self._handle_key(handle)
        original = self._captured_identities.get(key)
        if not refresh_image and original is None:
            raise RuntimeError("retained HANDLE requires initial captured identity")
        coordinates = self._process_coordinates(handle)
        if original is not None:
            self._same_coordinates(coordinates, original)
        signaled = self.wait(handle, 0)
        queried = False
        image_error = None
        if refresh_image and (original is None or not signaled):
            queried = True
            try:
                image = self._process_image(handle)
            except OSError as error:
                # An alive failure is still a failure. Only an actual transition
                # to signaled permits the previously captured image, and all
                # coordinates plus exit code must remain readable on THIS handle.
                if original is None or not self.wait(handle, 0):
                    raise
                coordinates = self._process_coordinates(handle)
                self._same_coordinates(coordinates, original)
                signaled = True
                image_error = getattr(error, "winerror", None)
            else:
                if original is None:
                    original = _identity_record(dict(coordinates, image=image))
                    self._captured_identities[key] = dict(original)
                elif image != original["image"]:
                    raise RuntimeError("retained active process image differs from original capture")
                signaled = self.wait(handle, 0)
        code = self.exit_code(handle) if signaled else None
        return {"identity": dict(coordinates, image=original["image"]),
                "signaled": signaled, "exit_code": code,
                "coordinate_source": "GetProcessId/GetProcessTimes on retained HANDLE",
                "image_source": "initial_successful_query_on_retained_handle",
                "image_queried_this_observation": queried, "image_query_error": image_error,
                "authority": "continuously retained HANDLE; image is original capture, not a fresh post-exit path"}

    def identity(self, handle):
        """Stable three-field identity; image is the original HANDLE capture.

        Coordinates are always reacquired. Live image queries must succeed;
        signaled retained objects use the captured image and fresh exit proof.
        """
        return self.identity_observation(handle)["identity"]

    def current_identity(self):
        return self.identity(self.k.GetCurrentProcess())

    def wait(self, handle, timeout_ms):
        result = self.k.WaitForSingleObject(handle, _milliseconds(timeout_ms))
        if result == 0:
            return True
        if result == 258:
            return False
        if result == INFINITE:
            raise c.WinError(c.get_last_error())
        raise RuntimeError("unexpected process wait result")

    def exit_code(self, handle):
        code = w.DWORD()
        self.require(self.k.GetExitCodeProcess(handle, c.byref(code)))
        return int(code.value)

    def resume(self, thread):
        result = self.k.ResumeThread(thread)
        if result == INFINITE:
            raise c.WinError(c.get_last_error())
        if result != 1:
            raise RuntimeError("new primary thread suspend count is not one")

    def set_inherit(self, handle, inherit):
        self.require(self.k.SetHandleInformation(handle, 1, int(bool(inherit))))

    def _duplicate(self, handle, access, inherit, options=0):
        result = w.HANDLE()
        current = self.k.GetCurrentProcess()
        self.require(self.k.DuplicateHandle(current, handle, current, c.byref(result),
                                             access, inherit, options))
        return result.value

    def duplicate_query(self, handle):
        return self._duplicate(handle, QUERY_SYNCHRONIZE, True)

    def create_suspended(self, argv, *, cwd, stdin, stdout, stderr,
                         environment=None, inherited_handles=()):
        import msvcrt

        args = [os.fspath(arg) for arg in argv]
        if not args or any("\0" in arg for arg in args):
            raise ValueError("nonempty NUL-free argv required")
        command = subprocess.list2cmdline(args)
        if len(command.encode("utf-16-le")) // 2 + 1 > 32767:
            raise ValueError("Windows command line exceeds UTF-16 limit")
        env_buffer = None
        if environment is not None:
            items = []
            for key, value in sorted(environment.items(), key=lambda pair: pair[0].upper()):
                if not isinstance(key, str) or not key or "=" in key or "\0" in key:
                    raise ValueError("invalid environment key")
                if not isinstance(value, str) or "\0" in value:
                    raise ValueError("invalid environment value")
                items.append(key + "=" + value)
            env_buffer = c.create_unicode_buffer("\0".join(items) + "\0\0")
        process = None
        try:
            with ExitStack() as stack:
                process = self._create_with_attributes(command, cwd, stdin, stdout, stderr,
                                                       env_buffer, inherited_handles, stack, msvcrt)
            return process
        except BaseException:
            # Attribute/stdio cleanup can also fail AFTER CreateProcess. Keep
            # ownership locally until those resources have been released.
            if process is not None:
                try:
                    process._abort_suspended()
                finally:
                    process.close()
            raise

    def _create_with_attributes(self, command, cwd, stdin, stdout, stderr,
                                env_buffer, inherited_handles, stack, msvcrt):
        def std_handle(value, mode):
            if value is None or value == subprocess.DEVNULL:
                value = stack.enter_context(open(os.devnull, mode))
            fd = value if type(value) is int else value.fileno()
            raw = msvcrt.get_osfhandle(fd)
            duplicate = self._duplicate(raw, 0, True, 2)  # DUPLICATE_SAME_ACCESS
            stack.callback(self.close, duplicate)
            return duplicate

        input_handle = std_handle(stdin, "rb")
        output_handle = std_handle(stdout, "wb")
        error_handle = output_handle if stderr == subprocess.STDOUT else std_handle(stderr, "wb")
        handles = list(dict.fromkeys([input_handle, output_handle, error_handle, *inherited_handles]))
        size = c.c_size_t()
        # First call sizes the variable attribute list (expected FALSE).
        self.k.InitializeProcThreadAttributeList(None, 1, 0, c.byref(size))
        if not size.value:
            raise c.WinError(c.get_last_error())
        storage = c.create_string_buffer(size.value)
        self.require(self.k.InitializeProcThreadAttributeList(storage, 1, 0, c.byref(size)))
        stack.callback(self.k.DeleteProcThreadAttributeList, storage)
        handle_list = (w.HANDLE * len(handles))(*handles)
        self.require(self.k.UpdateProcThreadAttribute(storage, 0, 0x20002, handle_list,
                                                      c.sizeof(handle_list), None, None))
        startup = _StartupEx()
        startup.startup.cb = c.sizeof(startup)
        startup.startup.flags = 0x100  # STARTF_USESTDHANDLES
        startup.startup.stdin = input_handle
        startup.startup.stdout = output_handle
        startup.startup.stderr = error_handle
        startup.attributes = c.cast(storage, c.c_void_p)
        info = _ProcessInfo()
        # No breakaway; no console; original process and primary thread are
        # owned directly, never simultaneously owned by Popen/_winapi.
        flags = 0x4 | 0x08000000 | 0x00080000 | 0x00000400
        self.require(self.k.CreateProcessW(None, c.create_unicode_buffer(command), None, None,
                                           True, flags, env_buffer, os.fspath(cwd),
                                           c.byref(startup), c.byref(info)))
        return OwnedProcess(info.process, int(info.pid), info.thread, api=self)

    def create_job(self):
        job = self.k.CreateJobObjectW(None, None)
        self.require(job)
        port = None
        try:
            limits = _Extended()
            limits.basic.flags = 0x2000  # KILL_ON_JOB_CLOSE only; no breakaway.
            self.require(self.k.SetInformationJobObject(job, 9, c.byref(limits), c.sizeof(limits)))
            port = self.k.CreateIoCompletionPort(w.HANDLE(-1), None, 0, 1)
            self.require(port)
            link = _Association(1, port)
            self.require(self.k.SetInformationJobObject(job, 7, c.byref(link), c.sizeof(link)))
            return job, port
        except BaseException:
            try:
                if port:
                    self.close(port)
            finally:
                self.close(job)
            raise

    def assign(self, job, process):
        self.require(self.k.AssignProcessToJobObject(job, process))

    def in_job(self, process, job):
        member = w.BOOL()
        self.require(self.k.IsProcessInJob(process, job, c.byref(member)))
        return bool(member.value)

    def terminate_process(self, process, exit_code):
        self.require(self.k.TerminateProcess(process, exit_code))

    def terminate_job(self, job, exit_code):
        self.require(self.k.TerminateJobObject(job, exit_code))

    def next_completion(self, port, timeout_ms):
        message, key, pid = w.DWORD(), c.c_size_t(), c.c_void_p()
        ok = self.k.GetQueuedCompletionStatus(port, c.byref(message), c.byref(key),
                                              c.byref(pid), _milliseconds(timeout_ms))
        if not ok:
            error = c.get_last_error()
            if error == 258 and not pid.value:
                return None
            raise c.WinError(error)
        return {"message": message.value, "key": key.value, "pid": pid.value}

    def accounting(self, job):
        stats = _Accounting()
        self.require(self.k.QueryInformationJobObject(job, 1, c.byref(stats), c.sizeof(stats), None))
        return {name: int(getattr(stats, name)) for name, _ in stats._fields_}

    def active_pids(self, job):
        # A bounded query representation, not a session lifetime/packet limit.
        capacity = 64
        for _ in range(12):
            buffer = c.create_string_buffer(8 + c.sizeof(c.c_size_t) * capacity)
            returned = w.DWORD()
            ok = self.k.QueryInformationJobObject(job, 3, buffer, len(buffer), c.byref(returned))
            assigned = c.c_uint32.from_buffer(buffer, 0).value
            count = c.c_uint32.from_buffer(buffer, 4).value
            if not ok and c.get_last_error() != 234:  # ERROR_MORE_DATA
                raise c.WinError(c.get_last_error())
            if not ok or count < assigned:
                capacity = max(capacity * 2, assigned)
                if capacity > 65536:
                    break
                continue
            if count > assigned or count > capacity or not 8 + count * c.sizeof(c.c_size_t) <= returned.value <= len(buffer):
                raise RuntimeError("invalid Job process-list range")
            return list((c.c_size_t * count).from_buffer(buffer, 8))
        raise RuntimeError("Job process-list exceeds bounded observation capacity")


def _api():
    return _Windows()


class OwnedProcess:
    """Unique owner of original process HANDLE (and suspended primary thread)."""

    def __init__(self, handle, pid, thread=None, *, api=None):
        self._api = api if api is not None else _api()
        self._handle = handle
        self._thread = thread
        self.pid = pid
        self._suspended = thread is not None

    def __copy__(self):
        raise TypeError("OwnedProcess cannot be copied")

    def __deepcopy__(self, memo):
        raise TypeError("OwnedProcess cannot be copied")

    def _live_handle(self):
        if self._handle is None:
            raise RuntimeError("process HANDLE already closed")
        return self._handle

    def identity(self):
        """Return PID/creation/image; image denotes the original pre-resume capture.

        The retained OS object is revalidated, including wait/exit for a signaled
        process. This does not claim a fresh image-path query after termination.
        """
        identity = self._api.identity(self._live_handle())
        if identity["pid"] != self.pid:
            raise RuntimeError("original process HANDLE/PID mismatch")
        return identity

    def identity_observation(self):
        """Optional expanded provenance without changing identity()'s wire shape."""
        observation = self._api.identity_observation(self._live_handle())
        if observation["identity"]["pid"] != self.pid:
            raise RuntimeError("original process HANDLE/PID mismatch")
        return observation

    def retained_observation(self):
        """Observe an admitted process without re-querying its captured image."""
        observation = self._api.identity_observation(self._live_handle(), refresh_image=False)
        if observation["identity"]["pid"] != self.pid:
            raise RuntimeError("original process HANDLE/PID mismatch")
        return observation

    def wait(self, timeout_ms=0):
        return self._api.wait(self._live_handle(), _milliseconds(timeout_ms))

    def exit_code(self):
        return self._api.exit_code(self._live_handle()) if self.wait(0) else None

    def _resume(self):
        if not self._suspended or self._thread is None:
            raise RuntimeError("process is not newly suspended")
        self._api.resume(self._thread)
        self._suspended = False
        thread, self._thread = self._thread, None
        self._api.close(thread)

    def _abort_suspended(self):
        if self._suspended:
            self._api.terminate_process(self._live_handle(), ABORTED_BEFORE_RESUME)
            self._suspended = False

    def close(self):
        # Clear ownership before each CloseHandle attempt; never double-close a
        # numeric value that could subsequently be recycled by the OS.
        try:
            if self._thread is not None:
                thread, self._thread = self._thread, None
                self._api.close(thread)
        finally:
            if self._handle is not None:
                handle, self._handle = self._handle, None
                self._api.close(handle)


class JobOwner:
    """Unnamed Job + continuously drained IOCP; disk journal is authoritative."""

    def __copy__(self):
        raise TypeError("JobOwner cannot be copied")

    def __deepcopy__(self, memo):
        raise TypeError("JobOwner cannot be copied")

    def __init__(self, journal_path):
        self._api = _api()  # Platform guard before file effects.
        self._job = self._port = self._stream = None
        self._thread = None
        self._thread_started = False
        self._closed = False
        self._forced = False
        self._zero_seen = False
        self._error = None
        self._condition = threading.Condition()
        self._stop = threading.Event()
        self._recent = deque(maxlen=_RECENT_EVENTS)
        self._count = self._bytes = 0
        self._sha = hashlib.sha256()
        self._path = _new_path(journal_path)
        try:
            self._stream = self._path.open("xb")
            self._job, self._port = self._api.create_job()
            self._thread = threading.Thread(target=self._drain, name="managed-job-iocp", daemon=True)
            self._thread.start()
            self._thread_started = True
        except BaseException:
            self.close()
            raise

    def _check(self):
        if self._closed:
            raise RuntimeError("JobOwner already closed")
        if self._error is not None:
            raise RuntimeError("Job IOCP journal drain failed") from self._error

    def _drain_once(self, timeout_ms):
        event = self._api.next_completion(self._port, timeout_ms)
        if event is None:
            return False
        with self._condition:
            row = dict(event, sequence=self._count, at=time.time(), dequeue_monotonic=time.monotonic())
            raw = (json.dumps(row, sort_keys=True, separators=(",", ":")) + "\n").encode("utf-8")
            self._stream.write(raw)
            self._stream.flush()
            self._sha.update(raw)
            self._bytes += len(raw)
            self._count += 1
            if event["key"] != 1:
                raise RuntimeError("unexpected IOCP ownership key")
            self._recent.append(row)
            if event["message"] == ACTIVE_PROCESS_ZERO:
                self._zero_seen = True
            self._condition.notify_all()
        return True

    def _drain(self):
        try:
            while not self._stop.is_set():
                self._drain_once(100)
            # Closing our sole Job HANDLE ends event production. Preserve the
            # queued tail as well, not just the event last seen by the caller.
            while self._drain_once(0):
                pass
        except BaseException as error:
            with self._condition:
                self._error = error
                self._condition.notify_all()

    def spawn(self, argv, *, cwd, stdin, stdout, stderr, environment=None):
        self._check()
        child = self._api.create_suspended(argv, cwd=cwd, stdin=stdin, stdout=stdout,
                                           stderr=stderr, environment=environment)
        try:
            self._api.assign(self._job, child._live_handle())
            if not self._api.in_job(child._live_handle(), self._job):
                raise RuntimeError("new root is not in the specific owned Job")
            child.identity()
            self._check()
            child._resume()
            return child
        except BaseException:
            try:
                child._abort_suspended()
            finally:
                child.close()
            raise

    def poll(self, timeout_ms=100):
        timeout_ms = _milliseconds(timeout_ms)
        with self._condition:
            self._check()
            if not self._recent and timeout_ms:
                self._condition.wait(timeout_ms / 1000)
                self._check()
            result = list(self._recent)
            self._recent.clear()
            return result

    def accounting(self):
        self._check()
        stats = self._api.accounting(self._job)
        pids = self._api.active_pids(self._job)
        with self._condition:
            self._check()
            return dict(stats, accounting=dict(stats), active_pids=pids,
                        zero_seen=self._zero_seen, forced_cleanup=self._forced,
                        job_closed=False, journal={"path": str(self._path),
                        "packet_count": self._count, "bytes": self._bytes,
                        "sha256": self._sha.hexdigest(), "flushed": True})

    def terminate_owned(self, exit_code):
        self._check()
        self._api.terminate_job(self._job, _milliseconds(exit_code))
        self._forced = True

    def close(self):
        if self._closed:
            return
        error = self._error
        try:
            if self._job is not None:
                # Closing an active Job is forced cleanup, not natural ZERO.
                try:
                    if self._api.accounting(self._job)["active"]:
                        self._forced = True
                except BaseException as exc:
                    self._forced = True
                    error = error or exc
                job, self._job = self._job, None
                self._api.close(job)
        finally:
            self._stop.set()
            if self._thread_started:
                self._thread.join(timeout=2)
                if self._thread.is_alive():
                    # Do not close an IOCP/file still in use by the drain.
                    raise RuntimeError("IOCP drain did not stop; handles retained")
            try:
                if self._port is not None:
                    port, self._port = self._port, None
                    self._api.close(port)
            finally:
                if self._stream is not None:
                    stream, self._stream = self._stream, None
                    stream.close()
                self._closed = True
        error = error or self._error
        if error is not None:
            raise RuntimeError("Job closed with failed observation") from error


def _admission_budget(timeout_ms, origin):
    default = timeout_ms is _DEFAULT_ADMISSION_TIMEOUT
    timeout_ms = 30000 if default else timeout_ms
    if type(timeout_ms) is not int or timeout_ms <= 0:
        raise ValueError("admission_timeout_ms must be a positive integer")
    try:
        if not math.isfinite(timeout_ms / 1000):
            raise ValueError("admission timeout is not representable")
    except OverflowError:
        raise ValueError("admission timeout is not representable") from None
    if origin is None:
        origin = "default" if default else "caller"
    if not isinstance(origin, str) or not origin or len(origin) > 128:
        raise ValueError("admission_timeout_origin must be a nonempty bounded string")
    return {"effective_ms": timeout_ms, "origin": origin}


def _wait_witness_admission(observer, receipt, ack_path, *, context, timeout_ms):
    deadline = time.monotonic() + timeout_ms / 1000
    while True:
        if time.monotonic() >= deadline:
            raise TimeoutError("witness admission handshake timed out before workload release")
        if observer.wait(0):
            raise RuntimeError("witness exited before verified admission")
        try:
            ack_path.lstat()
        except FileNotFoundError:
            pass
        else:
            # The child exclusively publishes complete JSON. A present but bad
            # ack is a failure, not a transient reason to keep retrying.
            receipt["witness_admission"] = _file_descriptor(ack_path)
            validated_witness_admission(receipt, receipt["manager"], context=context)
            if time.monotonic() >= deadline:
                raise TimeoutError("witness admission validation exceeded handshake budget")
            if observer.wait(0):
                raise RuntimeError("witness exited during admission validation")
            return
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("witness admission handshake timed out before workload release")
        # HANDLE wait detects an init failure promptly; the bounded interval
        # also checks for the child's file ack. It is not a session idle timer.
        observer.wait(min(50, max(1, math.ceil(remaining * 1000))))


def _cleanup_unadmitted(process, timeout_ms):
    """Only a process created suspended by THIS dispatch, before workload release."""
    if not process.wait(0):
        process._api.terminate_process(process._live_handle(), ABORTED_BEFORE_RESUME)
        process._suspended = False
    deadline = time.monotonic() + timeout_ms / 1000
    while not process.wait(0):
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError("unadmitted owned process cleanup exit is unconfirmed")
        process.wait(min(50, max(1, math.ceil(remaining * 1000))))


def dispatch_manager(manager_argv, witness_argv, *, cwd, log_root, admission_path, context,
                     admission_timeout_ms=_DEFAULT_ADMISSION_TIMEOUT, admission_timeout_origin=None):
    budget = _admission_budget(admission_timeout_ms, admission_timeout_origin)
    api = _api()  # No files/launch side effects on unsupported platforms.
    cwd, log_root = _directory(cwd), _directory(log_root)
    admission_path = _new_path(admission_path)
    witness_output = _new_path(log_root / "witness.json")
    ack_path = _new_path(log_root / "witness-admission.json")
    context_path = _new_path(log_root / "witness-context.json")
    logs = {name: str(_new_path(log_root / (name.replace("_", "-") + ".log"))) for name in
            ("manager_stdout", "manager_stderr", "witness_stdout", "witness_stderr")}
    # Fail serialization before creating even the suspended manager.
    json.dumps(context, allow_nan=False)
    manager = observer = None
    target_handle = None
    try:
        with ExitStack() as stack:
            streams = {name: stack.enter_context(Path(path).open("xb")) for name, path in logs.items()}
            manager = api.create_suspended(manager_argv, cwd=cwd, stdin=subprocess.DEVNULL,
                                            stdout=streams["manager_stdout"], stderr=streams["manager_stderr"])
            target = manager.identity()
            target_handle = api.duplicate_query(manager._live_handle())
            if api.identity(target_handle) != target:
                raise RuntimeError("query duplicate identity mismatch")
            publish_new_json(context_path, {"schema": "bgs-scene-managed-witness-context/v1",
                                            "manager": target, "context": context})
            context_source = _file_descriptor(context_path)
            observer_args = [*witness_argv, "--target-handle", str(target_handle),
                             "--target-pid", str(target["pid"]), "--target-creation",
                             str(target["creation_time"]), "--target-image", target["image"],
                             "--output", str(witness_output), "--context-path", str(context_path),
                             "--context-bytes", str(context_source["bytes"]),
                             "--context-sha256", context_source["sha256"],
                             "--admission-output", str(ack_path)]
            observer = api.create_suspended(observer_args, cwd=cwd, stdin=subprocess.DEVNULL,
                                             stdout=streams["witness_stdout"], stderr=streams["witness_stderr"],
                                             inherited_handles=(target_handle,))
            observer_identity = observer.identity()
            api.set_inherit(target_handle, False)
            receipt = {"schema": "bgs-scene-managed-dispatch/v1", "state": "DISPATCHED",
                       "manager": target, "witness": observer_identity,
                       "manager_identity": target, "witness_identity": observer_identity,
                       "admission_path": str(admission_path), "witness_output": str(witness_output),
                       "witness_context": context_source, "admission_timeout": budget,
                       "logs": logs, "binding": {"target": target, "access_mask": QUERY_SYNCHRONIZE,
                       "same_preopened_handle": True, "termination_permitted": False,
                       "inherited_handles": "target-query-synchronize-and-stdio-only"}, "context": context}
            observer._resume()
            _wait_witness_admission(observer, receipt, ack_path, context=context,
                                    timeout_ms=budget["effective_ms"])
            publish_new_json(admission_path, receipt)
            manager._resume()
            return receipt
    except BaseException as error:
        # Scope is the two ORIGINAL objects created suspended by this dispatch.
        # Before manager release, a resumed witness can still be stuck in init;
        # terminate/confirm that owned object too, never an arbitrary PID.
        if manager is not None and manager._suspended:
            for process in (manager, observer):
                if process is not None:
                    try:
                        _cleanup_unadmitted(process, budget["effective_ms"])
                    except BaseException as cleanup_error:
                        error.add_note("owned pre-admission cleanup: " + str(cleanup_error))
        raise
    finally:
        try:
            if target_handle is not None:
                api.close(target_handle)
        finally:
            try:
                if observer is not None:
                    observer.close()
            finally:
                if manager is not None:
                    manager.close()
