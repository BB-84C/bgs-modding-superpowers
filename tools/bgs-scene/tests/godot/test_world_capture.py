"""CPU-only tests for the world-capture job contract (no Godot, no device).

The live proof (real portable GLB world -> 1280x720 frames on the hardware adapter)
belongs to an owned run directory, not to this suite.
"""
import hashlib
import json
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))

import world_capture_contract as contract  # noqa: E402
import bgs_scene_worker as worker  # noqa: E402
from exterior_job_build import partition_classic_placements  # noqa: E402

FIXTURE_GLB = Path(__file__).resolve().parent / "fixtures" / "world" / "triangle.glb"


def png_bytes(width, height):
    header = contract.PNG_MAGIC + (13).to_bytes(4, "big") + b"IHDR"
    body = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes([8, 6, 0, 0, 0])
    return header + body + b"\x00\x00\x00\x00"


def job(**overrides):
    world = FIXTURE_GLB
    value = {
        "schema": contract.SCHEMA_JOB,
        "world": {"path": str(world), "bytes": world.stat().st_size,
                  "sha256": contract.sha256_file(world)},
        "resolution": {"width": 1280, "height": 720},
        "antialiasing": {"msaa_samples": 0},
        "device": {"kind": "hardware"},
        "device_name": "NVIDIA GeForce RTX 4090",
        "output": str(Path(tempfile.gettempdir()) / "world-capture-out"),
        "camera_limits": {"near": 5.0, "far": 2000000.0},
        "frames_per_pose": 4,
        "poses": [
            {"id": "pose-01", "camera": {"eye": [0.0, 200.0, 500.0], "look_at": [0.0, 0.0, -500.0],
                                         "up": [0.0, 1.0, 0.0], "fov": 62.0}},
            {"id": "pose-02", "camera": {"eye": [0.0, 5000.0, 0.0], "look_at": [0.0, 0.0, -1.0],
                                         "up": [0.0, 0.0, -1.0], "span": 4096.0}},
        ],
    }
    value.update(overrides)
    return value


def receipt(value, frames=None, **overrides):
    width = value["resolution"]["width"]
    height = value["resolution"]["height"]
    built = {
        "schema": contract.SCHEMA_RECEIPT,
        "ok": True,
        "device": {"name": value["device_name"], "driver": "d3d12", "method": "mobile", "adapter_type": 2},
        "viewport": {"width": width, "height": height},
        "frames": [],
    }
    directory = tempfile.mkdtemp()
    for pose in value["poses"]:
        data = png_bytes(width, height)
        path = str(Path(directory) / (pose["id"] + ".png"))
        Path(path).write_bytes(data)
        built["frames"].append({"id": pose["id"], "width": width, "height": height,
                                "png": {"path": path, "bytes": len(data),
                                        "sha256": hashlib.sha256(data).hexdigest()}})
    if frames is not None:
        built["frames"] = frames
    built.update(overrides)
    return built


class ValidateJobTests(unittest.TestCase):
    def test_valid_job_normalises_cameras(self):
        value = contract.validate_job(job())
        self.assertEqual([p["id"] for p in value["poses"]], ["pose-01", "pose-02"])
        self.assertEqual(value["poses"][0]["camera"]["projection"], "perspective")
        self.assertEqual(value["poses"][1]["camera"]["projection"], "orthogonal")
        self.assertEqual(value["poses"][1]["camera"]["span"], 4096.0)

    def test_large_classic_roster_keeps_every_reference_under_native_caps(self):
        rows = [{"refr": f"refr-{i:08x}", "logical": f"meshes/{i % 699}.nif",
                 "translation": [4096 * (i % 5), 4096 * ((i // 5) % 5), 0]} for i in range(3500)]
        batches = partition_classic_placements(rows)
        self.assertGreater(len(batches), 1)
        self.assertCountEqual([r["refr"] for batch in batches for r in batch], [r["refr"] for r in rows])
        for batch in batches:
            self.assertLessEqual(len(batch), 4096)
            self.assertLessEqual(len({r["logical"] for r in batch}), 512)
        self.assertEqual(partition_classic_placements(rows[:9]), [rows[:9]])

    def test_routes_native_world_capture_to_exterior_worker(self):
        value = {"schema": "bgs-scene-exterior-view/v1"}
        args = SimpleNamespace(config=FIXTURE_GLB)
        with patch.object(worker, "read_json", return_value=value), \
                patch.object(worker, "command_exterior_view", return_value={"ok": True}) as native:
            self.assertEqual(worker.command_world_capture(args), {"ok": True})
            native.assert_called_once_with(args, value)

    def test_native_route_rejects_unsafe_pose_id_and_offset(self):
        camera = job()["poses"][0]["camera"]
        route = {"poses": [{"id": str(i), "camera": camera, "ground_offset_bu": 180} for i in range(16)]}
        worker.validate_exterior_poses(route)
        for bad in ({"id": "../outside"}, {"id": "0"}, {"ground_offset_bu": -180}):
            with self.subTest(bad), self.assertRaises(worker.WorkerError):
                worker.validate_exterior_poses({"poses": [*route["poses"][:-1], {**route["poses"][-1], **bad}]})

    def test_admits_sixteen_poses(self):
        camera = job()["poses"][0]["camera"]
        value = job(poses=[{"id": f"walk-{i:02}", "camera": camera} for i in range(16)])
        self.assertEqual(len(contract.validate_job(value)["poses"]), 16)

    def test_rejections(self):
        cases = [
            ("schema", job(schema="bgs-scene-world-capture/v2")),
            ("missing field", {k: v for k, v in job().items() if k != "camera_limits"}),
            ("world bytes", job(world={"path": str(FIXTURE_GLB), "bytes": 0, "sha256": "0" * 64})),
            ("world sha", job(world={"path": str(FIXTURE_GLB), "bytes": FIXTURE_GLB.stat().st_size,
                                     "sha256": "not-a-digest"})),
            ("relative world", job(world={"path": "triangle.glb", "bytes": 1, "sha256": "0" * 64})),
            ("resolution", job(resolution={"width": 16384, "height": 720})),
            ("msaa", job(antialiasing={"msaa_samples": 3})),
            ("device kind", job(device={"kind": "software-regression"})),
            ("device name", job(device_name="")),
            ("limits", job(camera_limits={"near": 10.0, "far": 5.0})),
            ("poses empty", job(poses=[])),
            ("poses many", job(poses=[{"id": "p%d" % i, "camera": {"eye": [0, 1, 0], "look_at": [0, 0, 0],
                                                                    "up": [0, 0, 1], "fov": 60}} for i in range(17)])),
            ("duplicate id", job(poses=[job()["poses"][0], job()["poses"][0]])),
            ("both span fov", job(poses=[{"id": "p", "camera": {"eye": [0, 1, 0], "look_at": [0, 0, 0],
                                                                  "up": [0, 0, 1], "fov": 60, "span": 10}}])),
            ("neither", job(poses=[{"id": "p", "camera": {"eye": [0, 1, 0], "look_at": [0, 0, 0], "up": [0, 0, 1]}}])),
            ("bad fov", job(poses=[{"id": "p", "camera": {"eye": [0, 1, 0], "look_at": [0, 0, 0],
                                                          "up": [0, 0, 1], "fov": 500}}])),
            ("parallel up", job(poses=[{"id": "p", "camera": {"eye": [0, 1, 0], "look_at": [0, 0, 0],
                                                              "up": [0, 1, 0], "fov": 60}}])),
        ]
        for name, value in cases:
            with self.subTest(name):
                with self.assertRaises(contract.ContractError):
                    contract.validate_job(value)


class GlbHeaderTests(unittest.TestCase):
    def test_fixture_is_a_pinned_glb(self):
        data = FIXTURE_GLB.read_bytes()
        magic, version, length = contract.glb_header(data)
        self.assertEqual((magic, version, length), (b"glTF", 2, len(data)))
        self.assertLessEqual(len(data), 1024 * 1024)

    def test_rejections(self):
        good = FIXTURE_GLB.read_bytes()
        cases = [b"", b"\x89PNG" + b"\x00" * 40, b"glTF" + good[4:8] + (1).to_bytes(4, "big") + good[12:],
                 b"glTF" + good[4:8] + (len(good) + 4).to_bytes(4, "big") + good[12:]]
        for index, data in enumerate(cases):
            with self.subTest(index):
                with self.assertRaises(contract.ContractError):
                    contract.glb_header(data)


class WorldPinTests(unittest.TestCase):
    def test_good_pin_and_mismatches(self):
        value = contract.validate_job(job())
        pin = dict(value["world"])
        self.assertEqual(contract.verify_world_pin(pin["path"], pin)["bytes"], pin["bytes"])
        for name, broken in [
            ("bytes", dict(pin, bytes=pin["bytes"] + 1)),
            ("sha", dict(pin, sha256="0" * 64)),
            ("path", dict(pin, path=str(FIXTURE_GLB.parent / "other.glb"))),
        ]:
            with self.subTest(name):
                with self.assertRaises(contract.ContractError):
                    contract.verify_world_pin(pin["path"], broken)

class ReceiptTests(unittest.TestCase):
    def test_accepts_matching_receipt(self):
        value = contract.validate_job(job())
        summary = contract.check_receipt(receipt(value), value, verify_files=True)
        self.assertEqual(summary["frames"], ["pose-01", "pose-02"])
        self.assertEqual(summary["viewport"], [1280, 720])

    def test_rejections(self):
        value = contract.validate_job(job())
        good = receipt(value)
        broken_frames = json.loads(json.dumps(good["frames"]))
        broken_frames[0]["png"]["sha256"] = "0" * 64
        missing_frame = json.loads(json.dumps(good["frames"]))[:1]
        bad_size = json.loads(json.dumps(good["frames"]))
        bad_size[0]["width"] = 640
        cases = [
            ("schema", receipt(value, schema="bgs-scene-world-capture-result/v0")),
            ("device name", receipt(value, device={"name": "AMD Radeon", "driver": "d3d12",
                                                   "method": "mobile", "adapter_type": 2})),
            ("driver", receipt(value, device={"name": value["device_name"], "driver": "vulkan",
                                              "method": "mobile", "adapter_type": 2})),
            ("viewport", receipt(value, viewport={"width": 640, "height": 360})),
            ("frame order", receipt(value, frames=list(reversed(good["frames"])))),
            ("frame count", receipt(value, frames=missing_frame)),
            ("frame size", receipt(value, frames=bad_size)),
            ("png sha", receipt(value, frames=broken_frames)),
            ("not ok", receipt(value, ok=False)),
        ]
        for name, value2 in cases:
            with self.subTest(name):
                with self.assertRaises(contract.ContractError):
                    contract.check_receipt(value2, value, verify_files=True)


if __name__ == "__main__":
    unittest.main()
