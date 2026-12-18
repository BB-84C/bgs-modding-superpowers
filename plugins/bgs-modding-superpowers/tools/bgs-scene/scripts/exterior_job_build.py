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
  ring/levelN/       the `lod-tiles` converter's output for one LOD level
  job.json           ready for `bgs_scene_worker.py exterior-view`
  build.json         what was built, what was skipped and why

Two games share the wiring. TES5 (`skyrim-se-classic`) and FO4 (`fallout4`) both keep their
meshes and textures in per-game archives, both name a terrain LOD tile
`<dir>/<worldspace>.<level>.<x>.<y>.btr`, and both sit on the same 4096-unit cell grid, so the
only per-game knowledge is the archive list and the worldspace's file stem.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import bgs_scene_worker as W          # noqa: E402  (the worker owns every wire format)
import scene_asset_freeze as FREEZE   # noqa: E402
import xedit_pipe                     # noqa: E402
import starfield_exterior_terrain as SF  # noqa: E402
import starfield_cache as SFC  # noqa: E402

GAMES = {
    "starfield": {"master": "Starfield.esm", "worldspace": None},
    "skyrim-se-classic": {
        "meshes": ["Skyrim - Meshes0.bsa", "Skyrim - Meshes1.bsa",
                   "Skyrim - Misc.bsa", "Skyrim - Patch.bsa"],
        "textures": tuple("Skyrim - Textures%d.bsa" % n for n in range(9)),
        "animations": ["Skyrim - Animations.bsa"],
        "worldspace": "tamriel",
    },
    "fallout4": {
        "meshes": ["Fallout4 - Meshes.ba2", "Fallout4 - MeshesExtra.ba2",
                   "Fallout4 - Misc.ba2", "Fallout4 - Materials.ba2"],
        "animations": ["Fallout4 - Animations.ba2"],
        "textures": tuple("Fallout4 - Textures%d.ba2" % n for n in range(1, 10)),
        "worldspace": "commonwealth",
    },
}
# NG keeps the same classic LAND/BTR formats. The official Steam layout does
# not have the optional Patch BSA carried by the Classic fixture.
GAMES["skyrim-ng"] = dict(GAMES["skyrim-se-classic"], meshes=[
    name for name in GAMES["skyrim-se-classic"]["meshes"] if name != "Skyrim - Patch.bsa"
])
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
        "base_signature": base.get("signature"),
        "model": base.get("modelLogical") or base.get("model") or "",
        "translation": [float(position.get(axis, 0.0) or 0.0) for axis in ("x", "y", "z")],
        # `cell.references` reports degrees; the package dialect takes radians: one conversion.
        "angles": [math.radians(float(rotation.get(axis, 0.0) or 0.0)) for axis in ("x", "y", "z")],
        "scale": xscale if xscale > 0 else 1.0,
    }


def roster_from_pipe(pipe, file_name, worldspace, grid_min, grid_max, max_refs=100000, *, actor_refs=None,
                     actor_cell_units=4096):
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
            if result.get("collectionTruncated"):
                raise ValueError("cell.references truncated the roster at grid %s" % (grid,))
            references = result.get("references") or []
            for entry in references:
                if entry.get('deleted') or entry.get('initiallyDisabled'):
                    continue
                if actor_refs is not None and entry.get('signature') == 'ACHR':
                    # A persistent parent is not its actor's position. Starfield
                    # uses 100 m cells, not the 4096 BU LAND grid.
                    position = entry.get('position') or {}
                    if position.get('present') and all(math.floor(position[k]/actor_cell_units) == grid[i]
                                                       for i,k in enumerate('xy')):
                        actor_refs.append(entry)
                else:
                    rows.append(roster_row(entry))
            offset += len(references)
            if not references or not result.get("hasMore"):
                break
    return rows


def _large_ref_children(pipe, location, path, *, optional=False):
    result = []
    while True:
        reply = pipe.call('elements.children', {**location, 'path': path, 'limit': 512, 'offset': len(result)})
        if not reply.get('ok'):
            error = reply.get('error') or {}
            if optional and error.get('code') in ('element_not_found', 'path_not_found'):
                return []
            raise ValueError('Cannot read Starfield large-reference index: %s' % error)
        data = reply['result']
        rows = data.get('children', [])
        result.extend(rows)
        if not data.get('truncated'):
            return result
        if not rows:
            raise ValueError('Empty continuation in Starfield large-reference index')


def _legacy_large_refs(pipe, file_name, worldspace, grid, existing):
    """Compatibility path for pre-0.42 daemons without world.large_references."""
    base = {'file': file_name, 'formId': worldspace}
    winning = SF.call(pipe, 'records.winning_override', base)['locator']
    winner = {'file': winning['file'], 'formId': winning['formId']}
    locations = [base] if winner == base else [winner, base]
    x0,y0,x1,y1 = grid
    already = {row['refr'] for row in existing}
    targets = {}
    index_cells = 0
    for location in locations:
        for row in _large_ref_children(pipe, location, 'Large References', optional=True):
            match = re.fullmatch(r'X: (-?\d+), Y: (-?\d+)', row['object'].get('summary', ''))
            if not match:
                raise ValueError('Malformed Starfield RNAM coverage cell')
            x, y = map(int, match.groups())
            if not (x0 <= x <= x1 and y0 <= y <= y1):
                continue
            index_cells += 1
            path = row['locator']['path'] + '\\References'
            for item in _large_ref_children(pipe, location, path):
                ref = re.fullmatch(r'\[REFR:([0-9A-Fa-f]{8})\]', item['object'].get('summary', ''))
                if ref is None:
                    continue
                identifier = ref[1].upper()
                if identifier in already or identifier in targets:
                    continue
                fields = {child['object']['name']: child['object'].get('value') for child in
                          _large_ref_children(pipe, location, item['locator']['path'])}
                targets[identifier] = int(fields['X']), int(fields['Y'])
    return targets, index_cells


def starfield_coverage(pipe, file_name, worldspace, grid, *, inline=False):
    """Fetch one RNAM rectangle and bucket by *covered*, not anchor, cell."""
    x0,y0,x1,y1 = grid
    result = {}
    offset = 0
    while True:
        query = dict(file=file_name, formId=worldspace, grid=list(grid), offset=offset, limit=512)
        if inline:
            query['includeReferences'] = True
        reply = pipe.call('world.large_references', query)
        if not reply.get('ok'):
            error = reply.get('error') or {}
            if offset == 0 and error.get('code') == 'unknown_command' and not inline:
                return None
            raise ValueError('Cannot read Starfield large-reference index: %s' % error)
        data = reply['result']
        if data.get('returned') != len(data['rows']) or (data['hasMore'] and not data['returned']):
            raise ValueError('Invalid Starfield large-reference pagination')
        for row in data['rows']:
            ref, winner = row.get('ref') or {}, row.get('winner') or {}
            if not ref.get('file') or not ref.get('formId') or not winner.get('file'):
                continue
            x,y = row['coverage']
            if not (x0 <= x <= x1 and y0 <= y <= y1):
                raise ValueError('Starfield large reference outside requested coverage')
            bucket = result.setdefault((x,y), {})
            if winner.get('deleted') or winner.get('initiallyDisabled'):
                continue
            form = ref['formId'].upper()
            placement = None
            if inline and row.get('reference'):
                entry = row['reference']
                if str(entry.get('formId', '')).upper() != form:
                    raise ValueError('Starfield large reference has a different placement ID')
                if not (entry.get('deleted') or entry.get('initiallyDisabled')):
                    placement = roster_row(entry)
            bucket[form] = (tuple(row['source']), placement)
        if not data['hasMore']:
            return result
        offset += data['returned']


def starfield_large_refs(pipe, file_name, worldspace, grid, existing, *, source_roster=None, inline=False,
                         coverage=None):
    """Prefer xEdit's merged RNAM carriers and filter the live winning placements."""
    already = {row['refr'] for row in existing}
    targets, resolved = {}, {}
    provider = 'world.large_references'
    if coverage is None:
        coverage = starfield_coverage(pipe, file_name, worldspace, grid, inline=inline)
    if coverage is None:
        provider = 'legacy-elements'
        targets, index_cells = _legacy_large_refs(pipe, file_name, worldspace, grid, existing)
    else:
        index_cells = len(coverage)
        for bucket in coverage.values():
            for form, (coord, placement) in bucket.items():
                if form not in already:
                    targets[form] = coord
                    if placement is not None:
                        resolved[form] = placement
    cells = {}
    for identifier, coord in targets.items():
        cells.setdefault(coord, set()).add(identifier)
    added = {}
    for coord, identifiers in sorted(cells.items()):
        if inline and provider == 'world.large_references':
            rows = (resolved[form] for form in sorted(identifiers) if form in resolved)
        else:
            rows = source_roster(coord) if source_roster else roster_from_pipe(pipe, file_name, worldspace, coord, coord)
        for row in rows:
            if row['refr'] in identifiers and row.get('model'):
                added[row['refr']] = row
    return list(added.values()), {'provider': provider, 'indexCells': index_cells, 'sourceCells': len(cells),
        'candidates': len(targets), 'added': len(added), 'addedRefs': sorted(added),
        'unresolvedRefs': sorted(targets.keys() - added.keys())}


def ring_rect(grid_min, grid_max, level, margin):
    """The tile-aligned cell rectangle of one LOD level, `margin` tiles around the block."""
    x0 = (min(grid_min[0], grid_max[0]) // level - margin) * level
    x1 = (max(grid_min[0], grid_max[0]) // level + margin) * level
    y0 = (min(grid_min[1], grid_max[1]) // level - margin) * level
    y1 = (max(grid_min[1], grid_max[1]) // level + margin) * level
    return x0, x1, y0, y1



def overview_map_bounds(pipe, file, worldspace):
    as_record = W._xedit_call(pipe, 'records.winning_override', dict(file=file, formId=worldspace), 'overview WRLD')
    result = W._xedit_call(pipe, 'elements.children', {**as_record['locator'], 'path':'MNAM', 'limit':12}, 'overview map bounds')
    for entry in result['children']:
        field = entry['object']
        if field.get('name') == 'Cell Coordinates':
            xy = list(map(int, re.findall(r'-?\d+', field.get('summary', ''))))
            if len(xy) == 4 and xy[0] <= xy[2] and xy[3] <= xy[1] and max(xy[2]-xy[0],xy[1]-xy[3]) < 256:
                return xy[0], xy[3], xy[2], xy[1]
    raise ValueError('winning WRLD MNAM does not give bounded Cell Coordinates')


def plan_overview(grid_min, grid_max, map_rect):
    plans = {}
    for level in (4,8,16,32):
        lo, hi = (map_rect[:2], map_rect[2:]) if level == 32 else (grid_min, grid_max)
        x0,x1,y0,y1 = ring_rect(lo,hi,level,0 if level == 32 else 1)
        plans[level] = [(x,y) for x in range(x0,x1+1,level) for y in range(y0,y1+1,level)]
    return plans


def overview_coverage(rect, levels, land):
    from collections import Counter
    x0,y0,x1,y1 = rect
    hits, missing = Counter(), []
    tiles = [(row['level'],set(map(tuple,row['coords']))) for row in levels]
    for y in range(y0,y1+1):
        for x in range(x0,x1+1):
            if (x,y) in land:
                hits['LAND'] += 1
                continue
            for level, coords in tiles:
                if (x//level*level,y//level*level) in coords:
                    hits[f'LOD{level}'] += 1
                    break
            else:
                missing.append([x,y])
    return dict(covered_cells=sum(hits.values()),total_cells=(x1-x0+1)*(y1-y0+1),missing_cells=missing,owners=dict(hits))



def overview_render_bounds(cover_levels, near):
    """Actual admitted tile envelopes can extend past the authored MNAM map edges."""
    rectangles = [(x,y,x,y) for x,y in near]
    for row in cover_levels:
        level = row['level']
        rectangles.extend((x,y,x+level-1,y+level-1) for x,y in row['coords'])
    if not rectangles:
        raise ValueError('no admitted near or distant terrain to frame')
    return [min(r[0] for r in rectangles),min(r[1] for r in rectangles),
            max(r[2] for r in rectangles),max(r[3] for r in rectangles)]

def overview_cameras(map_rect, grid_min, grid_max):
    x = (grid_min[0]+grid_max[0]+1)*2048.0
    z = -(grid_min[1]+grid_max[1]+1)*2048.0
    x0,y0,x1,y1 = map_rect
    mx, mz = (x0+x1+1)*2048.0, -(y0+y1+1)*2048.0
    span = 1.08*4096*max(y1-y0+1,(x1-x0+1)*720/1280)
    return [dict(id='aerial',camera=dict(eye=[x,36000.,z],look_at=[x+12000.,0.,z-14000.],up=[0.,1.,0.],fov=80.)),
            dict(id='whole-map',camera=dict(eye=[mx,36000.,mz],look_at=[mx,0.,mz],up=[0.,0.,-1.],span=span))]

def lod_logical(worldspace, level, x, y):
    return "meshes/terrain/%s/%s.%d.%d.%d.btr" % (worldspace, worldspace, level, x, y)


def lod_page_logical(worldspace, level, x, y):
    return "textures/terrain/%s/%s.%d.%d.%d.dds" % (worldspace, worldspace, level, x, y)


def build_lod_level(args, out, root, index, level, margin, *, materialize=None, coords=None):
    """One ring band: freeze its BTRs, then let `lod-tiles` produce `lod-tiles.json`.

    The tiles are named explicitly (`--tile X:Y`) instead of by rectangle: the converter
    only produces what the band needs. Pages come from the game archives: `lod-tiles`
    extracts and converts them itself (TES5's LOD page DDS is uncompressed and Godot
    cannot read it straight from DDS, so it ships as PNG).
    """
    if coords is None:
        x0, x1, y0, y1 = ring_rect(args.grid_min, args.grid_max, level, margin)
        coords = [(gx, gy) for gx in range(x0, x1 + 1, level) for gy in range(y0, y1 + 1, level)]
    paths = [lod_logical(args.worldspace_name, level, gx, gy) for gx, gy in coords]
    if materialize is None:
        _, stuck = freeze_paths(args, index, root, paths)
    else:
        _, stuck = materialize(paths + [lod_page_logical(args.worldspace_name, level, gx, gy) for gx, gy in coords])
    if stuck:
        print("ring tiles no archive carries (level %d): %s"
              % (level, json.dumps(stuck[:5])), flush=True)
    target = out / "ring" / ("level%d" % level)
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.exists():
        shutil.rmtree(target)
    argv = [sys.executable, "-X", "utf8", "-B", str(HERE / "bgs_scene_worker.py"), "lod-tiles",
            "--game", args.game, "--worldspace", args.worldspace_name, "--level", str(level),
            "--root", str(root), "--out", str(target), "--terrain", str(args.terrain),
            "--bgs-archive", str(args.bgs_archive), "--json"]
    member_cache = getattr(args,'frozen_members',None)
    if member_cache and materialize is None:
        argv.extend(['--decoded-cache',str(member_cache/'decoded-lod')])
    for gx, gy in coords:
        # `--tile=X:Y`, not `--tile X:Y`: a negative cell coordinate ("-16:-16") would
        # otherwise be parsed as another option.
        argv.append("--tile=%d:%d" % (gx, gy))
    if materialize is None:
        for archive in GAMES[args.game]["textures"]:
            argv.extend(["--archive", str(args.data_dir / archive)])
    if materialize is not None:
        # Resolve the page named by the *winning* BTR, not just the stock naming convention.
        parsed = W.build_parser().parse_args(argv[5:])
        def page_from_profile(path):
            _, missing = materialize([path])
            return str(root / path.replace('\\', '/').lower()) if not missing else None
        W.command_lod_tiles(parsed, extract_page=page_from_profile)
        return json.loads((target / 'lod-tiles.json').read_text(encoding='utf-8'))
    done = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if done.returncode != 0:
        raise SystemExit("lod-tiles level %d failed:\n%s\n%s"
                         % (level, done.stdout[-2000:], done.stderr[-2000:]))
    result = json.loads((target / "lod-tiles.json").read_text(encoding="utf-8"))
    if getattr(args,'cache_stats',None) is not None:
        args.cache_stats['lod_tile_hits'] += int(result.pop('cache_hits',0))
    return result


def rect_contains(outer, inner):
    return (len(outer) == 4 and len(inner) == 4
            and float(outer[0]) <= float(inner[0]) + 1.0 and float(outer[1]) >= float(inner[1]) - 1.0
            and float(outer[2]) <= float(inner[2]) + 1.0 and float(outer[3]) >= float(inner[3]) - 1.0)


def stock_lod_index(args):
    """The stock archive index, built on demand for the LOD ring.

    A profile-backed job does not freeze its seed assets from the stock archives, but the LOD
    ring can still need them: a pack's own BTR tiles are not always readable by the native
    terrain decoder (xLODGen writes a bound mode the reader treats as unqualified), and a
    missing ring would drop the whole frame. Building the index only when that happens keeps
    the MO2 route from paying the stock prefill cost on every job.
    """
    global FREEZE_INDEX
    if FREEZE_INDEX is None:
        archives = [args.data_dir / name
                    for name in list(GAMES[args.game]["meshes"]) + list(GAMES[args.game]["textures"])]
        missing = [str(path) for path in archives if not path.is_file()]
        if missing:
            raise SystemExit("missing archives: %s" % ", ".join(missing))
        FREEZE_INDEX = FREEZE.ArchiveIndex(args.bgs_archive, archives)
        FREEZE_INDEX.prefill()
    return FREEZE_INDEX


def profile_lod_probe(args, assets, level):
    """Can the native terrain decoder read this profile's own ring tiles?

    Returns `(True, None)` for readable tiles, `(False, detail)` when the profile carries a
    tile the decoder rejects, and `(None, reason)` when it carries none to test.
    """
    x0, x1, y0, y1 = ring_rect(args.grid_min, args.grid_max, level, 1)
    terrain = W._terrain_cli(args.terrain)
    for gx in (x0, x1):
        for gy in (y0, y1):
            logical = lod_logical(args.worldspace_name, level, gx, gy)
            _, missing = assets.freeze([logical])
            if missing:
                continue
            done = subprocess.run([str(terrain), "inspect-land", "--game", args.game,
                                   "--root", str(assets.root), "--input", logical],
                                  capture_output=True, timeout=600)
            if done.returncode == 0:
                return True, None
            detail = (done.stdout or b"").decode("utf-8", "replace").strip()
            return False, detail[-400:] or "inspect-land rejected the profile's ring tile"
    return None, "the profile carries none of the probed ring tiles"


def parse_levels(value):
    levels = [int(item) for item in str(value).replace(",", " ").split()]
    if not levels:
        raise SystemExit("--ring-levels needs at least one level")
    if sorted(set(levels)) != levels:
        raise SystemExit("--ring-levels must list distinct levels in ascending order")
    for level in levels:
        if level not in (4, 8, 16, 32):
            raise SystemExit("--ring-levels takes only 4, 8, 16 and 32")
    return levels


def terrain_pages(args, out, pages_dir, page_table, *, assets=None):
    if assets is not None:
        result = W.command_terrain_pages(argparse.Namespace(land=out/'land.json', out=page_table,
            assets_out=pages_dir, file=args.file, xedit_pid=args.xedit_pid, asset_archive=None,
            data_dir=None), extract_page=assets.extract)
        return result['archive_members']
    argv = [sys.executable, "-X", "utf8", "-B", str(HERE / "bgs_scene_worker.py"),
            "terrain-pages", "--land", str(out / "land.json"), "--out", str(page_table),
            "--assets-out", str(pages_dir), "--file", args.file,
            "--bgs-archive", str(args.bgs_archive), "--data-dir", str(args.data_dir)]
    if args.xedit_pid:
        argv.extend(["--xedit-pid", str(args.xedit_pid)])
    # Materials carry an FO4 layer's diffuse (TXST has no direct path), and they arrive as BA2
    # for some sets and as loose Data files for the rest; the worker resolves both.
    for archive in list(GAMES[args.game]["textures"]) + ["Fallout4 - Materials.ba2"
                                                         if args.game == "fallout4" else None]:
        if archive is None:
            continue
        path = args.data_dir / archive
        if path.is_file():
            argv.extend(["--asset-archive", str(path)])
    if getattr(args,'frozen_members',None):
        argv.extend(['--archive-member-cache',str(args.frozen_members/'near-pages-assets')])
    done = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", errors="replace")
    if done.returncode != 0:
        raise SystemExit("terrain-pages failed:\n%s\n%s" % (done.stdout[-2000:], done.stderr[-2000:]))
    return json.loads(done.stdout.strip().splitlines()[-1]).get('archive_members',{})


def freeze_paths(args, index, root, paths, *, package_inputs=False):
    """Freeze logical paths into the root: the archives first, then the game's own loose files.

    FO4 ships its `.bgsm` materials as loose Data files, so an archive-only freeze leaves every
    object that samples a material missing. A path nothing carries is returned as `stuck` and its
    models stay skipped (a NIF that names an absolute texture path from a replacer mod can never
    be lifted out of the stock archives either); that reason is recorded, not retried forever.
    """
    created, stuck, archived = [], [], []
    profile_assets = getattr(args, 'profile_assets', None)
    if getattr(args, 'force_stock_freeze', False):
        profile_assets = None
    if profile_assets is not None:
        return profile_assets.freeze(paths)
    if index is None:
        raise ValueError("classic archive freeze requires an index")
    cache = getattr(args, 'frozen_members', None)
    reuse = getattr(args, 'cache_stats', None)
    for logical in sorted(set(paths)):
        logical = logical.replace("\\", "/").lower()
        if not re.fullmatch(r"(?:[a-z0-9 ._()-]+/)+[a-z0-9 ._()-]+", logical) or any(
                segment in (".", "..") for segment in logical.split("/")):
            stuck.append(logical)
            continue
        target = root / logical
        if target.is_file():
            continue
        if logical in index.found:
            cached = cache / logical if cache else None
            if cached is not None and cached.is_file() and not cached.is_symlink():
                target.parent.mkdir(parents=True,exist_ok=True)
                try:
                    W.touch_cache_entry(cached)
                    os.link(cached,target)
                    created.append(logical)
                    if reuse is not None: reuse['asset_hits'] += 1
                    continue
                except OSError:
                    pass
            archived.append(logical)
        else:
            if hasattr(args,'package_loose'): args.package_loose.add(logical)
            loose = args.data_dir / logical
            if not loose.is_file():
                stuck.append(logical)
            else:
                target.parent.mkdir(parents=True,exist_ok=True)
                shutil.copy2(loose,target)
                created.append(logical)
    if archived:
        tick = time.perf_counter()
        index.ensure_grouped(root,archived,workers=6)
        if reuse is not None:
            reuse['ba2_ms'] += (time.perf_counter()-tick)*1000
        for logical in archived:
            target = root / logical
            if not target.is_file():
                stuck.append(logical)
                continue
            created.append(logical)
            if reuse is not None: reuse['extracted'] += 1
            # A completed classic package already retains the compressed mip
            # bytes. Keep scan-only DDS inputs in the request root, not twice in
            # the LRU. Terrain pages, weather and non-package callers are separate.
            if cache and not (package_inputs and logical.endswith('.dds')):
                cached = cache / logical
                cached.parent.mkdir(parents=True,exist_ok=True)
                try: os.link(target,cached)
                except OSError: pass
    return created, stuck


CLASSIC_PACKAGE_MODELS = 512
CLASSIC_PACKAGE_PLACEMENTS = 4096


def partition_classic_placements(instances):
    """Retain complete REFRs in spatial batches fitting both native package limits."""
    if len(instances) <= CLASSIC_PACKAGE_PLACEMENTS and len({row["logical"] for row in instances}) <= CLASSIC_PACKAGE_MODELS:
        return [instances]
    if len({row["refr"].casefold() for row in instances}) != len(instances):
        raise ValueError("Duplicate REFR in classic exterior roster")
    rows = sorted(instances, key=lambda row: (math.floor(row["translation"][1] / 4096),
                                               math.floor(row["translation"][0] / 4096), row["refr"].casefold()))
    batches, current, models = [], [], set()
    for row in rows:
        model = row["logical"]
        if len(current) == CLASSIC_PACKAGE_PLACEMENTS or (model not in models and len(models) == CLASSIC_PACKAGE_MODELS):
            batches.append(current)
            current, models = [], set()
        current.append(row)
        models.add(model)
    if current:
        batches.append(current)
    return batches



def _loose_pin(data, logical):
    path = data/logical
    if not path.is_file():
        return None
    with path.open('rb') as handle:
        return hashlib.file_digest(handle,'sha256').hexdigest()


def _package_link(source, target):
    """Clone native payload only, all paths below one ordinary package directory."""
    for child in sorted(source.rglob('*')):
        relative = child.relative_to(source)
        if child.is_symlink() or not child.resolve().is_relative_to(source.resolve()):
            raise ValueError('unexpected link in frozen package')
        dest = target/relative
        if child.is_file():
            dest.parent.mkdir(parents=True,exist_ok=True)
            os.link(child,dest)


def restore_stock_package(args, roster, directory):
    cache = getattr(args,'frozen_members',None)
    if not cache or not hasattr(args,'cache_stats'):
        return None, None
    key=hashlib.sha256(args.exporter.read_bytes()+Path(__file__).read_bytes()+roster.read_bytes()).hexdigest()
    entry=cache/'classic-packages'/key
    marker=entry/'complete.json'
    if marker.is_file():
        metadata=json.loads(marker.read_bytes())
        if all(_loose_pin(args.data_dir,k)==v for k,v in metadata['loose'].items()):
            try:
                _package_link(entry/'payload',directory)
                data=pin(directory/'scene.json')
                if data['sha256'] != metadata['scene_sha']:
                    raise ValueError('cached scene pin mismatch')
            except (OSError,ValueError):
                shutil.rmtree(directory,ignore_errors=True)
            else:
                W.touch_cache_entry(marker)
                args.cache_stats['package_hits']+=1
                return entry, (directory/'scene.json',metadata['skipped'])
    return entry, None


def publish_stock_package(args, entry, directory, skipped):
    if entry is None or entry.exists():
        return
    # The enclosing MCP lease serializes all readers/publishers of this root.
    entry.parent.mkdir(parents=True,exist_ok=True)
    temp=entry.with_name(entry.name+'.staging')
    if temp.exists():
        return
    temp.mkdir()
    try:
        _package_link(directory,temp/'payload')
        W.write_new_json(temp/'complete.json',dict(scene_sha=pin(directory/'scene.json')['sha256'],
            skipped=skipped,loose={k:_loose_pin(args.data_dir,k) for k in sorted(args.package_loose)}))
        temp.rename(entry)
    except (OSError,ValueError):
        pass
    finally:
        if temp.exists(): shutil.rmtree(temp)

def export_package(args, out, work, root, mirror, refr_list, manifest, timings=None):
    """Export the block, widening the frozen root until the export stops asking for new files.

    The first rounds usually end refused: the exporter reports `Every model in the roster was
    skipped` and lists what each model is missing, so a refusal is a freeze request, not the end.
    """
    package_dir = work / "package"
    entry, cached = restore_stock_package(args,refr_list,package_dir)
    if cached:
        return cached
    args.package_loose = set(getattr(args,'package_loose',set()))
    frozen = set()
    stuck = set()
    skipped = []
    payload = {}
    argv = [str(args.exporter), "export-scene-package", "--game", args.game,
            "--root", str(mirror), "--out", str(package_dir), "--work-root", str(work),
            "--dataset-id", "%s-%s-exterior" % (args.game, args.worldspace_name),
            "--revision", "1",
            "--source-manifest", str(manifest), "--json",
            "--refr-list", str(refr_list),
            "--max-scene-models", "512", "--max-scene-instances", "4096",
            "--max-scene-draws", "8192"]
    if getattr(args,'can_scan',False):
        scan_argv = argv[2:]
        output_flag = scan_argv.index('--out')
        del scan_argv[output_flag:output_flag+2]
        seq = 0
        def scan():
            nonlocal seq
            seq += 1
            report = work / ('overview-missing-%d.json' % seq)
            tick=time.perf_counter()
            payload = W._exporter_payload(args.exporter, ['export-scene-package', *scan_argv, '--collect-missing', str(report)])
            if timings is not None:
                timings['asset_scan_ms'] += (time.perf_counter()-tick)*1000
                timings['asset_scans'] += 1
            return W._checked_missing_report(payload, W.read_json(report) if report.is_file() else None)
        def freeze_extra(paths):
            tick=time.perf_counter()
            created, _ = freeze_paths(args, FREEZE_INDEX, root, paths, package_inputs=entry is not None)
            if timings is not None:
                timings['dependency_freeze_ms'] += (time.perf_counter()-tick)*1000
                timings['dependency_files'] += len(created)
            if created:
                tick=time.perf_counter()
                W.cell_asset_mirror(root,mirror)
                if timings is not None: timings['mirror_ms'] += (time.perf_counter()-tick)*1000
        W.materialize_until_complete(scan, mirror, freeze_extra, attempts=5)
        tick=time.perf_counter()
        payload = W._exporter_payload(args.exporter, argv[1:])
        if timings is not None:
            timings['exporter_ms'] += (time.perf_counter()-tick)*1000
            timings['exporter_calls'] += 1
        scene = package_dir / 'scene.json'
        W.require(payload.get('ok') and scene.is_file(), 'overview_export', json.dumps(payload.get('error') or {})[:600])
        skipped = W._skipped_ledger(payload)
        publish_stock_package(args,entry,package_dir,skipped)
        return scene, skipped
    for attempt in range(24):
        shutil.rmtree(package_dir, ignore_errors=True)
        started = time.perf_counter()
        done = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8", errors="replace")
        if timings is not None:
            timings['exporter_ms'] += (time.perf_counter() - started) * 1000
            timings['exporter_calls'] += 1
        payload = {}
        for line in (done.stdout or "").splitlines():
            line = line.strip()
            if line.startswith("{"):
                try:
                    payload = json.loads(line)
                except ValueError:
                    payload = {}
        error = payload.get("error") or {}
        # A refused export carries the same per-model ledger under `error.context.skipped`.
        skipped = list((payload.get("data") or {}).get("skipped")
                       or (error.get("context") or {}).get("skipped") or [])
        missing = set()
        for entry in skipped:
            match = MISSING_ASSET.search(str(entry))
            if match:
                missing.add(match.group(1).replace("\\", "/"))
        wanted = {path for path in missing if not (root / path).is_file()} - stuck - frozen
        scene_json = package_dir / "scene.json"
        if payload.get("ok") is True and scene_json.is_file():
            if not wanted:
                break
        elif not wanted:
            raise SystemExit("export failed (%d): %s\n%s\n%s"
                             % (done.returncode, (error.get("message") or "")[:400],
                                done.stdout[-2500:], done.stderr[-1500:]))
        started = time.perf_counter()
        created, blocked = freeze_paths(args, FREEZE_INDEX, root, sorted(wanted))
        if timings is not None:
            timings['dependency_freeze_ms'] += (time.perf_counter() - started) * 1000
            timings['dependency_files'] += len(created)
        frozen |= set(created)
        stuck |= set(blocked)
        if created:
            started = time.perf_counter()
            W.cell_asset_mirror(root, mirror)
            if timings is not None:
                timings['mirror_ms'] += (time.perf_counter() - started) * 1000
        print("freeze round %d: +%d files, %d unfreezable, %d still skipped"
              % (attempt + 1, len(created), len(blocked), len(skipped)), flush=True)
        if not created and payload.get("ok") is not True:
            raise SystemExit("export stuck (%d): %s\n%s"
                             % (done.returncode, (error.get("message") or "")[:400],
                                json.dumps(sorted(stuck)[:10], indent=1)))
    else:
        raise SystemExit("export did not converge")
    final = out / "package"
    if final.exists():
        shutil.rmtree(final)
    shutil.copytree(package_dir, final)
    return final / "scene.json", skipped


# The native exporter independently enforces this per package; do not raise its hard ceiling.
STARFIELD_PACKAGE_PLACEMENTS = 4096


def partition_starfield_placements(instances, limit=STARFIELD_PACKAGE_PLACEMENTS):
    """Keep whole REFRs in deterministic spatial batches without changing their transforms."""
    if not 1 <= limit <= STARFIELD_PACKAGE_PLACEMENTS:
        raise ValueError("invalid Starfield package placement limit")
    rows = list(instances)
    if len({item["refr"].casefold() for item in rows}) != len(rows):
        raise ValueError("Duplicate REFR in the Starfield package roster")
    if len(rows) <= limit:
        return [rows] if rows else []
    def spatial_key(row):
        x, y = row["translation"][:2]
        unit = SF.BTD.BTD_CELL_UNITS
        return math.floor(y / unit), math.floor(x / unit), row["refr"].casefold()

    groups = {}
    for row in sorted(rows, key=spatial_key):
        # A model belongs to the first cell in which it occurs, even when its other refs cross cells.
        groups.setdefault(row["logical"], []).append(row)
    batches, current = [], []
    for group in groups.values():
        if len(group) > limit:
            raise ValueError("Model %s has too many placements for one package (%d > %d)" %
                             (group[0]["logical"], len(group), limit))
        if len(current) + len(group) > limit:
            batches.append(current)
            current = []
        current.extend(group)
    if current:
        batches.append(current)
    return batches


STARFIELD_PACKAGE_INPUT_BYTES = 512 * 1024 * 1024


def plan_starfield_byte_batches(instances, model_assets, sizes, *, cdb_bytes,
                                byte_limit=STARFIELD_PACKAGE_INPUT_BYTES):
    """Cut existing spatial batches at actual file-union byte boundaries."""
    result, estimates = [], []
    for initial in partition_starfield_placements(instances):
        groups = {}
        for row in initial:
            groups.setdefault(row['logical'], []).append(row)
        current, seen, used = [], set(), cdb_bytes
        for logical, rows in groups.items():
            # Native reads remain authoritative: an unavailable file has no TOC
            # bytes, and over-limit single models still reach native admission.
            edges = model_assets[logical]
            added = sum(sizes.get(path, 0) for path in edges - seen)
            if current and added + used > byte_limit:
                result.append(current); estimates.append(used)
                current, seen, used = [], set(), cdb_bytes
                added = sum(sizes.get(path, 0) for path in edges)
            current.extend(rows)
            seen.update(edges)
            used += added
        if current:
            result.append(current); estimates.append(used)
    return result, estimates


STARFIELD_INPUT_SPILL = "resource_limit:Scene distinct actual input byte budget exceeded"
#: Same native receipt, but for the classic (FO4/TES5) exporter: its package byte budget is per
#: package, and it drops whole models instead of failing, so a batch has to be re-exported with
#: only the dropped models.
INPUT_BYTE_SPILL = STARFIELD_INPUT_SPILL


def split_input_byte_spill(batch, ledger):
    """Whole-model split of one export batch at the native package's input-byte budget.

    Returns `(keep, carry, other_skips)`: `keep` are the models the package admitted, `carry` the
    models the budget dropped (they belong in a follow-up package), and `other_skips` every skip
    that is not a budget spill. Splitting by model, never by instance, keeps every placement with
    its model.
    """
    overflow, other = set(), []
    for line in ledger:
        logical, _, reason = str(line).partition(":")
        if reason == INPUT_BYTE_SPILL:
            overflow.add(logical.casefold())
        else:
            other.append(str(line))
    if not overflow:
        return list(batch), [], other
    carry = [row for row in batch if row["logical"].casefold() in overflow]
    keep = [row for row in batch if row["logical"].casefold() not in overflow]
    return keep, carry, other


class ManifestOverflow(Exception):
    """A package request overran the native manifest byte budget and must be cut."""

    def __init__(self, batch, overflow):
        super().__init__("package manifest needs %d bytes (limit %d)" %
                         (overflow["required"], overflow["limit"]))
        self.batch = list(batch)
        self.overflow = dict(overflow)


def manifest_overflow(payload):
    """Return the complete manifest size a rejected request would need, or None."""
    error = (payload or {}).get("error") or {}
    context = error.get("context") or {}
    if error.get("code") != "resource_limit" or context.get("name") != "manifest_bytes":
        return None
    required, limit = context.get("required"), context.get("limit")
    W.require(type(required) is int and type(limit) is int and limit > 0 and required > limit,
              "exterior_budget", "Manifest budget overflow must report its complete size and limit")
    return {"required": required, "limit": limit}


def split_manifest_batch(batch, overflow, limit=STARFIELD_PACKAGE_PLACEMENTS):
    """Cut one over-budget package at model boundaries into parts that fit the budget."""
    rows = list(batch)
    W.require(len(rows) > 1, "exterior_budget", "A single placement cannot be split by manifest bytes")
    # Keep the fixed tables per package well inside the limit: one extra part of headroom
    # for the tables that repeat in every package.
    parts_wanted = min(len(rows), max(2, -(-overflow["required"] // overflow["limit"]) + 1))
    groups, order = {}, []
    for row in rows:
        if row["logical"] not in groups:
            groups[row["logical"]] = []
            order.append(row["logical"])
        groups[row["logical"]].append(row)
    target = -(-len(rows) // parts_wanted)
    parts, current = [], []

    def flush():
        nonlocal current
        if current:
            parts.append(current)
            current = []

    for logical in order:
        group = groups[logical]
        if len(group) > limit:
            raise W.WorkerError("exterior_budget", "Model %s has too many placements for one package" % logical)
        # A single model may own more placements than one part holds: its instances are
        # independent draws modulo the shared model table, so cut the group by order.
        for start in range(0, len(group), target):
            chunk = group[start:start + target]
            if len(current) + len(chunk) > target:
                flush()
            current.extend(chunk)
    flush()
    W.require(len(parts) >= 2 and all(len(part) <= limit for part in parts), "exterior_budget",
              "Manifest byte split produced an unusable batch")
    return parts



def route_starfield_spill(batch, ledger, budget):
    """Requeue only models that exhausted the native package's deduplicated source budget."""
    if budget is not None:
        W.require(type(budget.get("limit")) is int and type(budget.get("observed")) is int
                  and 0 <= budget["observed"] <= budget["limit"] and budget["limit"] > 0,
                  "exterior_budget", "Invalid exporter unique_input_bytes receipt")
    overflow, skips = set(), []
    for line in ledger:
        logical, _, reason = line.partition(":")
        if reason == STARFIELD_INPUT_SPILL:
            overflow.add(logical.casefold())
        else:
            skips.append(line)
    if not overflow:
        return batch, [], skips
    W.require(budget is not None, "exterior_budget", "Exporter reported a byte spill without its budget receipt")
    W.require(overflow <= {row["logical"].casefold() for row in batch}, "exterior_budget",
              "Exporter byte spill named a model outside this package")
    owned, carry = [], []
    for row in batch:
        (carry if row["logical"].casefold() in overflow else owned).append(row)
    W.require(bool(owned), "exterior_budget", "No progress while splitting the input-byte budget")
    return owned, carry, skips


def starfield_scan_rows(instances, limit=STARFIELD_PACKAGE_PLACEMENTS):
    """Discovery consumes the model roster, not instance multiplicity."""
    unique = {}
    for row in instances:
        unique.setdefault(row['logical'], row)
    rows = list(unique.values())
    return [rows[start:start + limit] for start in range(0, len(rows), limit)]


def scan_starfield_dependencies(args, out, root, freeze, models, instances):
    """One closure over the whole scene; the native limit may require disjoint model lists."""
    scan_s = freeze_s = 0.0
    invocation_count = 0
    lists = []
    for index, rows in enumerate(starfield_scan_rows(instances), start=1):
        placements = out / ('discovery-%03d-placements.txt' % index)
        W.write_place_matrix_file(placements, {r['logical']: models[r['logical']] for r in rows}, rows)
        lists.append(placements)

    def scan():
        nonlocal scan_s, invocation_count
        missing, skipped, inventory = set(), [], {}
        have_inventory = True
        started = time.monotonic()
        for i, placements in enumerate(lists, start=1):
            invocation_count += 1
            report = out / ('discovery-%03d-%04d.json' % (i, invocation_count))
            payload = W._exporter_payload(args.exporter, [
                'export-scene-package', '--game', 'starfield', '--root', str(root), '--json',
                '--work-root', str(out), '--cdb', str(args.cdb or root / SF.CDB),
                '--place-matrix-file', str(placements), '--collect-missing', str(report)])
            evidence = W.read_json(report, 64 * 1024 * 1024) if report.is_file() else None
            validated = W._checked_missing_report(payload, evidence)['data']
            missing.update(validated['missing_assets'])
            skipped.extend(validated['skipped'])
            if 'model_assets' in validated:
                for model, paths in validated['model_assets'].items():
                    inventory.setdefault(model, set()).update(paths)
            else:
                have_inventory = False
        scan_s += time.monotonic() - started
        return {'ok': True, 'data': {'missing_assets': sorted(missing), 'skipped': skipped},
                'model_assets': inventory if have_inventory else None}

    def materialize(paths):
        nonlocal freeze_s
        started = time.monotonic()
        freeze(paths)
        freeze_s += time.monotonic() - started

    report, _, files = W.materialize_until_complete(scan, root, materialize)
    return {'scannerInvocations': invocation_count, 'modelLists': len(lists),
            'materializedDependencies': len(files), 'scan_s': round(scan_s, 2),
            'freeze_s': round(freeze_s, 2), 'convergence': report.get('asset_convergence')}, report.get('model_assets')


def export_starfield_chains(batches, export, *, workers, consumer=None):
    """Distinct primary chains can export concurrently; committed draw order must not change."""
    def chain(item):
        primary, batch = item
        first = 'package-%03d' % primary
        outputs = []
        pending = [batch]
        splits = 0
        while pending:
            current = pending.pop(0)
            label = first if not outputs else '%s-spill-%03d' % (first, len(outputs))
            try:
                package, info, carry = export(current, label)
            except ManifestOverflow as overflow:
                splits += 1
                W.require(splits <= 32, "exterior_budget", "Manifest byte split exceeded its part budget")
                pending = split_manifest_batch(current, overflow.overflow) + pending
                continue
            if consumer is not None:
                info["handoff"] = consumer(package)
            outputs.append((package, info))
            if carry:
                pending.insert(0, carry)
        return outputs

    tasks = list(enumerate(batches, start=1))
    if not tasks:
        return [], []
    if consumer is not None:
        done = [part for task in tasks for part in chain(task)]
        return [], [item[1] for item in done]
    with ThreadPoolExecutor(max_workers=min(workers, len(tasks))) as pool:
        done = [part for group in pool.map(chain, tasks) for part in group]
    return [item[0] for item in done], [item[1] for item in done]


def export_starfield_batch(args, out, root, freeze, unavailable, models, batch, label, grid, *, scan=True,
                           rigs=None, sf_idle=None):
    package = out / label
    placements = out / (label + "-placements.txt")
    models = {item["logical"]: models[item["logical"]] for item in batch}
    if rigs is not None:
        W.write_place_matrix_file(placements, models, batch, rigs=rigs, sf_idle=sf_idle)
    else:
        W.write_place_matrix_file(placements, models, batch)
    manifest = out / (label + "-source.json")
    manifest.write_text(json.dumps({"schema": W.SCHEMA_VIEW_MANIFEST, "game": "starfield",
                                    "xedit": {"pid": args.xedit_pid, "files": [args.file]},
                                    "worldspace": {"formId": args.worldspace, "grid": grid},
                                    "part": label, "placements": len(batch)}), encoding="utf-8")
    attempt = 0
    native_s = 0.0
    started = time.monotonic()
    argv = ["export-scene-package", "--game", "starfield", "--root", str(root),
            "--cdb", str(args.cdb or root / SF.CDB), "--work-root", str(out),
            "--dataset-id", "wrld-" + args.worldspace + "-" + label, "--revision", "1", "--json",
            "--source-manifest", str(manifest), "--place-matrix-file", str(placements),
            "--max-scene-models", str(STARFIELD_PACKAGE_PLACEMENTS),
            "--max-scene-instances", str(STARFIELD_PACKAGE_PLACEMENTS), "--max-scene-draws", "65536"]

    native_collect = b"--collect-missing" in args.exporter.read_bytes()
    cancel = getattr(args, 'cell_cancel', None)
    def native(command):
        if cancel is not None:
            return W._exporter_payload(args.exporter, command, cancel=cancel)
        return W._exporter_payload(args.exporter, command)

    def run_export():
        nonlocal attempt, native_s
        attempt += 1
        # Keep the last usable output until native publication of its replacement.
        candidate = package if native_collect else out / (label + "-candidate")
        tick = time.monotonic()
        payload = native(argv + ["--out", str(candidate)])
        native_s += time.monotonic() - tick
        if payload.get("ok") is True and not native_collect:
            if package.exists():
                shutil.rmtree(package)
            candidate.rename(package)
        return payload

    def scan_dependencies():
        nonlocal attempt
        attempt += 1
        report = out / ("%s-missing-%03d.json" % (label, attempt))
        reply = native(argv + ["--collect-missing", str(report)])
        return W._checked_missing_report(reply, W.read_json(report) if report.is_file() else None)

    def freeze_dependencies(paths):
        print("Starfield %s round %d: freezing %d named dependencies" % (label, attempt, len(paths)),
              flush=True)
        freeze(paths)

    before = len(unavailable)
    convergence = None
    if b"--collect-missing" in args.exporter.read_bytes():
        dependencies = set()
        if scan:
            report, _, dependencies = W.materialize_until_complete(scan_dependencies, root, freeze_dependencies)
            convergence = report.get("asset_convergence")
        payload = run_export()
        if payload.get("ok") is not True:
            overflow = manifest_overflow(payload)
            if overflow is not None:
                # A manifest budget refusal carries the complete size, so the caller can
                # cut this request at model boundaries instead of shipping a partial package.
                # The refused attempt may have created its destination directory; the retry
                # reuses this label and the exporter requires a new output directory.
                if package.exists():
                    shutil.rmtree(package, ignore_errors=True)
                raise ManifestOverflow(batch, overflow)
            raise W.WorkerError("export", "final Starfield package failed: " +
                                json.dumps(payload.get("error"))[:1000])
        skipped = W._skipped_ledger(payload)
    else:
        payload, skipped, dependencies = W.materialize_until_complete(run_export, root, freeze_dependencies)
        convergence = payload.get("asset_convergence")
    data = payload.get("data") or {}
    budget = next((item for item in data.get("budgets", []) if item.get("name") == "unique_input_bytes"), None)
    owned, carry, final_skips = route_starfield_spill(batch, skipped, budget)
    info = {"part": label, "placements": len(batch), "ownedPlacements": len(owned),
            "models": len(models), "deferredModels": len({row["logical"] for row in carry}),
            "deferredPlacements": len(carry), "uniqueInputBytes": budget,
            "counts": data.get("counts"), "skipped": len(final_skips),
            "skippedExamples": final_skips[:8], "attempts": attempt,
            "materializedDependencies": len(dependencies), "unavailable": len(unavailable) - before,
            "native_export_s": round(native_s, 2), "elapsed_s": round(time.monotonic() - started, 2)}
    if convergence:
        info["asset_convergence"] = convergence
    features = data.get("unsupported_features") or []
    if features:
        by_reason = {}
        for row in features:
            feature = row.get("feature", "")
            if feature.startswith("material_semantics_degraded:"):
                reason = feature.split(":", 2)[1]
                by_reason[reason] = by_reason.get(reason, 0) + 1
        info["unsupportedFeatureCount"] = len(features)
        info["materialDegradations"] = by_reason
        (out / (label + "-features.json")).write_text(json.dumps(features, indent=1), encoding="utf-8")
    # Keep complete native ledgers with the package, not in the inline MCP receipt.
    (out / (label + "-skipped.json")).write_text(json.dumps(skipped, indent=1), encoding="utf-8")
    return pin(package / "scene.json"), info, carry


def starfield_frozen_assets(args, root, *, atomic_members=False, composite_names=None):
    """One archive index and frozen root for every request of one Starfield world."""
    # Stock BA2s are the same archive/loose source used by the shared worldspace path.
    archives = sorted((p for p in args.data_dir.glob("*.ba2")
                       if not p.name.lower().startswith("starfield - voices")),
                      key=lambda p: ("patch" not in p.name.lower(), p.name.lower()))
    index = FREEZE.ArchiveIndex(args.bgs_archive, archives)
    index.prefill()
    if composite_names is not None:
        composite_names.extend(n for n in index.found if n.startswith('meshes/lod/generated/composite/'))
    unavailable = set()
    member_cache = args.frozen_members
    reuse = dict(hits=0, published=0, bypassed=0, extraction_s=0.0)

    def publish(source, target):
        target.parent.mkdir(parents=True, exist_ok=True)
        if atomic_members:
            tmp = target.with_name(target.name + ".freeze-tmp")
            try:
                W._link_or_copy(source, tmp)
                os.replace(tmp, target)
            finally:
                tmp.unlink(missing_ok=True)
        else:
            W._link_or_copy(source, target)

    requested = set()
    def freeze(paths, *, required=False, for_package=True):
        archived = []
        for path in paths:
            path = path.replace("\\", "/").lower()
            if for_package:
                requested.add(path)
            # Literal archive argv supports apostrophes, used by stock Va'ruun NIFs.
            if not re.fullmatch(r"(?:[a-z0-9 ._'()-]+/)+[a-z0-9 ._'()-]+", path) or any(
                    part in (".", "..") for part in path.split("/")):
                unavailable.add(path)
                continue
            if (root / path).is_file():
                continue
            loose = args.data_dir / path
            if loose.is_file():
                publish(loose, root / path)
            elif path in index.found:
                cached = member_cache / path if member_cache else None
                if cached is not None and cached.is_file():
                    target = root / path
                    target.parent.mkdir(parents=True, exist_ok=True)
                    try:
                        W.touch_cache_entry(cached)
                        os.link(cached, target)
                        reuse["hits"] += 1
                        continue
                    except OSError:
                        reuse["bypassed"] += 1
                archived.append(path)
            else:
                unavailable.add(path)
        if archived:
            tick = time.monotonic()
            workers = max(1, min(12, int(os.environ.get("BGS_SCENE_FREEZE_WORKERS", "6"))))
            if atomic_members:
                staging = root / ".member-stage"
                staging.mkdir()
                try:
                    index.ensure_grouped(staging, archived, workers=workers)
                    for member in dict.fromkeys(archived):
                        destination = root / member
                        destination.parent.mkdir(parents=True, exist_ok=True)
                        os.replace(staging / member, destination)
                finally:
                    shutil.rmtree(staging)
            else:
                index.ensure_grouped(root, archived, workers=workers)
            reuse["extraction_s"] += time.monotonic() - tick
        if member_cache:
            # Only fully extracted files enter the leased sibling cache. A
            # cross-volume setup bypasses the cache, never copies twice.
            for path in archived:
                target = member_cache / path
                target.parent.mkdir(parents=True, exist_ok=True)
                try:
                    os.link(root / path, target)
                    reuse["published"] += 1
                except FileExistsError:
                    pass
                except OSError:
                    reuse["bypassed"] += 1
        if required and any(not (root / path).is_file() for path in paths):
            raise ValueError("Required Starfield terrain assets are missing: %s" %
                             [path for path in paths if not (root / path).is_file()])

    freeze.requested = requested
    return freeze, unavailable, reuse


def build_starfield(args):
    """Same exterior job shape; BTD replaces LAND, not the roster or renderer."""
    started = time.monotonic()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    root = out / "root"
    root.mkdir()
    args.file = args.file or GAMES[args.game]["master"]
    if not args.xedit_pid:
        raise ValueError("Starfield worldspace build needs the live WRLD and LTEX records")
    grid = (*args.grid_min, *args.grid_max)
    overview = getattr(args, 'world_overview', False)
    composite_names = [] if getattr(args, "object_lod", False) else None
    def index_assets():
        tick = time.monotonic()
        assets = starfield_frozen_assets(args, root, composite_names=composite_names)
        return (*assets, round(time.monotonic() - tick, 3))

    if not overview:
        freeze, unavailable, reuse, index_s = index_assets()
    overview_lod = None
    t = time.monotonic()
    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        files = SF.call(pipe, "files.list", {}).get("files", [])
        # Archive bytes have their own lease. Record reuse additionally requires
        # the same uneditable daemon snapshot and ordered plugin revisions.
        store = args.frozen_members / 'starfield-v1' if args.frozen_members and args.package_stream else None
        stamp = SFC.record_stamp(args,files,SF.winning(pipe,args.file,args.worldspace)) if store else None
        code = SFC.digest(*(SFC.file_hash(path) for path in (__file__,W.__file__,SFC.__file__,SF.__file__,SF.BTD.__file__)))
        record_entry = store/'roster'/SFC.digest(code,stamp,grid) if stamp else None
        stored = SFC.read(record_entry) if not overview else None
        import starfield_exterior_actors as A
        actor_refs = []
        if overview:
            # Whole-world snapshots are live, never inferred from a cached near roster.
            import starfield_overview as maps
            def snapshot_world():
                entries, summary = maps.export(pipe, args.file, args.worldspace)
                return entries, summary, round(time.monotonic()-t, 3)
            snapshot_result, assets = maps.overlap(snapshot_world, index_assets)
            entries, snapshot_info, query_s = snapshot_result
            del snapshot_result
            freeze, unavailable, reuse, index_s = assets
            rnam_s = 0.0
        elif stored:
            rows, large_refs = stored['rows'], stored['large_refs']
            actor_refs = stored['actor_refs']
            query_s = rnam_s = 0.0
        else:
            rows = roster_from_pipe(pipe,args.file,args.worldspace,args.grid_min,args.grid_max,
                                    actor_refs=actor_refs,actor_cell_units=100)
            rnam_tick = time.monotonic()
            query_s = round(rnam_tick-t,3)
            capabilities = SF.call(pipe, 'system.capabilities', {})
            inline = capabilities.get('supports', {}).get('worldLargeReferencePlacements') is True
            additions,large_refs = starfield_large_refs(pipe,args.file,args.worldspace,grid,rows,inline=inline)
            large_refs['inline'] = inline
            rows.extend(additions)
            rnam_s = round(time.monotonic()-rnam_tick,3)
            SFC.publish(record_entry,dict(rows=rows,large_refs=large_refs,actor_refs=actor_refs))
        actors = A.resolve(pipe, actor_refs, grid, lambda form:W._file_for_form_id(files,form,'starfield'))
        roster_s = round(time.monotonic() - t, 2)
        diagnostic = args.diagnostic or args.exporter.with_name("bgs-scene.exe")
        terrain_entry = None
        early_lod = overview and composite_names is not None
        if stamp or early_lod:
            overlay = SF.overlay_path(pipe,args.file,args.worldspace,lambda f:W._file_for_form_id(files,f))
        if stamp:
            terrain_entry = store/'btd'/SFC.digest(code,stamp,grid,overlay,SFC.file_hash(args.terrain),
                    SFC.file_hash(diagnostic),SFC.loose_stamp(args.data_dir,[SF.CDB,overlay]))

        def load_terrain():
            def make_terrain():
                return SF.build(pipe,args.file,args.worldspace,lambda form:W._file_for_form_id(files,form),
                        args.terrain,diagnostic,root,out,grid,required,cache=store)
            return SFC.terrain(terrain_entry,make_terrain,root,out,required)

        if early_lod:
            import starfield_object_lod
            from threading import Lock
            # Only asset publication is shared: do not race a grouped archive
            # extraction, or pollute the native placement plan with LOD paths.
            publish = Lock()
            def required(paths):
                with publish:
                    freeze(paths, required=True)
            def freeze_lod(paths):
                with publish:
                    freeze(paths, for_package=False)
            required([overlay])
            layout = SF.inspect(args.terrain, 'inspect-btd-layout', '--root', root, '--input', overlay)
            x, y = layout['file_cell_origin_xy']
            w, h = layout['cell_shape']
            bounds = [x, y, x+w-1, y+h-1]
            def load_lod():
                return starfield_object_lod.build(root, out, overlay, grid, composite_names, freeze_lod,
                                                  diagnostic, cache=store, overview_bounds=bounds)
            ground, overview_lod = maps.overlap(load_terrain, load_lod)
            terrain, terrain_receipt = ground
            if terrain_receipt['logical'] != overlay or terrain_receipt['authoredCellGrid'] != bounds:
                raise ValueError('Starfield overview terrain changed during composite assembly')
        else:
            def required(paths):
                freeze(paths, required=True)
            terrain, terrain_receipt = load_terrain()
        if overview:
            picked, overview_info = maps.select(entries, snapshot_info, terrain_receipt['authoredCellGrid'])
            rows = [roster_row(r) for r in picked]
            large_refs = dict(provider='world.export_placements', candidates=overview_info['rnam_unique'],
                              added=len(rows), addedRefs=[r['refr'] for r in rows])
            del entries, snapshot_info
        from exterior_water import starfield_water_sources, starfield_persistent_water
        persistent = [] if overview else starfield_persistent_water(pipe,args.file,args.worldspace,roster_row)
        x0,y0,x1,y1 = grid
        candidates = list({row['refr']:row for row in rows if abs(row['translation'][2]) <= 5000}.values())
        extra = [row for row in persistent if x0 <= math.floor(row['translation'][0]/100) <= x1
                 and y0 <= math.floor(row['translation'][1]/100) <= y1 and abs(row['translation'][2])<=5000]
        candidates = list({row['refr']:row for row in (*candidates,*extra)}.values())
        # The finite view already meshes the entire authored BTD. Keep water visible in
        # that same footprint without expanding the expensive placed-object roster.
        water, water_refs = starfield_water_sources(pipe, args.file, args.worldspace,
                                                   terrain_receipt['authoredCellGrid'], candidates,
                                                   lambda form: W._file_for_form_id(files, form))
        import starfield_weather as SFW
        weather_tick = time.monotonic()
        weather_doc = None if overview else SFW.preview(pipe, args)
        weather_s = round(time.monotonic() - weather_tick, 3)
    from exterior_water import starfield_water_meshes
    starfield_water_meshes(water, water_refs, freeze, diagnostic, root)
    water_pin = W.write_new_json(out/'water.json', water) if water['planes'] or water['meshes'] else None
    (out / "roster.json").write_text(json.dumps(rows), encoding="utf-8")
    # GRID queries may return the same persistent placement in more than one cell.
    rows = list({row["refr"]: row for row in rows if abs(row["translation"][2]) <= 5000}.values())
    deferred = []
    models, instances, markers, effects = W.build_cell_scene(rows, full_form_ids=True, water_deferred=deferred)
    roster = {"rows": len(rows), "models": len(models), "instances": len(instances),
              "markers": markers, "effects": effects, "water_surface_deferred": len(deferred)}
    accepted = {e["refr"] for e in water["water_projected_approx"] if e["status"] == "water_projected_approx"}
    deferred = [row for row in deferred if row["refr"] not in accepted]
    roster["water_surface_deferred"] = len(deferred)
    roster["water_projected_approx"] = len(accepted)
    roster["largeReferences"] = large_refs
    proxy_pin = None
    if overview:
        proxy_pin, instances = maps.proxies(root,out,diagnostic,freeze,instances,store)
        models = {inst['logical']:inst['model'] for inst in instances}
        overview_info['native_candidates'] = len(instances)
        overview_info['representation'] = 'BTDB, composite LOD, selected native models and merged coarse NIF proxies'
    if deferred:
        (out / "water_surface_deferred.json").write_text(json.dumps(deferred, indent=1), encoding="utf-8")
    batches = partition_starfield_placements(instances)
    t = time.monotonic()
    freeze(models)
    model_freeze_s = round(time.monotonic() - t, 2)
    t = time.monotonic()
    shared_scan = bool(batches and b"--collect-missing" in args.exporter.read_bytes())
    snapshot = None
    if store and shared_scan:
        snapshot = store/'plans'/SFC.digest(code,args.file,args.worldspace,grid,models,instances,
                SFC.file_hash(args.exporter),SFC.file_hash(args.cdb or root/SF.CDB))
    saved = SFC.read(snapshot)
    cache_identity = None
    if saved and SFC.loose_stamp(args.data_dir,saved['paths']) == saved['loose']:
        restore_tick = time.monotonic()
        freeze(saved['paths'])
        discovery = dict(saved['receipt'],cacheHit=True,scan_s=0,scannerInvocations=0,
                         freeze_s=round(time.monotonic()-restore_tick,3))
        inventory = ({key:set(values) for key,values in saved['inventory'].items()}
                     if saved['inventory'] is not None else None)
        cache_identity = SFC.digest(snapshot.name,saved['loose'])
    else:
        discovery,inventory = scan_starfield_dependencies(args,out,root,freeze,models,instances) if shared_scan else ({},None)
        if snapshot:
            paths = sorted(freeze.requested)
            loose = SFC.loose_stamp(args.data_dir,paths)
            serial = {key:sorted(values) for key,values in inventory.items()} if inventory is not None else None
            SFC.publish(snapshot,dict(paths=paths,loose=loose,receipt=discovery,inventory=serial))
            cache_identity = SFC.digest(snapshot.name,loose)
    estimates = None
    if inventory is not None and set(inventory) == set(models):
        paths = {path for assets in inventory.values() for path in assets}
        sizes = {}
        for name in paths:
            path = root / name
            if path.is_file():
                sizes[name] = path.stat().st_size
        cdb = args.cdb or root / SF.CDB
        batches, estimates = plan_starfield_byte_batches(instances, inventory, sizes,
                                                         cdb_bytes=cdb.stat().st_size if cdb.is_file() else 0)
    parallel = max(1, min(3, int(os.environ.get("BGS_SCENE_STARFIELD_EXPORT_WORKERS", "3")))) if shared_scan else 1

    def export(batch, label):
        tick = time.monotonic()
        entry = store/'parts'/SFC.digest(cache_identity,label,batch) if cache_identity else None
        target = out/label
        hit = SFC.load_part(entry,root,target) if entry else None
        if hit is not None:
            info,carry = hit
            info.update(native_export_s=0.0,cacheHit=True,elapsed_s=round(time.monotonic()-tick,3))
            return pin(target/'scene.json'),info,carry
        result,info,carry = export_starfield_batch(args,out,root,freeze,unavailable,models,batch,label,grid,
                                                   scan=not shared_scan)
        SFC.save_part(entry,target,info,carry)
        info.update(cacheHit=False,elapsed_s=round(time.monotonic()-tick,3))
        return result,info,carry

    # Preview registration follows the centered BTDB v6 calibration, not engine overlay simulation.
    x0, y0, x1, y1 = grid
    cx = (x0 + x1 + 1) * 50.0
    cy = (y0 + y1 + 1) * 50.0
    z = terrain_receipt["nearCenterHeight"]
    if water.get('ocean'):
        # The default overview should be above the surface, not amongst the submerged piles.
        z = max(z, water['ocean']['height_m'])
    span = max(x1-x0+1, y1-y0+1) * SF.BTD.BTD_CELL_UNITS
    job = {"schema": "bgs-scene-exterior-view/v1", "terrain": terrain,
           "resolution": {"width": 1280, "height": 720}, "frames_per_pose": 6,
           "ground_objects": True,
           "poses": [{"id": "starfield-exterior", "camera": {
               "eye": args.eye or [cx - span * .35, z + span * .35, -cy + span * .45],
               "look_at": args.look_at or [cx, z, -cy], "up": [0, 1, 0], "fov": args.fov}}]}
    if overview:
        job['world_overview'] = overview_info
        job['map_models'] = proxy_pin
        job['poses'] = [dict(id='whole-map',camera=maps.map_camera(overview_info['cell_bounds']))]
        # At kilometre-scale overview distances, a local weather fog obscures
        # the entire map. The fixed daylight overview has no weather override.
        overview_info['lighting'] = 'map-daylight-no-local-weather'
        weather_doc = None
    if water_pin:
        job['water_planes'] = water_pin
    if weather_doc is not None:
        import starfield_weather as SFW
        job['weather'] = SFW.build(out, weather_doc)
    if overview_lod is not None:
        job['object_lod'] = overview_lod
    elif composite_names is not None:
        import starfield_object_lod
        job['object_lod'] = starfield_object_lod.build(root, out, terrain_receipt['logical'], grid,
                                                      composite_names, freeze, diagnostic, cache=store)
    consume = None
    if args.package_stream:
        from exterior_stream_control import PackageDelivery
        job["package_stream"] = str(args.package_stream)
        W.write_atomic_json(out / "job.json", job)
        delivery = PackageDelivery(args.package_stream, out, args.stream_timeout)
        consume = delivery.mount
        parallel = 1

    export_tick = time.monotonic()
    package_pins, parts = export_starfield_chains(batches, export, workers=parallel, consumer=consume)
    static_count = len(parts)
    actor_pins, actor_parts = A.export(args,out,root,freeze,unavailable,grid,actors,len(batches),consume)
    package_pins.extend(actor_pins)
    parts.extend(actor_parts)
    if actors[1]:
        roster['actors'] = actors[1]
        roster['actor_placements'] = sum((p.get('counts') or {}).get('instances',0) for p in actor_parts)
    export_wall_s = round(time.monotonic() - export_tick, 2)
    package_info = parts[0] if len(parts) == 1 else {"parts": parts} if parts else {}
    package_info["dependencyClosure"] = discovery
    reuse["extraction_s"] = round(reuse["extraction_s"], 3)
    package_info["frozenMembers"] = reuse
    package_info["exportWorkers"] = min(parallel, len(batches))
    package_info["bytePlan"] = {"estimatedBytes": estimates, "initialPackages": len(batches),
                                "nativeSpillPackages": static_count - len(batches), "actorPackages": len(actor_parts)}
    export_s = round(time.monotonic() - t, 2)
    if len(package_pins) == 1:
        job["package"] = package_pins[0]
    elif package_pins:
        job["packages"] = package_pins
    if not args.package_stream:
        W.write_atomic_json(out / "job.json", job)
    summary = {"job": str(out / "job.json"), "roster": roster, "btd": terrain_receipt,
               "water": {"planes": len(water["planes"]),"meshes":water["water_projected_approx"]},
               "package": package_info, "timings": {"archive_index_s": index_s, "roster_s": roster_s,
               "btd_s": terrain_receipt["elapsed_s"], "model_freeze_s": model_freeze_s,
                 "weather_s": weather_s,
                 "cell_query_s":query_s, "rnam_s":rnam_s, "roster_cache_hit":bool(stored),
                 "package_cache_hits":sum(1 for part in parts if part.get('cacheHit')),
                 "package_cache_s":round(sum(part['elapsed_s']-part['native_export_s'] for part in parts),3),
                "dependency_scan_s": discovery.get("scan_s", 0), "dependency_freeze_s": discovery.get("freeze_s", 0),
                "export_only_wall_s": export_wall_s,
                "native_export_sum_s": round(sum(p["native_export_s"] for p in parts), 2), "export_s": export_s}}
    W.write_atomic_json(out / "build.json", summary)
    if consume is not None:
        delivery.finish()
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xedit-pid", type=int, default=0)
    parser.add_argument("--land-json", type=Path, default=None)
    parser.add_argument("--roster-json", type=Path, default=None)
    parser.add_argument("--game", default="skyrim-se-classic", choices=sorted(GAMES))
    parser.add_argument("--data-dir", type=Path, required=True)
    parser.add_argument("--asset-source", help="MO2 source: mo2:<instance-root>:<profile>")
    parser.add_argument("--frozen-members", type=Path)
    parser.add_argument("--package-stream", type=Path)
    parser.add_argument("--stream-timeout", type=float, default=180.0)
    parser.add_argument("--bgs-archive", type=Path, required=True)
    parser.add_argument("--exporter", type=Path, required=True)
    parser.add_argument("--terrain", type=Path, required=True)
    parser.add_argument("--diagnostic", type=Path)
    parser.add_argument("--cdb", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--file", default=None, help="plugin holding the WRLD (default: the game master)")
    parser.add_argument("--worldspace", default="0000003C")
    parser.add_argument("--worldspace-name", default=None,
                        help="the WRLD's file stem for terrain tiles (default: tamriel / commonwealth)")
    parser.add_argument("--grid-min", type=int, nargs=2, default=[3, -13])
    parser.add_argument("--grid-max", type=int, nargs=2, default=[5, -11])
    parser.add_argument("--ring-levels", default="4,16",
                        help="LOD levels of the far ring, innermost first (default 4,16)")
    parser.add_argument("--no-ring", action="store_true", help="build without the far LOD ring")
    parser.add_argument("--world-overview", action="store_true", help="expand terrain to winning WRLD map bounds (up to 5x5 near LAND)")
    parser.add_argument("--object-lod", action="store_true", help="attach archived object BTOs or Starfield composites")
    parser.add_argument("--grass", action="store_true", help="preview authored near LAND grasses")
    parser.add_argument("--fov", type=float, default=68.0)
    parser.add_argument("--eye", type=float, nargs=3, default=None)
    parser.add_argument("--look-at", type=float, nargs=3, default=None)
    args = parser.parse_args(argv)
    if args.asset_source:
        if not args.asset_source.startswith('mo2:'):
            parser.error('--asset-source requires an identified MO2 profile')
        args.frozen_members = None  # never read or publish to Stock caches
    if args.object_lod and args.no_ring:
        parser.error("--object-lod requires native terrain rings")
    if args.game == "starfield":
        if args.asset_source:
            # Starfield's exterior chain freezes its assets through its own stock archive list
            # (btd + cdb + geometries). Wiring the profile resolver through it is not implemented,
            # and silently rendering stock bytes under an MO2 session is exactly the bypass this
            # route exists to remove: refuse instead of guessing.
            parser.error("--asset-source is not implemented for the Starfield exterior chain")
        return build_starfield(args)
    if args.file is None:
        args.file = "Fallout4.esm" if args.game == "fallout4" else "Skyrim.esm"
    detect_lod_stem = args.worldspace_name is None
    if detect_lod_stem:
        args.worldspace_name = GAMES[args.game]["worldspace"]
    args.ring_levels = [] if args.no_ring else parse_levels(args.ring_levels)
    if args.world_overview:
        if args.no_ring or not args.xedit_pid or any(not 0 <= args.grid_max[i] - args.grid_min[i] <= 4 for i in (0,1)):
            raise ValueError('--world-overview requires live xEdit and an ordered near grid up to 5x5')
        args.ring_levels = [4,8,16,32]

    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    work = out / "work"
    work.mkdir(exist_ok=True)
    timings = dict(exporter_ms=0.,exporter_calls=0,dependency_freeze_ms=0.,dependency_files=0,mirror_ms=0.)
    timings.update(asset_scan_ms=0.,asset_scans=0)
    args.cache_stats = dict(asset_hits=0,extracted=0,ba2_ms=0.,lod_tile_hits=0,package_hits=0)
    summary = {"timings":timings,"frozen_cache":args.cache_stats}
    stamp = time.perf_counter
    t = stamp()

    # 1. Ground document, water and roster.
    import exterior_actors
    actor_rows, actors = [], []
    water_pin = None
    water = None
    weather_doc = None
    map_bounds = None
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
            import exterior_water
            capabilities = W._xedit_call(pipe, "system.capabilities", {}, "exterior water capabilities")
            query = {"file": args.file, "formId": args.worldspace,
                "gridMin": list(args.grid_min), "gridMax": list(args.grid_max),
                "maxCells": len(block_grids(args.grid_min, args.grid_max)), "includeHeight": True}
            if (capabilities.get("supports") or {}).get("cellWaterMetadata"):
                query["includeWater"] = True
            # The grass metadata also carries each LAND texture's resolved load-order
            # identity and winning LTEX file. Only --grass enables drawing the grass.
            if (args.grass or args.asset_source) and (capabilities.get("supports") or {}).get("terrainGrassMetadata"):
                query["includeGrass"] = True
            land_started = stamp()
            reply = pipe.call("terrain.land_layers", query)
            timings["xedit_land_ms"] = 1000*(stamp()-land_started)
            if reply.get("ok") is not True:
                raise SystemExit("terrain.land_layers failed: %s" % json.dumps(reply.get("error"))[:300])
            land = reply["result"]
            if detect_lod_stem and args.worldspace != '0000003C':
                stem = (land.get('worldspace') or {}).get('editorId', '').lower()
                if re.fullmatch(r'[a-z0-9_-]+', stem):
                    args.worldspace_name = exterior_actors.lod_parent(pipe, args.file, args.worldspace, stem)
            map_bounds = overview_map_bounds(pipe,args.file,args.worldspace) if args.world_overview else None
            water = exterior_water.collect_water(pipe, land, args.grid_min, args.grid_max, bool(args.ring_levels), args.game, lod_extent=map_bounds)
            import exterior_weather
            weather_started = stamp()
            try:
                weather_doc = exterior_weather.collect(pipe, args.game, args.file, args.worldspace)
            except (ValueError, KeyError) as error:
                weather_doc = {"availability": "unavailable", "reason": str(error)[:200]}
            timings["xedit_weather_ms"] = 1000*(stamp()-weather_started)
            water_path = out / "water-planes.json"
            W.write_new_json(water_path, water)
            water_pin = pin(water_path)
            summary["water"] = {"planes": len(water["planes"]), "lod_planes": sum(p["scope"] == "lod" for p in water["planes"])}
            land["cells"] = [cell for cell in land["cells"] if cell.get("landPresent", True)]
            land["cellCount"] = len(land["cells"])
            roster_started = stamp()
            actor_refs = []
            rows = roster_from_pipe(pipe, args.file, args.worldspace, args.grid_min, args.grid_max,
                                    actor_refs=actor_refs)
            actor_rows, actors = exterior_actors.resolve(pipe, args.game, actor_refs)
            timings["xedit_roster_ms"] = 1000*(stamp()-roster_started)
    else:
        raise SystemExit("give --xedit-pid, or --land-json together with --roster-json")
    timings["xedit_total_ms"] = 1000*(stamp()-t)
    from terrain_pages import canonicalize_land_textures
    canonicalize_land_textures(land)
    (out / "land.json").write_text(json.dumps(land), encoding="utf-8")
    (out / "roster.json").write_text(json.dumps(rows), encoding="utf-8")
    summary["land"] = {"cells": land.get("cellCount"), "missing": land.get("missingCount"),
                       "layers": sum(cell.get("layerCount") or 0 for cell in land.get("cells") or [])}
    # Distinct plugins can place objects with the same low 24 bits in one
    # window. Keep their full IDs, just as the resident exterior does.
    models, instances, markers, effects = W.build_cell_scene(rows, full_form_ids=True)
    summary["roster"] = {"rows": len(rows), "models": len(models),
                         "instances": len(instances), "markers": markers,
                         "effects": effects}
    print("land: %s" % summary["land"], flush=True)
    print("roster: rows=%d models=%d instances=%d markers=%d effects=%d"
          % (len(rows), len(models), len(instances), markers, effects), flush=True)

    # All MO2 batches, pages and LOD packets share this frozen namespace.
    root = out / 'root'
    root.mkdir(exist_ok=True)
    args.profile_assets = W.ExteriorProfileAssets(args.asset_source, root, args.bgs_archive) if args.asset_source else None
    profile_freeze = args.profile_assets.freeze if args.profile_assets else None
    summary['asset_source'] = args.asset_source or 'stock'

    # 2. Layered ground pages.
    pages_dir = out / "pages"
    pages_dir.mkdir(exist_ok=True)
    page_table = out / "pages.json"
    if page_table.exists():
        page_table.unlink()
    t = stamp()
    page_reuse = terrain_pages(args, out, pages_dir, page_table, assets=args.profile_assets)
    args.cache_stats["near_pages_archive"] = page_reuse
    timings["near_pages_ms"] = 1000*(stamp()-t)
    pages = json.loads(page_table.read_text(encoding="utf-8"))
    resolved = sum(1 for row in (pages.get("pages") or {}).values() if row.get("status") == "resolved")
    summary["pages"] = {"resolved": resolved, "total": len(pages.get("pages") or {})}
    print("pages: resolved=%d of %d" % (resolved, len(pages.get("pages") or {})), flush=True)

    # 3. Frozen asset root and the object package.
    global FREEZE_INDEX
    FREEZE_INDEX = None
    t = stamp()
    if args.profile_assets is None:
        sources = list(GAMES[args.game]['meshes']) + list(GAMES[args.game]['textures'])
        archives = [args.data_dir / name for name in sources]
        archives.extend(args.data_dir / name for name in GAMES[args.game].get('animations', ())
                        if (args.data_dir / name).is_file())
        missing_archives = [str(path) for path in archives if not path.is_file()]
        if missing_archives:
            raise SystemExit('missing archives: %s' % ', '.join(missing_archives))
        FREEZE_INDEX = FREEZE.ArchiveIndex(args.bgs_archive, archives)
        FREEZE_INDEX.prefill()
    timings["archive_index_ms"] = 1000*(stamp()-t)
    t = stamp()
    args.package_loose = set()
    created, stuck_models = freeze_paths(args, FREEZE_INDEX, root, sorted(models))
    if stuck_models:
        print("models no source carries (%d): %s"
              % (len(stuck_models), json.dumps(stuck_models[:5])), flush=True)
    timings["seed_freeze_ms"] = 1000*(stamp()-t)
    timings["seed_files"] = len(created)
    t = stamp()
    mirror = out / "root-mirror"
    aliases = W.cell_asset_mirror(root, mirror)
    timings["mirror_ms"] += 1000*(stamp()-t)
    refr_list = out / "refr-list.txt"
    W.write_cell_refr_list(refr_list, instances, aliases, "radians")
    manifest = out / "source-manifest.json"
    manifest_value = {"schema": W.SCHEMA_VIEW_MANIFEST, "game": args.game,
                      "view": {"session_id": "%s-exterior" % args.worldspace_name,
                               "camera": {"frame": "exterior"}, "root": str(root),
                               "asset_source": args.asset_source or ""},
                      "xedit": {"pid": int(args.xedit_pid or 0), "files": [args.file],
                                "identity": {"formId": args.worldspace}},
                      "records": [],
                      "cell": {"file": args.file, "formId": args.worldspace,
                               "worldspace": args.worldspace,
                               "gridMin": list(args.grid_min), "gridMax": list(args.grid_max),
                               "rows": len(rows), "rosterSource": "cell.references"}}
    manifest.write_text(json.dumps(manifest_value, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    help_reply = W._exporter_payload(args.exporter, ['--help'], timeout=15)
    args.can_scan = args.game in (help_reply.get('data') or {}).get('collect_missing_games', [])
    batches = partition_classic_placements(instances) if instances else []
    scene_pins, skipped = [], []
    counts = dict(models=0, instances=0, bytes=0, skipped=0, batches=len(batches), spill_packages=0)
    for batch_index, batch in enumerate(batches):
        base_out = out if len(batches) == 1 else out / f"batch-{batch_index + 1:02}"
        base_roster = refr_list if len(batches) == 1 else base_out / "refr-list.txt"
        if len(batches) > 1:
            base_out.mkdir(parents=True, exist_ok=True)
            W.write_cell_refr_list(base_roster, batch, aliases, "radians")
        pending = [(base_roster, base_out, batch)]
        spill_round = 0
        while pending:
            roster_path, batch_out, current = pending.pop(0)
            batch_work = work if batch_out == out else batch_out / "work"
            batch_work.mkdir(parents=True, exist_ok=True)
            if roster_path != base_roster:
                W.write_cell_refr_list(roster_path, current, aliases, "radians")
            scene_json, batch_skipped = export_package(args, batch_out, batch_work, root, mirror,
                                                       roster_path, manifest, timings)
            native_counts = json.loads(scene_json.read_text(encoding="utf-8"))["counts"]
            scene_pins.append(pin(scene_json))
            for key in ("models", "instances"):
                counts[key] += int(native_counts.get(key, 0))
            counts["bytes"] += scene_json.stat().st_size
            keep, carry, other_skips = split_input_byte_spill(current, batch_skipped)
            skipped.extend(other_skips)
            if not carry:
                continue
            # The package admitted `keep`; `carry` never entered it, so re-export only those models
            # in their own package instead of dropping them. A model that alone exceeds the budget
            # cannot make progress: report it instead of looping forever.
            spill_round += 1
            W.require(spill_round <= 8, "exterior_budget",
                      "input-byte spill did not converge (batch %s, %d models still spilled)" %
                      (base_out.name, len(carry)))
            W.require(bool(keep), "exterior_budget",
                      "a single model exceeds the exporter input-byte budget: %s" % carry[0]["logical"])
            spill_out = base_out / f"spill-{spill_round:02}"
            spill_out.mkdir(parents=True, exist_ok=True)
            counts["spill_packages"] += 1
            pending.append((spill_out / "refr-list.txt", spill_out, carry))
    def freeze_actors(paths):
        freeze_paths(args, FREEZE_INDEX, root, paths)
        if args.profile_assets is None:
            exterior_actors.freeze_aliases(FREEZE_INDEX, root, paths,
                                      lambda members: freeze_paths(args, FREEZE_INDEX, root, members))
        return root

    actor_pins = exterior_actors.export(args, out, actor_rows, actors, freeze_actors)
    scene_pins.extend(actor_pins)
    summary['roster']['actors'] = actors
    for actor_pin in actor_pins:
        actor_counts = W.read_json(Path(actor_pin['path']))['counts']
        counts['batches'] += 1
        counts['bytes'] += actor_pin['bytes']
        for key in ('models', 'instances'):
            counts[key] += int(actor_counts.get(key, 0))
    counts["skipped"] = len(skipped)
    codes = {}
    for line in skipped:
        _logical, _, reason = str(line).partition(":")
        code = reason.partition(":")[0] or "unknown"
        codes[code] = codes.get(code, 0) + 1
    counts["skip_codes"] = dict(sorted(codes.items()))
    summary["package"] = counts
    print("package: %s" % json.dumps(counts), flush=True)
    if skipped:
        print("first skip: %s" % skipped[0][:200], flush=True)
    # The per-model skip ledger is the evidence for "the frame is missing a model": without it the
    # only trace is a count, and a missing landmark cannot be attributed to the exporter or to the
    # pack's own records.
    W.write_new_json(out / "skipped.json", {"schema": "bgs-scene-exterior-skips/v1",
                                            "count": len(skipped), "entries": skipped})

    # 4. Far LOD ring: one band per level through the ring-tile converter. The innermost band
    # borders the near block, so its footprint must be exactly the block's own bbox; every outer
    # band is cut outside the previous level's tile rectangle (`world_rect`), which is why the
    # bands are built in ascending level order.
    #
    # The ring and object LOD keep the profile as their source when the native decoders can read
    # the pack's own tiles. A pack whose LOD output uses an unqualified bound mode, or that
    # carries no ring tiles at all, would otherwise drop the whole frame: those two layers
    # degrade to the stock archives and say so, rather than failing or silently mixing sources.
    lod_materialize = profile_freeze
    if args.profile_assets is not None and args.ring_levels:
        supported, detail = profile_lod_probe(args, args.profile_assets, args.ring_levels[0])
        if supported is not True:
            lod_materialize = None
            args.force_stock_freeze = True
            stock_lod_index(args)
            summary['lod_degradation'] = {
                'ring': 'stock archives', 'object_lod': 'stock archives',
                'reason': 'profile LOD tiles are not readable by the native decoder; near terrain '
                          'pages and objects still come from the profile',
                'detail': detail}
            print('lod: degrading to stock archives (%s)' % str(detail)[:200], flush=True)
    t = stamp()
    near_footprint = [args.grid_min[0] * 4096.0, (args.grid_max[0] + 1) * 4096.0,
                      args.grid_min[1] * 4096.0, (args.grid_max[1] + 1) * 4096.0]
    bands, outer_rect, ring_summary = [], near_footprint, []
    tile_plan = plan_overview(args.grid_min,args.grid_max,map_bounds) if map_bounds else {}
    overview_manifests = {}
    if map_bounds:
        unmatched = set(block_grids(map_bounds[:2], map_bounds[2:])) - {tuple(c['grid']) for c in land['cells']}
        for level in reversed(args.ring_levels):
            requested = set(tile_plan[level]) | {(x//level*level,y//level*level) for x,y in unmatched}
            manifest = build_lod_level(args,out,root,FREEZE_INDEX,level,1,coords=sorted(requested),materialize=lod_materialize)
            have = {tuple(map(int,row['tile'].split('.')[-2:])) for row in manifest.get('tiles',[])}
            unmatched = {(x,y) for x,y in unmatched if (x//level*level,y//level*level) not in have}
            overview_manifests[level] = manifest
            print('overview LOD%d: %d/%d BTR admitted, %d uncovered cells remain' % (level,len(have),len(requested),len(unmatched)),flush=True)
    cover_levels = []
    for band_index, level in enumerate(args.ring_levels):
        # Every band keeps a one-tile margin: its tiles must extend past the footprint they are
        # cut outside of, or a band whose tiles exactly fill their own footprint clips away
        # entirely and draws nothing.
        manifest = overview_manifests.get(level) or build_lod_level(args, out, root, FREEZE_INDEX, level, 1, materialize=lod_materialize)
        rectangle = manifest.get("world_rect") or []
        if map_bounds:
            coords = tile_plan[level]
            rectangle = [min(x for x,y in coords)*4096.,(max(x for x,y in coords)+level)*4096.,
                         min(y for x,y in coords)*4096.,(max(y for x,y in coords)+level)*4096.]
        if not rect_contains(rectangle, outer_rect):
            raise SystemExit("level %d covers %r, which does not contain the band footprint %r"
                             % (level, rectangle, outer_rect))
        bands.append({"level": level, "footprint": [float(value) for value in outer_rect],
                      "tiles": manifest.get("tiles") or [],
                      "textures": manifest.get("textures") or [], "world_rect": rectangle})
        ring_summary.append({"level": level, "tiles": len(manifest.get("tiles") or []),
                             "textures": len(manifest.get("textures") or []),
                             "skipped": len(manifest.get("skipped") or []),
                             "cell_rect": manifest.get("cell_rect")})
        if map_bounds:
            cover_levels.append(dict(level=level, coords=[list(map(int,x['tile'].split('.')[-2:])) for x in bands[-1]['tiles']]))
        outer_rect = [float(value) for value in rectangle]
    timings["lod_ring_ms"] = 1000*(stamp()-t)
    summary["lod_ring"] = ring_summary
    print("lod ring: %s" % json.dumps(ring_summary), flush=True)

    # 5. The job config.
    centre_x = ((args.grid_min[0] + args.grid_max[0] + 1) / 2.0) * 4096.0
    centre_y = ((args.grid_min[1] + args.grid_max[1] + 1) / 2.0) * 4096.0
    eye = args.eye or [centre_x - 2400.0, 1100.0, -(centre_y + 2400.0)]
    look_at = args.look_at or [centre_x, 0.0, -centre_y]
    job = {
        "schema": "bgs-scene-exterior-view/v1",
        "land": pin(out / "land.json"),
        **({"package": scene_pins[0]} if len(scene_pins) == 1 else ({"packages": scene_pins} if scene_pins else {})),
        "terrain_pages": pin(page_table),
        "resolution": {"width": 1280, "height": 720},
        "device": {"kind": "hardware"},
        "device_name": os.environ.get("BGS_SCENE_DEVICE_NAME", "NVIDIA GeForce RTX 4090"),
        "frames_per_pose": 6,
        "ground_objects": True,
        "terrain_page_size": 128,
        "poses": [{"id": args.worldspace_name, "camera": {
            "eye": [round(value, 3) for value in eye],
            "look_at": [round(value, 3) for value in look_at],
            "up": [0.0, 1.0, 0.0], "fov": args.fov}}],
    }
    if bands:
        job["lod_ring"] = {"levels": bands}
    if water_pin is not None:
        job["water_planes"] = water_pin
    if map_bounds:
        coverage = overview_coverage(map_bounds,cover_levels,{tuple(c['grid']) for c in land['cells']})
        render_bounds = overview_render_bounds(cover_levels,{tuple(c['grid']) for c in land['cells']})
        job['world_overview'] = dict(cell_bounds=map_bounds, render_cell_bounds=render_bounds, asset_envelope=coverage)
        summary['world_overview'] = job['world_overview']
        job['poses'] = overview_cameras(render_bounds,args.grid_min,args.grid_max)
    if args.grass:
        import exterior_grass
        def freeze_grass(paths):
            created,_ = freeze_paths(args,FREEZE_INDEX,root,paths)
            if created:
                W.cell_asset_mirror(root,mirror)
        def export_grass(models):
            grass_work = out/'grass-build'
            grass_work.mkdir()
            roster = grass_work/'refr-list.txt'
            W.write_cell_refr_list(roster,[dict(refr=key,logical=path,translation=[0.,0.,0.],angles=[0.,0.,0.],scale=1.)
                                          for key,path in models], {}, 'radians')
            try:
                scene,_=export_package(args,out,grass_work,root,mirror,roster,out/'source-manifest.json')
            except (W.WorkerError, ValueError, SystemExit) as error:
                return {"export_error":str(error)[:600]}
            return pin(scene)
        job['grass'] = exterior_grass.build(args,out,land,water,freeze_grass,export_grass)
    if weather_doc is not None:
        import exterior_weather
        def freeze_weather(paths):
            created,_ = freeze_paths(args,FREEZE_INDEX,root,paths)
            return created
        weather_started = stamp()
        job['weather'] = exterior_weather.build(out,root,weather_doc,freeze_weather)
        timings["weather_build_ms"] = 1000*(stamp()-weather_started)
        summary["weather"] = job['weather']
    if args.object_lod and bands:
        import exterior_object_lod as BTO
        if map_bounds:
            selection, bounds = tile_plan, map_bounds
        else:
            selection = BTO.local_plan([b['world_rect'] for b in bands],
                [*args.grid_min,*args.grid_max], tuple(b['level'] for b in bands))
            bounds = BTO.inclusive_bounds(outer_rect)
        job['object_lod'] = BTO.build(args,out,root,FREEZE_INDEX,selection,bounds,local=not map_bounds,materialize=lod_materialize)
        summary['object_lod'] = job['object_lod']
        import exterior_tree_lod as trees
        tree = trees.build(args,out,root,bounds,[*args.grid_min,*args.grid_max],
                           lambda paths: freeze_paths(args,FREEZE_INDEX,root,paths),overview=bool(map_bounds))
        if tree:
            job['tree_lod'] = tree
    (out / "job.json").write_text(json.dumps(job, indent=1), encoding="utf-8")
    summary["job"] = str(out / "job.json")
    if args.profile_assets:
        rows = args.profile_assets.rows
        summary['asset_resolutions'] = dict(requested=len(rows),
            materialized=sum(bool(r.get('materialized')) for r in rows.values()),
            mod_winners=sum(bool(r.get('winner')) and r['winner']['mod'] != '<game data>' for r in rows.values()))
        W.write_atomic_json(out / 'asset-winners.json', {'source': args.asset_source, 'sources': list(rows.values())})
    (out / "build.json").write_text(json.dumps(summary, indent=1), encoding="utf-8")
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
