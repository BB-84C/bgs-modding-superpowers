"""Regression tests for plugin file resolution without ``__file__`` (MO2 2.4.2).

MO2 2.5.x imports Python plugins through importlib, so ``__file__`` exists. MO2
2.4.2 executes the plugin source in a bare namespace instead; the plugin then
died with ``NameError: name '__file__' is not defined`` inside init, before the
runtime bootstrap was published, which looked like a stale control plane.
"""

from __future__ import annotations

import ctypes
import os
from pathlib import Path
import sys
import types
from unittest.mock import Mock

import pytest

PLUGIN_PATH = Path(__file__).resolve().parents[1] / "mo2_agent_control.py"


@pytest.fixture()
def stub_runtime(monkeypatch: pytest.MonkeyPatch) -> None:
    # Importing the bridge needs the MO2 host symbols and the Win32 kernel shim.
    monkeypatch.syspath_prepend(str(PLUGIN_PATH.parent))
    monkeypatch.setitem(sys.modules, "mobase", types.SimpleNamespace(IPluginTool=object))
    monkeypatch.setattr(ctypes, "WinDLL", lambda *a, **kw: Mock(), raising=False)
    sys.modules.pop("mo2_agent_control", None)


def test_imported_plugin_uses_its_own_file(stub_runtime: None) -> None:
    import importlib

    bridge = importlib.import_module("mo2_agent_control")
    assert bridge.plugin_module_file() == Path(bridge.__file__).resolve()
    root = bridge.get_runtime_root()
    assert root.name == "runtime" and root.parent.name == "bootstrap"


def test_bare_namespace_plugin_falls_back_to_working_directory(
    stub_runtime: None, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    # MO2 2.4.2 runs the source in a dict without __file__; reproduce that shape.
    source = PLUGIN_PATH.read_text(encoding="utf-8")
    namespace: dict[str, object] = {"__name__": "mo2_agent_control_bare"}
    monkeypatch.chdir(tmp_path)
    exec(compile(source, str(PLUGIN_PATH), "exec"), namespace)  # noqa: S102 - executing the plugin is the point

    assert "__file__" not in namespace
    plugin_file = namespace["plugin_module_file"]
    assert plugin_file() == tmp_path / "plugins" / "mo2_agent_control.py"
    assert namespace["get_runtime_root"]() == (
        tmp_path / "plugins" / "Mo2AgentControl" / "bootstrap" / "runtime"
    )


def test_bare_namespace_publishes_runtime_bootstrap(
    stub_runtime: None, tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    source = PLUGIN_PATH.read_text(encoding="utf-8")
    namespace: dict[str, object] = {"__name__": "mo2_agent_control_bare_publish"}
    monkeypatch.chdir(tmp_path)
    (tmp_path / "plugins").mkdir()
    exec(compile(source, str(PLUGIN_PATH), "exec"), namespace)  # noqa: S102

    root = Path(namespace["publish_runtime_bootstrap"]())
    for name in ("status.json", "endpoint.json", "capabilities.json"):
        assert (root / name).is_file(), name
    status = (root / "status.json").read_text(encoding="utf-8")
    assert '"state": "ok"' in status
    assert f'"mo2Pid": {os.getpid()}' in status
