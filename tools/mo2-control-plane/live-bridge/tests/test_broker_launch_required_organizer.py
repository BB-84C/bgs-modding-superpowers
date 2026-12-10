"""Pure mock proof of the opt-in native launch contract; no live processes."""

import os
import subprocess
import types
from unittest.mock import Mock

import pytest

from test_broker_launch_handles import load_bridge, request


def required_request(**overrides):
    message = request()
    message["payload"]["transport"].update(
        required_backend="organizer", expected_profile="Probe Profile", env={},
    )
    message["payload"]["transport"].update(overrides)
    return message


def run_request(bridge, monkeypatch, organizer, message, pump=None):
    fallback = Mock(side_effect=AssertionError("must not fall back"))
    monkeypatch.setattr(bridge, "start_subprocess_launch", fallback)
    registry = bridge.create_launch_registry()
    handlers = bridge.build_command_handlers(
        registry, organizer=organizer,
        main_thread_pump=pump or bridge.MainThreadCallPump(),
    )
    response = bridge.dispatch_transport_request(message, handlers)
    fallback.assert_not_called()
    if not response["ok"]:
        assert registry[bridge.LAUNCH_REGISTRY_ENTRIES_FIELD] == {}
        assert response.get("result") is None
    return response


@pytest.mark.parametrize("organizer", [None, object(), types.SimpleNamespace(startApplication=None)])
def test_required_backend_missing_api_never_falls_back(monkeypatch, organizer):
    bridge = load_bridge(monkeypatch)
    response = run_request(bridge, monkeypatch, organizer, required_request())
    assert response["ok"] is False
    assert "organizer" in response["error"]["message"].lower()
    bridge.KERNEL32.GetProcessId.assert_not_called()


@pytest.mark.parametrize("fields", [
    {"required_backend": "subprocess"}, {"required_backend": ""},
    {"required_backend": 42}, {"expected_profile": ""},
    {"expected_profile": None}, {"expected_profile": 42},
    {"env": {"TEST_CREDENTIAL": "must-not-be-logged"}},
])
def test_invalid_contract_or_environment_rejected_before_creation(monkeypatch, fields):
    bridge = load_bridge(monkeypatch)
    organizer = types.SimpleNamespace(startApplication=Mock(return_value=123), profileName=Mock(return_value="Probe Profile"))
    environment_before = dict(os.environ)
    response = run_request(bridge, monkeypatch, organizer, required_request(**fields))
    assert response["ok"] is False
    assert "must-not-be-logged" not in str(response)
    assert dict(os.environ) == environment_before
    organizer.startApplication.assert_not_called()
    bridge.KERNEL32.GetProcessId.assert_not_called()
    bridge.KERNEL32.CloseHandle.assert_not_called()


class CallbackPump:
    """Represent queue delivery without a real Qt loop or background thread."""

    def __init__(self, on_enter=lambda: None):
        self.active = False
        self.calls = 0
        self.on_enter = on_enter

    def invoke(self, callback):
        self.calls += 1
        self.active = True
        try:
            self.on_enter()
            return callback()
        finally:
            self.active = False


def test_profile_changed_before_ui_callback_rejects_without_start(monkeypatch):
    bridge = load_bridge(monkeypatch)
    state = {"profile": "Probe Profile"}
    pump = CallbackPump(lambda: state.update(profile="Other Profile"))

    def profile():
        assert pump.active
        return state["profile"]

    organizer = types.SimpleNamespace(startApplication=Mock(return_value=123), profileName=Mock(side_effect=profile))
    response = run_request(bridge, monkeypatch, organizer, required_request(), pump)
    assert response["ok"] is False
    assert "profile" in response["error"]["message"].lower()
    assert pump.calls == 1
    organizer.profileName.assert_called_once()
    organizer.startApplication.assert_not_called()
    bridge.KERNEL32.GetProcessId.assert_not_called()
    bridge.KERNEL32.CloseHandle.assert_not_called()


@pytest.mark.parametrize("profile_api", [None, Mock(side_effect=RuntimeError("profile unavailable"))])
def test_unavailable_profile_fails_closed(monkeypatch, profile_api):
    bridge = load_bridge(monkeypatch)
    organizer = types.SimpleNamespace(startApplication=Mock(return_value=123), profileName=profile_api)
    response = run_request(bridge, monkeypatch, organizer, required_request())
    assert response["ok"] is False
    organizer.startApplication.assert_not_called()


@pytest.mark.parametrize("missing", ["required_backend", "expected_profile"])
def test_partial_contract_is_not_silently_ignored(monkeypatch, missing):
    bridge = load_bridge(monkeypatch)
    organizer = types.SimpleNamespace(startApplication=Mock(return_value=123), profileName=Mock(return_value="Probe Profile"))
    message = required_request()
    del message["payload"]["transport"][missing]
    response = run_request(bridge, monkeypatch, organizer, message)
    assert response["ok"] is False
    organizer.startApplication.assert_not_called()


def test_profile_is_rechecked_before_signature_retry(monkeypatch):
    bridge = load_bridge(monkeypatch)
    pump = CallbackPump()
    events = []

    def profile():
        assert pump.active
        events.append("profile")
        return "Probe Profile" if len(events) == 1 else "Other Profile"

    def start(*args):
        assert pump.active
        events.append("signature-rejected")
        raise TypeError("four arguments unsupported")

    organizer = types.SimpleNamespace(startApplication=Mock(side_effect=start), profileName=Mock(side_effect=profile))
    response = run_request(bridge, monkeypatch, organizer, required_request(), pump)
    assert response["ok"] is False
    assert events == ["profile", "signature-rejected", "profile"]
    organizer.startApplication.assert_called_once()
    bridge.KERNEL32.GetProcessId.assert_not_called()


def test_direct_payload_uses_the_same_contract(monkeypatch):
    bridge = load_bridge(monkeypatch)
    message = required_request(env={"TEST_CREDENTIAL": "must-not-be-logged"})
    message["payload"] = message["payload"]["transport"]
    organizer = types.SimpleNamespace(startApplication=Mock(return_value=123))
    response = run_request(bridge, monkeypatch, organizer, message)
    assert response["ok"] is False
    assert "must-not-be-logged" not in str(response)
    organizer.startApplication.assert_not_called()


def test_legacy_subprocess_environment_is_still_forwarded(monkeypatch):
    bridge = load_bridge(monkeypatch)
    message = request()
    message["payload"]["transport"]["env"] = {"LEGACY_OPTION": "enabled"}
    fallback = Mock(return_value=types.SimpleNamespace(pid=4242))
    monkeypatch.setattr(bridge, "start_subprocess_launch", fallback)
    registry = bridge.create_launch_registry()
    response = bridge.dispatch_transport_request(message, bridge.build_command_handlers(registry))
    assert response["ok"] is True
    assert response["result"]["artifacts"]["backend"] == "subprocess"
    assert "profile" not in response["result"]["artifacts"]
    fallback.assert_called_once_with({"target_path": "fake.exe", "args": ["arg"], "cwd": "work", "env": {"LEGACY_OPTION": "enabled"}})


def test_checked_profile_native_arguments_and_handle_ownership(monkeypatch):
    bridge = load_bridge(monkeypatch)
    pump = CallbackPump()
    events = []
    # An equal but separately observed value proves the response is readback.
    observed = "".join(["Probe", " Profile"])

    def profile():
        assert pump.active
        events.append("profile")
        return observed

    def start(*args):
        assert pump.active
        assert events == ["profile"]
        events.append("start")
        return 0x1234567887654321

    organizer = types.SimpleNamespace(startApplication=Mock(side_effect=start), profileName=Mock(side_effect=profile))
    bridge.KERNEL32.GetProcessId.return_value = 4242
    message = required_request(target_path="X:/Tool Dir/native.exe", args=["-D:X:/Data Dir/", "C:\\folder with spaces\\", 'quoted "value"', ""], cwd="X:/Tool Dir")
    response = run_request(bridge, monkeypatch, organizer, message, pump)
    assert response["ok"] is True
    assert response["result"]["pid"] == 4242
    assert response["result"]["artifacts"]["backend"] == "organizer"
    assert response["result"]["artifacts"]["profile"] is observed
    assert pump.calls == 1
    raw_args = message["payload"]["transport"]["args"]
    native_args = [subprocess.list2cmdline([arg]) for arg in raw_args] if os.name == "nt" else raw_args
    organizer.startApplication.assert_called_once_with(
        message["payload"]["transport"]["target_path"], native_args, "X:/Tool Dir", "",
    )
    bridge.KERNEL32.GetProcessId.assert_called_once_with(0x1234567887654321)
    bridge.KERNEL32.CloseHandle.assert_called_once_with(0x1234567887654321)


@pytest.mark.parametrize("failure", ["invalid_handle", "pid_zero", "pid_exception"])
def test_required_native_failure_never_publishes_pid_or_retries(monkeypatch, failure):
    bridge = load_bridge(monkeypatch)
    handle = 0 if failure == "invalid_handle" else 123
    organizer = types.SimpleNamespace(startApplication=Mock(return_value=handle), profileName=Mock(return_value="Probe Profile"))
    bridge.KERNEL32.GetProcessId.return_value = 0
    if failure == "pid_exception":
        bridge.KERNEL32.GetProcessId.side_effect = OSError("mock query failure")
    monkeypatch.setattr(bridge, "raise_last_windows_error", Mock(side_effect=OSError("mock query failure")))
    response = run_request(bridge, monkeypatch, organizer, required_request())
    assert response["ok"] is False
    organizer.startApplication.assert_called_once()
    if failure == "invalid_handle":
        bridge.KERNEL32.GetProcessId.assert_not_called()
        bridge.KERNEL32.CloseHandle.assert_not_called()
    else:
        bridge.KERNEL32.GetProcessId.assert_called_once_with(handle)
        bridge.KERNEL32.CloseHandle.assert_called_once_with(handle)
