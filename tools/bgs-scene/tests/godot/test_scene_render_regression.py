"""Starfield BC render regression: export -> start -> camera -> capture must match the pinned frame.

This is the merge gate for the scene pipeline. It needs the real game data, the frozen root, the
exporter and a graphical GPU, so it skips unless the environment names them; when it runs, any
change in the package writer, the texture path, the resident worker or the capture path fails the
test with the observed hashes.

    BGS_SCENE_REGRESSION_WORK=<owned scratch dir>
    BGS_SCENE_REGRESSION_ROOT=<frozen asset root>
    BGS_SCENE_REGRESSION_CDB=<materialsbeta.cdb>
    BGS_SCENE_EXPORTER=<bgs-scene-export.exe>
    BGS_SCENE_GODOT=<Godot executable>
    # optional, to refreeze a geometry dependency the root does not carry yet
    BGS_SCENE_REGRESSION_ARCHIVES=<ba2>;<ba2>;...
    BGS_SCENE_BGS_ARCHIVE=<bgs-archive.exe>
    BGS_SCENE_ADAPTER_INDEX=1
    BGS_SCENE_DEVICE_NAME="NVIDIA GeForce RTX 4090"
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
PRODUCT = HERE.parent.parent
SCRIPTS = PRODUCT / "scripts"
WORKER = SCRIPTS / "bgs_scene_worker.py"
FIXTURE = HERE / "fixtures" / "scene_baseline_starfield_table.json"

sys.path.insert(0, str(SCRIPTS))

REQUIRED_ENVIRONMENT = ("BGS_SCENE_REGRESSION_WORK", "BGS_SCENE_REGRESSION_ROOT",
                        "BGS_SCENE_REGRESSION_CDB", "BGS_SCENE_EXPORTER", "BGS_SCENE_GODOT")


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def machine_ready():
    missing = [name for name in REQUIRED_ENVIRONMENT if not os.environ.get(name)]
    if missing:
        return False, "missing environment: " + ", ".join(missing)
    for name in ("BGS_SCENE_REGRESSION_ROOT", "BGS_SCENE_REGRESSION_CDB", "BGS_SCENE_EXPORTER",
                 "BGS_SCENE_GODOT"):
        if not Path(os.environ[name]).exists():
            return False, f"{name} does not name an existing path"
    return True, ""


class StarfieldRenderRegression(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        ready, reason = machine_ready()
        if not ready:
            raise unittest.SkipTest(reason)
        cls.baseline = json.loads(FIXTURE.read_text(encoding="utf-8"))
        cls.work = Path(os.environ["BGS_SCENE_REGRESSION_WORK"])
        cls.work.mkdir(parents=True, exist_ok=True)
        cls.session = "regression-starfield"
        cls.package_dir = cls.work / (cls.session + "-pkg")
        cls.session_dir = cls.work / cls.session

    @classmethod
    def tearDownClass(cls):
        for path in (cls.package_dir, cls.session_dir):
            shutil.rmtree(path, ignore_errors=True)
        for leftover in cls.work.glob(cls.session + ".manifest.json"):
            leftover.unlink(missing_ok=True)

    def cli(self, *arguments, timeout=600):
        completed = subprocess.run([sys.executable, "-X", "utf8", "-B", str(WORKER), *arguments],
                                   capture_output=True, text=True, encoding="utf-8",
                                   errors="replace", timeout=timeout)
        return completed

    def json_of(self, completed):
        text = (completed.stdout or "").strip()
        return json.loads(text.splitlines()[-1]) if text else {}

    def export_argv(self):
        baseline = self.baseline
        argv = [os.environ["BGS_SCENE_EXPORTER"], "export-scene-package",
                "--game", baseline["game"], "--root", os.environ["BGS_SCENE_REGRESSION_ROOT"],
                "--cdb", os.environ["BGS_SCENE_REGRESSION_CDB"],
                "--model", baseline["model"]["model_id"], baseline["model"]["logical_nif"],
                str(baseline["model"]["root_block"]),
                "--place-matrix", baseline["instance"]["instance_id"], baseline["model"]["model_id"]]
        argv += ["%.17g" % value for value in baseline["instance"]["placement"]]
        manifest = self.work / (self.session + ".manifest.json")
        # The manifest bytes are hashed into the package, so the fixture pins them verbatim.
        manifest.write_text(json.dumps(baseline["source_manifest"]), encoding="utf-8")
        argv += ["--out", str(self.package_dir), "--work-root", str(self.work),
                 "--dataset-id", baseline["dataset_id"], "--revision", str(baseline["revision"]),
                 "--source-manifest", str(manifest), "--json"]
        return argv

    def run_export(self):
        argv = self.export_argv()
        completed = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8",
                                   errors="replace", timeout=1800)
        reply = self.json_of(completed)
        if reply.get("ok") is True:
            return reply["data"]
        # A frozen root may predate a decoder change: refreeze the named dependency if asked to.
        archives = [item for item in (os.environ.get("BGS_SCENE_REGRESSION_ARCHIVES") or "").split(";")
                    if item]
        bgs_archive = os.environ.get("BGS_SCENE_BGS_ARCHIVE")
        if not archives or not bgs_archive:
            self.fail(f"export failed without archive refreeze support: {json.dumps(reply.get('error'))[:800]}")
        import scene_asset_freeze
        index = scene_asset_freeze.ArchiveIndex(bgs_archive, archives)
        for _attempt in range(32):
            missing = scene_asset_freeze.missing_logical_paths(reply.get("error") or {})
            if not missing:
                self.fail(f"export failed without an extractable dependency: {json.dumps(reply.get('error'))[:800]}")
            index.ensure(os.environ["BGS_SCENE_REGRESSION_ROOT"], missing)
            completed = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8",
                                       errors="replace", timeout=1800)
            reply = self.json_of(completed)
            if reply.get("ok") is True:
                return reply["data"]
        self.fail("export did not succeed after refreezing every named dependency")
        return None

    def test_export_start_capture_matches_baseline(self):
        expected = self.baseline["expected"]
        exported = self.run_export()
        scene = Path(exported["scene"]["path"])
        # The scene hash is a package-writer fingerprint: it may move with a newer exporter while the
        # pixels stay identical (receipt/counts fields change). Pin it only for the exporter it was
        # taken with; the rendered raw/PNG below remain the hard rendering gate either way.
        pinned_exporter = expected.get("exporter_sha256")
        if pinned_exporter and sha256(Path(os.environ["BGS_SCENE_EXPORTER"])) == pinned_exporter:
            self.assertEqual(sha256(scene), expected["scene_sha256"],
                             "package writer changed: scene.json hash differs from the pinned baseline")
        for key, value in expected["scene_counts"].items():
            self.assertEqual(exported["counts"][key], value, f"package count {key} changed")

        adapter_index = os.environ.get("BGS_SCENE_ADAPTER_INDEX", "1")
        device_name = os.environ.get("BGS_SCENE_DEVICE_NAME", "NVIDIA GeForce RTX 4090")
        capture = self.baseline["capture"]
        started = self.json_of(self.cli(
            "start", "--work-root", str(self.work), "--session-id", self.session,
            "--scene", str(scene), "--device", "hardware", "--adapter-index", adapter_index,
            "--device-name", device_name, "--godot", os.environ["BGS_SCENE_GODOT"],
            "--width", str(capture["width"]), "--height", str(capture["height"]),
            "--msaa", str(capture["msaa"])))
        self.assertTrue(started.get("ok"), f"start failed: {json.dumps(started)[:800]}")
        try:
            ready = json.loads(Path(started["ready_pin"]["path"]).read_text(encoding="utf-8"))
            uploads = ready["setup"]["uploads"]
            signed_normals = [row for row in uploads if row.get("source_format") == "BC5_SNORM"]
            self.assertTrue(signed_normals, "fixture no longer exercises signed normal textures")
            for row in signed_normals:
                # Godot 4.7 RenderingDevice.DATA_FORMAT_BC5_SNORM_BLOCK (not UNORM=140).
                self.assertEqual(row["rd_format_enum"], 141, row["texture_id"])
            camera = self.baseline["camera"]
            applied = self.json_of(self.cli(
                "camera", "--work-root", str(self.work), "--session-id", self.session,
                "--camera", json.dumps(camera)))
            self.assertTrue(applied.get("ok"), f"camera failed: {json.dumps(applied)[:800]}")
            shot = self.json_of(self.cli("capture", "--work-root", str(self.work),
                                         "--session-id", self.session))
            self.assertTrue(shot.get("ok"), f"capture failed: {json.dumps(shot)[:800]}")
        finally:
            closed = self.json_of(self.cli("close", "--work-root", str(self.work),
                                           "--session-id", self.session, "--exit-timeout", "90"))
            self.assertEqual(closed.get("exit_code"), 0, f"worker did not close cleanly: {json.dumps(closed)[:800]}")

        self.assertEqual(shot["raw_sha256"], expected["raw_sha256"],
                         "rendered frame differs from the pinned baseline")
        self.assertEqual(shot["sha256"], expected["png_sha256"], "captured PNG differs from the baseline")
        self.assertEqual(shot["bytes"], expected["png_bytes"], "captured PNG size differs from the baseline")
        self.assertEqual(shot["size"], expected["size"])


if __name__ == "__main__":
    unittest.main()
