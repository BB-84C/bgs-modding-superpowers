"""Exercise the product IPluginTool icon callback without loading MO2 or Qt DLLs."""

import sys
from types import ModuleType

import pytest

from test_broker_launch_handles import load_bridge


@pytest.fixture
def qt_modules(monkeypatch):
    def install(*, cores, guis):
        icon_types = {}
        for major in (5, 6):
            package = ModuleType(f"PyQt{major}")
            package.__path__ = []
            core = ModuleType(f"{package.__name__}.QtCore")
            gui = ModuleType(f"{package.__name__}.QtGui")
            core.QCoreApplication = core.QTimer = object
            gui.QIcon = type(f"Qt{major}Icon", (), {})
            # A None entry blocks discovery of any Qt installed on the test host.
            monkeypatch.setitem(sys.modules, package.__name__, package if major in cores or major in guis else None)
            monkeypatch.setitem(sys.modules, core.__name__, core if major in cores else None)
            monkeypatch.setitem(sys.modules, gui.__name__, gui if major in guis else None)
            icon_types[major] = gui.QIcon
        return icon_types

    return install


@pytest.mark.parametrize(
    "cores, expected_major",
    [pytest.param((5,), 5, id="qt5-only"), pytest.param((6,), 6, id="qt6-only"),
     pytest.param((5, 6), 6, id="qt6-preferred")],
)
def test_icon_matches_host_qt_core(monkeypatch, qt_modules, cores, expected_major):
    icons = qt_modules(cores=cores, guis=cores)
    plugin = load_bridge(monkeypatch).createPlugin()

    assert type(plugin.icon()) is icons[expected_major]


@pytest.mark.parametrize("cores, selected_major, available_gui", [((5,), 5, 6), ((5, 6), 6, 5)])
def test_icon_does_not_use_other_qt_gui_when_selected_gui_is_unavailable(
    monkeypatch, qt_modules, cores, selected_major, available_gui,
):
    qt_modules(cores=cores, guis=(available_gui,))
    plugin = load_bridge(monkeypatch).createPlugin()

    with pytest.raises(ModuleNotFoundError) as error:
        plugin.icon()
    assert error.value.name == f"PyQt{selected_major}.QtGui"


def test_icon_fails_without_supported_qt_core_even_if_gui_is_available(monkeypatch, qt_modules):
    qt_modules(cores=(), guis=(5, 6))
    plugin = load_bridge(monkeypatch).createPlugin()

    with pytest.raises(RuntimeError, match="require PyQt5/PyQt6 QtCore"):
        plugin.icon()
