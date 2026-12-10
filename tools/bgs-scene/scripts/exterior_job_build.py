"""Build every input an exterior-view job needs for one TES5 exterior grid block.

The product still has no single command that turns "render this grid block" into a job
config: the pieces exist (`cell.references` for the roster, `terrain.land_layers` for the
ground, `terrain-pages` for the layered ground pages, `export-scene-package` for the
objects, `bgs-scene-terrain inspect-land` for the LOD4 ring) but nothing wires them
together. This module is that wiring for TES5, used by the release smoke and by anyone
who wants an exterior frame without re-deriving the chain by hand.

It writes, under `--out`:
  land.json          the `terrain.land_layers` document for the block
  refr-list/         the roster rows (radians) plus the place-matrix input
  root/              the frozen asset root (NIFs, textures, LOD4 BTRs)
  pages/             resolved ground DDS pages + pages.json (`bgs-scene-terrain-pages/v1`)
  lod/               LOD4 tile envelopes
  package/           the exported scene package (`scene.json`)
  job.json           the `bgs-scene-exterior-view/v1` config, ready for `exterior-view`
"""
import argparse
import hashlib
import json
import math
import os
import shutil
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import bgs_scene_worker as W          # noqa: E402  (the worker owns every wire format)
import scene_asset_freeze as FREEZE   # noqa: E402
import xedit_pipe                     # noqa: E402

TES5_MESH_ARCHIVES = ("Skyrim - Meshes0.bsa", "Skyrim - Meshes1.bsa")
TES5_TEXTURE_ARCHIVES = tuple("Skyrim - Textures%d.bsa" % n for n in range(9))
MESHES_WITH_ACTORS = {"Skyrim - Misc.bsa", "Skyrim - Patch.bsa"}


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def pin(path):
    path = Path(path)
    return {"path": str(path), "bytes": path.stat().st_size, "sha256": sha256_of(path)}


def block_grids(grid_min, grid_max):
    """Every exterior grid coordinate of the block, in row order."""
    return [(x, y)
            for y in range(min(grid_min[1], grid_max[1]), max(grid_min[1], grid_max[1]) + 1)
            for x in range(min(grid_min[0], grid_max[0]), max(grid_min[0], grid_max[0]) + 1)]


def roster_rows(pipe, file_name, worldspace, grid_min, grid_max, max_refs=100000):
    """Every REFR/ACHR of the block, in the package dialect (radians, logical NIFs)."""
    rows = []
    for grid in block_grids(grid_min, grid_max):
        rows.extend(_grid_rows(pipe, file_name, worldspace, grid, max_refs))
    return rows


def _grid_rows(pipe, file_name, worldspace, grid, max_refs):
    rows = []
    offset = 0
    while True:
        reply = pipe.call("cell.references", {
            "file": file_name, "formId": worldspace,
            "grid": [grid[0], grid[1]],
            "offset": offset, "limit": 2000, "maxRefs": max_refs})
        if reply.get("ok") is not True:
            raise SystemExit("cell.references failed: %s" % json.dumps(reply.get("error"))[:300])
        result = reply.get("result") or {}
        references = result.get("references") or []
        for entry in references:
            if entry.get("deleted") or entry.get("initiallyDisabled"):
                continue
            base = entry.get("base") or {}
            model = base.get("modelLogical") or base.get("model") or ""
            position = entry.get("position") or {}
            rotation = entry.get("rotation") or {}
            rows.append({
                "refr": str(entry.get("formId") or "").upper().zfill(8),
                "base": str(base.get("formId") or "").upper().zfill(8),
                "model": model,
                "translation": [float(position.get(axis, 0.0) or 0.0) for axis in ("x", "y", "z")],
                "angles": [math.radians(float(rotation.get(axis, 0.0) or 0.0)) for axis in ("x", "y", "z")],
                "scale": float(entry.get("scale") if entry.get("scale") not in (None, "", "-") else 1.0),
            })
        offset += len(references)
        if not references or not result.get("hasMore"):
            break
    return rows


def write_place_matrix(path, models, instances):
    """`--place-matrix-file`: one `model <id> <nif> <block>` row, then `place <id> <model> 16 floats`."""
    lines = []
    for model, block in models.items():
        lines.append("model %s %s %d" % (W._model_id(model), model, block))
    for instance in instances:
        numbers = " ".join("%.17g" % value for value in instance["placement"])
        lines.append("place %s %s %s" % (instance["id"], W._model_id(instance["model"]), numbers))
    Path(path).write_text("\n".join(lines) + "\n", encoding="utf-8")


def freeze_archives(data_dir, bgs_archive, extra=()):
    names = list(TES5_MESH_ARCHIVES) + list(TES5_TEXTURE_ARCHIVES) + list(extra)
    archives = [Path(data_dir) / name for name in names]
    missing = [str(path) for path in archives if not path.is_file()]
    if missing:
        raise SystemExit("missing archives: %s" % ", ".join(missing))
    return FREEZE.ArchiveIndex(Path(bgs_archive), archives)


def lod4_tiles(grid_min, grid_max):
    """Level-4 LOD tiles tile 4x4 cells: every multiple of 4 that touches the block."""
    x0 = (min(grid_min[0], grid_max[0]) // 4) * 4
    x1 = (max(grid_min[0], grid_max[0]) // 4) * 4
    y0 = (min(grid_min[1], grid_max[1]) // 4) * 4
    y1 = (max(grid_min[1], grid_max[1]) // 4) * 4
    return [(x, y) for x in range(x0, x1 + 1, 4) for y in range(y0, y1 + 1, 4)]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xedit-pid", type=int, required=True)
    parser.add_argument("--data-dir", type=Path, required=True)
    parser.add_argument("--bgs-archive", type=Path, required=True)
    parser.add_argument("--exporter", type=Path, required=True)
    parser.add_argument("--terrain", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--file", default="Skyrim.esm")
    parser.add_argument("--worldspace", default="0000003C")
    parser.add_argument("--grid-min", type=int, nargs=2, default=[3, -13])
    parser.add_argument("--grid-max", type=int, nargs=2, default=[5, -11])
    parser.add_argument("--lod-level", type=int, default=4)
    parser.add_argument("--fov", type=float, default=68.0)
    parser.add_argument("--eye", type=float, nargs=3, default=None)
    parser.add_argument("--look-at", type=float, nargs=3, default=None)
    args = parser.parse_args(argv)

    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    work = out / "work"
    work.mkdir(exist_ok=True)
    summary = {}

    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        # 1. Ground document for the whole block, with the 33x33 VHGT rows.
        reply = pipe.call("terrain.land_layers", {
            "file": args.file, "formId": args.worldspace,
            "gridMin": list(args.grid_min), "gridMax": list(args.grid_max),
            "includeHeight": True})
        if reply.get("ok") is not True:
            raise SystemExit("terrain.land_layers failed: %s" % json.dumps(reply.get("error"))[:300])
        land = reply["result"]
        (out / "land.json").write_text(json.dumps(land), encoding="utf-8")
        summary["land"] = {"cells": land.get("cellCount"), "missing": land.get("missingCount"),
                           "layers": sum(cell.get("layerCount") or 0 for cell in land.get("cells") or [])}
        print("land: %s" % summary["land"], flush=True)

        # 2. Roster of the block.
        rows = roster_rows(pipe, args.file, args.worldspace, args.grid_min, args.grid_max)
        models, instances, markers = W.build_cell_scene(rows)
        print("roster: rows=%d models=%d instances=%d markers=%d"
              % (len(rows), len(models), len(instances), markers), flush=True)
        summary["roster"] = {"rows": len(rows), "models": len(models),
                             "instances": len(instances), "markers": markers}
        (out / "roster.json").write_text(json.dumps(rows), encoding="utf-8")

        # 3. Ground pages: LTEX -> TXST -> TX00 -> DDS, pinned per layer.
        pages_dir = out / "pages"
        pages_dir.mkdir(exist_ok=True)
        page_table = out / "pages.json"
        if page_table.exists():
            page_table.unlink()
        page_argv = [sys.executable, "-X", "utf8", "-B", str(HERE / "bgs_scene_worker.py"),
                     "terrain-pages", "--xedit-pid", str(args.xedit_pid),
                     "--land", str(out / "land.json"), "--out", str(page_table),
                     "--assets-out", str(pages_dir), "--file", args.file,
                     "--bgs-archive", str(args.bgs_archive)]
        for archive in TES5_TEXTURE_ARCHIVES:
            page_argv.extend(["--asset-archive", str(args.data_dir / archive)])
        done = subprocess.run(page_argv, capture_output=True, text=True, encoding="utf-8",
                              errors="replace")
        if done.returncode != 0:
            raise SystemExit("terrain-pages failed:\n%s\n%s" % (done.stdout[-2000:], done.stderr[-2000:]))
        pages = json.loads(page_table.read_text(encoding="utf-8"))
        resolved = sum(1 for row in (pages.get("pages") or {}).values() if row.get("status") == "resolved")
        print("pages: resolved=%d of %d" % (resolved, len(pages.get("pages") or {})), flush=True)
        summary["pages"] = {"resolved": resolved, "total": len(pages.get("pages") or {})}

    # 4. Frozen asset root: the block's NIFs, their textures, and the LOD4 tiles.
    root = out / "root"
    root.mkdir(exist_ok=True)
    freezer = freeze_archives(args.data_dir, args.bgs_archive, MESHES_WITH_ACTORS)
    freezer.prefill()
    freezer.ensure(root, sorted(models))
    manifest = out / "source-manifest.json"
    cell_view = {"file": args.file, "formId": args.worldspace,
                 "worldspace": args.worldspace,
                 "gridMin": list(args.grid_min), "gridMax": list(args.grid_max),
                 "rows": len(rows), "rosterSource": "cell.references"}
    manifest_value = {"schema": W.SCHEMA_VIEW_MANIFEST, "game": "skyrim-se-classic",
                      "view": {"session_id": "riverwood-exterior",
                               "camera": {"frame": "exterior"},
                               "root": str(root), "asset_source": ""},
                      "xedit": {"pid": int(args.xedit_pid), "files": [args.file],
                                "identity": {"formId": args.worldspace}},
                      "records": [], "cell": cell_view}
    manifest.write_text(json.dumps(manifest_value, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    # 5. Object package: `--refr-list` (radians) over a hardlink mirror, with the frozen root
    # extended until the exporter stops naming new textures. The exporter reports each skipped
    # model as `<nif>:<code>:<message>`, so the missing logical path is read straight out of it.
    mirror = out / "root-mirror"
    aliases = W.cell_asset_mirror(root, mirror)
    refr_list = out / "refr-list.txt"
    W.write_cell_refr_list(refr_list, instances, aliases, "radians")
    # The exporter only writes strictly inside its owned work root.
    # The exporter writes only inside its owned work root and refuses an existing --out.
    # The exporter writes only inside its owned work root and refuses an existing --out. It
    # reports every model it could not lift as `<nif>:<code>:<message>`; a missing texture is
    # read out of that message, frozen, and the export is retried until the skipped set stops
    # naming anything new. A model that is rejected for its own geometry is a recorded
    # degradation, not a reason to loop.
    package_dir = work / "package"
    missing_seen = set()
    skipped_final = []
    for attempt in range(14):
        shutil.rmtree(package_dir, ignore_errors=True)
        export_argv = [str(args.exporter), "export-scene-package", "--game", "skyrim-se-classic",
                       "--root", str(mirror), "--out", str(package_dir), "--work-root", str(work),
                       "--dataset-id", "riverwood-exterior", "--revision", "1",
                       "--source-manifest", str(manifest), "--json",
                       "--refr-list", str(refr_list),
                       "--max-scene-models", "512", "--max-scene-instances", "4096",
                       "--max-scene-draws", "8192"]
        done = subprocess.run(export_argv, capture_output=True, text=True, encoding="utf-8", errors="replace")
        payload = {}
        for line in (done.stdout or "").splitlines():
            line = line.strip()
            if line.startswith("{"):
                try:
                    payload = json.loads(line)
                except ValueError:
                    payload = {}
        scene_json = package_dir / "scene.json"
        if payload.get("ok") is not True or not scene_json.is_file():
            raise SystemExit("export failed (%d):\n%s\n%s"
                             % (done.returncode, done.stdout[-2500:], done.stderr[-1500:]))
        data = payload.get("data") or {}
        skipped_final = list(data.get("skipped") or [])
        missing = set()
        for entry in skipped_final:
            match = re.search(r"Required resource is missing:\s*([^\s\"']+)", str(entry))
            if match:
                missing.add(match.group(1))
        missing = {path for path in missing if not (mirror / path).is_file()}
        if not missing or missing <= missing_seen:
            break
        missing_seen |= missing
        try:
            freezer.ensure(root, sorted(missing))
        except Exception as error:
            # A NIF that names an absolute texture path from a replacer mod cannot be lifted
            # out of the stock archives; the exporter skips that model and keeps the reason.
            print("freeze skipped (not in stock archives): %s" % str(error)[:180], flush=True)
            continue
        aliases = W.cell_asset_mirror(root, mirror)
        print("freeze round %d: +%d textures" % (attempt + 1, len(missing)), flush=True)
    exported_skipped = skipped_final
    if exported_skipped:
        print("export skipped %d model(s), first: %s"
              % (len(exported_skipped), exported_skipped[0][:160]), flush=True)
    summary["skipped_models"] = len(exported_skipped)
    final_package = out / "package"
    if final_package.exists():
        shutil.rmtree(final_package)
    shutil.copytree(package_dir, final_package)
    scene_json_out = final_package / "scene.json"
    exported = json.loads(scene_json_out.read_text(encoding="utf-8"))
    counts = exported.get("counts") or {}
    print("package: models=%s instances=%s skipped≈%d"
          % (counts.get("models"), counts.get("instances"), len(exported_skipped)), flush=True)
    summary["counts"] = counts
    tiles = []
    # 6. LOD4 far ring: tile envelopes from the frozen BTRs plus the pages they sample.
    lod_dir = out / "lod"
    if lod_dir.exists():
        shutil.rmtree(lod_dir)
    lod_dir.mkdir(parents=True)
    ring_textures = {}
    for gx, gy in lod4_tiles(args.grid_min, args.grid_max):
        logical = "meshes/terrain/tamriel/tamriel.%d.%d.%d.btr" % (args.lod_level, gx, gy)
        try:
            freezer.ensure(root, [logical])
        except Exception as error:                      # a hole in the ring is not fatal
            print("lod tile %s unavailable: %s" % (logical, str(error)[:120]), flush=True)
            continue
        target = lod_dir / ("tile.%d.%d.json" % (gx, gy))
        done = subprocess.run([str(args.terrain), "inspect-land", "--game", "skyrim-se-classic",
                               "--root", str(root), "--input", logical],
                              capture_output=True, text=True, encoding="utf-8", errors="replace")
        if done.returncode != 0:
            print("inspect-land %s failed: %s" % (logical, (done.stdout or done.stderr)[-300:]), flush=True)
            continue
        target.write_text(done.stdout, encoding="utf-8")
        tiles.append(pin(target))
        try:
            document = json.loads(done.stdout)
        except ValueError:
            document = {}
        for texture in document.get("textures") or []:
            name = texture.get("path") if isinstance(texture, dict) else texture
            if not name:
                continue
            frozen = root / str(name).replace("\\", "/")
            if frozen.is_file():
                ring_textures[str(name)] = frozen
    ring_pages_dir = out / "lod-pages"
    ring_pages_dir.mkdir(exist_ok=True)
    ring_textures_pins = []
    for name, source in sorted(ring_textures.items()):
        shutil.copy2(source, ring_pages_dir / Path(name).name)
        ring_textures_pins.append(pin(ring_pages_dir / Path(name).name))
    print("lod ring: tiles=%d textures=%d" % (len(tiles), len(ring_textures_pins)), flush=True)
    summary["lod_ring"] = {"tiles": len(tiles), "textures": len(ring_textures_pins)}

    # 7. The job config.
    centre_x = ((args.grid_min[0] + args.grid_max[0] + 1) / 2.0) * 4096.0
    centre_y = ((args.grid_min[1] + args.grid_max[1] + 1) / 2.0) * 4096.0
    eye = args.eye or [centre_x - 2200.0, 900.0, -(centre_y + 2200.0)]
    look_at = args.look_at or [centre_x, 0.0, -centre_y]
    job = {
        "schema": "bgs-scene-exterior-view/v1",
        "land": pin(out / "land.json"),
        "package": pin(scene_json_out),
        "terrain_pages": pin(out / "pages.json"),
        "resolution": {"width": 1280, "height": 720},
        "device": {"kind": "hardware"},
        "device_name": os.environ.get("BGS_SCENE_DEVICE_NAME", "NVIDIA GeForce RTX 4090"),
        "frames_per_pose": 6,
        "ground_objects": True,
        "terrain_page_size": 128,
        "poses": [{"id": "riverwood", "camera": {
            "eye": [round(value, 3) for value in eye],
            "look_at": [round(value, 3) for value in look_at],
            "up": [0.0, 1.0, 0.0], "fov": args.fov}}],
    }
    if tiles:
        job["lod_ring"] = {"footprint": [4 * 4096.0, 4 * 4096.0],
                           "tiles": tiles, "textures": ring_textures_pins}
    (out / "job.json").write_text(json.dumps(job, indent=1), encoding="utf-8")
    summary["job"] = str(out / "job.json")
    summary["package"] = {"models": exported.get("counts", {}).get("models"),
                          "instances": exported.get("counts", {}).get("instances"),
                          "bytes": scene_json_out.stat().st_size}
    (out / "build.json").write_text(json.dumps(summary, indent=1), encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
    
