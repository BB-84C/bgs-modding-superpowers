"""Windows organizer argv conversion belongs only to the opt-in native call."""
import copy
import os
import subprocess
import types
from unittest.mock import Mock

import pytest

from test_broker_launch_handles import load_bridge, request
from test_broker_launch_required_organizer import required_request


pytestmark = pytest.mark.skipif(os.name != "nt", reason="Windows organizer argv contract")

ARGV = [
    "-FO4", "-automation-serve", r"-P:X:\session\plugins.txt",
    "-D:X:\\Stock Game\\Fallout 4\\Data\\",
    "中文 纹理\\", "", 'a "quoted" value', "ends in space ",
]


def test_native_signature_retry_encodes_once_leaves_wire_and_registry_raw(monkeypatch):
    bridge = load_bridge(monkeypatch)
    bridge.KERNEL32.GetProcessId.return_value = 712
    start = Mock(side_effect=[TypeError("four-argument signature absent"), 123])
    organizer = types.SimpleNamespace(startApplication=start, profileName=lambda: "Probe Profile")
    message = required_request(target_path="X:/Direct Tool/echo.exe", args=ARGV[:])
    before = copy.deepcopy(message)
    registry = bridge.create_launch_registry()
    handlers = bridge.build_command_handlers(registry, organizer=organizer,
                                             main_thread_pump=bridge.MainThreadCallPump())
    response = bridge.dispatch_transport_request(message, handlers)
    assert response["ok"] is True
    calls = start.call_args_list
    assert [len(c.args) for c in calls] == [4, 3]
    encoded = [subprocess.list2cmdline([arg]) for arg in ARGV]
    assert all(c.args[1] == encoded for c in calls)
    assert all(c.args[1] is not message["payload"]["transport"]["args"] for c in calls)
    assert message == before
    entry = registry[bridge.LAUNCH_REGISTRY_ENTRIES_FIELD][response["result"]["launch_id"]]
    assert entry["args"] == ARGV
    bridge.KERNEL32.CloseHandle.assert_called_once_with(123)


def test_subprocess_fallback_popen_receives_raw_list(monkeypatch):
    bridge = load_bridge(monkeypatch)
    message = request()
    message["payload"]["transport"]["args"] = ARGV[:]
    before = copy.deepcopy(message)
    child = types.SimpleNamespace(pid=4242)
    popen = Mock(return_value=child)
    monkeypatch.setattr(bridge.subprocess, "Popen", popen)
    registry = bridge.create_launch_registry()
    response = bridge.dispatch_transport_request(message, bridge.build_command_handlers(registry))
    assert response["ok"] and response["result"]["artifacts"]["backend"] == "subprocess"
    assert popen.call_args.args == (["fake.exe", *ARGV],)
    assert message == before
    entry = registry[bridge.LAUNCH_REGISTRY_ENTRIES_FIELD][response["result"]["launch_id"]]
    assert entry["args"] == ARGV


def test_legacy_registered_title_still_passes_caller_fragments_verbatim(monkeypatch):
    bridge = load_bridge(monkeypatch)
    already_serialized = ['"configured title argument"', '--tail']
    start = Mock(return_value=123)
    organizer = types.SimpleNamespace(startApplication=start)
    bridge.KERNEL32.GetProcessId.return_value = 712
    assert bridge.start_organizer_launch(organizer, {
        "target_path": "Registered Tool", "args": already_serialized, "cwd": "",
    }) == 712
    start.assert_called_once_with("Registered Tool", already_serialized, "", "")


def test_dedicated_registered_organizer_api_keeps_argument_contract(monkeypatch):
    bridge = load_bridge(monkeypatch)
    start = Mock(return_value=123)
    organizer = types.SimpleNamespace(startApplication=start)
    pump = types.SimpleNamespace(invoke_blocking=lambda callback, **kw: callback())
    serialized = ['"already serialized"', '--literal']
    for argv in ([], serialized):
        result = bridge._handle_organizer_startApplication(organizer, pump, {
            "executable": "Registered Tool", "args": argv,
        })
        assert result["ok"]
        assert start.call_args.args == ("Registered Tool", argv, "", "", "", False)
