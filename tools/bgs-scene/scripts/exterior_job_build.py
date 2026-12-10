"""Build every input an exterior-view job needs for one TES5 exterior grid block.

The product has the pieces -- `cell.references` for the roster, `terrain.land_layers` for the
ground, `terrain-pages` for the layered ground pages, `export-scene-package` for the objects,
`bgs-scene-terrain inspect-land` for the LOD4 ring -- but nothing wires them together into a
`bgs-scene-exterior-view/v1` job. This module is that wiring for TES5.

Two ways to get the daemon data:

* `--xedit-pid PID` -- talk to a running automation daemon over its pipe;
* `--land-json FILE --roster-json FILE` -- take documents already fetched through the xEdit MCP
  (`terrain.land_layers` result and the `cell.references` rows), which is how the release smoke
  drives it: the MCP owns the session, this builder owns the files.

Output under `--out`:

  land.json          the `terrain.land_layers` document for the block
  roster.json        the REFR/ACHR rows the package was built from
  root/              frozen asset root (NIFs, their textures, the LOD4 BTRs)
  root-mirror/       hardlink mirror with underscore aliases for paths that carry spaces
  refr-list.txt      the exporter's `--refr-list` rows (radians)
  pages/ pages.json  resolved ground DDS pages and their pin table
  lod/               LOD4 tile envelopes
  package/           the exported scene package
  job.json           ready for `bgs_scene_worker.py exterior-view`
  build.json         what was built, what was skipped and why
"""
import argparse
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import bgs_scene_worker as W          # noqa: E402  (the worker owns every wire format)
import scene_asset_freeze as FREEZE   # noqa: E402
import xedit_pipe                     # noqa: E402

TES5_MESH_ARCHIVES = ("Skyrim - Meshes0.bsa", "Skyrim - Meshes1.bsa",
                      "Skyrim - Misc.bsa", "Skyrim - Patch.bsa")
TES5_TEXTURE_ARCHIVES = tuple("Skyrim - Textures%d.bsa" % n for n in range(9))
MISSING_ASSET = re.compile(r"Required resource is missing:\s*([^\s\"']+)")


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
    return [(x, y)
            for y in range(min(grid_min[1], grid_max[1]), max(grid_min[1], grid_max[1]) + 1)
            for x in range(min(grid_min[0], grid_max[0]), max(grid_min[0], grid_max[0]) + 1)]


def roster_row(entry):
    """One `cell.references` row in the package dialect: logical NIF, radians, raw scale."""
    base = entry.get("base") or {}
    position = entry.get("position") or {}
    rotation = entry.get("rotation") or {}
    scale = entry.get("scale")
    xscale = 1.0 if scale in (None, "", "-") else float(scale)
    return {
        "refr": str(entry.get("formId") or "").upper().zfill(8),
        "base": str(base.get("formId") or "").upper().zfill(8),
        "model": base.get("modelLogical") or base.get("model") or "",
        "translation": [float(position.get(axis, 0.0) or 0.0) for axis in ("x", "y", "z")],
        # `cell.references` reports degrees; the package dialect takes radians: one conversion.
        "angles": [math.radians(float(rotation.get(axis, 0.0) or 0.0)) for axis in ("x", "y", "z")],
        "scale": xscale if xscale > 0 else 1.0,
    }


def roster_from_pipe(pipe, file_name, worldspace, grid_min, grid_max, max_refs=100000):
    rows = []
    for grid in block_grids(grid_min, grid_max):
        offset = 0
        while True:
            reply = pipe.call("cell.references", {
                "file": file_name, "formId": worldspace, "grid": [grid[0], grid[1]],
                "offset": offset, "limit": 2000, "maxRefs": max_refs})
            if reply.get("ok") is not True:
                raise SystemExit("cell.references failed: %s" % json.dumps(reply.get("error"))[:300])
            result = reply.get("result") or {}
            references = result.get("references") or []
            rows.extend(roster_row(entry) for entry in references
                        if not (entry.get("deleted") or entry.get("initiallyDisabled")))
            offset += len(references)
            if not references or not result.get("hasMore"):
                break
    return rows


def lod4_tiles(grid_min, grid_max):
    """A level-4 tile covers 4x4 cells: every multiple of 4 that touches the block."""
    x0 = (min(grid_min[0], grid_max[0]) // 4) * 4
    x1 = (max(grid_min[0], grid_max[0]) // 4) * 4
    y0 = (min(grid_min[1], grid_max[1]) // 4) * 4
    y1 = (max(grid_min[1], grid_max[1]) // 4) * 4
    return [(x, y) for x in range(x0, x1 + 1, 4) for y in range(y0, y1 + 1, 4)]


def terrain_pages(args, out, pages_dir, page_table):
    argv = [sys.executable, "-X", "utf8", "-B", str(HERE / "bgs_scene_worker.py"),
            "terrain-pages", "--land", str(out / "land.json"), "--out", str(page_table),
            "--assets-out", str(pages_dir), "--file", args.file,
            "--bgs-archive", str(args.bgs_archive)]
    if args.xedit_pid:
        argv.extend(["--xedit-pid", str(args.xedit_pid)])
    for archive in TES5_TEXTURE_ARCHIVES:
        argv.extend(["--asset-archive", str(args.data_dir / archive)])
    done = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if done.returncode != 0:
        raise SystemExit("terrain-pages failed:\n%s\n%s" % (done.stdout[-2000:], done.stderr[-2000:]))


def export_package(args, out, work, root, mirror, refr_list, manifest):
    """Export the block, widening the frozen root until the skipped list stops naming new files."""
    package_dir = work / "package"
    missing_seen = set()
    skipped = []
    for attempt in range(16):
        shutil.rmtree(package_dir, ignore_errors=True)
        argv = [str(args.exporter), "export-scene-package", "--game", "skyrim-se-classic",
                "--root", str(mirror), "--out", str(package_dir), "--work-root", str(work),
                "--dataset-id", "riverwood-exterior", "--revision", "1",
                "--source-manifest", str(manifest), "--json",
                "--refr-list", str(refr_list),
                "--max-scene-models", "512", "--max-scene-instances", "4096",
                "--max-scene-draws", "8192"]
        done = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", errors="replace")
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
        skipped = list((payload.get("data") or {}).get("skipped") or [])
        missing = set()
        for entry in skipped:
            match = MISSING_ASSET.search(str(entry))
            if match:
                missing.add(match.group(1))
        missing = {path for path in missing if not (mirror / path).is_file()}
        if not missing or missing <= missing_seen:
            break
        missing_seen |= missing
        try:
            FREEZE_INDEX.ensure(root, sorted(missing))
        except Exception as error:
            # A NIF that names an absolute texture path from a replacer mod can never be lifted
            # out of the stock archives; that model stays skipped and the reason is recorded.
            print("freeze skipped: %s" % str(error)[:160], flush=True)
            continue
        W.cell_asset_mirror(root, mirror)
        print("freeze round %d: +%d textures" % (attempt + 1, len(missing)), flush=True)
    else:
        raise SystemExit("export did not converge")
    final = out / "package"
    if final.exists():
        shutil.rmtree(final)
    shutil.copytree(package_dir, final)
    return final / "scene.json", skipped


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xedit-pid", type=int, default=0)
    parser.add_argument("--land-json", type=Path, default=None)
    parser.add_argument("--roster-json", type=Path, default=None)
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

    # 1. Ground document and roster.
    if args.land_json and args.roster_json:
        land = json.loads(args.land_json.read_text(encoding="utf-8"))
        rows = json.loads(args.roster_json.read_text(encoding="utf-8"))
    elif args.xedit_pid:
        # The launch client reports ready before the automation pipe serves requests, so wait for
        # the pipe instead of failing on the first connect.
        pipe = xedit_pipe.XeditPipe(args.xedit_pid)
        import time as _time
        deadline = _time.monotonic() + 240.0
        while True:
            try:
                pipe.call("system.ping", {}, timeout_ms=240000)
                break
            except Exception as error:
                if _time.monotonic() > deadline:
                    raise SystemExit("daemon %s never answered: %s" % (args.xedit_pid, error))
                _time.sleep(2.0)
        with pipe:
            reply = pipe.call("terrain.land_layers", {
                "file": args.file, "formId": args.worldspace,
                "gridMin": list(args.grid_min), "gridMax": list(args.grid_max),
                "includeHeight": True})
            if reply.get("ok") is not True:
                raise SystemExit("terrain.land_layers failed: %s" % json.dumps(reply.get("error"))[:300])
            land = reply["result"]
            rows = roster_from_pipe(pipe, args.file, args.worldspace, args.grid_min, args.grid_max)
    else:
        raise SystemExit("give --xedit-pid, or --land-json together with --roster-json")
    (out / "land.json").write_text(json.dumps(land), encoding="utf-8")
    (out / "roster.json").write_text(json.dumps(rows), encoding="utf-8")
    summary["land"] = {"cells": land.get("cellCount"), "missing": land.get("missingCount"),
                       "layers": sum(cell.get("layerCount") or 0 for cell in land.get("cells") or [])}
    models, instances, markers = W.build_cell_scene(rows)
    summary["roster"] = {"rows": len(rows), "models": len(models),
                         "instances": len(instances), "markers": markers}
    print("land: %s" % summary["land"], flush=True)
    print("roster: rows=%d models=%d instances=%d markers=%d"
          % (len(rows), len(models), len(instances), markers), flush=True)

    # 2. Layered ground pages.
    pages_dir = out / "pages"
    pages_dir.mkdir(exist_ok=True)
    page_table = out / "pages.json"
    if page_table.exists():
        page_table.unlink()
    terrain_pages(args, out, pages_dir, page_table)
    pages = json.loads(page_table.read_text(encoding="utf-8"))
    resolved = sum(1 for row in (pages.get("pages") or {}).values() if row.get("status") == "resolved")
    summary["pages"] = {"resolved": resolved, "total": len(pages.get("pages") or {})}
    print("pages: resolved=%d of %d" % (resolved, len(pages.get("pages") or {})), flush=True)

    # 3. Frozen asset root and the object package.
    root = out / "root"
    root.mkdir(exist_ok=True)
    archives = [args.data_dir / name for name in TES5_MESH_ARCHIVES + TES5_TEXTURE_ARCHIVES]
    missing_archives = [str(path) for path in archives if not path.is_file()]
    if missing_archives:
        raise SystemExit("missing archives: %s" % ", ".join(missing_archives))
    global FREEZE_INDEX
    FREEZE_INDEX = FREEZE.ArchiveIndex(args.bgs_archive, archives)
    FREEZE_INDEX.prefill()
    FREEZE_INDEX.ensure(root, sorted(models))
    mirror = out / "root-mirror"
    aliases = W.cell_asset_mirror(root, mirror)
    refr_list = out / "refr-list.txt"
    W.write_cell_refr_list(refr_list, instances, aliases, "radians")
    manifest = out / "source-manifest.json"
    manifest_value = {"schema": W.SCHEMA_VIEW_MANIFEST, "game": "skyrim-se-classic",
                      "view": {"session_id": "riverwood-exterior",
                               "camera": {"frame": "exterior"}, "root": str(root),
                               "asset_source": ""},
                      "xedit": {"pid": int(args.xedit_pid or 0), "files": [args.file],
                                "identity": {"formId": args.worldspace}},
                      "records": [],
                      "cell": {"file": args.file, "formId": args.worldspace,
                               "worldspace": args.worldspace,
                               "gridMin": list(args.grid_min), "gridMax": list(args.grid_max),
                               "rows": len(rows), "rosterSource": "cell.references"}}
    manifest.write_text(json.dumps(manifest_value, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    scene_json, skipped = export_package(args, out, work, root, mirror, refr_list, manifest)
    exported = json.loads(scene_json.read_text(encoding="utf-8"))
    counts = exported.get("counts") or {}
    summary["package"] = {"models": counts.get("models"), "instances": counts.get("instances"),
                          "bytes": scene_json.stat().st_size, "skipped": len(skipped)}
    print("package: models=%s instances=%s skipped=%d"
          % (counts.get("models"), counts.get("instances"), len(skipped)), flush=True)
    if skipped:
        print("first skip: %s" % skipped[0][:200], flush=True)

    # 4. LOD4 far ring: tile envelopes plus the pages they sample.
    lod_dir = out / "lod"
    if lod_dir.exists():
        shutil.rmtree(lod_dir)
    lod_dir.mkdir(parents=True)
    tiles, ring_textures = [], {}
    for gx, gy in lod4_tiles(args.grid_min, args.grid_max):
        logical = "meshes/terrain/tamriel/tamriel.%d.%d.%d.btr" % (args.lod_level, gx, gy)
        try:
            FREEZE_INDEX.ensure(root, [logical])
        except Exception as error:
            print("lod tile %s unavailable: %s" % (logical, str(error)[:120]), flush=True)
            continue
        done = subprocess.run([str(args.terrain), "inspect-land", "--game", "skyrim-se-classic",
                               "--root", str(root), "--input", logical],
                              capture_output=True, text=True, encoding="utf-8", errors="replace")
        if done.returncode != 0:
            print("inspect-land %s failed: %s" % (logical, (done.stdout or done.stderr)[-300:]), flush=True)
            continue
        target = lod_dir / ("tile.%d.%d.json" % (gx, gy))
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
    if ring_pages_dir.exists():
        shutil.rmtree(ring_pages_dir)
    ring_pages_dir.mkdir(parents=True)
    ring_pins = []
    for name, source in sorted(ring_textures.items()):
        target = ring_pages_dir / Path(name).name
        shutil.copy2(source, target)
        ring_pins.append(pin(target))
    summary["lod_ring"] = {"tiles": len(tiles), "textures": len(ring_pins)}
    print("lod ring: tiles=%d textures=%d" % (len(tiles), len(ring_pins)), flush=True)

    # 5. The job config.
    centre_x = ((args.grid_min[0] + args.grid_max[0] + 1) / 2.0) * 4096.0
    centre_y = ((args.grid_min[1] + args.grid_max[1] + 1) / 2.0) * 4096.0
    eye = args.eye or [centre_x - 2400.0, 1100.0, -(centre_y + 2400.0)]
    look_at = args.look_at or [centre_x, 0.0, -centre_y]
    job = {
        "schema": "bgs-scene-exterior-view/v1",
        "land": pin(out / "land.json"),
        "package": pin(scene_json),
        "terrain_pages": pin(page_table),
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
                           "tiles": tiles, "textures": ring_pins}
    (out / "job.json").write_text(json.dumps(job, indent=1), encoding="utf-8")
    summary["job"] = str(out / "job.json")
    (out / "build.json").write_text(json.dumps(summary, indent=1), encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
