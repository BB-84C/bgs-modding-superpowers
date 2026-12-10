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


class _RosterPipe:
    """Just enough of the daemon pipe to page cell.references replies."""

    def __init__(self, pages):
        self.pages = list(pages)
        self.calls = []

    def call(self, command, payload):
        self.calls.append((command, dict(payload)))
        return {"ok": True, "result": self.pages.pop(0)}


class CellRosterTests(unittest.TestCase):
    def test_rotation_is_converted_from_degrees_exactly_once_and_disabled_rows_are_skipped(self):
        pages = [{"references": [
            {"formId": "00000001", "base": {"formId": "00000002",
             "modelLogical": "meshes/a.nif"},
             "position": {"x": 1.0, "y": 2.0, "z": 3.0},
             "rotation": {"x": 0.0, "y": 0.0, "z": 90.0}, "scale": 1.0},
            {"formId": "00000003", "deleted": True, "base": {}, "position": {},
             "rotation": {"z": 45.0}},
            {"formId": "00000004", "initiallyDisabled": True, "base": {}, "position": {}},
        ], "hasMore": False}]
        pipe = _RosterPipe(pages)
        rows = worker.read_cell_references(pipe, "Skyrim.esm", "000133C6")
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["refr"], "00000001")
        # cell.references reports degrees; the roster converts to radians exactly once.
        self.assertEqual(rows[0]["angles"], [0.0, 0.0, math.radians(90.0)])
        self.assertEqual(pipe.calls[0][1]["offset"], 0)

    def test_paging_follows_has_more_and_the_native_path_is_reported(self):
        pages = [{"references": [{"formId": "00000001", "base": {"modelLogical": "meshes/a.nif"},
                                    "position": {}, "rotation": {"z": 10.0}}], "hasMore": True},
                 {"references": [{"formId": "00000002", "base": {"modelLogical": "meshes/b.nif"},
                                    "position": {}, "rotation": {"z": 20.0}}], "hasMore": False}]
        pipe = _RosterPipe(pages)
        rows, source = worker.read_cell_rows(pipe, "Skyrim.esm", "000133C6")
        self.assertEqual(len(rows), 2)
        self.assertEqual(source, "cell.references")
        self.assertEqual([call[1]["offset"] for call in pipe.calls], [0, 1])


class WorldspaceViewTests(unittest.TestCase):
    """One command for an exterior grid: the roster, the height decode and the camera."""

    def _land_document(self, grid=(5, -11)):
        # Two-by-two height grids keep the arithmetic readable: base = offset * 8, a row
        # starts from the running cross-row total, then every sample adds its own delta.
        return {"cells": [{"grid": list(grid),
                           "height": {"offset": 2.0, "rows": [[1, 2], [0, 0]]}}]}

    def test_land_height_decode_follows_the_documented_vhgt_convention(self):
        heights = worker.land_heights(self._land_document())
        self.assertEqual(heights[(5, -11)], [[24.0, 40.0], [24.0, 24.0]])

    def test_height_sample_maps_world_position_into_the_grid(self):
        heights = worker.land_heights(self._land_document())
        origin_x = 5 * worker.WORLDSPACE_CELL_UNITS
        origin_y = -11 * worker.WORLDSPACE_CELL_UNITS
        # The first sample sits on the cell corner, the last one a cell away.
        self.assertEqual(worker.land_height_at(heights, origin_x, origin_y), 24.0)
        self.assertEqual(worker.land_height_at(heights, origin_x + 0.9 * worker.WORLDSPACE_CELL_UNITS,
                                               origin_y + 0.9 * worker.WORLDSPACE_CELL_UNITS), 24.0)
        self.assertIsNone(worker.land_height_at(heights, origin_x + 3 * worker.WORLDSPACE_CELL_UNITS,
                                                origin_y))

    def test_default_camera_sits_at_the_grid_centre_and_stays_level(self):
        units = worker.WORLDSPACE_CELL_UNITS
        camera = worker.worldspace_camera(self._land_document(), [4, -12], [6, -10], [])
        self.assertEqual(camera["eye"][0], 5.5 * units)
        self.assertEqual(camera["eye"][2], 10.5 * units)
        # Level view: eye and look_at share the height, and it is the ground plus eye height.
        self.assertEqual(camera["eye"][1], camera["look_at"][1])
        self.assertEqual(camera["eye"][1], 24.0 + worker.WORLDSPACE_EYE_HEIGHT)
        self.assertEqual(camera["source"], "grid-centre-level")
        # No objects: aim one cell north (game +y is -z in the job's frame).
        self.assertEqual(camera["look_at"][2], 10.5 * units + units)

    def test_default_camera_aims_at_the_placed_objects(self):
        instances = [{"translation": [23000.0, -41000.0, 100.0]},
                     {"translation": [22000.0, -43000.0, 120.0]}]
        camera = worker.worldspace_camera(self._land_document(), [4, -12], [6, -10], instances)
        self.assertEqual(camera["look_at"][0], 22500.0)
        self.assertEqual(camera["look_at"][2], 42000.0)
        self.assertEqual(camera["eye"][1], camera["look_at"][1])

    def test_exterior_camera_argument_takes_fov_and_rejects_span_only_shapes(self):
        parsed = worker.exterior_camera_argument(
            '{"eye": [1, 2, 3], "look_at": [1, 2, 300], "up": [0, 1, 0], "fov": 60}')
        self.assertEqual(parsed["fov"], 60.0)
        self.assertEqual(parsed["up"], [0.0, 1.0, 0.0])
        with self.assertRaises(worker.WorkerError):
            worker.exterior_camera_argument('{"span": 220}')

    def test_worldspace_roster_uses_the_wrld_grid_form_and_converts_degrees_once(self):
        pages = [{"references": [
            {"formId": "00000001", "base": {"formId": "00000002",
             "modelLogical": "meshes/landscape/tree.nif"},
             "position": {"x": 1.0, "y": 2.0, "z": 3.0},
             "rotation": {"x": 0.0, "y": 0.0, "z": 90.0}, "scale": 1.0},
        ], "hasMore": False}]
        pipe = _RosterPipe(pages)
        rows = worker.read_cell_references(pipe, "Skyrim.esm", "0000003C", grid=[5, -11])
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["angles"], [0.0, 0.0, math.radians(90.0)])
        command, payload = pipe.calls[0]
        self.assertEqual(command, "cell.references")
        self.assertEqual(payload["grid"], [5, -11])
        self.assertEqual(payload["formId"], "0000003C")
        self.assertGreaterEqual(payload["maxRefs"], 20000)

    def test_worldspace_view_refuses_a_missing_or_inverted_grid(self):
        base = {"game": "skyrim-se-classic", "cdb": None, "ring": None, "root": None,
                "asset_source": None, "work_root": None, "session_id": "ws"}
        inverted = type("Args", (), {**base, "grid": [6, -12, 4, -10], "worldspace": "0000003C"})
        with self.assertRaises(worker.WorkerError) as raised:
            worker.command_worldspace_view(inverted)
        self.assertEqual(raised.exception.code, "worldspace_grid")
        missing = type("Args", (), {**base, "grid": None, "worldspace": "0000003C"})
        with self.assertRaises(worker.WorkerError) as raised:
            worker.command_worldspace_view(missing)
        self.assertEqual(raised.exception.code, "worldspace_grid")

    def test_ring_document_pins_are_verified_before_the_job_sees_them(self):
        with tempfile.TemporaryDirectory() as folder:
            tile = Path(folder) / "tamriel.4.0.-16.json"
            tile.write_text("{}", encoding="utf-8")
            raw = tile.read_bytes()
            document = {"tiles": [{"tile": "tamriel.4.0.-16", "path": str(tile),
                                   "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}]}
            path = Path(folder) / "ring.json"
            path.write_text(json.dumps(document), encoding="utf-8")
            ring = worker.read_lod_ring(path, [4, -12], [6, -10])
            self.assertEqual(ring["footprint"], [4 * 4096.0, 7 * 4096.0, -12 * 4096.0, -9 * 4096.0])
            document["tiles"][0]["sha256"] = "0" * 64
            path.write_text(json.dumps(document), encoding="utf-8")
            with self.assertRaises(worker.WorkerError) as raised:
                worker.read_lod_ring(path, [4, -12], [6, -10])
            self.assertEqual(raised.exception.code, "worldspace_ring")


if __name__ == "__main__":
    unittest.main()
