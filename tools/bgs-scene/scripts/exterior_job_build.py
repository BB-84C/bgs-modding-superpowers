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
        lifted = 0
        for path in sorted(missing):
            try:
                FREEZE_INDEX.ensure(root, [path])
                lifted += 1
            except Exception as error:
                # A NIF that names an absolute texture path from a replacer mod can never be
                # lifted out of the stock archives; that model stays skipped with the reason.
                print("freeze skipped %s: %s" % (path, str(error)[:120]), flush=True)
        W.cell_asset_mirror(root, mirror)
        print("freeze round %d: +%d/%d textures" % (attempt + 1, lifted, len(missing)), flush=True)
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
    parser.add_argument("--lod-levels", type=int, nargs="+", default=[4, 32])
    parser.add_argument("--lod-worldspace", default="tamriel")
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

    # 4. LOD rings: `lod-tiles` turns the frozen BTRs into tile envelopes plus their pages, one
    # level at a time. The innermost level's footprint must equal the near block's bbox; each
    # outer level uses the previous level's world_rect, which is what `lod-tiles` reports.
    near_footprint = [args.grid_min[0] * 4096.0, (args.grid_max[0] + 1) * 4096.0,
                      args.grid_min[1] * 4096.0, (args.grid_max[1] + 1) * 4096.0]
    levels = []
    footprint = near_footprint
    for level in args.lod_levels:
        span = level
        lx0 = (min(args.grid_min[0], args.grid_max[0]) // span) * span
        ly0 = (min(args.grid_min[1], args.grid_max[1]) // span) * span
        lx1 = (max(args.grid_min[0], args.grid_max[0]) // span) * span
        ly1 = (max(args.grid_min[1], args.grid_max[1]) // span) * span
        wanted = ["meshes/terrain/%s/%s.%d.%d.%d.btr" % (args.lod_worldspace, args.lod_worldspace,
                                                         level, gx, gy)
                  for gy in range(ly0, ly1 + 1, span) for gx in range(lx0, lx1 + 1, span)]
        for logical in wanted:
            try:
                FREEZE_INDEX.ensure(root, [logical])
            except Exception as error:
                print("lod btr unavailable %s: %s" % (logical, str(error)[:120]), flush=True)
        tiles_dir = out / ("lod-%d" % level)
        if tiles_dir.exists():
            shutil.rmtree(tiles_dir)
        tile_span = level                                        # a level-N tile covers N x N cells
        x0 = (min(args.grid_min[0], args.grid_max[0]) // tile_span) * tile_span
        y0 = (min(args.grid_min[1], args.grid_max[1]) // tile_span) * tile_span
        x1 = (max(args.grid_min[0], args.grid_max[0]) // tile_span) * tile_span
        y1 = (max(args.grid_min[1], args.grid_max[1]) // tile_span) * tile_span
        argv = [sys.executable, "-X", "utf8", "-B", str(HERE / "bgs_scene_worker.py"), "lod-tiles",
                "--game", "skyrim-se-classic", "--worldspace", args.lod_worldspace,
                "--level", str(level), "--x0", str(x0), "--y0", str(y0),
                "--x1", str(x1), "--y1", str(y1),
                "--root", str(root), "--out", str(tiles_dir), "--terrain", str(args.terrain),
                "--json"]
        done = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", errors="replace")
        payload = {}
        for line in (done.stdout or "").splitlines():
            line = line.strip()
            if line.startswith("{"):
                try:
                    payload = json.loads(line)
                except ValueError:
                    payload = {}
        if payload.get("ok") is not True:
            raise SystemExit("lod-tiles %d failed: %s" % (level, (done.stdout or done.stderr)[-600:]))
        manifest = json.loads(Path(payload["manifest"]).read_text(encoding="utf-8"))
        entry = {"level": level, "footprint": footprint,
                 "tiles": manifest.get("tiles") or [],
                 "textures": manifest.get("textures") or []}
        levels.append(entry)
        print("lod level %d: tiles=%d textures=%d skipped=%d world_rect=%s"
              % (level, len(entry["tiles"]), len(entry["textures"]),
                 len(manifest.get("skipped") or []), payload.get("world_rect")), flush=True)
        footprint = payload.get("world_rect") or footprint
        summary.setdefault("lod_ring", {})[str(level)] = {
            "tiles": len(entry["tiles"]), "textures": len(entry["textures"]),
            "world_rect": payload.get("world_rect")}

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
    if levels:
        job["lod_ring"] = {"footprint": near_footprint, "levels": levels}
    (out / "job.json").write_text(json.dumps(job, indent=1), encoding="utf-8")
    summary["job"] = str(out / "job.json")
    (out / "build.json").write_text(json.dumps(summary, indent=1), encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
