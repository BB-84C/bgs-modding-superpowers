"""Renderer-independent source preparation and legacy compatibility.

Use BGS_SCENE_REF_TEST_WORK for an existing owned workspace. Optional
BGS_SCENE_REF_LEGACY_MODULE and BGS_SCENE_REF_REAL_CASE supply an archived
preview module and a JSON object of prepare keyword arguments for read-only
real-fixture comparison. No executable is launched.
"""
import copy
import hashlib
import importlib
import importlib.util
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

SCENE = Path(__file__).resolve().parents[2]
if not (SCENE / "CMakeLists.txt").is_file():
    raise RuntimeError("cannot establish bgs-scene root")
sys.path.insert(0, str(SCENE / "scripts"))
from test_ref_adapter import SyntheticBundle
import starfield_ref_preview as preview


def legacy_module(path):
    # A distinct identity leaves the active preview and its helper globals intact.
    name = "_bgs_scene_archived_ref_preview"
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class SourceTests(unittest.TestCase):
    def setUp(self):
        work = Path(os.environ["BGS_SCENE_REF_TEST_WORK"])
        if not work.is_absolute() or not work.is_dir() or len(work.parts) < 4:
            raise RuntimeError("test work must be an existing non-root owned directory")
        self.temp = tempfile.TemporaryDirectory(prefix="source-", dir=work)
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def source(self, bundle, **kwargs):
        bundle.save()
        module = importlib.import_module("starfield_ref_source")
        return module.prepare(self.root / "snapshot.json", self.root / "bindings.json",
                              self.root / "new-output", **kwargs)

    def test_renderer_independent_complete_metadata_and_projections(self):
        bundle = SyntheticBundle(self.root, members=3, selected=2)
        bundle.rows[2].update(member={"status": "unresolved"}, status="refused", errors=["unresolved-member"])
        bundle.refresh_metadata()
        expected = bundle.prepare()
        renderer = self.root / "renderer.exe"
        renderer.unlink()
        original_open = Path.open
        def guarded(path, *args, **kwargs):
            if path == renderer:
                self.fail("source attempted renderer IO")
            return original_open(path, *args, **kwargs)
        with patch.object(Path, "open", guarded):
            result = self.source(bundle)
        self.assertEqual(result["schema"], "bgs-scene-starfield-ref-data-v1")
        self.assertEqual(result["metadata"], bundle.metadata)
        self.assertEqual(result["selected"], bundle.snapshot["selected"])
        self.assertEqual(result["resources"], dict(resource_root=str(bundle.assets), cdb=bundle.bindings["cdb"]))
        for key in ("scope", "provenance", "membership", "models", "instances", "budgets",
                    "exporter_member_budget", "expected_frame_mapping", "native_invoked", "output_created"):
            self.assertEqual(result[key], expected[key], key)
        self.assertEqual(result["input_pins"], [p for p in expected["input_pins"] if p["path"] != str(renderer)])
        self.assertTrue({"native_argv", "windows_command_line", "renderer"}.isdisjoint(result))
        self.assertFalse((self.root / "new-output").exists())

    def test_source_validation_precedes_all_asset_content_reads(self):
        bundle = SyntheticBundle(self.root)
        original_bindings = copy.deepcopy(bundle.bindings)
        original_open = Path.open
        forbidden = {self.root / "fixture.cdb", bundle.assets / "meshes/fixture.nif", self.root / "renderer.exe"}
        def guarded(path, *args, **kwargs):
            if path in forbidden:
                self.fail("invalid source opened an asset")
            return original_open(path, *args, **kwargs)
        cases = [lambda: bundle.rows[0].update(hasXSCL=False),
                 lambda: bundle.bindings["models"][0].update(logical_nif="meshes/wrong.nif"),
                 lambda: bundle.snapshot["selected"].append(bundle.snapshot["selected"][0])]
        for mutate in cases:
            with self.subTest(mutate=mutate):
                bundle.rows[0]["hasXSCL"] = True
                bundle.bindings = copy.deepcopy(original_bindings)
                mutate()
                bundle.refresh_metadata()
                with patch.object(Path, "open", guarded), self.assertRaises(ValueError):
                    self.source(bundle)
                self.assertFalse((self.root / "new-output").exists())

    def test_source_checks_assets_and_protects_output(self):
        bundle = SyntheticBundle(self.root)
        bundle.bindings["models"][0]["nif"]["sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "sha256"):
            self.source(bundle)
        module = importlib.import_module("starfield_ref_source")
        with self.assertRaisesRegex(ValueError, "out"):
            module.prepare(self.root / "snapshot.json", self.root / "bindings.json", bundle.assets / "child")
        self.assertFalse((self.root / "new-output").exists())

    def test_ids_use_full_identity_not_file_local_identity(self):
        bundle = SyntheticBundle(self.root)
        for row in bundle.rows:
            row["member"]["fileFormId"] = "00001000"
            row["winner"]["fileFormId"] = "00001000"
        bundle.refresh_metadata()
        result = self.source(bundle)
        identity = ("fixture.esm", "00000100")
        expected = "ref-" + hashlib.sha256(json.dumps(identity, ensure_ascii=True).encode("utf-8")).hexdigest()
        self.assertEqual(result["instances"][0]["id"], expected)
        self.assertEqual(result["metadata"]["rows"][0]["member"]["fileFormId"], "00001000")
        self.assertEqual(result["instances"][0]["matrix_bits"][3], "80000000")

    def test_relative_asset_descriptors_and_budget_report(self):
        bundle = SyntheticBundle(self.root)
        bundle.bindings["resource_root"] = "resources"
        bundle.bindings["cdb"]["path"] = "fixture.cdb"
        bundle.bindings["models"][0]["nif"]["path"] = "resources/meshes/fixture.nif"
        result = self.source(bundle, budgets={"max_selected": 2})
        self.assertEqual(result["resources"], dict(resource_root=str(bundle.assets), cdb=bundle.bindings["cdb"]))
        self.assertEqual(result["input_pins"][-2]["path"], str(self.root / "fixture.cdb"))
        self.assertEqual(result["input_pins"][-1]["path"], str(bundle.assets / "meshes/fixture.nif"))
        self.assertEqual(result["budgets"]["max_selected"], dict(value=2, source="caller"))
        expected = bundle.prepare(budgets={"max_selected": 2})
        self.assertEqual(result["instances"], expected["instances"])
        self.assertIn(str(self.root / "fixture.cdb"), expected["native_argv"])

    def test_legacy_parameter_and_command_length_guards_precede_asset_reads(self):
        bundle = SyntheticBundle(self.root, members=64, selected=64)
        with patch.object(preview, "verify_asset", side_effect=AssertionError("asset IO before command guard")) as verify:
            with self.assertRaisesRegex(ValueError, "32767"):
                # 64 ordinary placements alone still fit the Windows limit.
                # An accepted finite numeric token makes this unambiguously long.
                bundle.prepare(render_options=["--exposure-ev", "0." + "0" * 32767])
            verify.assert_not_called()
        # The renderer-independent source has no command-line size restriction.
        self.assertEqual(len(self.source(bundle)["instances"]), 64)
        with patch.object(preview.packet, "read_bytes", side_effect=AssertionError("source IO before parameter guard")):
            with self.assertRaisesRegex(ValueError, "render_options"):
                bundle.prepare(render_options=["--future", "1"])
            with self.assertRaisesRegex(ValueError, "out"):
                preview.prepare(self.root / "snapshot.json", self.root / "bindings.json",
                                self.root / "renderer.exe", self.root / "renderer.exe")

    @unittest.skipUnless(os.environ.get("BGS_SCENE_REF_LEGACY_MODULE"), "archived module not supplied")
    def test_legacy_serialized_result_and_read_order(self):
        old = legacy_module(os.environ["BGS_SCENE_REF_LEGACY_MODULE"])
        bundle = SyntheticBundle(self.root, members=3, selected=2)
        args = dict(snapshot=self.root / "snapshot.json", bindings=self.root / "bindings.json",
                    renderer=self.root / "renderer.exe", out=self.root / "new-output",
                    render_options=["--width", "128", "--light-direction", "1", "-2e-2", "1"])
        original_open = Path.open
        def run(module):
            opened = []
            def observed(path, *a, **kw):
                opened.append(str(path))
                return original_open(path, *a, **kw)
            with patch.object(Path, "open", observed):
                result = module.prepare(**args)
            return json.dumps(result, ensure_ascii=True, allow_nan=False), opened
        self.assertEqual(run(old), run(preview))
        bundle.bindings["resource_root"] = "resources"
        bundle.bindings["cdb"]["path"] = "fixture.cdb"
        bundle.bindings["models"][0]["nif"]["path"] = "resources/meshes/fixture.nif"
        bundle.save()
        self.assertEqual(run(old), run(preview))
        self.assertIs(sys.modules["starfield_ref_preview"], preview)

    @unittest.skipUnless(os.environ.get("BGS_SCENE_REF_LEGACY_MODULE") and os.environ.get("BGS_SCENE_REF_REAL_CASE"),
                         "read-only archived real fixture not supplied")
    def test_real_fixture_exact_legacy_output(self):
        old = legacy_module(os.environ["BGS_SCENE_REF_LEGACY_MODULE"])
        case = json.loads(Path(os.environ["BGS_SCENE_REF_REAL_CASE"]).read_text(encoding="utf-8"))
        case["out"] = str(self.root / "real-output")
        expected = old.prepare(**case)
        actual = preview.prepare(**case)
        self.assertEqual(json.dumps(actual, ensure_ascii=True, allow_nan=False),
                         json.dumps(expected, ensure_ascii=True, allow_nan=False))
        data = importlib.import_module("starfield_ref_source").prepare(case["snapshot"], case["bindings"], case["out"])
        self.assertEqual(data["instances"], expected["instances"])
        self.assertFalse(Path(case["out"]).exists())


if __name__ == "__main__":
    unittest.main()
