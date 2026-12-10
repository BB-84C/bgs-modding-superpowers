"""Parent-run tests for the real CPU exporter. No native process starts on import.

Requires an existing owned work root; all writable fixtures are in a new child
TemporaryDirectory. Optional real inputs are read-only. No renderer/Godot calls.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def invoke(exe: Path, args: list[str], timeout: int) -> tuple[int, dict]:
    result = subprocess.run(
        [str(exe), *args], capture_output=True, encoding="utf-8", errors="strict",
        timeout=timeout, creationflags=subprocess.CREATE_NO_WINDOW,
        env={**os.environ, "PYTHONUTF8": "1"},
    )
    packet = json.loads(result.stdout)
    assert type(packet["ok"]) is bool, packet
    assert result.returncode == (0 if packet["ok"] else 2), (result.returncode, packet)
    return result.returncode, packet


def verify_package(pin: dict, exe: Path, source_manifest: Path) -> dict:
    scene_file = Path(pin["path"])
    assert scene_file.stat().st_size == pin["bytes"] and digest(scene_file) == pin["sha256"]
    scene = json.loads(scene_file.read_text(encoding="utf-8"))
    assert scene["schema"] == "bgs-scene-cpu-package/v1" and scene["artifact_kind"] == "native_export"
    assert scene["producer"] == {"executable_sha256": digest(exe), "source_manifest_sha256": digest(source_manifest)}
    files = {row["file_id"]: row for row in scene["files"]}
    assert len(files) == len(scene["files"])
    root = scene_file.parent
    assert {str(p.relative_to(root)).replace("\\", "/") for p in root.rglob("*") if p.is_file()} == {"scene.json", *(f["path"] for f in files.values())}
    for f in files.values():
        p = root / f["path"]
        assert p.resolve().is_relative_to(root.resolve())
        assert p.stat().st_size == f["bytes"] and digest(p) == f["sha256"]
    assets = {a["asset_id"]: a for a in scene["assets"]}
    models = {m["model_id"]: m for m in scene["models"]}
    surfaces = {s["surface_id"]: s for s in scene["surfaces"]}
    instances = {i["instance_id"]: i for i in scene["instances"]}
    expected = {(i["instance_id"], sid) for i in instances.values() for sid in assets[models[i["model_id"]]["asset_id"]]["surface_ids"]}
    actual = [(d["instance_id"], d["surface_id"]) for d in scene["draws"]]
    assert len(actual) == len(set(actual)) and set(actual) == expected

    def f32(x: float) -> float:
        return struct.unpack("<f", struct.pack("<f", x))[0]

    for draw in scene["draws"]:
        instance = instances[draw["instance_id"]]
        assert draw["model_id"] == instance["model_id"]
        assert surfaces[draw["surface_id"]]["asset_id"] == models[draw["model_id"]]["asset_id"]
        a, b = instance["placement_source"], surfaces[draw["surface_id"]]["source_world"]
        result = []
        for r in range(4):
            for c in range(4):
                value = 0.0
                for k in range(4):
                    value = f32(value + f32(a[4*r+k] * b[4*k+c]))
                result.append(value)
        assert result == draw["effective_world_source"], "root-once float32 composition mismatch"
    geometry_bytes = vertices = indices = 0
    for surface in surfaces.values():
        vc, ic = surface["vertex_count"], surface["index_count"]
        vertices += vc
        indices += ic
        for name, stride in [("vertices",20),("frames",28),("indices",4),("rgba8",4),("uv2",8)]:
            stream = surface["geometry"][name]
            assert stream["stride_bytes"] == stride
            if stream["file_id"] is None:
                assert name in ("rgba8", "uv2") and stream["count"] == 0
                continue
            assert stream["count"] == (ic if name == "indices" else vc)
            file = files[stream["file_id"]]
            assert file["bytes"] == stream["count"] * stride
            geometry_bytes += file["bytes"]
            payload = (root / file["path"]).read_bytes()
            if name == "indices":
                assert all(i[0] < vc and i[0] <= 2147483647 for i in struct.iter_unpack("<I",payload))
            elif name != "rgba8":
                assert all(math.isfinite(f[0]) for f in struct.iter_unpack("<f",payload))
        if surface["material"]["kind"] == "single-layer-v1":
            assert surface["material"]["vertex_color_affects_material"] is False
    texture_bytes = 0
    for texture in scene["textures"]:
        file = files[texture["file_id"]]
        data = (root/file["path"]).read_bytes()
        offset = 0
        assert texture["mip_count"] == len(texture["mips"])
        for level, mip in enumerate(texture["mips"]):
            size = mip["width"] * mip["height"] * texture["channels"] * 4
            assert mip["level"] == level and mip["offset_bytes"] == offset and mip["bytes"] == size
            assert hashlib.sha256(data[offset:offset+size]).hexdigest() == mip["sha256"]
            offset += size
        assert offset == len(data)
        texture_bytes += offset
    counts = scene["counts"]
    for name in ("assets", "models", "surfaces", "instances", "draws", "textures", "sources", "files"):
        assert counts[name] == len(scene[name])
    assert counts["vertices"] == vertices and counts["indices"] == indices
    assert counts["geometry_bytes"] == geometry_bytes and counts["texture_bytes"] == texture_bytes
    assert counts["payload_bytes"] == geometry_bytes + texture_bytes
    budgets = {r["name"]:r for r in scene["budgets"]}
    assert budgets["manifest_bytes"]["observed"] == scene_file.stat().st_size
    assert budgets["output_bytes"]["observed"] == counts["payload_bytes"] + scene_file.stat().st_size
    assert all(b["observed"] <= b["limit"] for b in budgets.values())
    for source in scene["sources"]:
        p = Path(source["physical_path"])
        assert p.stat().st_size == source["bytes"] and digest(p) == source["sha256"], "source mutated"
    return scene


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True, type=Path)
    ap.add_argument("--work-root", required=True, type=Path)
    ap.add_argument("--timeout-seconds", type=int, default=120)
    ap.add_argument("--real-root", type=Path)
    ap.add_argument("--real-cdb", type=Path)
    ap.add_argument("--real-model", nargs=3, action="append", metavar=("ID","NIF","ROOT"))
    a = ap.parse_args()
    if os.name != "nt":
        raise SystemExit("Windows-only native tests; rejected before filesystem writes")
    work, exe = a.work_root.resolve(strict=True), a.exe.resolve(strict=True)
    assert work.is_dir() and work != Path(work.anchor) and a.timeout_seconds > 0
    assert bool(a.real_root) == bool(a.real_cdb) == bool(a.real_model)
    roots_before = tuple(sorted(p.name for p in Path(work.anchor).iterdir()))
    with tempfile.TemporaryDirectory(prefix="scene-package-cli-", dir=work) as temporary:
        owned = Path(temporary)
        source_manifest = owned/"test-source-manifest.json"
        source_manifest.write_text('{"synthetic_test_identity":true}', encoding="utf-8")
        matrix = ["1","0","0","0","0","1","0","0","0","0","1","0","0","0","0","1"]
        base = ["export-scene-package","--game","starfield","--root",str(owned/"absent-root"),"--cdb",str(owned/"absent.cdb"),
                "--out",str(owned/"out"),"--work-root",str(owned),"--dataset-id","test","--revision","1", "--source-manifest",str(source_manifest),
                "--model","m","meshes/test.nif","0","--place-matrix","i","m",*matrix]
        # Invalid arguments must reject before any acquisition/output side effects.
        for suffix in (["--unknown","1"],["--max-textures","true"],["--max-textures","1.5"],["--max-textures","0"],
                       ["--max-textures","9007199254740992"],["--max-scene-models","65"],["--revision","2"],
                       ["--place","i","m","0","0","0","0","0","0","1"]):
            _, result = invoke(exe, base+suffix, a.timeout_seconds)
            assert result["ok"] is False and result["error"]["code"] == "invalid_arguments", result
            assert not (owned/"out").exists()
        for invalid in ("NaN","Infinity","true","1e100"):
            changed = base.copy();changed[-16] = invalid
            _, result = invoke(exe, changed, a.timeout_seconds)
            assert result["error"]["code"] == "invalid_arguments", result
        for index, invalid in ((-16,"-1"),(-1,"0")):
            changed = base.copy();changed[index] = invalid
            _, result = invoke(exe, changed, a.timeout_seconds)
            assert not result["ok"] and result["error"]["code"] == "invalid_arguments"
        _, absent = invoke(exe, base, a.timeout_seconds)
        assert not absent["ok"] and not (owned/"out").exists()
        real_summary = None
        if a.real_model:
            root, cdb = a.real_root.resolve(strict=True), a.real_cdb.resolve(strict=True)
            prior_cdb = digest(cdb)
            argv = base[:base.index("--model")]
            argv[argv.index("--root")+1] = str(root)
            argv[argv.index("--cdb")+1] = str(cdb)
            for model_id, nif, footer in a.real_model:
                argv += ["--model",model_id,nif,footer,"--place-matrix",model_id+"-instance",model_id,*matrix]
            code, result = invoke(exe, argv, a.timeout_seconds)
            assert code == 0, result
            scene = verify_package(result["data"]["scene"],exe,source_manifest)
            assert digest(cdb) == prior_cdb
            _, repeat = invoke(exe, argv, a.timeout_seconds)
            assert repeat["error"]["code"] == "output_exists"
            bad = argv.copy();bad[bad.index("--out")+1] = str(owned/"bad-second")
            bad += ["--model","missing","meshes/not-present.nif","0","--place-matrix","missing-instance","missing",*matrix]
            _, result = invoke(exe,bad,a.timeout_seconds)
            assert not result["ok"] and not (owned/"bad-second").exists()
            assert digest(cdb) == prior_cdb
            real_summary = scene["counts"]
        assert not any(p.name.startswith(".bgs-scene-stage-") for p in owned.iterdir())
    assert roots_before == tuple(sorted(p.name for p in Path(work.anchor).iterdir())), "drive root changed"
    print(json.dumps({"cli_negative_controls":"passed","real_package":real_summary,"synthetic_source_manifest":True}))


if __name__ == "__main__":
    main()
