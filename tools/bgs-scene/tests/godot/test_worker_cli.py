"""CPU-only tests for the T5 worker CLI seams (no Godot, no device, no session).

The live end-to-end proof (start → two cameras → two 720p PNG → orderly close)
belongs to an owned run directory, not to this suite.
"""
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))

import bgs_scene_worker as worker  # noqa: E402


def png_bytes(width, height):
    header = b"\x89PNG\r\n\x1a\n" + (13).to_bytes(4, "big") + b"IHDR"
    body = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes([8, 6, 0, 0, 0])
    return header + body + b"\x00\x00\x00\x00"


class CaptureConfigTests(unittest.TestCase):
    def test_software_720p_exact_shape(self):
        value = worker.build_capture_config(
            "software-regression", 1280, 720, 0,
            {"eye": [1, 2, 3], "look_at": [0, 0, 0], "up": [0, 0, 1], "span": 5},
        )
        self.assertEqual(value["schema"], "bgs-scene-capture-settings/v1")
        self.assertEqual(value["device"], {"kind": "software-regression"})
        self.assertEqual(value["resolution"], {"width": 1280, "height": 720})
        self.assertEqual(value["antialiasing"], {"msaa_samples": 0})
        self.assertEqual(value["camera"]["span"], 5.0)

    def test_device_defaults(self):
        software = worker.build_capture_config("software-regression", None, None, None, None)
        hardware = worker.build_capture_config("hardware", None, None, None, None)
        self.assertEqual(software["resolution"], {"width": 640, "height": 360})
        self.assertEqual(software["antialiasing"], {"msaa_samples": 0})
        self.assertEqual(hardware["resolution"], {"width": 2560, "height": 1440})
        self.assertEqual(hardware["antialiasing"], {"msaa_samples": 4})

    def test_rejections(self):
        with self.assertRaises(worker.WorkerError):
            worker.build_capture_config("software-regression", 1280, None, 0, None)
        with self.assertRaises(worker.WorkerError):
            worker.build_capture_config("software-regression", 1280, 720, 3, None)
        with self.assertRaises(worker.WorkerError):
            worker.build_capture_config("vulkan", 1280, 720, 0, None)


class CameraTests(unittest.TestCase):
    def test_parse_camera_normalizes_and_rejects(self):
        camera = worker.parse_camera({"eye": [1, 2, 3], "look_at": [0, 0, 0], "up": [0, 0, 1], "span": 4})
        self.assertEqual(camera["eye"], [1.0, 2.0, 3.0])
        for bad in (
            {"eye": [1, 2, 3], "look_at": [1, 2, 3], "up": [0, 0, 1], "span": 4},     # degenerate
            {"eye": [1, 2, 3], "look_at": [0, 0, 0], "up": [0, 0, 0], "span": 4},     # zero up
            {"eye": [1, 2, 3], "look_at": [0, 0, 0], "up": [1, 2, 3], "span": 4},     # parallel
            {"eye": [1, 2, 3], "look_at": [0, 0, 0], "up": [0, 0, 1], "span": 0},     # non-positive span
            {"eye": [1, 2, 3], "look_at": [0, 0, 0], "up": [0, 0, 1]},                # missing span
        ):
            with self.assertRaises(worker.WorkerError):
                worker.parse_camera(bad)

    def test_camera_from_csv_arguments(self):
        class Args:
            camera = None
            eye = "1,2,3"
            look_at = "0,0,0"
            up = None
            span = "4.5"

        self.assertEqual(worker.camera_from_arguments(Args())["span"], 4.5)
        Args.camera = '{"eye":[1,2,3],"look_at":[0,0,0],"up":[0,0,1],"span":4}'
        with self.assertRaises(worker.WorkerError):
            worker.camera_from_arguments(Args())


class SceneAndStartupTests(unittest.TestCase):
    def test_load_scene_pins_actual_bytes(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "scene.json"
            raw = b'{"dataset_id":"fixture","revision":1,"other":true}'
            path.write_bytes(raw)
            loaded = worker.load_scene(path)
            self.assertEqual(loaded["scene"], {"dataset_id": "fixture", "revision": 1,
                                               "entry_sha256": hashlib.sha256(raw).hexdigest()})
            self.assertEqual(loaded["pin"]["bytes"], len(raw))

    def test_load_scene_rejects_missing_revision(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "scene.json"
            path.write_bytes(b'{"dataset_id":"fixture"}')
            with self.assertRaises(worker.WorkerError):
                worker.load_scene(path)

    def test_startup_has_exactly_nine_fields(self):
        layout = {"session_dir": Path("D:/owned/session"), "output": Path("D:/owned/session/worker")}
        scene = {"pin": {"path": "D:/pkg/scene.json", "bytes": 3, "sha256": "a" * 64}}
        startup = worker.build_startup(layout, scene, {"path": "x", "bytes": 1, "sha256": "b" * 64},
                                       "Microsoft Basic Render Driver", "sid")
        self.assertEqual(set(startup), {"schema", "session_id", "scene", "capture_config",
                                        "expected_device_name", "work_root", "output",
                                        "package_limits", "control_limits"})
        self.assertEqual(startup["output"], str(Path("D:/owned/session/worker")))

    def test_worker_argv_keeps_user_args_after_separator(self):
        argv = worker.worker_argv(Path("G:/Godot.exe"), Path("D:/stage"), 2, Path("D:/log"),
                                  Path("D:/startup.json"), {"bytes": 7, "sha256": "c" * 64})
        self.assertEqual(argv[argv.index("--gpu-index") + 1], "2")
        tail = argv[argv.index("--") + 1:]
        self.assertEqual(tail[0], "--session")
        self.assertEqual(tail[2:], ["--session-bytes", "7", "--session-sha256", "c" * 64])


class SessionLayoutTests(unittest.TestCase):
    def test_new_layout_refuses_existing_session(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "taken").mkdir()
            with self.assertRaises(worker.WorkerError):
                worker.new_session_layout(Path(folder), "taken")

    def test_existing_layout_requires_ready(self):
        with tempfile.TemporaryDirectory() as folder:
            layout = worker.new_session_layout(Path(folder), "fresh")
            layout["session_dir"].mkdir()
            with self.assertRaises(worker.WorkerError):
                worker.existing_session_layout(Path(folder), "fresh")
            (layout["worker"]).mkdir()
            (layout["worker"] / "ready.json").write_text("{}", encoding="utf-8")
            self.assertEqual(worker.existing_session_layout(Path(folder), "fresh")["session_dir"],
                             layout["session_dir"])


class CaptureRecordTests(unittest.TestCase):
    def _layout(self, folder):
        session = Path(folder) / "session"
        (session / "worker").mkdir(parents=True)
        return {"worker": session / "worker"}

    def test_verify_capture_reads_actual_bytes(self):
        raw = png_bytes(1280, 720)
        with tempfile.TemporaryDirectory() as folder:
            layout = self._layout(folder)
            captured = layout["worker"] / "captures/00000001/colour.png"
            captured.parent.mkdir(parents=True)
            captured.write_bytes(raw)
            response = {"result": {"capture": {
                "png": {"path": "captures/00000001/colour.png", "bytes": len(raw),
                        "sha256": hashlib.sha256(raw).hexdigest()},
                "png_decoded_size": [1280, 720], "raw": {"sha256": "d" * 64}}}}
            shot = worker.verify_capture(response, layout, (1280, 720))
            self.assertEqual(shot["size"], [1280, 720])
            with self.assertRaises(worker.WorkerError):
                worker.verify_capture(response, layout, (1920, 1080))

    def test_verify_capture_rejects_wrong_pin(self):
        raw = png_bytes(640, 360)
        with tempfile.TemporaryDirectory() as folder:
            layout = self._layout(folder)
            captured = layout["worker"] / "captures/00000001/colour.png"
            captured.parent.mkdir(parents=True)
            captured.write_bytes(raw)
            response = {"result": {"capture": {
                "png": {"path": "captures/00000001/colour.png", "bytes": len(raw), "sha256": "0" * 64},
                "png_decoded_size": [640, 360]}}}
            with self.assertRaises(worker.WorkerError):
                worker.verify_capture(response, layout, None)


if __name__ == "__main__":
    unittest.main()
