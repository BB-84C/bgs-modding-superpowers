"""A resident session must survive a frame with nothing visible.

Regression for the exit-intent-79 failure: after an edit puts every object outside the camera the
worker used to kill the whole session. The frame is now a degraded capture, so this test exports a
small Starfield package from the shared frozen fixture, points the camera at empty space, captures,
and checks that the session reports alive afterwards and still answers a second capture.
"""

import json
import os
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
WORKER = HERE.parent.parent / "scripts" / "bgs_scene_worker.py"
FIXTURE = Path(os.environ.get("BGS_SCENE_FIXTURE_DIR",
                              r"D:\RE\.dsh\tools\bgs-scene-fixtures\starfield-table"))

EMPTY_CAMERA = {"eye": [0.0, 0.0, 60000.0], "look_at": [0.0, 0.0, 66000.0],
                "up": [0.0, 1.0, 0.0], "span": 256.0}
MODEL = {"model_id": "table", "logical_nif": "meshes/setdressing/shiptables/shiptable_long_01.nif",
         "root_block": 0}
PLACEMENT = [1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0]


def machine_ready():
    for key in ("BGS_SCENE_EMPTY_FRAME_WORK", "BGS_SCENE_EXPORTER", "BGS_SCENE_GODOT"):
        if not os.environ.get(key):
            return False, f"{key} must name the regression inputs"
    for path in (os.environ["BGS_SCENE_EXPORTER"], os.environ["BGS_SCENE_GODOT"],
                 FIXTURE / "root", FIXTURE / "materialsbeta.cdb"):
        if not Path(path).exists():
            return False, f"missing regression input: {path}"
    return True, ""


def run_cli(*arguments, timeout=1800):
    completed = subprocess.run([sys.executable, "-X", "utf8", "-B", str(WORKER), *arguments],
                               capture_output=True, text=True, encoding="utf-8",
                               errors="replace", timeout=timeout)
    text = (completed.stdout or "").strip()
    reply = json.loads(text.splitlines()[-1]) if text else {}
    if completed.returncode != 0 and not reply:
        raise AssertionError(f"worker exited {completed.returncode}: {completed.stderr[-800:]}")
    return reply


class EmptyFrameDegradation(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        ready, reason = machine_ready()
        if not ready:
            raise unittest.SkipTest(reason)
        cls.work = Path(os.environ["BGS_SCENE_EMPTY_FRAME_WORK"])
        shutil.rmtree(cls.work, ignore_errors=True)
        cls.work.mkdir(parents=True, exist_ok=True)
        cls.session = "empty-frame"
        manifest = cls.work / "manifest.json"
        manifest.write_text('{"schema":"bgs-scene-view-manifest/v1"}', encoding="ascii")
        package = cls.work / "package"
        argv = [os.environ["BGS_SCENE_EXPORTER"], "export-scene-package", "--game", "starfield",
                "--root", str(FIXTURE / "root"), "--cdb", str(FIXTURE / "materialsbeta.cdb"),
                "--model", MODEL["model_id"], MODEL["logical_nif"], str(MODEL["root_block"]),
                "--place-matrix", "inst", MODEL["model_id"]]
        argv += ["%.17g" % value for value in PLACEMENT]
        argv += ["--out", str(package), "--work-root", str(cls.work),
                 "--dataset-id", "empty-frame", "--revision", "1",
                 "--source-manifest", str(manifest), "--json"]
        completed = subprocess.run(argv, capture_output=True, text=True, timeout=1800)
        reply = json.loads(completed.stdout.strip().splitlines()[-1])
        if reply.get("ok") is not True:
            raise AssertionError(f"export failed: {json.dumps(reply.get('error'))[:600]}")
        cls.scene = Path(reply["data"]["scene"]["path"])
        cls.started = run_cli("start", "--work-root", str(cls.work), "--session-id", cls.session,
                              "--scene", str(cls.scene), "--device", "hardware",
                              "--adapter-index", os.environ.get("BGS_SCENE_ADAPTER_INDEX", "1"),
                              "--device-name", os.environ.get("BGS_SCENE_DEVICE_NAME",
                                                             "NVIDIA GeForce RTX 4090"),
                              "--godot", os.environ["BGS_SCENE_GODOT"], "--width", "320",
                              "--height", "180", "--msaa", "0",
                              "--camera", json.dumps(EMPTY_CAMERA))

    @classmethod
    def tearDownClass(cls):
        if getattr(cls, "started", {}).get("ok"):
            run_cli("close", "--work-root", str(cls.work), "--session-id", cls.session,
                    "--exit-timeout", "120", timeout=600)

    def test_empty_frame_is_a_degraded_capture(self):
        self.assertTrue(self.started.get("ok"), self.started)
        shot = run_cli("capture", "--work-root", str(self.work), "--session-id", self.session)
        self.assertTrue(shot.get("ok"), shot)
        self.assertGreater(shot.get("bytes", 0), 0)
        diagnostic = shot.get("diagnostic") or {}
        self.assertEqual(diagnostic.get("covered"), 0, diagnostic)
        self.assertTrue(shot.get("diagnostic_degraded"), shot)
        self.assertEqual(diagnostic.get("degraded_reason"), "empty_or_invalid_shading")
        status = run_cli("status", "--work-root", str(self.work), "--session-id", self.session)
        self.assertTrue(status.get("ok"), status)
        self.assertTrue(status.get("alive"), "the resident session must survive an empty frame")
        self.assertFalse(status.get("closed"))
        again = run_cli("capture", "--work-root", str(self.work), "--session-id", self.session)
        self.assertTrue(again.get("ok"), again)


if __name__ == "__main__":
    unittest.main(verbosity=2)
