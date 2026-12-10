"""CPU-only tests for the world-capture job layer of the worker CLI (no Godot, no device).

The Godot entry and its config/receipt contract live in `godot/world_capture.gd` and
`scripts/world_capture_contract.py` (tested by `test_world_capture.py`). This file
covers only the CLI job layer: argv shape, staging, config re-targeting, receipt
finalisation and the failure surface.
"""
import argparse
import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))

import bgs_scene_worker as worker  # noqa: E402

PRODUCT = Path(__file__).resolve().parents[2]
TRIANGLE = Path(__file__).resolve().parent / "fixtures" / "world" / "triangle.glb"
DEVICE = "NVIDIA GeForce RTX 4090"
NGINX = None


def png_bytes(width, height):
    return b"\x89PNG\r\n\x1a\n" + (13).to_bytes(4, "big") + b"IHDR" + width.to_bytes(4, "big") + height.to_bytes(4, "big")


def job_config(world_path, output, device_name=DEVICE, kind="hardware", width=1280, height=720):
    raw = world_path.read_bytes()
    return {
        "schema": "bgs-scene-world-capture/v1",
        "world": {"path": str(world_path), "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()},
        "resolution": {"width": width, "height": height},
        "antialiasing": {"msaa_samples": 0},
        "device": {"kind": kind},
        "device_name": device_name,
        "output": str(output),
        "camera_limits": {"near": 5.0, "far": 2000000.0},
        "poses": [{"id": "pose-01", "camera": {"eye": [0, 200, 500], "look_at": [0, 0, -500], "up": [0, 1, 0], "fov": 62}}],
    }


def write_job(folder, value):
    path = Path(folder) / "job.json"
    path.write_text(json.dumps(value), encoding="utf-8")
    return path


class ArgvTests(unittest.TestCase):
    def test_job_argv_uses_normal_render_loop_and_job_entry(self):
        argv = worker.world_job_argv(Path("G:/Godot.exe"), Path("D:/stage"), 1, Path("D:/stage/godot.log"),
                                     Path("D:/stage/cfg.json"), {"bytes": 12, "sha256": "a" * 64})
        self.assertNotIn("--disable-render-loop", argv)
        self.assertNotIn("--render-thread", argv)
        self.assertEqual(argv[argv.index("--script") + 1], "res://world_capture.gd")
        self.assertEqual(argv[argv.index("--gpu-index") + 1], "1")
        tail = argv[argv.index("--") + 1:]
        self.assertEqual(tail[:2], ["--world-capture", str(Path("D:/stage/cfg.json"))])
        self.assertEqual(tail[2:], ["12", "a" * 64])

    def test_stage_world_closure_is_three_files(self):
        with tempfile.TemporaryDirectory() as folder:
            stage = Path(folder) / "stage"
            pins = worker.stage_project(PRODUCT, stage, worker.WORLD_CLOSURE)
            self.assertEqual(sorted(pins), ["project.godot", "scene_json_admission.gd", "world_capture.gd"])
            self.assertTrue((stage / "world_capture.gd").is_file())


class LoadJobTests(unittest.TestCase):
    def test_accepts_a_pinned_triangle_job(self):
        with tempfile.TemporaryDirectory() as folder:
            path = write_job(folder, job_config(TRIANGLE, Path(folder) / "out"))
            job, pin, _ = worker.load_world_job(path, DEVICE)
            self.assertEqual(job["poses"][0]["id"], "pose-01")
            self.assertEqual(pin["bytes"], path.stat().st_size)

    def test_rejects_device_name_and_software_and_world_pin(self):
        with tempfile.TemporaryDirectory() as folder:
            path = write_job(folder, job_config(TRIANGLE, Path(folder) / "out", device_name="Other GPU"))
            with self.assertRaises(worker.WorkerError):
                worker.load_world_job(path, DEVICE)
            path = write_job(folder, job_config(TRIANGLE, Path(folder) / "out", kind="software-regression"))
            with self.assertRaises(worker.WorkerError):
                worker.load_world_job(path, DEVICE)
            value = job_config(TRIANGLE, Path(folder) / "out")
            value["world"]["sha256"] = "0" * 64
            path = write_job(folder, value)
            with self.assertRaises(worker.WorkerError):
                worker.load_world_job(path, DEVICE)


class FinalizeTests(unittest.TestCase):
    def _layout(self, folder):
        session = Path(folder) / "session"
        (session / "job" / "output").mkdir(parents=True)
        return {"session_dir": session, "job_receipt": session / "job.json"}

    def _receipt(self, job, output, width=None, height=None, name=DEVICE):
        width = width or job["resolution"]["width"]
        height = height or job["resolution"]["height"]
        frames = []
        for pose in job["poses"]:
            png = Path(output) / (pose["id"] + ".png")
            data = png_bytes(width, height)
            png.write_bytes(data)
            frames.append({"id": pose["id"], "width": width, "height": height,
                           "png": {"path": str(png), "bytes": len(data),
                                   "sha256": hashlib.sha256(data).hexdigest()}})
        return {"schema": "bgs-scene-world-capture-result/v1", "ok": True,
                "device": {"name": name, "driver": "d3d12", "method": "mobile", "adapter_type": 2},
                "viewport": {"width": job["resolution"]["width"], "height": job["resolution"]["height"]},
                "frames": frames}

    def test_writes_job_receipt_with_frame_pins(self):
        with tempfile.TemporaryDirectory() as folder:
            layout = self._layout(folder)
            job = worker.world_contract.validate_job(job_config(TRIANGLE, Path(folder) / "out"))
            output = layout["session_dir"] / "job" / "output"
            receipt = self._receipt(job, output)
            (output / "capture.json").write_text(json.dumps(receipt), encoding="utf-8")
            summary = worker.finalize_world_job(layout, output, job, ["godot"], 4242, 0, 1.5, {})
            self.assertEqual(summary["frames"][0]["id"], "pose-01")
            self.assertEqual(summary["device"]["name"], DEVICE)
            written = json.loads(layout["job_receipt"].read_text(encoding="utf-8"))
            self.assertEqual(written["exit_code"], 0)
            self.assertEqual(written["frames"][0]["png"]["sha256"], receipt["frames"][0]["png"]["sha256"])

    def test_rejects_missing_receipt_bad_device_and_bad_frame_size(self):
        with tempfile.TemporaryDirectory() as folder:
            layout = self._layout(folder)
            job = worker.world_contract.validate_job(job_config(TRIANGLE, Path(folder) / "out"))
            output = layout["session_dir"] / "job" / "output"
            with self.assertRaises(worker.WorkerError):
                worker.finalize_world_job(layout, output, job, ["godot"], 1, 0, 0.1, {})
            receipt = self._receipt(job, output, name="Other GPU")
            (output / "capture.json").write_text(json.dumps(receipt), encoding="utf-8")
            with self.assertRaises(worker.WorkerError):
                worker.finalize_world_job(layout, output, job, ["godot"], 1, 0, 0.1, {})
            receipt = self._receipt(job, output, width=640, height=360)
            (output / "capture.json").write_text(json.dumps(receipt), encoding="utf-8")
            with self.assertRaises(worker.WorkerError):
                worker.finalize_world_job(layout, output, job, ["godot"], 1, 0, 0.1, {})


class DryRunTests(unittest.TestCase):
    def _args(self, folder, value_path):
        godot = Path(folder) / "godot.exe"
        godot.write_bytes(b"stub")
        return argparse.Namespace(
            work_root=Path(folder), session_id="w1", config=value_path, device_name=DEVICE,
            adapter_index=1, godot=godot, product_root=PRODUCT, job_timeout=5.0, dry_run=True,
            timeout=5.0,
        )

    def test_dry_run_validates_without_launching(self):
        with tempfile.TemporaryDirectory() as folder:
            path = write_job(folder, job_config(TRIANGLE, Path(folder) / "out"))
            result = worker.command_world_capture(self._args(folder, path))
            self.assertEqual(result["status"], "validated")
            session = Path(folder) / "w1"
            self.assertTrue((session / "job-config.json").is_file())
            self.assertFalse((session / "job" / "output").exists())

    def test_dry_run_retargets_output_into_the_session(self):
        with tempfile.TemporaryDirectory() as folder:
            path = write_job(folder, job_config(TRIANGLE, Path(folder) / "somewhere-else"))
            worker.command_world_capture(self._args(folder, path))
            staged = json.loads((Path(folder) / "w1" / "job-config.json").read_text(encoding="utf-8"))
            self.assertEqual(staged["output"], str(Path(folder) / "w1" / "job" / "output"))


if __name__ == "__main__":
    unittest.main()
