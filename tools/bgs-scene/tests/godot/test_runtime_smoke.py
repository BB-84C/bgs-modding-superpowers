"""End-to-end GDScript smoke: a real worker must reach `ready` and capture a frame.

The CPU suites never execute `scene_runtime.gd`, so a merge that drops a runtime function
(2026-12-10: `normal_source()` was overwritten by a three-way merge while every unit test
stayed green) is invisible to them. This test starts the actual Godot product on an actual
package and fails when the runtime cannot assemble the scene.

Two dialects are covered because they take different runtime paths:

* native (Skyrim classic): no package `frames`, the runtime synthesises flat normals and
  reports `normal_source.kind == "flat"`;
* Starfield: the package carries tangent frames, `normal_source.kind == "tangent"`.

The fixtures are generated at test time from the same exporter the product ships with, so
a contract/budget mismatch surfaces here too. Set the environment to opt in; without it the
test skips (CI machines that do not carry the game data).

    BGS_SCENE_SMOKE_WORK        writable run dir
    BGS_SCENE_EXPORTER          bgs-scene-export.exe
    BGS_SCENE_GODOT             Godot binary
    BGS_SCENE_SMOKE_NATIVE_ROOT frozen root holding the native model (commontableround01.nif)
    BGS_SCENE_SMOKE_STARFIELD_ROOT / BGS_SCENE_SMOKE_CDB   Starfield assets (+ cdb when needed)

Both dialect fixtures may be omitted independently; each case skips on its own missing env.
"""

import json
import os
import shutil
import subprocess
import sys
import unittest
import uuid
from pathlib import Path

WORKER = Path(__file__).resolve().parents[2] / "scripts" / "bgs_scene_worker.py"
TABLE_NIF = "meshes/clutter/common/commontableround01.nif"
SF_TABLE_NIF = "meshes/setdressing/shiptables/shiptable_long_01.nif"


def env(name):
    value = os.environ.get(name)
    return Path(value) if value else None


def identity_matrix():
    return ["1", "0", "0", "0", "0", "1", "0", "0", "0", "0", "1", "0", "0", "0", "0", "1"]


class SmokeCase:
    """One dialect: export a one-model package, start the worker, assert ready, capture, close."""

    def __init__(self, case, game, root, cdb, model_id, logical_nif, session):
        self.case = case
        self.game = game
        self.root = root
        self.cdb = cdb
        self.model_id = model_id
        self.logical_nif = logical_nif
        self.session = session

    def requirement(self):
        exporter, godot = env("BGS_SCENE_EXPORTER"), env("BGS_SCENE_GODOT")
        work = env("BGS_SCENE_SMOKE_WORK")
        if not (exporter and godot and work and self.root and self.root.is_dir()):
            return None
        if self.game == "starfield" and not (self.cdb and self.cdb.is_file()):
            return None
        return exporter, godot, work

    def run(self):
        tools = self.requirement()
        if tools is None:
            self.case.skipTest("smoke environment is not configured")
        exporter, godot, work = tools
        tag = uuid.uuid4().hex[:8]
        self.session = self.session + "-" + tag
        package = work / ("pkg-" + tag)
        manifest = work / ("manifest-" + tag + ".json")
        shutil.rmtree(package, ignore_errors=True)
        package.parent.mkdir(parents=True, exist_ok=True)
        manifest.write_text('{"schema":"bgs-scene-view-manifest/v1"}', encoding="ascii")

        argv = [str(exporter), "export-scene-package", "--game", self.game, "--root", str(self.root)]
        if self.cdb:
            argv += ["--cdb", str(self.cdb)]
        argv += ["--model", self.model_id, self.logical_nif, "0",
                 "--place-matrix", "inst", self.model_id, *identity_matrix(),
                 "--out", str(package), "--work-root", str(work),
                 "--dataset-id", "smoke", "--revision", "1",
                 "--source-manifest", str(manifest), "--json"]
        exported = subprocess.run(argv, capture_output=True, text=True, timeout=600)
        self.case.assertEqual(exported.returncode, 0, exported.stdout[-2000:] + exported.stderr[-2000:])
        receipt = json.loads(exported.stdout.strip().splitlines()[-1])
        self.case.assertTrue(receipt.get("ok"), receipt)

        common = [sys.executable, "-B", str(WORKER)]
        work_dir = ["--work-root", str(work), "--session-id", self.session]
        device = ["--device", "hardware", "--godot", str(godot), "--width", "320", "--height", "240",
                  "--msaa", "0"]
        adapter = os.environ.get("BGS_SCENE_ADAPTER_INDEX")
        if adapter:
            device += ["--adapter-index", adapter]
        name = os.environ.get("BGS_SCENE_DEVICE_NAME")
        if name:
            device += ["--device-name", name]

        started = subprocess.run(common + ["start", *work_dir, "--scene", str(package / "scene.json"),
                                          *device],
                                 capture_output=True, text=True, timeout=900)
        self.case.assertEqual(started.returncode, 0, started.stdout[-2000:] + started.stderr[-2000:])
        ready = json.loads(started.stdout.strip().splitlines()[-1])
        self.case.assertTrue(ready.get("ok"), ready)

        ready_path = work / self.session / "worker" / "ready.json"
        captured_receipt = json.loads(ready_path.read_text(encoding="utf-8-sig"))
        # The native path falls back to flat normals when a package carries no frames, and uses
        # tangent frames when the exporter synthesises them; both are valid. Starfield must be tangent.
        kind = captured_receipt["normal_source"]["kind"]
        self.case.assertIn(kind, ("flat", "tangent"), "unknown normal path: " + kind)
        if self.game == "starfield":
            self.case.assertEqual(kind, "tangent")
        self.case.assertTrue(captured_receipt["normal_source"]["surfaces"])

        captured = subprocess.run(common + ["capture", *work_dir], capture_output=True, text=True,
                                  timeout=900)
        self.case.assertEqual(captured.returncode, 0, captured.stdout[-2000:] + captured.stderr[-2000:])
        frame = json.loads(captured.stdout.strip().splitlines()[-1])
        self.case.assertTrue(frame.get("ok"), frame)
        self.case.assertGreater(frame.get("bytes", 0), 0)

        closed = subprocess.run(common + ["close", *work_dir, "--exit-timeout", "120"],
                                capture_output=True, text=True, timeout=900)
        self.case.assertEqual(closed.returncode, 0, closed.stdout[-2000:] + closed.stderr[-2000:])


class RuntimeSmoke(unittest.TestCase):
    def test_native_package_reaches_ready(self):
        SmokeCase(self, "skyrim-se-classic", env("BGS_SCENE_SMOKE_NATIVE_ROOT"), None,
                  "table", TABLE_NIF, "smoke-native").run()

    def test_starfield_package_reaches_ready(self):
        SmokeCase(self, "starfield", env("BGS_SCENE_SMOKE_STARFIELD_ROOT"),
                  env("BGS_SCENE_SMOKE_CDB"), "table", SF_TABLE_NIF, "smoke-starfield").run()


if __name__ == "__main__":
    unittest.main()
