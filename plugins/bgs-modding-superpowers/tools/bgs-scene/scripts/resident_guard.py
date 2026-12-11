"""Internal Windows watcher. Handles are inherited from the one-shot launcher."""
import ctypes
import sys
import time
from pathlib import Path


def owner_lost(signaled, launcher, owner, handed_off):
    return bool((owner and signaled(owner)) or (not handed_off and signaled(launcher)))


def main(argv):
    root = Path(argv[0])
    job, launcher, owner, worker, detachable = map(int, argv[1:])
    api = ctypes.WinDLL("kernel32", use_last_error=True)
    api.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    api.WaitForSingleObject.restype = ctypes.c_uint32
    api.CloseHandle.argtypes = [ctypes.c_void_p]

    def signaled(handle, timeout=0):
        result = api.WaitForSingleObject(handle, timeout)
        if result not in (0, 258):
            raise ctypes.WinError(ctypes.get_last_error())
        return result == 0

    handed_off = False
    try:
        while not signaled(worker, 250):
            handed_off = handed_off or (bool(detachable) and (root / "control.json").is_file())
            if owner_lost(signaled, launcher, owner, handed_off):
                # Cooperative close leaves a session receipt; the Job
                # also bounds exit if Godot cannot run another main-thread poll.
                (root / "parent-exited").touch(exist_ok=True)
                signaled(worker, 1700)
                break
    finally:
        for handle in (worker, owner, launcher, job):
            if handle:
                api.CloseHandle(handle)


if __name__ == "__main__":
    main(sys.argv[1:])
