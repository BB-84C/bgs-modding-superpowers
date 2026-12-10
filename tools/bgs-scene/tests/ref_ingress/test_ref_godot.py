"""CPU-only caller tests; synthetic exports/readbacks are NOT native evidence.

BGS_SCENE_REF_TEST_WORK must name an existing owned workspace directory.
Each test removes only its own TemporaryDirectory. No default temp or processes.
"""
import copy
import hashlib
import importlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
PRODUCT = HERE.parents[1]
assert PRODUCT.name == "bgs-scene" and (PRODUCT / "scripts").is_dir()
sys.path.insert(0, str(PRODUCT / "scripts"))
sys.path.insert(0, str(HERE))
from test_ref_adapter import SyntheticBundle, details, identity


class GodotCallerTests(unittest.TestCase):
    def setUp(self):
        self.api = importlib.import_module("starfield_ref_godot")
        work = Path(os.environ["BGS_SCENE_REF_TEST_WORK"])
        if not work.is_absolute() or not work.is_dir() or len(work.parts) < 4:
            raise RuntimeError("explicit existing owned test root required")
        self.temp = tempfile.TemporaryDirectory(prefix="godot-caller-", dir=work)
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def test_cpu_options_reject_warp_and_adapter_owned_flags(self):
        for options in (("--device", "warp"), ("--width", "128"),
                        ("--root", "elsewhere"), ("--max-textures", "0"),
                        ("--max-textures", "2", "--max-textures", "3")):
            with self.subTest(options=options), self.assertRaises(ValueError):
                self.api.export_arguments(options)
        self.assertEqual(self.api.export_arguments(("--max-textures", "2")), ["--max-textures", "2"])

    def fixture(self, shared_asset=False):
        source_api = importlib.import_module("starfield_ref_source")
        self.bundle = SyntheticBundle(self.root, members=3, selected=2)
        if shared_asset:
            other_base = identity("00000003", "STAT")
            self.bundle.rows[1]["base"] = other_base
            self.bundle.rows[1]["globalBase"] = other_base
            self.bundle.rows[1]["name"]["value"] = 3
            binding = copy.deepcopy(self.bundle.bindings["models"][0])
            binding["base"]["formId"] = "00000003"
            self.bundle.bindings["models"].append(binding)
            self.bundle.refresh_metadata()
            self.bundle.save()
        self.source = source_api.prepare(self.root / "snapshot.json", self.root / "bindings.json", self.root / "unused")
        self.manifest = self.root / "build-manifest.json"
        self.manifest.write_text('{"test":"synthetic producer"}', encoding="utf-8")
        self.plan = self.api.prepare_export(self.source, self.root / "renderer.exe", self.root / "package",
                                           self.root, "test-dataset", 2, self.manifest)
        model = self.source["models"][0]
        cdb = self.source["resources"]["cdb"]
        # Full dependency closure includes a non-NIF/CDB source.
        extra = self.bundle.assets / "extra.mesh"
        extra.write_bytes(b"synthetic dependency")
        def source_row(key, desc, logical, origin):
            return dict(source_id=key, physical_path=desc["path"], bytes=desc["bytes"],
                        sha256=desc["sha256"], logical_path=logical, origin=origin)
        self.scene = dict(schema="bgs-scene-cpu-package/v1", artifact_kind="native_export", game="starfield",
                          coordinate_contract="row-major-column-vector-root-once-source-v1", dataset_id="test-dataset",
                          revision=2, producer=copy.deepcopy(self.plan.producer),
                          provider=dict(scope="frozen-root", root=str(self.bundle.assets)),
                          sources=[source_row("c", cdb, "fixture.cdb", "explicit-cdb"),
                                   source_row("n", model["nif"], model["logical_nif"], "frozen-root"),
                                   source_row("g", self.bundle.pin(extra), "extra.mesh", "frozen-root")],
                          assets=[dict(asset_id="asset", cdb_source_id="c", nif_source_id="n", root_block=0, surface_ids=["s"])],
                          models=[dict(model_id=m["id"], asset_id="asset") for m in self.source["models"]],
                          instances=[dict(instance_id=i["id"], model_id=i["model_id"], placement_source=i["matrix"]) for i in self.source["instances"]],
                          surfaces=[dict(surface_id="s")], textures=[], files=[], draws=[], counts={}, budgets={})
        for index, inst in enumerate(self.source["instances"]):
            self.scene["draws"].append(dict(draw_id=f"d{index}", instance_id=inst["id"], model_id=inst["model_id"], surface_id="s"))
        self.scene_path = self.root / "scene.json"
        self.scene_path.write_text(json.dumps(self.scene), encoding="utf-8")
        self.scene_pin = self.bundle.pin(self.scene_path)
        # Exporter publishes under the requested output leaf.
        self.plan_path = self.root / "package"
        self.plan_path.mkdir()
        self.scene_path.rename(self.plan_path / "scene.json")
        self.scene_path = self.plan_path / "scene.json"
        self.scene_pin = self.bundle.pin(self.scene_path)
        self.identity = dict(dataset_id="test-dataset", revision=2, entry_sha256=self.scene_pin["sha256"])
        self.state = dict(camera=dict(eye=[1, 2, 3], look_at=[0, 0, 0], up=[0, 1, 0], span=4),
                          placements={i["id"]: i["matrix"] for i in self.source["instances"]})
        self.members = dict(viewport_instance_id=10, viewport_rid="RID(1)", world_rid="RID(2)",
                            scene_pin=self.scene_pin, dataset_id="test-dataset", revision=2,
                            surface_resources={"s": dict(mesh_rid="RID(3)", material_rid="RID(4)")}, texture_resources={},
                            camera_observed={"test": "fixed"}, nodes={})
        for row in self.scene["draws"]:
            self.members["nodes"][row["draw_id"]] = dict(node="/root/" + row["draw_id"], **{k: row[k] for k in ("instance_id", "model_id", "surface_id")},
                                                       applied_source_world=self.state["placements"][row["instance_id"]],
                                                       applied_godot_matrix={"test": "observed"})
        self.ready = dict(schema="bgs-scene-godot-ready/v1", session_id="owned-session", worker_pid=123,
                          scene=self.identity, scene_pin=self.scene_pin, dataset_id="test-dataset", package_revision=2,
                          state_revision=0, next_sequence=1, initial_state=self.state, members=self.members,
                          sources=self.scene["sources"], producer=self.scene["producer"], provider=self.scene["provider"],
                          consumer_pins={"worker": dict(bytes=1, sha256="a"*64)}, dependency_pins={"worker": dict(bytes=1, sha256="a"*64)},
                          control_limits=dict(max_request_bytes=65536, max_response_bytes=1048576))
        self.receipt = dict(ok=True, command="export-scene-package", error=None,
                            data=dict(scene=self.scene_pin, dataset_id="test-dataset", revision=2, counts={}, budgets={}))
        self.binding = self.api.bind_scene(self.source, self.scene_pin, self.receipt, self.ready, export_plan=self.plan)

    def prepare_source(self):
        self.bundle.save()
        return importlib.import_module("starfield_ref_source").prepare(
            self.root / "snapshot.json", self.root / "bindings.json", self.root / "unused")

    def response(self, sequence=1, revision=0, prepared=None, status="completed", state=None):
        return dict(schema="bgs-scene-godot-control-result/v1", session_id="owned-session", scene=self.identity,
                    sequence=sequence, next_sequence=sequence+1, request_id="get" if prepared is None else prepared.request["request_id"],
                    request_sha256="b"*64 if prepared is None else hashlib.sha256(prepared.raw).hexdigest(),
                    ok=True, status=status, error={}, state_revision=revision,
                    result=dict(adopted_state=copy.deepcopy(state or self.state), members=copy.deepcopy(self.members)))

    def head(self, source=None):
        return {k: v for k, v in next(p for p in (source or self.source)["input_pins"] if p.get("role") == "snapshot").items() if k != "role"}

    def test_export_and_apply_exact_bytes_without_camera_or_output(self):
        self.fixture()
        self.assertEqual(self.plan.argv[1], "export-scene-package")
        self.assertEqual(self.plan.argv.count("--place-matrix"), 2)
        for instance in self.source["instances"]:
            index = self.plan.argv.index(instance["id"])
            self.assertEqual(self.plan.argv[index+2:index+18], instance["matrix_text"])
        prepared = self.api.prepare_apply(self.source, self.head(), self.binding, self.response(sequence=7), "apply")
        request = json.loads(prepared.raw)
        self.assertEqual(request["sequence"], 8)
        self.assertEqual(request["payload"], dict(expected_state_revision=0, placements=self.state["placements"]))
        self.assertEqual(prepared.provenance["request_sha256"], hashlib.sha256(prepared.raw).hexdigest())
        self.assertNotIn("camera", request["payload"])
        self.assertFalse((self.root / "unused").exists())

    def test_wrong_head_tampered_source_and_startup_ready_rejected(self):
        self.fixture()
        head = self.head(); head["sha256"] = "0"*64
        with self.assertRaises(ValueError):
            self.api.prepare_apply(self.source, head, self.binding, self.response(), "bad")
        with self.assertRaises(ValueError):
            self.api.prepare_apply(self.source, self.head(), self.binding, self.ready, "bad")
        altered = copy.deepcopy(self.source); altered["instances"][0]["matrix"][3] = 88
        with self.assertRaises(ValueError):
            self.api.prepare_apply(altered, self.head(), self.binding, self.response(), "bad")

    def test_apply_capture_chain_uses_actual_revision_and_members(self):
        self.fixture()
        prepared = self.api.prepare_apply(self.source, self.head(), self.binding, self.response(), "apply")
        actual = self.response(2, 1, prepared, "applied")
        adopted = self.api.bind_apply(prepared, actual)
        capture = self.api.prepare_capture(adopted, actual, "capture")
        self.assertEqual(capture.request["sequence"], 3)
        self.assertEqual(capture.request["payload"], {"expected_state_revision": 1})
        result = self.response(3, 1, capture)
        result["result"]["capture"] = dict(capture_sequence=1, sequence=3, request_id="capture", state_revision=1,
             scene=self.identity, members_before=copy.deepcopy(self.members), members_after=copy.deepcopy(self.members),
             raw=dict(path="captures/00000001/colour.rgba8", bytes=16, sha256="c"*64),
             png=dict(path="captures/00000001/colour.png", bytes=80, sha256="d"*64),
             size=[2, 2], png_decoded_size=[2, 2], png_decoded_raw_sha256="c"*64)
        bound = self.api.bind_capture(capture, result)
        self.assertEqual(bound["frame"]["raw"]["sha256"], "c"*64)
        self.assertEqual(bound["binding"].next_sequence, 4)
        for mutate in (lambda r: r.update(request_sha256="f"*64),
                       lambda r: r.update(state_revision=0),
                       lambda r: r["result"]["capture"].update(state_revision=0),
                       lambda r: r["result"]["capture"]["members_after"].update(world_rid="changed")):
            bad = copy.deepcopy(result); mutate(bad)
            with self.assertRaises(ValueError): self.api.bind_capture(capture, bad)

    def test_bad_adoption_is_not_ack_success(self):
        self.fixture()
        prepared = self.api.prepare_apply(self.source, self.head(), self.binding, self.response(), "apply")
        good = self.response(2, 1, prepared, "applied")
        for mutate in (lambda r: r.update(status="completed"), lambda r: r.update(state_revision=3),
                       lambda r: r.update(request_sha256="e"*64),
                       lambda r: r["result"]["adopted_state"]["placements"].clear(),
                       lambda r: r["result"]["members"]["surface_resources"].clear()):
            bad = copy.deepcopy(good); mutate(bad)
            with self.assertRaises(ValueError): self.api.bind_apply(prepared, bad)
        adopted = self.api.bind_apply(prepared, good)
        with self.assertRaises(ValueError):
            self.api.prepare_apply(self.source, self.head(), adopted, self.response(), "stale")

    def test_source_closure_and_ready_members_are_not_nif_only(self):
        self.fixture()
        (self.bundle.assets / "extra.mesh").write_bytes(b"changed dependency")
        with self.assertRaises(ValueError):
            self.api.prepare_apply(self.source, self.head(), self.binding, self.response(), "bad")
        bad = copy.deepcopy(self.ready); bad["sources"] = bad["sources"][:2]
        with self.assertRaises(ValueError):
            self.api.bind_scene(self.source, self.scene_pin, self.receipt, bad, export_plan=self.plan)

    def test_two_models_can_share_one_asset(self):
        self.fixture(shared_asset=True)
        self.assertEqual(len(self.source["models"]), 2)
        self.assertEqual(len(self.scene["assets"]), 1)
        prepared = self.api.prepare_apply(self.source, self.head(), self.binding, self.response(), "both")
        self.assertEqual(set(prepared.request["payload"]["placements"]), set(self.state["placements"]))

    def test_real_source_preparer_changed_payload_and_restore(self):
        self.fixture()
        target, anchor = [i["id"] for i in self.source["instances"]]
        original = copy.deepcopy(self.source["instances"][0]["raw_fields"])
        baseline_head = self.head()
        field = self.bundle.snapshot["fields"][0]
        self.bundle.mutate_capture(field, lambda c: c["response"]["data"].update(valueDetails=details(9.25)))
        changed = self.prepare_source()
        with self.assertRaises(ValueError):
            self.api.prepare_apply(changed, baseline_head, self.binding, self.response(), "old-head")
        prepared = self.api.prepare_apply(changed, self.head(changed), self.binding, self.response(), "changed")
        placements = prepared.request["payload"]["placements"]
        self.assertEqual(placements[anchor], self.state["placements"][anchor])
        self.assertEqual(placements[target][3], 9.25)
        observed = self.response(2, 1, prepared, "applied", prepared.expected_state)
        observed["result"]["members"]["nodes"]["d0"]["applied_source_world"] = placements[target]
        adopted = self.api.bind_apply(prepared, observed)
        self.bundle.mutate_capture(field, lambda c: c["response"]["data"].update(
            valueDetails=original["DATA\\Position\\X"]["valueDetails"]))
        restored = self.prepare_source()
        restore_request = self.api.prepare_apply(restored, self.head(restored), adopted, observed, "restore")
        self.assertEqual(restore_request.request["payload"]["placements"], self.state["placements"])
        self.assertEqual(restored["instances"][0]["matrix_bits"], self.source["instances"][0]["matrix_bits"])

    def test_full_metadata_and_epoch_cannot_change(self):
        self.fixture()
        self.bundle.metadata["cellFlags"]["value"] = 3
        self.bundle.refresh_metadata()
        changed = self.prepare_source()
        with self.assertRaises(ValueError):
            self.api.prepare_apply(changed, self.head(changed), self.binding, self.response(), "flags")
        self.bundle.metadata["cellFlags"]["value"] = 1
        self.bundle.rows[2]["recordFlags"]["value"] = 32
        self.bundle.refresh_metadata()
        changed = self.prepare_source()
        with self.assertRaises(ValueError):
            self.api.prepare_apply(changed, self.head(changed), self.binding, self.response(), "unselected")
        self.bundle.rows[2]["recordFlags"]["value"] = 0
        self.bundle.refresh_metadata()
        for endpoint in ("before", "after"):
            self.bundle.mutate_capture(self.bundle.snapshot["session"][endpoint]["status"],
                lambda c: c["response"]["data"].update(readySince=654321))
        changed = self.prepare_source()
        with self.assertRaises(ValueError):
            self.api.prepare_apply(changed, self.head(changed), self.binding, self.response(), "epoch")

    def test_binding_rejects_entry_receipt_producer_provider_and_unknown_members(self):
        self.fixture()
        for mutation in (
            lambda ready: ready.update(scene=dict(self.identity, entry_sha256="f"*64)),
            lambda ready: ready["members"]["nodes"].pop("d0"),
            lambda ready: ready["initial_state"]["placements"].update(unknown=[1]*16),
            lambda ready: ready["producer"].update(executable_sha256="f"*64),
            lambda ready: ready["provider"].update(scope="runtime-winner")):
            ready = copy.deepcopy(self.ready); mutation(ready)
            with self.subTest(mutation=mutation), self.assertRaises(ValueError):
                self.api.bind_scene(self.source, self.scene_pin, self.receipt, ready, export_plan=self.plan)
        receipt = copy.deepcopy(self.receipt); receipt["data"]["revision"] = 3
        with self.assertRaises(ValueError):
            self.api.bind_scene(self.source, self.scene_pin, receipt, self.ready, export_plan=self.plan)

    def test_current_same_revision_changed_node_is_not_accepted(self):
        self.fixture()
        bad = self.response()
        bad["result"]["members"]["nodes"]["d0"]["applied_source_world"][3] = 100
        with self.assertRaises(ValueError):
            self.api.prepare_apply(self.source, self.head(), self.binding, bad, "bad-current")

    def test_cpu_structural_limits_are_not_only_uint32_limits(self):
        for option, value in (("--max-scene-models", "65"), ("--max-scene-instances", "65"),
                              ("--max-scene-draws", "4097"), ("--max-object-surfaces", "4097")):
            with self.subTest(option=option), self.assertRaises(ValueError):
                self.api.export_arguments((option, value))

    def test_godot_source_byte_counts_accept_integer_floats_without_mutation(self):
        self.fixture()
        ready = copy.deepcopy(self.ready)
        for row in ready["sources"]:
            row["bytes"] = float(row["bytes"])
        original = json.dumps(ready, sort_keys=True)
        bound = self.api.bind_scene(self.source, self.scene_pin, self.receipt, ready, export_plan=self.plan)
        self.assertEqual(json.dumps(ready, sort_keys=True), original)
        self.assertTrue(all(type(row["bytes"]) is float for row in ready["sources"]))
        self.assertTrue(all(type(row["bytes"]) is int for row in bound.sources))
        self.assertEqual(bound.provenance["scene_binding"]["ready_sha256"], hashlib.sha256(self.api._json(ready)).hexdigest())
        self.assertFalse(self.api._same({"bytes": 1}, {"bytes": 1.0}))

    def test_source_byte_count_projection_rejects_invalid_numbers(self):
        # Use a tiny row directly so True would otherwise equal an expected 1,
        # and test the legal exact-integer endpoints without huge files.
        row = dict(source_id="source", origin="frozen-root", logical_path="asset.mesh",
                   physical_path="asset.mesh", bytes=1, sha256="a"*64)
        for value in (0, 0.0, 1, 1.0, 9007199254740991, float(9007199254740991)):
            projected = self.api._source_rows_for_comparison([dict(row, bytes=value)])
            self.assertIs(type(projected[0]["bytes"]), int)
            self.assertEqual(projected[0]["bytes"], value)
        for value in (True, False, 1.5, -1, -1.0, 9007199254740992, float(9007199254740992),
                      float("inf"), float("-inf"), float("nan"), "1"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.api._source_rows_for_comparison([dict(row, bytes=value)])
        for invalid in ([dict(row, unexpected=1)], [dict(row), dict(row)], [dict(row, sha256=True)]):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                self.api._source_rows_for_comparison(invalid)

    def test_ready_source_comparison_keeps_other_fields_strict(self):
        self.fixture()
        for field, value in (("source_id", "other"), ("origin", "runtime-winner"),
                             ("sha256", self.scene["sources"][0]["sha256"].upper()),
                             ("physical_path", self.scene["sources"][0]["physical_path"] + ".other"),
                             ("logical_path", "different.cdb"), ("bytes", 1.5),
                             ("bytes", True), ("bytes", 9007199254740992)):
            ready = copy.deepcopy(self.ready)
            for row in ready["sources"]: row["bytes"] = float(row["bytes"])
            ready["sources"][0][field] = value
            with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                self.api.bind_scene(self.source, self.scene_pin, self.receipt, ready, export_plan=self.plan)

    @unittest.skipUnless(os.environ.get("BGS_SCENE_GODOT_READY_REFERENCE"), "archived actual ready reference not supplied")
    def test_archived_actual_ready_source_number_representation(self):
        # Historical shape evidence ONLY, never a current source/session binding.
        import starfield_ref_packet as packet
        ready_path = Path(os.environ["BGS_SCENE_GODOT_READY_REFERENCE"])
        ready = json.loads(packet.read_bytes(ready_path, 16*1024*1024, "archived ready"))
        scene_path = Path(ready["scene_pin"]["path"])
        raw = packet.read_bytes(scene_path, 16*1024*1024, "archived scene")
        packet.verify_pin(ready["scene_pin"], scene_path, raw, "archived scene")
        scene = json.loads(raw)
        original = copy.deepcopy(ready)
        self.assertTrue(any(type(row["bytes"]) is float for row in ready["sources"]))
        self.assertTrue(all(type(row["bytes"]) is int for row in scene["sources"]))
        self.assertFalse(self.api._same(ready["sources"], scene["sources"]))
        self.assertTrue(self.api._same(self.api._source_rows_for_comparison(ready["sources"]),
                                       self.api._source_rows_for_comparison(scene["sources"])))
        self.assertEqual(ready, original)


if __name__ == "__main__":
    unittest.main()
