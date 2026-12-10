"""Minimal Windows named-pipe client for the xEdit automation daemon.

The daemon serves one message-mode pipe per process (`\\.\pipe\xedit-<pid>`) once every plugin has
loaded. Requests and replies are single UTF-8 JSON messages; this module speaks only that framing so
the scene worker can read live records without the shared MCP server.
"""
import ctypes
import json
import time
from ctypes import wintypes

GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
PIPE_READMODE_MESSAGE = 2
ERROR_MORE_DATA = 234
ERROR_PIPE_BUSY = 231
ERROR_FILE_NOT_FOUND = 2
ERROR_ACCESS_DENIED = 5
MAX_REPLY_BYTES = 8 * 1024 * 1024


class PipeError(RuntimeError):
    pass


kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
CreateFileW = kernel32.CreateFileW
CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.LPVOID,
                        wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
CreateFileW.restype = wintypes.HANDLE
CloseHandle = kernel32.CloseHandle
CloseHandle.argtypes = [wintypes.HANDLE]
CloseHandle.restype = wintypes.BOOL
SetNamedPipeHandleState = kernel32.SetNamedPipeHandleState
SetNamedPipeHandleState.argtypes = [wintypes.HANDLE, wintypes.LPDWORD, wintypes.LPDWORD, wintypes.LPDWORD]
SetNamedPipeHandleState.restype = wintypes.BOOL
WriteFile = kernel32.WriteFile
WriteFile.argtypes = [wintypes.HANDLE, wintypes.LPCVOID, wintypes.DWORD, wintypes.LPDWORD, wintypes.LPVOID]
WriteFile.restype = wintypes.BOOL
ReadFile = kernel32.ReadFile
ReadFile.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD, wintypes.LPDWORD, wintypes.LPVOID]
ReadFile.restype = wintypes.BOOL
PeekNamedPipe = kernel32.PeekNamedPipe
PeekNamedPipe.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD, wintypes.LPDWORD,
                          wintypes.LPDWORD, wintypes.LPDWORD]
PeekNamedPipe.restype = wintypes.BOOL
WaitNamedPipeW = kernel32.WaitNamedPipeW
WaitNamedPipeW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD]
WaitNamedPipeW.restype = wintypes.BOOL
INVALID_HANDLE_VALUE = wintypes.HANDLE(-1).value


def pipe_name(pid):
    return "\\\\.\\pipe\\xedit-%d" % int(pid)


class XeditPipe:
    """One synchronous request/reply exchange per call; reconnects if the server dropped us."""

    def __init__(self, pid):
        self.pid = int(pid)
        self._handle = None

    def close(self):
        if self._handle is not None:
            CloseHandle(self._handle)
            self._handle = None

    def __enter__(self):
        return self

    def __exit__(self, *_exc):
        self.close()

    def _connect(self, timeout_ms):
        name = pipe_name(self.pid)
        deadline = time.monotonic() + timeout_ms / 1000.0
        while True:
            handle = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, None, OPEN_EXISTING, 0, None)
            if handle != INVALID_HANDLE_VALUE:
                mode = wintypes.DWORD(PIPE_READMODE_MESSAGE)
                if not SetNamedPipeHandleState(handle, ctypes.byref(mode), None, None):
                    error = ctypes.get_last_error()
                    CloseHandle(handle)
                    raise PipeError("SetNamedPipeHandleState failed: %d" % error)
                self._handle = handle
                return
            error = ctypes.get_last_error()
            if error == ERROR_PIPE_BUSY:
                remaining = int((deadline - time.monotonic()) * 1000)
                if remaining > 0:
                    WaitNamedPipeW(name, min(remaining, 1000))
            elif error in (ERROR_FILE_NOT_FOUND, ERROR_ACCESS_DENIED):
                # The daemon retires its pipe instance between requests; retry briefly.
                time.sleep(0.05)
            else:
                raise PipeError("cannot open %s: %d" % (name, error))
            if time.monotonic() >= deadline:
                raise PipeError("timeout waiting for %s" % name)

    def call(self, command, args=None, timeout_ms=60000):
        if self._handle is None:
            self._connect(timeout_ms)
        payload = json.dumps({"command": command, "args": args or {}}, separators=(",", ":")).encode("utf-8")
        written = wintypes.DWORD(0)
        if not WriteFile(self._handle, payload, len(payload), ctypes.byref(written), None) or written.value != len(payload):
            error = ctypes.get_last_error()
            self.close()
            raise PipeError("write failed for %s: %d" % (command, error))
        buffer = ctypes.create_string_buffer(MAX_REPLY_BYTES)
        deadline = time.monotonic() + timeout_ms / 1000.0
        chunks = []
        while True:
            if time.monotonic() > deadline:
                self.close()
                raise PipeError("reply timeout for %s" % command)
            available = wintypes.DWORD(0)
            if not PeekNamedPipe(self._handle, None, 0, None, ctypes.byref(available), None):
                error = ctypes.get_last_error()
                self.close()
                raise PipeError("peek failed for %s: %d" % (command, error))
            if available.value == 0:
                time.sleep(0.005)
                continue
            read = wintypes.DWORD(0)
            ok = ReadFile(self._handle, buffer, MAX_REPLY_BYTES, ctypes.byref(read), None)
            if ok:
                chunks.append(buffer.raw[: read.value])
                break
            error = ctypes.get_last_error()
            if error == ERROR_MORE_DATA:
                chunks.append(buffer.raw[: read.value])
                continue
            self.close()
            raise PipeError("read failed for %s: %d" % (command, error))
        # The daemon serves one request per connection and closes it afterwards, so release this
        # handle before returning; the next call reconnects.
        self.close()
        raw = b"".join(chunks)
        if not raw:
            self.close()
            raise PipeError("empty reply for %s" % command)
        reply = json.loads(raw.decode("utf-8", "strict"))
        if not isinstance(reply, dict) or "ok" not in reply:
            raise PipeError("reply for %s is not an automation envelope" % command)
        return reply


def main():
    import argparse
    parser = argparse.ArgumentParser(description="Send one command to an xEdit automation daemon")
    parser.add_argument("pid", type=int)
    parser.add_argument("command")
    parser.add_argument("--args", default="{}")
    parser.add_argument("--timeout-ms", type=int, default=60000)
    options = parser.parse_args()
    with XeditPipe(options.pid) as pipe:
        reply = pipe.call(options.command, json.loads(options.args), options.timeout_ms)
    print(json.dumps(reply, sort_keys=True)[:2000])


if __name__ == "__main__":
    main()
