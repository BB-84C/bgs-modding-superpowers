"""organizer.start_application must not report a refused launch as success.

mobase signals failure with INVALID_HANDLE_VALUE. On 64-bit that is 2**64-1, so
a "handle != 0" test publishes ok=True for a launch that never created a
process (live organizer, 2026-12-09: ok=true / handle=18446744073709551615 and
no process appeared).
"""

import ctypes
import importlib
import sys
import types
from pathlib import Path
from unittest.mock import MagicMock

import pytest


LIVE_BRIDGE_DIR = Path(__file__).resolve().parents[1]


class _FakeWinFunction:
    def __call__(self, *args, **kwargs):
        return 1


class _FakeWinDll:
    def __getattr__(self, name):
        function = _FakeWinFunction()
        setattr(self, name, function)
        return function


def _load_bridge(monkeypatch):
    monkeypatch.syspath_prepend(str(LIVE_BRIDGE_DIR))
    monkeypatch.setitem(
        sys.modules,
        "mobase",
        types.SimpleNamespace(IPluginTool=object, VersionInfo=lambda *args: args),
    )
    monkeypatch.setattr(ctypes, "WinDLL", lambda *args, **kwargs: _FakeWinDll(), raising=False)
    sys.modules.pop("mo2_agent_control", None)
    return importlib.import_module("mo2_agent_control")


def _call(bridge, handle):
    organizer = MagicMock()
    organizer.startApplication.return_value = handle
    pump = MagicMock()
    pump.invoke_blocking.side_effect = lambda fn, timeout_s=60: fn()
    return bridge._handle_organizer_startApplication(
        organizer,
        pump,
        {"executable": "SSEEdit", "args": [], "cwd": "", "profile": "Default"},
    )


def test_invalid_handle_value_is_a_failure_not_a_success(monkeypatch):
    bridge = _load_bridge(monkeypatch)
    result = _call(bridge, ctypes.c_void_p(-1).value)

    assert result["ok"] is False
    assert result["result"] is None
    assert "invalid handle" in result["error"]["message"]
    assert "SSEEdit" in result["error"]["message"]


@pytest.mark.parametrize("handle", [0, -1])
def test_zero_and_signed_invalid_handle_are_failures(monkeypatch, handle):
    bridge = _load_bridge(monkeypatch)
    result = _call(bridge, handle)

    assert result["ok"] is False
    assert result["result"] is None


@pytest.mark.parametrize("handle", [None, ctypes.c_void_p(42), "42"])
def test_non_integer_handle_is_a_failure(monkeypatch, handle):
    bridge = _load_bridge(monkeypatch)
    result = _call(bridge, handle)

    assert result["ok"] is False
    assert result["result"] is None
    assert "startApplication returned" in result["error"]["message"]


def test_real_handle_still_succeeds(monkeypatch):
    bridge = _load_bridge(monkeypatch)
    result = _call(bridge, 42)

    assert result["ok"] is True
    assert result["result"] == {"handle": 42, "executable": "SSEEdit"}
    assert result["error"] is None
