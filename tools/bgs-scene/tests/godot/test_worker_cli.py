"""CPU-only tests for the T5 worker CLI seams (no Godot, no device, no session).

The live end-to-end proof (start → two cameras → two 720p PNG → orderly close)
belongs to an owned run directory, not to this suite.
"""
import hashlib
import json
import math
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
            raw = b'{"dataset_id":"fixture","revision":1,"game":"starfield","other":true}'
            path.write_bytes(raw)
            loaded = worker.load_scene(path)
            self.assertEqual(loaded["scene"], {"dataset_id": "fixture", "revision": 1,
                                               "entry_sha256": hashlib.sha256(raw).hexdigest()})
            self.assertEqual(loaded["pin"]["bytes"], len(raw))

    def test_load_scene_rejects_missing_revision(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "scene.json"
            path.write_bytes(b'{"dataset_id":"fixture","game":"starfield"}')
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


class RecordBatchTests(unittest.TestCase):
    """Fixture = the 2026-11-20 accepted mixed22 REFR readback (raw f32 leaves only)."""

    BASELINE = [
        {"path": "DATA\\Position\\X", "bits": "40A00000"},
        {"path": "DATA\\Position\\Y", "bits": "BD0A6281"},
        {"path": "DATA\\Position\\Z", "bits": "BBEEC000"},
        {"path": "DATA\\Rotation\\X", "bits": "00000000"},
        {"path": "DATA\\Rotation\\Y", "bits": "80000000"},
        {"path": "DATA\\Rotation\\Z", "bits": "4096CBE4"},
        {"path": "XSCL", "bits": "3F7AE147"},
    ]
    BASELINE_MATRIX = [1.1686382528353079e-08, -0.9799999594688416, 0.0, 5.0,
                       0.9799999594688416, 1.1686382528353079e-08, 0.0, -0.033785346895456314,
                       0.0, 0.0, 0.9799999594688416, -0.00728607177734375, 0.0, 0.0, 0.0, 1.0]

    def batch(self, fields=None, instance="owned-live-table", revision=2):
        return {
            "schema": "bgs-scene-record-updates/v1",
            "expected_state_revision": revision,
            "updates": [{
                "instance_id": instance,
                "record": {"file": "BgsSceneLiveMove.esp", "formId": "0x2000800"},
                "fields": [dict(entry) for entry in self.BASELINE] if fields is None else fields,
            }],
        }

    def test_recorded_baseline_reproduces_the_accepted_matrix(self):
        values, matrix = worker.record_placement(self.BASELINE)
        self.assertEqual(matrix, self.BASELINE_MATRIX)
        self.assertEqual(values["XSCL"], 0.9799999594688416)

    def test_native_dialect_reads_the_package_direct_rotation(self):
        # Skyrim-se-classic table REFR: X -8, Y 595.6452026367188, Z -256, RZ 4.541593551635742 rad.
        # The exporter emits Rz(theta) directly, so a restored edit reproduces these rows exactly.
        leaves = [
            {"path": "DATA\\Position\\X", "bits": "C1000000"},
            {"path": "DATA\\Position\\Y", "bits": "4414E94B"},
            {"path": "DATA\\Position\\Z", "bits": "C3800000"},
            {"path": "DATA\\Rotation\\X", "bits": "00000000"},
            {"path": "DATA\\Rotation\\Y", "bits": "80000000"},
            {"path": "DATA\\Rotation\\Z", "bits": "409154BC"},
            {"path": "XSCL", "bits": "3F800000"},
        ]
        _, matrix = worker.record_placement(leaves, "skyrim-se-classic")
        self.assertEqual(matrix[:3], [-0.16996625065803528, 0.9854499101638794, 0.0])
        self.assertEqual(matrix[4:7], [-0.9854499101638794, -0.16996625065803528, 0.0])
        self.assertEqual(matrix[3], -8.0)
        _, starfield = worker.record_placement(leaves, "starfield")
        self.assertEqual(starfield[:3], [-0.16996625065803528, -0.9854499101638794, 0.0])

    def test_x_only_update_changes_only_the_translation(self):
        edited = [dict(entry) for entry in self.BASELINE]
        edited[0]["bits"] = "40C80000"  # X 5.0 -> 6.25
        _, matrix = worker.record_placement(edited)
        self.assertEqual(matrix[3], 6.25)
        self.assertEqual(matrix[:3], self.BASELINE_MATRIX[:3])
        self.assertEqual(matrix[4:], self.BASELINE_MATRIX[4:])

    def test_validate_batch_binds_instances_and_normalizes_form_id(self):
        batch = worker.validate_record_batch(self.batch(), ["owned-live-table", "refr-00266285"])
        self.assertEqual(batch["expected_state_revision"], 2)
        self.assertEqual(batch["placements"], {"owned-live-table": self.BASELINE_MATRIX})
        self.assertEqual(batch["updates"][0]["record"], {"file": "BgsSceneLiveMove.esp", "formId": "02000800"})

    def test_validate_batch_rejections(self):
        def bad(mutator):
            value = self.batch()
            mutator(value)
            with self.assertRaises(worker.WorkerError):
                worker.validate_record_batch(value, ["owned-live-table"])

        bad(lambda value: value.update(schema="bgs-scene-record-updates/v0"))
        bad(lambda value: value.update(expected_state_revision=-1))
        bad(lambda value: value.update(updates=[]))
        bad(lambda value: value["updates"][0].update(instance_id="not-loaded"))
        bad(lambda value: value["updates"].append(dict(value["updates"][0])))  # duplicate instance
        bad(lambda value: value["updates"][0].update(record={"file": "x.esp", "formId": "ZZ"}))
        bad(lambda value: value["updates"][0]["fields"].pop())
        bad(lambda value: value["updates"][0]["fields"].reverse())  # path order is the wire contract
        bad(lambda value: value["updates"][0]["fields"][0].update(bits="7F800000"))  # +Inf
        bad(lambda value: value["updates"][0]["fields"][0].update(bits="40A0"))  # truncated
        bad(lambda value: value["updates"][0]["fields"][6].update(bits="00000000"))  # XSCL 0 -> rejected by math


class DemoShotPersistenceTests(unittest.TestCase):
    def test_remember_shot_updates_control(self):
        with tempfile.TemporaryDirectory() as folder:
            layout = worker.new_session_layout(Path(folder), "demo")
            layout["session_dir"].mkdir()
            worker.save_control(layout, {"schema": worker.SCHEMA_CONTROL, "session_id": "demo"})
            shot = {"png": "D:/x/captures/00000001/colour.png", "bytes": 3, "sha256": "e" * 64,
                    "size": [1280, 720], "raw_sha256": "f" * 64}
            worker.remember_shot(layout, "camera-b", {"apply_sequence": 1, **shot})
            control = json.loads(layout["control"].read_text(encoding="utf-8"))
            self.assertEqual(control["last_capture"], shot)
            self.assertEqual(control["shots"][0]["label"], "camera-b")
            self.assertEqual(control["shots"][0]["apply_sequence"], 1)


class StageClosureTests(unittest.TestCase):
    """A preload the closure misses kills the worker at parse time (field 2026-12-10)."""

    PRODUCT = Path(__file__).resolve().parents[2]

    def test_staged_closure_covers_every_transitive_preload(self):
        self.assertEqual(worker.closure_gaps(self.PRODUCT, worker.CLOSURE), [])
        self.assertEqual(worker.closure_gaps(self.PRODUCT, worker.WORLD_CLOSURE, "world_capture.gd"), [])

    def test_missing_preload_is_reported_before_staging(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "godot"
            source.mkdir()
            (source / "entry.gd").write_text('const A = preload("res://a.gd")\n', encoding="utf-8")
            self.assertEqual(worker.closure_gaps(Path(folder), ("entry.gd",), "entry.gd"), ["a.gd"])
            with self.assertRaises(worker.WorkerError):
                worker.stage_project(Path(folder), Path(folder) / "stage", ("entry.gd",))


class CellRosterTests(unittest.TestCase):
    """`read_cell_rows` prefers the native read-only command and keeps 0.29 script fallback."""

    class FakePipe:
        def __init__(self, replies):
            self.replies = list(replies)
            self.calls = []

        def call(self, command, args):
            self.calls.append((command, args))
            if not self.replies:
                raise AssertionError("unexpected xEdit call: %s" % command)
            return self.replies.pop(0)

    def reference(self, form_id, model, position, rotation, scale):
        return {
            "file": "Skyrim.esm", "formId": form_id, "signature": "REFR",
            "base": {"file": "Skyrim.esm", "formId": "0000003B", "signature": "STAT",
                     "model": model, "modelLogical": "meshes/" + model.lower()},
            "position": {"x": position[0], "y": position[1], "z": position[2]},
            "rotation": {"x": rotation[0], "y": rotation[1], "z": rotation[2]},
            "scale": scale,
        }

    def test_native_command_maps_rows_and_pages(self):
        pipe = self.FakePipe([
            {"ok": True, "result": {"references": [self.reference("0010FEDB", "MarkerX.nif", (1, 2, 3), (0, 0, 0.5), 1.0)],
                                    "total": 2, "returned": 1, "hasMore": True}},
            {"ok": True, "result": {"references": [self.reference("0010FED8", "BlackPlane01.nif", (-4, 5, 6), (0.1, 0.2, 0.3), 3.95)],
                                    "total": 2, "returned": 1, "hasMore": False}},
        ])
        rows, source = worker.read_cell_rows(pipe, "Skyrim.esm", "000133C6")
        self.assertEqual(source, "cell.references")
        self.assertEqual([row["refr"] for row in rows], ["0010FEDB", "0010FED8"])
        self.assertEqual(rows[0]["translation"], [1.0, 2.0, 3.0])
        # `cell.references` reports degrees; the package dialect takes radians, so the
        # worker converts exactly once (measured unit, contract 0.31/0.32).
        self.assertEqual(rows[1]["angles"],
                         [math.radians(0.1), math.radians(0.2), math.radians(0.3)])
        self.assertEqual(rows[1]["scale"], 3.95)
        # The native command carries both spellings; the logical path is preferred so the\n        # package keeps one spelling per asset (older daemons only send "model").\n        self.assertEqual(rows[1]["model"], "meshes/blackplane01.nif")
        self.assertEqual([call[0] for call in pipe.calls], ["cell.references", "cell.references"])
        self.assertEqual(pipe.calls[1][1]["offset"], 1)
        self.assertNotIn("scripts.write", [call[0] for call in pipe.calls])

    def test_zero_scale_falls_back_to_one(self):
        pipe = self.FakePipe([
            {"ok": True, "result": {"references": [self.reference("0010FEDB", "MarkerX.nif", (0, 0, 0), (0, 0, 0), 0)],
                                    "hasMore": False}},
        ])
        rows, _source = worker.read_cell_rows(pipe, "Skyrim.esm", "000133C6")
        self.assertEqual(rows[0]["scale"], 1.0)

    def test_030_daemon_falls_back_to_the_roster_script(self):
        pipe = self.FakePipe([
            {"ok": False, "error": {"code": "unknown_command", "message": "cell.references"}},
            {"ok": True, "result": {}},
            {"ok": True, "result": {"messages": [
                "ROSTER|0010FEDB|0000003B|MarkerX.nif|1 2 3|0 0 0.5|1",
                "ROSTER|0010FED8|000F13C4|BlackPlane01.nif|-4 5 6|0.1 0.2 0.3|3.95",
            ]}},
        ])
        rows, source = worker.read_cell_rows(pipe, "Skyrim.esm", "000133C6")
        self.assertEqual(source, "script")
        self.assertEqual(len(rows), 2)
        self.assertEqual(rows[0]["translation"], [1.0, 2.0, 3.0])
        self.assertEqual(rows[1]["scale"], 3.95)
        self.assertEqual([call[0] for call in pipe.calls], ["cell.references", "scripts.write", "scripts.run"])

    def test_native_error_survives_when_the_fallback_also_fails(self):
        pipe = self.FakePipe([
            {"ok": False, "error": {"code": "invalid_request", "message": "cell.references formId does not resolve"}},
            {"ok": False, "error": {"code": "unknown_command", "message": "scripts.write"}},
        ])
        with self.assertRaises(worker.WorkerError) as caught:
            worker.read_cell_rows(pipe, "Skyrim.esm", "000133C6")
        self.assertIn("cell.references", str(caught.exception))


if __name__ == "__main__":
    unittest.main()
