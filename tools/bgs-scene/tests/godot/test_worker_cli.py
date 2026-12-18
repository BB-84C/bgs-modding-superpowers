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
from resident_guard import owner_lost  # noqa: E402
from unittest.mock import patch


class ArchiveExecutableTests(unittest.TestCase):
    def test_archive_resolution_uses_config_then_path_and_explains_failure(self):
        from scene_asset_freeze import resolve_archive_executable
        with patch.dict('os.environ', {'BGS_ARCHIVE_EXE': 'configured-bgs-archive'}, clear=True):
            with patch('shutil.which', return_value='resolved-archive') as which:
                self.assertEqual(resolve_archive_executable(), 'resolved-archive')
                which.assert_called_once_with('configured-bgs-archive')
        with patch.dict('os.environ', {}, clear=True):
            with patch('shutil.which', return_value=None) as which:
                with self.assertRaisesRegex(ValueError, 'BGS_ARCHIVE_EXE.*PATH'):
                    resolve_archive_executable()
                which.assert_called_once_with('bgs-archive')


class ManagedProfileFreezeTests(unittest.TestCase):
    def test_managed_room_uses_source_bytes_even_below_placement_limit(self):
        # Small placement counts do not imply a small room: model replacements
        # can exhaust the distinct-input budget before the last actor is admitted.
        for game in ('fallout4', 'skyrim-ng', 'skyrim-se-classic'):
            self.assertTrue(worker.plan_interior_by_bytes(game, True, True, True))
            self.assertFalse(worker.plan_interior_by_bytes(game, True, True, False))
            self.assertFalse(worker.plan_interior_by_bytes(game, True, False, True))
            self.assertFalse(worker.plan_interior_by_bytes(game, False, True, True))
        self.assertTrue(worker.plan_interior_by_bytes('starfield', True, True, False))

    def test_managed_classic_cell_uses_native_scan_before_export(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / 'exporter'
            exe.write_bytes(b'--collect-missing')
            self.assertTrue(worker.can_scan_cell(exe, 'fallout4', managed=True))
            self.assertTrue(worker.can_scan_cell(exe, 'skyrim-se-classic', managed=True))
            self.assertTrue(worker.can_scan_cell(exe, 'starfield', managed=False))
            self.assertFalse(worker.can_scan_cell(exe, 'fallout4', managed=False))
            exe.write_bytes(b'older exporter')
            self.assertFalse(worker.can_scan_cell(exe, 'fallout4', managed=True))

    def test_optional_missing_roles_are_retried_and_attributed_not_skipped(self):
        model = 'meshes/room.nif'
        glow = 'textures/diamondcorrugated01_m.dds'
        rough = 'textures/example.dds'
        reply = {'data': {'accepted_approximations': [f'{model}:optional_texture_missing:glow:{glow}',
                                                       f'{model}:optional_texture_missing:glow:../outside.dds'],
                          'unsupported_features': [{'logical_nif':model, 'feature':f'optional_texture_missing:roughness:{rough}'}]}}
        self.assertEqual(worker._missing_assets(reply, []), {glow, rough})
        self.assertEqual(worker._optional_texture_notes(reply), [
            {'logical_nif': model, 'role': 'glow', 'path': glow, 'reason': 'optional_texture_missing'},
            {'logical_nif': model, 'role': 'roughness', 'path': rough, 'reason': 'optional_texture_missing'}])
        reply['data']['accepted_approximations'].append(f'{model}:missing_diffuse_placeholder:textures/gray.dds')
        self.assertEqual(worker._missing_assets(reply, []), {glow, rough, 'textures/gray.dds'})
        self.assertEqual(worker._skipped_ledger(reply), [])

    def test_frozen_mo2_root_reuses_known_gaps_and_keeps_them_in_receipt(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            existing = 'materials/base.bgsm'
            (root / existing).parent.mkdir()
            (root / existing).write_bytes(b'material')
            gap = 'meshes/gap.nif'
            new = 'textures/dependency.dds'
            exports, pulls = [], []
            def export():
                exports.append(True)
                return {'ok': True, 'data': {'missing_assets': [gap, new, existing]}}
            def freeze(paths):
                pulls.append(paths)
                for path in paths:
                    (root / path).parent.mkdir(exist_ok=True)
                    (root / path).write_bytes(b'texture')
            payload, _, actual = worker.materialize_until_complete(export, root, freeze, known_missing={gap})
            self.assertEqual(pulls, [[new]])
            self.assertEqual(len(exports), 2)
            self.assertEqual(actual, {new})
            self.assertEqual(payload['asset_convergence']['assets']['unresolved'], [gap])
            self.assertEqual((root / existing).read_bytes(), b'material')
            exports.clear()
            worker.materialize_until_complete(export, root, freeze, known_missing={gap})
            self.assertEqual(len(exports), 1)

    def test_only_a_private_managed_matrix_root_bypasses_the_mirror(self):
        with tempfile.TemporaryDirectory() as folder:
            work = Path(folder)
            frozen = work / 'sc_001-frozen'
            frozen.mkdir()
            source = 'mo2:fixture:Default'
            self.assertTrue(worker.managed_mo2_root(source, frozen, work, 'sc_001', True, 'lease'))
            self.assertFalse(worker.managed_mo2_root(source, frozen, work, 'sc_001', False, 'lease'))
            self.assertFalse(worker.managed_mo2_root(source, frozen, work, 'sc_001', True, ''))
            self.assertFalse(worker.managed_mo2_root('data:fixture', frozen, work, 'sc_001', True, 'lease'))
            self.assertFalse(worker.managed_mo2_root(source, work, work, 'sc_001', True, 'lease'))


def png_bytes(width, height):
    header = b"\x89PNG\r\n\x1a\n" + (13).to_bytes(4, "big") + b"IHDR"
    body = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes([8, 6, 0, 0, 0])
    return header + body + b"\x00\x00\x00\x00"


class AssetConvergenceTests(unittest.TestCase):
    def test_cap_returns_last_success_without_freezing_an_unusable_round(self):
        missing = "geometries/a/second.mesh"
        with tempfile.TemporaryDirectory() as folder:
            payload = {"ok": True, "data": {"missing_assets": [missing, missing]}}
            frozen = []
            result, ledger, pulled = worker.materialize_until_complete(
                lambda: payload, folder, frozen.append, attempts=1)
            self.assertEqual(result["asset_convergence"],
                             {"degraded": "asset_convergence_cap", "assets": {"unresolved": [missing]}})
            self.assertEqual((ledger, pulled, frozen), ([], set(), []))
            self.assertNotIn("asset_convergence", payload)

    def test_deadline_keeps_last_success_but_not_an_all_failed_run(self):
        from unittest.mock import patch

        path = "textures/with spaces.dds"
        with tempfile.TemporaryDirectory() as folder:
            reply = {"ok": True, "data": {"missing_assets": [path]}}
            with patch.object(worker.time, "monotonic", side_effect=[10, 11, 12]):
                args = (lambda: reply, folder, lambda _: self.fail("timed-out round was extracted"))
                result, _, _ = worker.materialize_until_complete(*args, deadline=11)
            self.assertEqual(result["asset_convergence"]["assets"]["unresolved"], [path])
            reply = {"ok": False, "error": {"context": {"missing_assets": [path]}}}
            with self.assertRaisesRegex(worker.WorkerError, "no usable package"):
                worker.materialize_until_complete(lambda: reply, folder, lambda _: None, attempts=1)

    def test_later_failure_at_cap_keeps_earlier_package_and_its_missing_assets(self):
        path = "textures/medical instruments/a.dds"
        good = {"ok": True, "data": {"skipped": ["meshes/a.nif:missing_asset:Required resource is missing: " + path]}}
        bad = {"ok": False, "error": {"context": {"missing_assets": ["geometries/b/c.mesh"]}}}
        run = iter([good, bad])
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / path
            def pull(paths):
                self.assertEqual(paths, [path])
                target.parent.mkdir(parents=True)
                target.write_bytes(b"asset")
            result, ledger, frozen = worker.materialize_until_complete(lambda: next(run), folder, pull, attempts=2)
            self.assertEqual(frozen, {path})
            self.assertEqual(ledger, good["data"]["skipped"])
            self.assertEqual(result["asset_convergence"]["assets"]["unresolved"], ["geometries/b/c.mesh", path])

    def test_scan_only_exit_codes_are_not_package_success(self):
        report = {"schema": "bgs-scene-missing-assets/v1", "complete": False,
                  "missing_assets": ["textures/a.dds"], "skipped": []}
        self.assertEqual(worker._checked_missing_report({"_returncode": 3, "ok": True}, report)["data"], report)
        for code in (0, 2):
            with self.assertRaises(worker.WorkerError):
                worker._checked_missing_report({"_returncode": code, "ok": True}, report)

    def test_structured_closure_uses_success_and_error_arms(self):
        paths = ["textures/a file.dds", "geometries/x/y.mesh"]
        bad = {"ok": False, "error": {"context": {"missing_assets": [*paths, "../foreign", "C:/foreign"]}}}
        good = {"ok": True, "data": {"missing_assets": []}}
        run = iter([bad, good])
        with tempfile.TemporaryDirectory() as folder:
            frozen = []
            result, _, _ = worker.materialize_until_complete(lambda: next(run), folder, frozen.append)
            self.assertEqual(frozen, [sorted(paths)])
            self.assertEqual(result, good)


class ResidentLifecycleTests(unittest.TestCase):
    def test_owner_exit_and_launcher_handoff(self):
        self.assertTrue(owner_lost({56}.__contains__, 56, 43, False))
        self.assertFalse(owner_lost({56}.__contains__, 56, 43, True))
        self.assertTrue(owner_lost({43}.__contains__, 56, 43, True))
        self.assertFalse(owner_lost({56}.__contains__, 56, 0, True))

    def test_default_and_configured_owner_and_idle_timeout(self):
        self.assertEqual(worker.resident_lifecycle(56, env={}),
                         {"launcher_pid": 56, "owner_pid": 0, "idle_ms": 1800000})
        self.assertEqual(worker.resident_lifecycle(56, env={"BGS_SCENE_OWNER_PID": "43",
                                                            "BGS_SCENE_IDLE_TIMEOUT_SECONDS": "0.25"}),
                         {"launcher_pid": 56, "owner_pid": 43, "idle_ms": 250})
        self.assertEqual(worker.resident_lifecycle(56, 43, 1.25, {})["idle_ms"], 1250)
        for value in (0, -1, float("nan"), float("inf"), "not-a-time"):
            with self.assertRaises(worker.WorkerError):
                worker.resident_lifecycle(56, idle_seconds=value, env={})
        with self.assertRaises(worker.WorkerError):
            worker.resident_lifecycle(56, 56, env={})


class ViewReceiptTests(unittest.TestCase):
    def test_inline_keeps_png_without_sidecar_in_both_view_modes(self):
        from types import SimpleNamespace
        for worldspace in (False, True):
            with self.subTest(worldspace=worldspace), tempfile.TemporaryDirectory() as scratch:
                out = Path(scratch)
                raster = out / "frame.png"
                raster.write_bytes(png_bytes(640, 360))
                receipt = {"ok": True, "png": {"path": str(raster)}}
                worker.write_view_receipt(SimpleNamespace(session_id="test", inline_receipt=True),
                                          out, receipt, worldspace=worldspace)
                self.assertEqual(list(out.iterdir()), [raster])
                worker.write_view_receipt(SimpleNamespace(session_id="test"), out, receipt, worldspace=worldspace)
                suffix = "worldspace" if worldspace else "view"
                self.assertEqual(json.loads((out / f"test-{suffix}.json").read_text()), receipt)


class ReleaseRouteTests(unittest.TestCase):
    def test_ng_has_classic_land_inputs_without_requiring_classic_patch_bsa(self):
        import exterior_job_build as builder
        classic, ng = builder.GAMES["skyrim-se-classic"], builder.GAMES["skyrim-ng"]
        self.assertEqual(ng["worldspace"], "tamriel")
        self.assertEqual(ng["textures"], classic["textures"])
        self.assertIn("Skyrim - Meshes0.bsa", ng["meshes"])
        self.assertNotIn("Skyrim - Patch.bsa", ng["meshes"])

    def test_stock_data_source_uses_roster_and_no_mo2_root(self):
        self.assertEqual(worker.asset_resolver_source_args("data:X:/Game/Data|X:/Probe/plugins.txt"),
                         ["--data-dir", "X:/Game/Data", "--plugins", "X:/Probe/plugins.txt"])


class AssetConvergenceTests(unittest.TestCase):
    def test_cap_returns_last_success_without_freezing_an_unusable_round(self):
        missing = "geometries/a/second.mesh"
        with tempfile.TemporaryDirectory() as folder:
            payload = {"ok": True, "data": {"missing_assets": [missing, missing]}}
            frozen = []
            result, ledger, pulled = worker.materialize_until_complete(
                lambda: payload, folder, frozen.append, attempts=1)
            self.assertEqual(result["asset_convergence"],
                             {"degraded": "asset_convergence_cap", "assets": {"unresolved": [missing]}})
            self.assertEqual((ledger, pulled, frozen), ([], set(), []))
            self.assertNotIn("asset_convergence", payload)

    def test_deadline_keeps_last_success_but_not_an_all_failed_run(self):
        from unittest.mock import patch

        path = "textures/with spaces.dds"
        with tempfile.TemporaryDirectory() as folder:
            reply = {"ok": True, "data": {"missing_assets": [path]}}
            with patch.object(worker.time, "monotonic", side_effect=[10, 11, 12]):
                args = (lambda: reply, folder, lambda _: self.fail("timed-out round was extracted"))
                result, _, _ = worker.materialize_until_complete(*args, deadline=11)
            self.assertEqual(result["asset_convergence"]["assets"]["unresolved"], [path])
            reply = {"ok": False, "error": {"context": {"missing_assets": [path]}}}
            with self.assertRaisesRegex(worker.WorkerError, "no usable package"):
                worker.materialize_until_complete(lambda: reply, folder, lambda _: None, attempts=1)

    def test_later_failure_at_cap_keeps_earlier_package_and_its_missing_assets(self):
        path = "textures/medical instruments/a.dds"
        good = {"ok": True, "data": {"skipped": ["meshes/a.nif:missing_asset:Required resource is missing: " + path]}}
        bad = {"ok": False, "error": {"context": {"missing_assets": ["geometries/b/c.mesh"]}}}
        run = iter([good, bad])
        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / path
            def pull(paths):
                self.assertEqual(paths, [path])
                target.parent.mkdir(parents=True)
                target.write_bytes(b"asset")
            result, ledger, frozen = worker.materialize_until_complete(lambda: next(run), folder, pull, attempts=2)
            self.assertEqual(frozen, {path})
            self.assertEqual(ledger, good["data"]["skipped"])
            self.assertEqual(result["asset_convergence"]["assets"]["unresolved"], ["geometries/b/c.mesh", path])

    def test_scan_only_exit_codes_are_not_package_success(self):
        report = {"schema": "bgs-scene-missing-assets/v1", "complete": False,
                  "missing_assets": ["textures/a.dds"], "skipped": []}
        self.assertEqual(worker._checked_missing_report({"_returncode": 3, "ok": True}, report)["data"], report)
        for code in (0, 2):
            with self.assertRaises(worker.WorkerError):
                worker._checked_missing_report({"_returncode": code, "ok": True}, report)

    def test_structured_closure_uses_success_and_error_arms(self):
        paths = ["textures/a file.dds", "geometries/x/y.mesh"]
        bad = {"ok": False, "error": {"context": {"missing_assets": [*paths, "../foreign", "C:/foreign"]}}}
        good = {"ok": True, "data": {"missing_assets": []}}
        run = iter([bad, good])
        with tempfile.TemporaryDirectory() as folder:
            frozen = []
            result, _, _ = worker.materialize_until_complete(lambda: next(run), folder, frozen.append)
            self.assertEqual(frozen, [sorted(paths)])
            self.assertEqual(result, good)


class MultipartInteriorTests(unittest.TestCase):
    def test_entry_pose_respects_degrees_and_active_marker(self):
        marker = {"base": {"editorId": "COCMarkerHeading"},
                  "position": {"present": True, "x": -14598, "y": 3048, "z": 0},
                  "rotation": {"present": True, "unit": "degrees", "z": 180}}
        page = {"references": [dict(marker, initiallyDisabled=True), marker]}
        pose = worker.interior_entry_camera([page])
        self.assertEqual(pose["eye"], [-14598, 2896, 100])
        self.assertAlmostEqual(pose["look_at"][0], -14598)
        self.assertAlmostEqual(pose["look_at"][1], 2384)
        self.assertIsNone(worker.interior_entry_camera([{"references": [dict(marker, deleted=True)]}]))
        marker["rotation"]["unit"] = "radians"
        self.assertIsNone(worker.interior_entry_camera([page]))


class CellModelPathTests(unittest.TestCase):
    def test_qualified_data_mesh_prefix_is_canonical(self):
        for raw in (r"Data\Meshes\flora\deposit.nif", "meshes/data/meshes/flora/deposit.nif"):
            self.assertEqual(worker._logical_nif(raw), "meshes/flora/deposit.nif")
        self.assertEqual(worker._logical_nif("kit/data/meshes/a.nif"), "meshes/kit/data/meshes/a.nif")


class StarfieldCellBudgetTests(unittest.TestCase):
    def test_starfield_cell_camera_uses_walkable_storey_and_faces_objects(self):
        room = [{"logical": "meshes/items/chair.nif", "translation": [0, y, 2.1]} for y in (1, 2, 3)]
        room.append({"logical": "meshes/floor.nif", "translation": [0, -20, 7]})
        anchors = [{"model": "meshes/markers/navmeshseedmarker01.nif", "translation": xyz}
                   for xyz in [(-1, -1, 2), (1, 1, 2), (0, 0, 2.1), (9, 9, 20)]]
        pose = worker.starfield_cell_camera(room, anchors)
        self.assertAlmostEqual(pose["eye"][2], 3.65)
        self.assertTrue(-1 <= pose["eye"][1] <= 1)
        self.assertGreater(pose["look_at"][1], pose["eye"][1])
        self.assertLess(pose["span"], 20.0)

    def test_starfield_single_seed_is_kept_inside_walk_area(self):
        room = [{"logical": "meshes/furniture/chair01.nif", "translation": [9, 5, 10.4]}]
        seed = [{"model": "meshes/markers/navmeshseedmarker01.nif", "translation": [6, 6, 10.4]}]
        self.assertEqual(worker.starfield_cell_camera(room, seed)["eye"], [6, 6, 12.05])

    def test_timeout_names_phase_and_measured_overrun(self):
        error = worker.view_stage_timeout("export", 110.0, 135.0, clock=lambda: 247.25)
        self.assertEqual(error.code, "export_budget")
        self.assertIn("elapsed 137.25s, budget 135.00s, over by 2.25s", str(error))

    def test_stage_allocations_fit_the_mcp_envelope(self):
        phases = worker.STARFIELD_CELL_BUDGET
        self.assertEqual(phases["freeze"], 60)
        self.assertEqual(phases["godot_ready"], 120)
        self.assertEqual(sum(phases.values()), 445)
        self.assertLess(sum(phases.values()) - phases["preflight"], 510)
        self.assertLessEqual(phases["preflight"] + 510, 600)


class XeditFileSlotTests(unittest.TestCase):
    def test_full_light_and_medium_file_ids(self):
        files = [{"loadOrderFileId": "00", "fileName": "Base.esm"},
                 {"loadOrderFileId": "FE 0F5", "fileName": "Light.esp"},
                 {"loadOrderFileId": "FE:0F6", "fileName": "Other.esl"},
                 {"loadOrderFileId": "FD 23", "fileName": "Medium.esm"}]
        self.assertEqual(worker._file_for_form_id(files, "000133C6"), "Base.esm")
        self.assertEqual(worker._file_for_form_id(files, "FE0F50A8"), "Light.esp")
        self.assertEqual(worker._file_for_form_id(files, "0xfe0f60a8"), "Other.esl")
        self.assertEqual(worker._file_for_form_id(files, "FD2300A8", "starfield"), "Medium.esm")
        self.assertEqual(worker._file_for_form_id([{"loadOrderFileId":"FD","fileName":"Full.esp"}],
                                                  "FD2300A8", "fallout4"), "Full.esp")
        with self.assertRaisesRegex(worker.WorkerError, "FE0F7"):
            worker._file_for_form_id(files, "FE0F70A8")

    def test_light_and_medium_instance_ids_retain_the_namespace(self):
        self.assertEqual(worker._resident_instance_id("FE023ABC"), "refr-FE023ABC")
        self.assertEqual(worker._resident_instance_id("FD023ABC"), "refr-FD023ABC")
        self.assertEqual(worker._resident_instance_id("000133C6"), "refr-0133C6")


class StarfieldAuthoredLightTests(unittest.TestCase):
    def test_native_shadow_eligibility_uses_only_inline_binary_flags(self):
        from cell_lights import native_interior_shadow_roles
        def row(form, binary=None, **extra):
            return dict(formId=form, base={"signature":"LIGH"},
                        baseLight={"flagsBinary":binary,"flags":4096}, **extra)
        rows = [row("shadow_omni", "1001000000001"), row("shadow_fo4_omni", "10000000000011"),
                row("shadow_spot", "00000000001"), row("shadow_hemisphere", "000000000001"), row("flicker", "1001"),
                row("no_inline_bits"), row("not_binary", "Shadow Omnidirectional"),
                row("disabled", "1001000000001", initiallyDisabled=True)]
        page = {"cell":{"exterior":False},"references":rows}
        for game in ("skyrim-ng", "skyrim-se-classic", "fallout4"):
            self.assertEqual(native_interior_shadow_roles([page], game),
                             {"shadow_omni":"omni","shadow_fo4_omni":"omni","shadow_spot":"spot","shadow_hemisphere":"hemisphere"})
        self.assertEqual(native_interior_shadow_roles([page], "starfield"), {})
        self.assertEqual(native_interior_shadow_roles([{**page,"cell":{"exterior":True}}], "fallout4"), {})

    def test_only_starfield_with_authored_lights_requests_forward_plus(self):
        doc = {"lights": [{} for _ in range(16)]}
        for game, lights, expected in [("starfield", doc, "forward_plus"),
                                       ("starfield", {"lights": []}, "mobile"),
                                       ("starfield", None, "mobile"),
                                       ("skyrim-ng", doc, "mobile"),
                                       ("fallout4", doc, "mobile")]:
            method = worker.resident_rendering_method(game, lights)
            self.assertEqual(method, expected)
            command = worker.worker_argv("godot", "stage", 1, "log", "startup", {"bytes": 1, "sha256": "x"}, method)
            self.assertEqual(command[command.index("--rendering-method") + 1], expected)

    def test_actual_dat2_defines_extent_and_type_xrds_does_not(self):
        from cell_lights import collect_starfield_preview
        from copy import deepcopy

        light = {"formId": "001D915F", "base": {"file": "Starfield.esm", "formId": "0007930C", "signature": "LIGH"},
                 "position": {"x": 1, "y": 2, "z": 3, "present": True}, "rotation": {"y": 270},
                 "baseLight": {"radius": 5, "luminousPower": 5000, "fov": 90},
                 "lightData": {"luminousScale": 0.4, "endDistanceCap": 4}, "lightRadius": {"value": -10000}}
        area = deepcopy(light)
        area["formId"] = "001D9164"
        area["areaLight"] = {"width": 2, "height": 2}
        lookups = []

        def typed(*args):
            lookups.append(args)
            return [{"object": {"name": "Light Type", "value": "Shadow Spotlight"}},
                    {"object": {"name": "Color", "summary": "RGB(255, 128, 0)"}}]

        result = collect_starfield_preview({"references": [light, area]}, typed)
        spot, omni = result["lights"]
        self.assertEqual(lookups, [("Starfield.esm", "0007930C", "DAT2")])
        self.assertEqual((spot["kind"], spot["radius"], spot["halfAngleDegrees"], spot["energy"]), ("spot", 4, 45, 1))
        self.assertAlmostEqual(spot["direction"][2], -1.0)
        self.assertEqual(spot["color"], [1, 128 / 255, 0])
        self.assertEqual(omni["kind"], "omni")
        self.assertGreater(omni["radius"], spot["radius"])
        self.assertIn("area_to_enlarged_omni", omni["notes"])


class CellLightingRoutingTests(unittest.TestCase):
    def test_starfield_never_calls_tes5_fo4_auto_lighting_collector(self):
        from argparse import Namespace
        from unittest.mock import patch

        pages = [{"cell": {"file": "Starfield.esm", "formId": "00000025"}, "references": []}]
        with patch.object(worker, "exporter_accepts_light_list", return_value=True), \
                patch.dict(worker.os.environ, {"BGS_SCENE_LIGHT_LIST": ""}), \
                patch("cell_lights.collect", side_effect=AssertionError("Wrong lighting adapter")) as collect:
            self.assertIsNone(worker.resolve_light_list(Namespace(work_root=Path.cwd(), session_id="unused"), None, "Starfield.esm", "00000025",
                                                         pages, "starfield", "unused"))
            collect.assert_not_called()
            self.assertEqual(worker.resolve_light_list(Namespace(light_list="explicit.txt"), None,
                                                        "Starfield.esm", "00000025", pages,
                                                        "starfield", "unused"), Path("explicit.txt"))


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


class Fo4HeightFogTests(unittest.TestCase):
    def test_maps_effective_z_and_low_high_density_contrast(self):
        cell = {"file": "Fallout4.esm", "formId": "00001E44", "interior": True}
        scene = {"game": "fallout4", "cell_lighting": {"cell": cell}}
        effective = {"nearHeightMid": 100, "farHeightMid": 300,
                     "nearHeightRange": 50, "farHeightRange": 150,
                     "highDensityScale": 0.5, "fogNearScale": 1.5,
                     "fogFarScale": 0.5, "fogHighNearScale": 0.75,
                     "fogHighFarScale": 1.25}
        source = {"schema": "bgs-scene-lights/v1", "game": "fallout4", "cell": cell,
                  "cellLighting": {"effective": effective, "local": {"nearHeightMid": -900}}}
        mapped = worker.fo4_height_fog(source, scene)
        self.assertEqual(mapped["height"], 200.0)
        self.assertAlmostEqual(mapped["density"], 0.005)
        effective["highDensityScale"] = 1.0
        self.assertEqual(worker.fo4_height_fog(source, scene)["density"], 0.0)
        effective["highDensityScale"] = 1.5
        self.assertAlmostEqual(worker.fo4_height_fog(source, scene)["density"], -0.005)
        other = dict(scene, cell_lighting={"cell": dict(cell, formId="00012345")})
        with self.assertRaisesRegex(worker.WorkerError, "cell identity"):
            worker.fo4_height_fog(source, other)
        effective["farHeightRange"] = float("nan")
        with self.assertRaisesRegex(worker.WorkerError, "farHeightRange"):
            worker.fo4_height_fog(source, scene)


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


class ReadyDetailTests(unittest.TestCase):
    def test_variable_large_room_ready_reserves_capture_close_and_delivery(self):
        payload = 3_287_817_646
        seconds = worker.set_ready_seconds(9, payload, elapsed=502, max_ready=1250)
        self.assertGreater(seconds, 483)
        self.assertLessEqual(seconds + 502 + 25 + 20 + 15, 1250)
        self.assertLess(worker.set_ready_seconds(8, payload, 502, 1250), seconds)
        self.assertLess(worker.set_ready_seconds(9, payload // 2, 502, 1250), seconds)
        self.assertEqual(worker.set_ready_seconds(16, 5 * 1024**3, 900, 1250), 290)
        self.assertEqual(worker.set_ready_seconds(9, payload, 400, 115), 115)
        with self.assertRaisesRegex(worker.WorkerError, 'godot_ready_budget'):
            worker.set_ready_seconds(10, payload, 1190, 1250)

    def test_oversize_ready_preserves_full_roster_only_from_pinned_session_leaf(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            ready = dict(schema=worker.READY_SCHEMA, session_id='session', scene={'revision': 4},
                         worker_pid=1234, startup_pin={'sha256': 'a' * 64}, state_revision=0,
                         next_sequence=1, device={'method': 'mobile'}, control_limits={'max_response_bytes': 4096})
            roster = {'id-%04d' % i: list(range(16)) for i in range(400)}
            full = dict(ready, initial_state={'placements': roster}, members={'instance_ids': list(roster)})
            detail = root / 'ready-details.json'
            detail_pin = worker.write_new_json(detail, full)
            self.assertGreater(detail_pin['bytes'], 4096)
            envelope = dict(ready, ready_details=detail_pin, ready_summary={'instances': len(roster)})
            expanded = worker.expand_ready(root, envelope)
            self.assertEqual(expanded['initial_state']['placements'], roster)
            self.assertEqual(expanded['ready_details'], detail_pin)
            self.assertEqual(expanded['ready_summary']['instances'], len(roster))
            self.assertIs(worker.expand_ready(root, full), full)
            for wrong in [dict(detail_pin, path=str(root / 'alias.json')), dict(detail_pin, sha256='0' * 64),
                          dict(detail_pin, bytes=4095), dict(detail_pin, bytes=2**40)]:
                with self.assertRaises(worker.WorkerError):
                    worker.expand_ready(root, dict(envelope, ready_details=wrong))
            with self.assertRaises(worker.WorkerError):
                worker.expand_ready(root, dict(envelope, session_id='wrong-session'))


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
    def test_level_one_png_preserves_rgba8_including_transparent_pixels(self):
        import struct
        import zlib
        rgba = bytes((255, 12, 55, 0, 44, 128, 98, 1, 16, 0, 0, 128, 1, 2, 3, 255))
        png = worker.encode_fast_png(rgba, 2, 2)
        self.assertEqual(worker.png_size(png), (2, 2))
        self.assertEqual(png[24:29], bytes((8, 6, 0, 0, 0)))
        n = struct.unpack_from('>I', png, 33)[0]
        self.assertEqual(png[37:41], b'IDAT')
        self.assertEqual(zlib.decompress(png[41:41+n]), b'\0'+rgba[:8]+b'\0'+rgba[8:])
        with self.assertRaises(worker.WorkerError):
            worker.encode_fast_png(rgba[:-1], 2, 2)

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
    def test_no_generated_light_list_for_a_cell_without_lights(self):
        from types import SimpleNamespace
        from unittest.mock import patch

        with patch.object(worker, "exporter_accepts_light_list", return_value=True), \
                patch.dict(worker.os.environ, {"BGS_SCENE_LIGHT_LIST": ""}), \
                patch("cell_lights.collect", return_value={"lights": []}), \
                patch("cell_lights.render_text", return_value="cell file Fallout4.esm\n") as render:
            args = SimpleNamespace(work_root=Path("unused"), session_id="cell")
            self.assertIsNone(worker.resolve_light_list(
                args, None, "Fallout4.esm", "0000DB41", [{"references": []}], "fallout4", None))
            render.assert_not_called()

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
        collected = []
        rows, source = worker.read_cell_rows(pipe, "Skyrim.esm", "000133C6", collected)
        self.assertEqual(len(rows), 2)
        self.assertEqual(source, "cell.references")
        self.assertEqual(collected, pages)
        self.assertEqual([call[1]["offset"] for call in pipe.calls], [0, 1])
        self.assertTrue(all(call[1]["includeLightRadius"] for call in pipe.calls))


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

    def test_default_camera_is_an_overview_at_the_grid_centre(self):
        units = worker.WORLDSPACE_CELL_UNITS
        camera = worker.worldspace_camera(self._land_document(), [4, -12], [6, -10], [])
        self.assertEqual(camera["eye"][0], 5.5 * units)
        self.assertEqual(camera["eye"][2], 10.5 * units)
        # A user-facing frame looks down from several hundred units, not level from eye height.
        self.assertEqual(camera["eye"][1], 24.0 + worker.WORLDSPACE_OVERVIEW_HEIGHT)
        self.assertLess(camera["look_at"][1], camera["eye"][1])
        self.assertAlmostEqual(camera["look_at"][1] - camera["eye"][1],
                               math.sin(math.radians(worker.WORLDSPACE_OVERVIEW_PITCH))
                               * worker.WORLDSPACE_OVERVIEW_DISTANCE, places=6)
        self.assertEqual(camera["source"], "grid-centre-overview")
        self.assertEqual(len(camera["bearing_candidates"]), 4)

    def test_default_camera_aims_down_the_busiest_side(self):
        units = worker.WORLDSPACE_CELL_UNITS
        # Every placement sits east of the grid centre, so bearing 0 (+x) is the busiest side.
        instances = [{"translation": [5.5 * units + 900.0 + index * 120.0, -10.5 * units, 100.0]}
                     for index in range(12)]
        camera = worker.worldspace_camera(self._land_document(), [4, -12], [6, -10], instances)
        self.assertEqual(camera["yaw"], 0.0)
        self.assertGreater(camera["look_at"][0], camera["eye"][0])
        self.assertEqual(camera["instances_ahead"], 12)

    def test_default_shoreline_camera_uses_visible_wet_samples_and_clears_water(self):
        doc = self._land_document(grid=(0, 0))
        water = {'planes':[{'scope':'near','cell':[0,0],'height_bu':450.0}]}
        result = worker.worldspace_camera(doc, [0,0], [0,0], [], water=water)
        self.assertEqual(result['source'], 'shoreline-overview')
        self.assertGreater(result['eye'][1], max(result['ground'], 450.0))
        self.assertEqual(result['look_at'][1], 450.0)
        self.assertGreaterEqual(result['visible_wet_samples'], 3)
        dry = worker.worldspace_camera(doc, [0,0], [0,0], [], water={'planes':[{'scope':'near','cell':[0,0],'height_bu':-450.0}]})
        self.assertEqual(dry['source'], 'grid-centre-overview')
        manual = worker.worldspace_camera(doc, [0,0], [0,0], [], height=900.0, water=water)
        self.assertEqual(manual['source'], 'grid-centre-overview')

    def test_overview_knobs_override_height_distance_and_bearing(self):
        camera = worker.worldspace_camera(self._land_document(), [4, -12], [6, -10], [],
                                          height=900.0, distance=3000.0, yaw=270.0)
        self.assertEqual(camera["height"], 900.0)
        self.assertEqual(camera["distance"], 3000.0)
        self.assertEqual(camera["yaw"], 270.0)
        self.assertEqual(camera["eye"][1], 24.0 + 900.0)
        # Bearing 270 degrees in game space is -y, which is +z in the job frame.
        self.assertGreater(camera["look_at"][2], camera["eye"][2])
        with self.assertRaises(worker.WorkerError) as raised:
            worker.worldspace_camera(self._land_document(), [4, -12], [6, -10], [], height=-5.0)
        self.assertEqual(raised.exception.code, "camera_height")
        with self.assertRaises(worker.WorkerError) as raised:
            worker.worldspace_camera(self._land_document(), [4, -12], [6, -10], [], distance=10.0)
        self.assertEqual(raised.exception.code, "camera_distance")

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

    def test_ring_documents_become_one_band_per_level(self):
        with tempfile.TemporaryDirectory() as folder:
            tiles = []
            for name in ("tamriel.4.0.-16", "tamriel.4.4.-16"):
                tile = Path(folder) / (name + ".json")
                tile.write_text("{}", encoding="utf-8")
                raw = tile.read_bytes()
                tiles.append({"tile": name, "logical_path": "meshes/terrain/tamriel/" + name + ".btr",
                              "path": str(tile), "bytes": len(raw),
                              "sha256": hashlib.sha256(raw).hexdigest()})
            inner = {"schema": "bgs-scene-lod-tiles/v1", "level": 4,
                     "cell_rect": [0, 8, -16, -8], "world_rect": [0, 32768, -65536, -32768],
                     "tiles": tiles, "textures": []}
            outer = {"schema": "bgs-scene-lod-tiles/v1", "level": 16,
                     "cell_rect": [0, 16, -16, 0], "world_rect": [0, 65536, -65536, 0],
                     "tiles": tiles, "textures": []}
            paths = []
            for index, document in enumerate((inner, outer)):
                path = Path(folder) / ("level%d.json" % index)
                path.write_text(json.dumps(document), encoding="utf-8")
                paths.append(path)
            ring = worker.ring_bands_from_documents(paths, [4, -12], [6, -10])
            # The innermost band borders the near block, so it is cut outside the block's bbox;
            # the outer band is cut outside the inner level's tile rectangle.
            self.assertEqual(ring["levels"][0]["footprint"],
                             [4 * 4096.0, 7 * 4096.0, -12 * 4096.0, -9 * 4096.0])
            self.assertEqual(ring["levels"][0]["level"], 4)
            self.assertEqual(ring["levels"][1]["footprint"], [0, 32768, -65536, -32768])
            self.assertEqual(ring["levels"][1]["level"], 16)
            self.assertEqual(len(worker.exterior_ring_pins(ring)), 4)
            inner["tiles"][0]["sha256"] = "0" * 64
            paths[0].write_text(json.dumps(inner), encoding="utf-8")
            with self.assertRaises(worker.WorkerError) as raised:
                worker.ring_bands_from_documents(paths, [4, -12], [6, -10])
            self.assertEqual(raised.exception.code, "worldspace_ring")

    def test_ring_document_must_cover_the_band_it_is_cut_outside_of(self):
        with tempfile.TemporaryDirectory() as folder:
            tile = Path(folder) / "tamriel.4.0.-16.json"
            tile.write_text("{}", encoding="utf-8")
            raw = tile.read_bytes()
            document = {"schema": "bgs-scene-lod-tiles/v1", "level": 4,
                        "cell_rect": [0, 4, -16, -12], "world_rect": [0, 16384, -65536, -49152],
                        "tiles": [{"tile": "tamriel.4.0.-16", "path": str(tile), "bytes": len(raw),
                                   "sha256": hashlib.sha256(raw).hexdigest()}],
                        "textures": []}
            path = Path(folder) / "level4.json"
            path.write_text(json.dumps(document), encoding="utf-8")
            # Cells 4..6 x -12..-10 reach past a single 4x4 tile block: a hole, not a ring.
            with self.assertRaises(worker.WorkerError) as raised:
                worker.ring_bands_from_documents([path], [4, -12], [6, -10])
            self.assertEqual(raised.exception.code, "worldspace_ring")

    def test_worldspace_data_dir_comes_from_the_flag_or_a_data_source(self):
        with tempfile.TemporaryDirectory() as folder:
            explicit = type("Args", (), {"data_dir": Path(folder), "asset_source": None})
            self.assertEqual(worker.worldspace_data_dir(explicit), Path(folder))
            via_source = type("Args", (), {"data_dir": None, "asset_source": "data:" + folder})
            self.assertEqual(worker.worldspace_data_dir(via_source), Path(folder))
            neither = type("Args", (), {"data_dir": None, "asset_source": "mo2:D:\\MO2:Default"})
            with self.assertRaises(worker.WorkerError) as raised:
                worker.worldspace_data_dir(neither)
            self.assertEqual(raised.exception.code, "worldspace_data")

    def test_worldspace_build_calls_the_shared_chain_with_the_grid_and_game(self):
        seen = {}

        def fake_run(argv, **kwargs):
            seen["argv"] = [str(item) for item in argv]
            for index, item in enumerate(seen["argv"]):
                if item == "--out":
                    Path(seen["argv"][index + 1]).mkdir(parents=True, exist_ok=True)
                    (Path(seen["argv"][index + 1]) / "build.json").write_text(
                        json.dumps({"roster": {"instances": 3}}), encoding="utf-8")
            return type("Done", (), {"returncode": 0, "stdout": "", "stderr": ""})()

        original = worker.subprocess.run
        worker.subprocess.run = fake_run
        try:
            with tempfile.TemporaryDirectory() as folder:
                args = type("Args", (), {
                    "xedit_pid": 4242, "bgs_archive": Path("bgs-archive.exe"),
                    "exporter": Path("bgs-scene-export.exe"), "grid": [4, -12, 6, -10],
                    "fov": None, "ring": None, "ring_levels": "4,16", "job_timeout": 900})
                summary = worker.run_worldspace_build(
                    args, data_dir=Path(folder), terrain=Path("bgs-scene-terrain.exe"),
                    game="skyrim-se-classic", file_name="Skyrim.esm",
                    worldspace_id="0000003C", build_dir=Path(folder) / "build")
                self.assertEqual(summary["roster"]["instances"], 3)
                argv = seen["argv"]
                self.assertTrue(any(item.endswith("exterior_job_build.py") for item in argv))
                self.assertEqual(argv[argv.index("--game") + 1], "skyrim-se-classic")
                self.assertEqual(argv[argv.index("--file") + 1], "Skyrim.esm")
                self.assertEqual(argv[argv.index("--data-dir") + 1], folder)
                self.assertEqual(argv[argv.index("--grid-min") + 1:argv.index("--grid-min") + 3],
                                 ["4", "-12"])
                self.assertEqual(argv[argv.index("--ring-levels") + 1], "4,16")
                args.ring = [Path("ring.json")]
                worker.run_worldspace_build(
                    args, data_dir=Path(folder), terrain=Path("bgs-scene-terrain.exe"),
                    game="fallout4", file_name="Fallout4.esm",
                    worldspace_id="0000003C", build_dir=Path(folder) / "build2")
                self.assertIn("--no-ring", seen["argv"])
        finally:
            worker.subprocess.run = original


if __name__ == "__main__":
    unittest.main()
