# -*- coding: utf-8 -*-
"""Build the placed-object and terrain surface scene of a Starfield exterior worldspace.

Inputs (all explicit; nothing about a particular machine is baked in):
  --refs     JSON {"refs": [{formID, base, pos[3], rotation[3], xscl}]}  reference placements
  --bases    JSON {"bases": {formID: {sig, edid, modl}}}                 static base records
  --data     absolute path to the game's Data directory (BSA/BA2 live here)
  --cli      absolute path to bgs-scene.exe            (default: $BGS_SCENE_BIN)
  --archive  path to bgs-archive                      (default: BGS_ARCHIVE_EXE, BGS_ARCHIVE_BIN, or PATH)
  --work     working directory for the extraction cache and the emitted scene
             (default: $BGS_EXTERIOR_WORK or ./exterior-work)

Per base (distinct MODL), dual path:
  A) preferred: product `inspect-diagnostic-scene` walks the NIF root graph and reports one
     draw per (geometry_block, mesh_slot) with `source_transform` =
     serialized_root * retained_ancestor_locals * geometry_local, plus the mesh logical path.
     Extracted .mesh files are supplied on demand by re-running the command after a
     `missing_asset` refusal. Instance matrix = placement_matrix * source_transform.
  B) fallback: `inspect-lit-object` only resolves the mesh logical paths; the instance
     matrix is the REFR pose alone. Counted in the census.

Every base also gets its base colour from the same material projection: a `*_color.dds` when the
material binds one, or the material's own Layer0 tint when the product admitted it as a
constant-colour surface, or -- when the product refuses the material twice over and no colour page
exists in any archive -- a stand-in constant read off the material's own authored file name, which
the scene package marks as such instead of silently painting white.

Matrix conventions (both verified against the product's own arithmetic):
  placement_matrix  = row-major hybrid: 3x3 TRANSPOSED, translation in the last column
  source_transform  = row-major, column vectors: 3x3 as-is, translation in the last column
  world = placement * source_transform   (the product's own `matrix_convention` string)

Outputs under --work
  scene/meshes.json      {meshLogical: {bin, vertices, triangles, texture|color}}
  scene/mesh_<id>.bin    <u32 vcount><u32 tcount><f32 xyz...><f32 uv...><u32 idx...>  (Godot axes)
  scene/instances.json   [{mesh, refr, base, matrix16}]
  census.json            coverage + failure classification
  terrain_assets/        written by starfield_exterior_terrain.py (LTEX -> CDB -> DDS)

  python -X utf8 -I -B starfield_exterior_build.py --refs refs.json --bases bases.json --data D:\...\Data --all --all-extent
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATA = Path(os.environ.get("BGS_STARFIELD_DATA", "")) if os.environ.get("BGS_STARFIELD_DATA") else None
CLI = Path(os.environ.get("BGS_SCENE_BIN", "")) if os.environ.get("BGS_SCENE_BIN") else None
REF_MATH = HERE / "starfield_ref_math.py"
ARCHIVES = ["Starfield - MeshesPatch.ba2", "Starfield - Meshes01.ba2", "Starfield - Meshes02.ba2",
            "Starfield - Materials.ba2"]
CDB = "materials/materialsbeta.cdb"
# Textures live in BTDX v3 / DX10 archives, which only the repository tool reads.
BGS_ARCHIVE = Path(os.environ.get("BGS_ARCHIVE_EXE") or os.environ.get("BGS_ARCHIVE_BIN") or "bgs-archive")
TEXTURE_ARCHIVES = [
    "Starfield - Textures01.ba2", "Starfield - Textures02.ba2", "Starfield - Textures03.ba2",
    "Starfield - Textures04.ba2", "Starfield - Textures05.ba2", "Starfield - Textures06.ba2",
    "Starfield - Textures07.ba2", "Starfield - Textures08.ba2", "Starfield - Textures09.ba2",
    "Starfield - Textures10.ba2", "Starfield - Textures11.ba2",
    "Starfield - TexturesPatch01.ba2", "Starfield - TexturesPatch02.ba2",
    "Starfield - Terrain01.ba2", "Starfield - Terrain02.ba2", "Starfield - Terrain03.ba2",
    "Starfield - Terrain04.ba2", "Starfield - TerrainPatch.ba2",
    "Starfield - GeneratedTextures.ba2", "ShatteredSpace - Textures.ba2",
]
WORK = Path(os.environ.get("BGS_EXTERIOR_WORK", "exterior-work")).resolve()
FROZEN = WORK / "frozen"
LIT_CACHE = WORK / "lit_object_cache.json"
_LIT: dict[str, dict] = {}
DRAWS_CACHE = WORK / "scene_draws_cache.json"
_DRAWS: dict[str, list] = {}
_TEXTURE_INDEX: dict[str, str] = {}
_TEX_BY_STEM: dict[str, list[str]] = {}
_TEXTURE_INDEX_FILE = WORK / "texture_index.json"
# Parallel shards share one extraction cache; a private staging dir per process keeps
# bgs-archive from writing over a file another shard is reading (see `_place_staged`).
_STAGING = WORK / "tmp" / ("stage%d" % os.getpid())

sys.path.insert(0, str(HERE))
from scene_asset_freeze import resolve_archive_executable  # noqa: E402

# The mesh/material archives are read through bgs-archive like every other archive in this repo;
# no second BA2 reader is vendored beside this script.


def configure(args) -> None:
    """Apply the command line over the environment defaults, before any work happens."""
    global DATA, CLI, BGS_ARCHIVE, WORK, FROZEN, LIT_CACHE, DRAWS_CACHE, TEXTURE_INDEX_FILE, _STAGING
    if args.data:
        DATA = Path(args.data)
    if args.cli:
        CLI = Path(args.cli)
    BGS_ARCHIVE = Path(resolve_archive_executable(args.archive or BGS_ARCHIVE))
    if args.work:
        WORK = Path(args.work).resolve()
        FROZEN = WORK / "frozen"
        LIT_CACHE = WORK / "lit_object_cache.json"
        DRAWS_CACHE = WORK / "scene_draws_cache.json"
        TEXTURE_INDEX_FILE = WORK / "texture_index.json"
        _STAGING = WORK / "tmp" / ("stage%d" % os.getpid())
    missing = [name for name, value in (("--data/BGS_STARFIELD_DATA", DATA),
                                       ("--cli/BGS_SCENE_BIN", CLI)) if value is None]
    if missing:
        raise SystemExit("missing required input: %s" % ", ".join(missing))
    if not DATA.is_dir():
        raise SystemExit("game Data directory not found: %s" % DATA)
    if not CLI.exists():
        raise SystemExit("bgs-scene binary not found: %s" % CLI)

def _atomic_write(path: Path, data: bytes, attempts: int = 8) -> None:
    """Unique temp name + rename: parallel shards never observe a half-written file.

    On Windows the rename loses with WinError 5 while another shard's child process is reading
    the same target, so it is retried; if a sibling has already produced the file, that counts
    as success because the bytes derive from the same archive entry.
    """
    tmp = path.with_name("%s.tmp%d" % (path.name, os.getpid()))
    tmp.parent.mkdir(parents=True, exist_ok=True)
    tmp.write_bytes(data)
    for attempt in range(attempts):
        try:
            os.replace(tmp, path)
            return
        except OSError:
            if attempt == attempts - 1:
                if path.exists():
                    try:
                        tmp.unlink()
                    except OSError:
                        pass
                    return
                raise
            time.sleep(0.15 * (attempt + 1))


def _read_json(path: Path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def _place_staged(staging: Path) -> int:
    """Move whatever bgs-archive wrote into the shared cache, atomically, without overwriting.

    Two shards can resolve the same texture at the same time; `os.replace` then loses against a
    reader holding the file open (WinError 5). Placement is cache warming, so a lost race is
    simply counted as "not placed" instead of killing the shard.
    """
    placed = 0
    if not staging.exists():
        return 0
    for f in staging.rglob("*"):
        if not f.is_file():
            continue
        dest = FROZEN / f.relative_to(staging)
        if dest.exists():
            continue
        try:
            dest.parent.mkdir(parents=True, exist_ok=True)
            os.replace(f, dest)
            placed += 1
        except OSError:
            continue
    return placed


def _archive_extract(archive_name: str, logical_filter: str) -> int:
    """One bgs-archive extraction through a private staging dir, then atomic placement."""
    if _STAGING.exists():
        import shutil as _sh
        _sh.rmtree(_STAGING, ignore_errors=True)
    _STAGING.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(BGS_ARCHIVE), "--json", "extract", str(DATA / archive_name),
                    "--out", str(_STAGING), "--filter", logical_filter],
                   capture_output=True, text=True, encoding="utf-8", errors="replace")
    return _place_staged(_STAGING)


def texture_index() -> dict[str, str]:
    if _TEXTURE_INDEX:
        return _TEXTURE_INDEX
    cached = _read_json(_TEXTURE_INDEX_FILE)
    if cached:
        _TEXTURE_INDEX.update(cached)
        return _TEXTURE_INDEX
    for name in TEXTURE_ARCHIVES:
        path = DATA / name
        if not path.exists():
            continue
        p = subprocess.run([str(BGS_ARCHIVE), "--json", "list", str(path)],
                           capture_output=True, text=True, encoding="utf-8", errors="replace")
        text = (p.stdout or "").strip()
        if not text:
            continue
        try:
            out = json.loads(text)
        except json.JSONDecodeError:
            continue
        for row in out.get("data") or []:
            _TEXTURE_INDEX.setdefault(row["path"].lower(), name)
    _atomic_write(_TEXTURE_INDEX_FILE, json.dumps(_TEXTURE_INDEX).encode("utf-8"))
    return _TEXTURE_INDEX


def extract_texture(logical: str) -> Path | None:
    dest = FROZEN / logical
    if dest.exists():
        return dest
    name = texture_index().get(logical.lower())
    if name is None:
        return None
    _archive_extract(name, logical)
    return dest if dest.exists() else None


def extract_new(logical: str) -> bool:
    """True only when this call actually put a new file on disk (an existing file is not news)."""
    if (FROZEN / logical).exists():
        return False
    return extract(logical) is not None


_DIR_DONE: set[str] = set()


def _extract_family(logical: str) -> int:
    """Extract every file sharing this texture's stem in one archive call; return new file count."""
    directory = os.path.dirname(logical).lower()
    stem = os.path.basename(logical).lower().rsplit("_", 1)[0]
    key = directory + "/" + stem
    if key in _DIR_DONE:
        return 0
    archive = texture_index().get(logical.lower())
    if archive is None:
        return 0
    _DIR_DONE.add(key)
    return _archive_extract(archive, key + "_*")


def extract_texture_dir(logical: str) -> bool:
    """Extract every file sharing this texture's stem in one archive call (batched, narrow).

    Returns whether *this* logical path is on disk: a family that was already extracted earlier
    can still be missing this particular member, and reporting success for it would make the
    refusal-retry loop ask for the same absent file until its budget runs out.
    """
    _extract_family(logical)
    return (FROZEN / logical).exists()


def supply(logical: str) -> int:
    """Satisfy one refused asset path; return how many new files appeared (0 = nothing to add)."""
    if (FROZEN / logical).exists():
        return 0
    if logical.lower().endswith(".dds"):
        added = _extract_family(logical)
        if added == 0 and not (FROZEN / logical).exists() and extract_texture(logical) is not None:
            added = 1
        return added
    return 1 if extract(logical) is not None else 0

def textures_by_stem() -> dict[str, list[str]]:
    """basename -> every logical path carrying that stem, built once from the archive index."""
    if _TEX_BY_STEM:
        return _TEX_BY_STEM
    for logical in texture_index():
        base = os.path.basename(logical)
        if not base.endswith(".dds"):
            continue
        stem = base.rsplit("_", 1)[0] if "_" in base else base.rsplit(".", 1)[0]
        _TEX_BY_STEM.setdefault(stem, []).append(logical)
    return _TEX_BY_STEM


def preload_material_assets(stem: str) -> int:
    """Extract every texture the material stem can reference, in one archive pass per file.

    The projection refuses one missing file at a time; supplying the whole stem family up front
    turns that into a single call per base instead of a round trip per texture.
    """
    if not stem:
        return 0
    paths = textures_by_stem().get(stem.lower(), [])
    got = 0
    for logical in paths[:24]:
        if extract_texture(logical) is not None:
            got += 1
    return got

MEMBER_INDEX_FILE = WORK / "archive_members.json"
_MEMBER_INDEX: dict[str, str] = {}


def member_index() -> dict[str, str]:
    """Logical path -> archive name, from one listing per archive, cached in the work dir.

    Spawning one gs-archive extract per candidate archive costs up to len(ARCHIVES)
    processes for every single mesh; the listing turns that into exactly one."""
    if _MEMBER_INDEX:
        return _MEMBER_INDEX
    cached = _read_json(MEMBER_INDEX_FILE)
    if cached:
        _MEMBER_INDEX.update(cached)
        return _MEMBER_INDEX
    for name in ARCHIVES:
        path = DATA / name
        if not path.exists():
            continue
        p = subprocess.run([str(BGS_ARCHIVE), "--json", "list", str(path)],
                           capture_output=True, text=True, encoding="utf-8", errors="replace")
        text = (p.stdout or "").strip()
        if not text:
            continue
        try:
            listed = json.loads(text.splitlines()[-1])
        except ValueError:
            continue
        payload = listed.get("data") or []
        rows = payload.get("members") or [] if isinstance(payload, dict) else payload
        for row in rows:
            member = str(row.get("path") or row.get("name") or "").lower()
            if member:
                # later archives win, so a patch archive overrides the base one
                _MEMBER_INDEX[member] = name
    if _MEMBER_INDEX:
        try:
            _atomic_write(MEMBER_INDEX_FILE, json.dumps(_MEMBER_INDEX).encode("utf-8"))
        except OSError:
            pass
    return _MEMBER_INDEX


def extract(logical: str) -> Path | None:
    """Put one logical file (mesh, material database) on disk through bgs-archive."""
    dest = FROZEN / logical
    if dest.exists():
        return dest
    known = member_index().get(logical.lower().replace("\\", "/"))
    if known is not None:
        _archive_extract(known, logical)
        if dest.exists():
            return dest
    for name in ARCHIVES:
        if not (DATA / name).exists():
            continue
        _archive_extract(name, logical)
        if dest.exists():
            return dest
    return None


def run_json(cmd: list[str]) -> dict:
    p = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    text = (p.stdout or "").strip()
    if not text:
        return {"ok": False, "error": {"code": "no_output", "message": (p.stderr or "")[:200]}}
    try:
        return json.loads(text.splitlines()[-1])
    except json.JSONDecodeError:
        return {"ok": False, "error": {"code": "bad_json", "message": text[:200]}}


def error_code(out: dict) -> str:
    err = out.get("error") or {}
    return ((err.get("context") or {}).get("cause") or {}).get("code") or err.get("code") or "unknown"


def resolve_scene(nif_logical: str) -> tuple[list[dict], str]:
    """Path A: one diagnostic-scene call per NIF gives every draw plus its matrix chain.

    `--model ... ROOT_BLOCK` names one footer/block root; a NIF whose geometry hangs off a
    different root reports zero draws, so the first few block indices are tried in order.
    """
    code = "unknown"
    for root in (0, 1, 2, 3, 5, 8):
        cmd = [str(CLI), "inspect-diagnostic-scene", "--game", "starfield", "--root", str(FROZEN),
               "--model", "M0", nif_logical, str(root),
               "--place", "I0", "M0", "0", "0", "0", "0", "0", "0", "1", "--json"]
        for _ in range(200):
            out = run_json(cmd)
            if out.get("ok"):
                draws = ((out.get("data") or {}).get("scene") or {}).get("draw_sources") or []
                rows = []
                for d in draws:
                    mesh = ((d.get("mesh_source") or {}).get("logical_path") or "")
                    if not mesh:
                        continue
                    rows.append({"mesh": mesh, "geometry_block": d.get("geometry_block"),
                                 "mesh_slot": d.get("mesh_slot"),
                                 "logical_material": d.get("logical_material"),
                                 "source_transform": [float(v) for v in d["source_transform"]]})
                if rows:
                    return rows, "ok"
                code = "no_draws"
                break
            code = error_code(out)
            ctx = (out.get("error") or {}).get("context") or {}
            needed = ctx.get("logical_mesh") or (ctx.get("cause") or {}).get("logical_path")
            if needed and str(needed).endswith(".mesh"):
                # Only a genuinely new file earns another CLI call; a refusal that survives its
                # own assets being on disk is a projection refusal, not a missing asset.
                if extract_new(str(needed)):
                    continue
                if not (FROZEN / str(needed)).exists():
                    return [], "mesh_missing"
            return [], code
    return [], code


def resolve_meshes_legacy(nif_logical: str) -> tuple[list[str], str]:
    """Path B: mesh logical paths only, from the product's lit-object diagnostic."""
    cdb = extract(CDB)
    if cdb is None:
        return [], "cdb_missing"
    out = run_json([str(CLI), "inspect-lit-object", "--game", "starfield", "--root", str(FROZEN),
                    "--input", nif_logical, "--cdb", str(cdb), "--root-block", "0", "--json"])
    if out.get("ok"):
        obj = out["data"].get("object") or {}
        meshes = sorted({s["logical_mesh"] for s in obj.get("surfaces", []) if s.get("logical_mesh")})
        return meshes, ("ok" if meshes else "no_draws")
    err = json.dumps(out)
    seen: list[str] = []
    marker = '"logical_mesh": "'
    pos = 0
    while True:
        i = err.find(marker, pos)
        if i < 0:
            break
        start = i + len(marker)
        end = err.find('"', start)
        value = err[start:end]
        if value and value not in seen:
            seen.append(value)
        pos = end
    if seen:
        return sorted(seen), "diagnostic"
    return [], error_code(out)


def prefetch_textures(modelled, bases) -> tuple[int, int]:
    """No separate prefetch pass: the projection names its texture per refusal, and the retry
    loop below extracts the whole owning directory in one bgs-archive call."""
    return 0, 0


def decode_mesh(path: Path) -> dict | None:
    out = run_json([str(CLI), "inspect-mesh", "--game", "starfield", "--mesh", str(path), "--json"])
    if not out.get("ok"):
        return None
    insp = out["data"]["inspection"]
    return {"positions": insp["positions"], "indices": insp["indices"], "uvs": insp.get("uvs") or []}


def _asset_paths(node, found: list[str]) -> list[str]:
    if isinstance(node, dict):
        for value in node.values():
            _asset_paths(value, found)
    elif isinstance(node, list):
        for value in node:
            _asset_paths(value, found)
    elif isinstance(node, str):
        low = node.lower()
        if low.endswith((".dds", ".mesh")) and node not in found:
            found.append(node)
    return found


MATERIAL_STRING = re.compile(rb"[Mm]aterials[\\/][A-Za-z0-9_\\/.\-]+\.mat")


def nif_material_paths(nif_path: Path) -> list[str]:
    """Material logical paths cited by a NIF, in file order, de-duplicated.

    The product's lit projection refuses layered/lit Starfield materials before it names a base
    map ('Layer0 tint operation is mathematically identity'), and its scene dump then reports no
    material. The NIF still cites the material, so a byte scan recovers the path that the
    material database can resolve to a colour page.
    """
    try:
        raw = nif_path.read_bytes()
    except OSError:
        return []
    found: list[str] = []
    for match in MATERIAL_STRING.findall(raw):
        text = match.decode("latin-1").replace("\\\\", "/")
        if text not in found:
            found.append(text)
    return found


def material_color_page(cdb: Path, material: str) -> tuple[str | None, str]:
    """Slot 0 colour page of one material, from the material database."""
    out = run_json([str(CLI), "inspect-material", "--game", "starfield", "--cdb", str(cdb),
                    "--material", material, "--json"])
    if not out.get("ok"):
        return None, error_code(out)
    derived = ((out.get("data") or {}).get("inspection") or {}).get("derived") or {}
    for row in derived.get("textures") or []:
        if int(row.get("slot", -1)) != 0:
            continue
        path = str(row.get("normalized_path") or "")
        if path.lower().endswith("_color.dds"):
            return path, "material_texture_set"
        return None, "material_slot0_not_color"
    return None, "material_no_textures"


_ALPHA_CACHE: dict[str, dict] = {}


def material_alpha(cdb: Path, material: str) -> dict:
    """Alpha cut-out settings of one material: HasOpacity, its threshold and the opacity page.

    Foliage materials carry `BSMaterial::AlphaSettingsComponent` with HasOpacity=true, an
    AlphaTestThreshold around 0.31 and an `_opacity.dds` in texture slot 2. Anything else has
    no cut-out.
    """
    out = run_json([str(CLI), "inspect-material", "--game", "starfield", "--cdb", str(cdb),
                    "--material", material, "--json"])
    if not out.get("ok"):
        return {}
    inspection = (out.get("data") or {}).get("inspection") or {}
    result: dict = {"alpha_test": False, "threshold": 0.5, "opacity": None, "normal": None}
    for obj in inspection.get("objects") or []:
        for comp in (obj.get("components") or []):
            if comp.get("class_name") != "BSMaterial::AlphaSettingsComponent":
                continue
            for field in ((comp.get("value") or {}).get("fields") or []):
                name = field.get("name")
                value = (field.get("value") or {}).get("value")
                if name == "HasOpacity" and value is True:
                    result["alpha_test"] = True
                elif name == "AlphaTestThreshold" and isinstance(value, (int, float)):
                    result["threshold"] = float(value)
    for row in ((inspection.get("derived") or {}).get("textures") or []):
        if int(row.get("slot", -1)) == 1:
            path = str(row.get("normalized_path") or "")
            if path.lower().endswith("_normal.dds"):
                result["normal"] = path
            continue
        if int(row.get("slot", -1)) == 2:
            path = str(row.get("normalized_path") or "")
            if path.lower().endswith("_opacity.dds"):
                result["opacity"] = path
                result["alpha_test"] = True
                break
    return result


def resolve_alpha_for(nif_logical: str) -> dict:
    """Cut-out settings for one NIF: first cited material that reports HasOpacity."""
    cached = _ALPHA_CACHE.get(nif_logical.lower())
    if cached is not None:
        return cached
    cdb = extract(CDB)
    nif = extract(nif_logical)
    if cdb is None or nif is None:
        return {}
    for material in prefer_own_material(nif_logical, nif_material_paths(nif))[:6]:
        alpha = material_alpha(cdb, material)
        if alpha.get("alpha_test"):
            _ALPHA_CACHE[nif_logical.lower()] = alpha
            return alpha
    _ALPHA_CACHE[nif_logical.lower()] = {}
    return {}


def prefer_own_material(nif_logical: str, materials: list[str]) -> list[str]:
    """Put the material named after the NIF first.

    A tree/prop NIF usually cites bark, leaf and decal materials; the one whose stem matches the
    model is the one the ref is about, so it must win over mere file order.
    """
    stem = os.path.basename(nif_logical).rsplit(".", 1)[0].lower()
    if not stem:
        return materials
    own = [m for m in materials if os.path.basename(m).rsplit(".", 1)[0].lower() == stem]
    return own + [m for m in materials if m not in own]


def guess_color_page(material: str) -> tuple[str | None, str]:
    """Colour page by name, for materials the database refuses.

    Rock materials come back as `unsupported_directory_metadata`, yet the page exists under the
    parallel textures path (`materials/landscape/rocks/sharp/RockSharpBoulder02.mat` ->
    `textures/landscape/rocks/sharp/rocksharpboulder02_color.dds`), so the texture index can
    settle it without touching the material database.
    """
    index = texture_index()
    if not index:
        return None, "texture_index_empty"
    path = material.replace("\\", "/").lower()
    if path.startswith("materials/"):
        path = "textures/" + path[len("materials/"):]
    directory, _, filename = path.rpartition("/")
    stem = filename.rsplit(".", 1)[0]
    exact = "%s/%s_color.dds" % (directory, stem)
    if exact in index:
        return exact, "texture_by_material_name"
    if stem.endswith("n") and "%s/%s_color.dds" % (directory, stem[:-1]) in index:
        return "%s/%s_color.dds" % (directory, stem[:-1]), "texture_by_material_name"
    return None, "texture_name_miss"


## Authored file names carry the colour word for the materials the product refuses (machine kits
## are `...TileGrey01`, `...TrimWhite01`), so a refused base still gets a colour that comes from
## the data rather than from a viewer default. Linear RGB: these multiply albedo under the sun.
NAME_TINTS = [
    ("white", [0.74, 0.74, 0.73]),
    ("grey", [0.30, 0.30, 0.31]),
    ("gray", [0.30, 0.30, 0.31]),
    ("black", [0.03, 0.03, 0.03]),
    ("red", [0.34, 0.03, 0.03]),
    ("orange", [0.44, 0.16, 0.02]),
    ("yellow", [0.52, 0.43, 0.05]),
    ("green", [0.05, 0.17, 0.05]),
    ("blue", [0.03, 0.07, 0.28]),
    ("cyan", [0.05, 0.24, 0.27]),
    ("brown", [0.15, 0.08, 0.04]),
    ("rust", [0.28, 0.10, 0.04]),
    ("chrome", [0.55, 0.56, 0.58]),
    ("metal", [0.30, 0.30, 0.32]),
]


def material_name_constant(material: str) -> list | None:
    """Constant colour named by a material's own authored file name.

    Two product refusals stand between these materials and their Layer0 tint: `inspect-material`
    answers `unsupported_selected_type` ("selected USER/controller semantics are not implemented",
    src/starfield_material/typed.cpp) and the lit projection refuses the NIF outright when it
    carries a `BSBind::DirectoryComponent`. No `_color` page exists in any archive either (checked
    against all twelve `Starfield - TexturesNN.ba2`), so the file name is the last authored
    evidence. Returning it as a stand-in -- labelled, counted, never silent -- is the honest
    degradation until the decoder learns the USER/controller path.
    """
    stem = os.path.basename(str(material).replace("\\", "/")).rsplit(".", 1)[0].lower()
    for token, tint in NAME_TINTS:
        if token in stem:
            return tint
    return None


## A surface with no colour page and no admitted Layer0 tint still needs a colour: dark neutral
## metal reads as a stand-in where white reads as a lighting bug.
STAND_IN_DEFAULT = [0.24, 0.24, 0.25]


def stand_in_constant(nif_logical: str) -> tuple[list | None, str]:
    """`(colour, material)` named by the first material of a NIF that carries a colour word.

    The diagnostic-scene projection that Path A uses reports no `logical_material`, so the NIF's
    own `.mat` strings are the only per-model material evidence here; the material database route
    in `resolve_material_color` has already failed by the time this is called. When no material
    carries a colour word the base still gets `STAND_IN_DEFAULT`, so no surface is left to the
    viewer's default white.
    """
    nif = extract(nif_logical)
    if nif is None:
        return None, ""
    materials = prefer_own_material(nif_logical, nif_material_paths(nif))[:6]
    for material in materials:
        tint = material_name_constant(material)
        if tint is not None:
            return tint, material
    if materials:
        return list(STAND_IN_DEFAULT), materials[0]
    return None, ""


def resolve_material_color(nif_logical: str) -> tuple[str | None, str]:
    """Fallback for materials the lit projection refuses: NIF material scan -> CDB slot 0."""
    cdb = extract(CDB)
    nif = extract(nif_logical)
    if cdb is None or nif is None:
        return None, "cdb_or_nif_missing"
    code = "material_scan_empty"
    materials = prefer_own_material(nif_logical, nif_material_paths(nif))[:6]
    for material in materials:
        color, code = material_color_page(cdb, material)
        if color:
            alpha = material_alpha(cdb, material)
            if alpha:
                _ALPHA_CACHE[nif_logical.lower()] = alpha
            return color, code
        # The database refused this material; a rock or trim page usually still exists by name.
        color, code = guess_color_page(material)
        if color:
            return color, code
    return None, code


def resolve_color_texture(nif_logical: str, material_stem: str = "") -> tuple[str | None, list | None, str]:
    """Base colour of one NIF, taken from the product's own lit-object projection.

    The projection loads every texture it cites, so a refusal names the next file it needs; those
    are supplied from the archive and the call is repeated. `required_files` then lists exactly the
    files the projection loaded. A material can load several `*_color.dds` (detail/grunge layers),
    so the base color is the one whose file stem matches the layer's material stem, with the first
    color file in load order as a counted fallback.

    Returns `(color_dds, constant_rgb, how)`. A surface the product admitted as a
    `constant_color_surface` has no DDS at all; its own Layer0 tint is the base colour, already in
    linear shader domain, and is returned as the constant so the renderer paints the real colour
    instead of a diagnostic stand-in.
    """
    cdb = extract(CDB)
    if cdb is None:
        return None, None, "cdb_missing"
    hit = _LIT.get(nif_logical.lower())
    if hit and (hit.get("color") or hit.get("constant")):
        return hit.get("color"), hit.get("constant"), hit.get("how", "cache")
    code = "unknown"

    def remember(color, how, constant=None):
        key = nif_logical.lower()
        _LIT[key] = {"color": color, "how": how}
        if constant is not None:
            _LIT[key]["constant"] = constant
        _atomic_write(LIT_CACHE, json.dumps(_LIT).encode("utf-8"))
        return color, constant, how

    for _ in range(24):
        out = run_json([str(CLI), "inspect-lit-object", "--game", "starfield", "--root", str(FROZEN),
                        "--input", nif_logical, "--cdb", str(cdb), "--root-block", "0", "--json"])
        if not out.get("ok"):
            code = error_code(out)
            added = sum(supply(logical) for logical in _asset_paths(out.get("error") or {}, []))
            if added:
                continue
            # The product refuses some layered/lit materials outright; the material database
            # still knows their base colour, so degrade to that instead of leaving the object grey.
            color, fallback = resolve_material_color(nif_logical)
            if color:
                return remember(color, fallback)
            return None, None, code
        base = ((out.get("data") or {}).get("asset") or {}).get("base") or {}
        meta = base.get("metadata") or {}
        files = [f.get("logical_path", "") for f in (base.get("required_files") or [])
                 if isinstance(f, dict)]
        colors = [f for f in files if f.lower().endswith("_color.dds")]

        def constant_color() -> list | None:
            """Layer0 linear tint of the first surface the product flagged as constant-coloured."""
            for surface in base.get("surfaces") or []:
                meta = (surface.get("material") or {}).get("metadata") or {}
                if not meta.get("constant_color_surface"):
                    continue
                tint = ((meta.get("color_transform") or {}).get("runtime_linear_tint")) or []
                if len(tint) >= 3:
                    return [round(float(tint[0]), 4), round(float(tint[1]), 4),
                            round(float(tint[2]), 4)]
            return None

        if not colors:
            const = constant_color()
            if const is not None:
                return remember(None, "constant_color_surface", const)
            return None, None, "no_color_texture"
        stems = [os.path.basename(str(r.get("logical_material", ""))).rsplit(".", 1)[0].lower()
                 for r in (meta.get("retained_requests") or [])]
        for stem in stems:
            if not stem:
                continue
            for candidate in colors:
                if os.path.basename(candidate).lower().startswith(stem):
                    return remember(candidate, "material_stem")
        return remember(colors[0], "first_color_file")
    return None, None, "asset_budget"


def godot_pos(v) -> tuple[float, float, float]:
    return (float(v[0]), float(v[2]), -float(v[1]))


def mul3(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


C = [[1, 0, 0], [0, 0, 1], [0, -1, 0]]
CT = [[C[j][i] for j in range(3)] for i in range(3)]


def refr_affine(m: list[float]):
    """placement_matrix hybrid layout -> (A 3x3 standard, t) in native axes."""
    a = [[m[0], m[4], m[8]], [m[1], m[5], m[9]], [m[2], m[6], m[10]]]
    t = [m[3], m[7], m[11]]
    return a, t


def std_affine(m: list[float]):
    """source_transform standard row-major column-vector layout -> (A, t)."""
    a = [[m[0], m[1], m[2]], [m[4], m[5], m[6]], [m[8], m[9], m[10]]]
    t = [m[3], m[7], m[11]]
    return a, t


def compose(pa, pt, ra, rt):
    a = mul3(pa, ra)
    t = [sum(pa[i][k] * rt[k] for k in range(3)) + pt[i] for i in range(3)]
    return a, t


def to_godot(a, t) -> list[float]:
    """(A, t) native -> hybrid Godot matrix array consumed by main.gd's Basis build."""
    rg = mul3(mul3(C, a), CT)
    tg = [sum(C[i][k] * t[k] for k in range(3)) for i in range(3)]
    return [rg[0][0], rg[0][1], rg[0][2], tg[0],
            rg[1][0], rg[1][1], rg[1][2], tg[1],
            rg[2][0], rg[2][1], rg[2][2], tg[2]]


def is_identity_affine(a, t) -> bool:
    for i in range(3):
        if abs(t[i]) > 1e-6:
            return False
        for j in range(3):
            if abs(a[i][j] - (1.0 if i == j else 0.0)) > 1e-6:
                return False
    return True


def write_bin(path: Path, verts: list[float], uvs: list[float], idx: list[int]) -> None:
    """<u32 vcount><u32 tcount><f32 xyz...><f32 uv...><u32 idx...> in Godot axes."""
    with path.open("wb") as f:
        f.write(struct.pack("<II", len(verts) // 3, len(idx) // 3))
        f.write(struct.pack("<%df" % len(verts), *verts))
        f.write(struct.pack("<%df" % len(uvs), *uvs))
        f.write(struct.pack("<%dI" % len(idx), *idx))


def recolour_scene(bases_path: Path) -> int:
    """Fill in base colours for an existing scene output, without re-parsing any geometry.

    The lit projection refuses some layered materials outright, so a full build leaves those
    meshes with no colour. The material database still knows their slot 0 page, so this pass
    resolves it, copies the DDS into scene/textures and rewrites meshes.json.
    """
    scene = WORK / "scene"
    meshes = _read_json(scene / "meshes.json") or {}
    base_draws = _read_json(scene / "base_draws.json") or {}
    bases_doc = _read_json(bases_path) or {}
    bases = bases_doc.get("bases") if isinstance(bases_doc.get("bases"), dict) else bases_doc
    if not meshes or not base_draws or not bases:
        print("recolour: scene output or bases file missing", flush=True)
        return 2
    texdir = scene / "textures"
    texdir.mkdir(parents=True, exist_ok=True)

    def copy_texture(logical: str) -> str | None:
        path = extract_texture(logical)
        if path is None:
            return None
        name = "tex_" + hashlib.sha256(logical.encode()).hexdigest()[:16] + ".dds"
        dest = texdir / name
        if not dest.exists():
            dest.write_bytes(path.read_bytes())
        return name

    recoloured = 0
    with_alpha = 0
    reasons: dict[str, int] = {}
    for base, draws in base_draws.items():
        rows = [d for d in draws if isinstance(d, dict)]
        plain = [d for d in rows
                 if not meshes.get(str(d.get("mesh")), {}).get("texture")
                 and not meshes.get(str(d.get("mesh")), {}).get("color")]
        if not plain:
            continue
        entry = bases.get(str(base)) or bases.get(base) or {}
        modl = str(entry.get("modl") or "").replace("\\\\", "/").lower()
        if not modl:
            reasons["no_model"] = reasons.get("no_model", 0) + 1
            continue
        if not modl.startswith("meshes/"):
            modl = "meshes/" + modl
        alpha = resolve_alpha_for(modl)
        normal_name = copy_texture(alpha["normal"]) if alpha.get("normal") else None
        if normal_name:
            for draw in rows:
                row = meshes.get(str(draw.get("mesh")))
                if row is not None:
                    row["normal"] = normal_name
        if alpha.get("alpha_test"):
            opacity_name = copy_texture(alpha["opacity"]) if alpha.get("opacity") else None
            for draw in rows:
                row = meshes.get(str(draw.get("mesh")))
                if row is None:
                    continue
                row["alpha_test"] = True
                row["alpha_threshold"] = float(alpha.get("threshold", 0.5))
                if opacity_name:
                    row["opacity"] = opacity_name
            with_alpha += 1
        if not plain:
            continue
        color, how = resolve_material_color(modl)
        if not color:
            reasons[how] = reasons.get(how, 0) + 1
            # No page anywhere: name the colour from the NIF's own cited material so the surface
            # is not left to the viewer's default white. Recorded as a stand-in, never as authored.
            stand_in, chosen = stand_in_constant(modl)
            if stand_in is not None:
                for draw in plain:
                    row = meshes.get(str(draw.get("mesh")))
                    if row is None:
                        continue
                    row["color"] = stand_in
                    row["color_source"] = "material_name_constant"
                    row["color_material"] = chosen
                recoloured += 1
            continue
        name = copy_texture(color)
        if not name:
            reasons["texture_extract_failed"] = reasons.get("texture_extract_failed", 0) + 1
            continue
        for draw in plain:
            row = meshes.get(str(draw.get("mesh")))
            if row is not None:
                row["texture"] = name
        recoloured += 1
    _atomic_write(scene / "meshes.json", json.dumps(meshes).encode("utf-8"))
    print(json.dumps({"recolouredBases": recoloured, "alphaCutBases": with_alpha,
                      "skipReasons": reasons}, indent=1), flush=True)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--refs", required=True, help="reference placement JSON")
    ap.add_argument("--bases", required=True, help="static base record JSON")
    ap.add_argument("--data", help="game Data directory (overrides $BGS_STARFIELD_DATA)")
    ap.add_argument("--cli", help="bgs-scene.exe (overrides $BGS_SCENE_BIN)")
    ap.add_argument("--archive", help="bgs-archive.exe (overrides $BGS_ARCHIVE_BIN)")
    ap.add_argument("--work", help="working/output directory (overrides $BGS_EXTERIOR_WORK)")
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--limit", type=int, default=0)
    ap.add_argument("--legacy-only", action="store_true")
    ap.add_argument("--all-extent", action="store_true", help="keep every reference of the 25 cells")
    ap.add_argument("--area", nargs=3, type=float, default=None,
                    metavar=("X", "Y", "R"), help="keep only refs within R of native (X, Y)")
    ap.add_argument("--shard", default=None, metavar="I/N",
                    help="process modelled[i::N] and write scene/shard<i> (run N of these in parallel)")
    ap.add_argument("--merge", type=int, default=0, metavar="N",
                    help="merge N shard dirs into scene/ (bins and textures deduped by name)")
    ap.add_argument("--prepare", action="store_true",
                    help="warm the shared cache once (CDB + texture index) before starting shards")
    ap.add_argument("--recolour", action="store_true",
                    help="re-resolve base colours for an existing scene/ output (no geometry work)")
    a = ap.parse_args()
    configure(a)
    if a.recolour:
        return recolour_scene(Path(a.bases))
    t0 = time.time()

    global LIT_CACHE
    if a.merge:
        return merge_shards(a.merge)
    if a.prepare:
        # Pay the fixed costs once: the 105 MB CDB extraction and the 20-archive list are both
        # far more expensive repeated inside six concurrent workers than once up front.
        print("  prepare: cdb=%s" % (extract(CDB) is not None), flush=True)
        print("  prepare: texture index %d entries in %.1fs" %
              (len(texture_index()), time.time() - t0), flush=True)
        print("  prepare: %d stems, %.1fs" % (len(textures_by_stem()), time.time() - t0), flush=True)
        return 0

    shard_index, shard_count = 0, 1
    if a.shard:
        try:
            shard_index, shard_count = (int(v) for v in a.shard.split("/"))
        except ValueError:
            raise SystemExit("--shard wants I/N, e.g. 0/6")
        if not 0 <= shard_index < shard_count:
            raise SystemExit("--shard index out of range")
        LIT_CACHE = WORK / ("lit_object_cache.shard%d.json" % shard_index)
        cached = _read_json(LIT_CACHE)
        if cached:
            _LIT.update(cached)
        print("  shard %d/%d: %d cached colour resolutions" % (shard_index, shard_count, len(_LIT)),
              flush=True)

    import importlib.util
    spec = importlib.util.spec_from_file_location("starfield_ref_math", REF_MATH)
    ref_math = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ref_math)

    refs = json.loads(Path(a.refs).read_text(encoding="utf-8"))["refs"]
    # The worldspace also carries orbiting/sky-box objects tens of kilometres up; they are not part
    # of an exterior ground view (one is a rock at z=100046). Anything beyond this shell is dropped
    # and counted, never silently kept.
    shell = float(os.environ.get("BGS_EXTERIOR_ABOVE_SHELL", "5000"))
    before_shell = len(refs)
    refs = [r for r in refs if abs(float((r.get("pos") or [0.0, 0.0, 0.0])[2])) <= shell]
    refs_outside_shell = before_shell - len(refs)
    bases = json.loads(Path(a.bases).read_text(encoding="utf-8"))["bases"]

    inside = [r for r in refs
              if -200.0 <= r["pos"][0] < 300.0 and -200.0 <= r["pos"][1] < 300.0]
    modelled = [r for r in inside if bases.get(r["base"], {}).get("modl")]
    if not a.all_extent:
        modelled = [r for r in modelled
                    if -60.0 <= r["pos"][0] <= 170.0 and -60.0 <= r["pos"][1] <= 140.0]
    # Only the bases inside the shot area are worth the texture round trip; the rest fall back
    # to the diagnostic shader and are counted. Keeps the pass bounded and the picture complete.
    TEXTURE_CENTRE = (55.0, 40.0)
    TEXTURE_RADIUS = 150.0
    if a.area:
        TEXTURE_CENTRE = (a.area[0], a.area[1])
        TEXTURE_RADIUS = a.area[2]
        modelled = [r for r in modelled
                    if (r["pos"][0] - TEXTURE_CENTRE[0]) ** 2 + (r["pos"][1] - TEXTURE_CENTRE[1]) ** 2
                    <= TEXTURE_RADIUS ** 2]
    textured_bases = {r["base"] for r in inside
                      if (r["pos"][0] - TEXTURE_CENTRE[0]) ** 2 + (r["pos"][1] - TEXTURE_CENTRE[1]) ** 2
                      <= TEXTURE_RADIUS ** 2}
    if a.limit:
        modelled = modelled[:a.limit]
    refs_total = len(modelled)
    if a.shard:
        modelled = modelled[shard_index::shard_count]
    if not a.merge and not a.recolour:
        print("  selection: refs=%d inside25=%d modelled=%d (bases with model=%d)" % (
            len(refs), len(inside), refs_total,
            sum(1 for v in bases.values() if isinstance(v, dict) and v.get("modl"))), flush=True)
        if refs_total < 5000:
            print("  WARNING: fewer modelled references than the 25 cells carry (%d); "
                  "check --bases is a full scan" % refs_total, flush=True)

    outdir = WORK / "scene"
    if a.shard:
        outdir = outdir / ("shard%d" % shard_index)
    outdir.mkdir(parents=True, exist_ok=True)
    import shutil
    shutil.rmtree(outdir / "textures", ignore_errors=True)
    for old in outdir.glob("*.bin"):
        old.unlink()
    for old in outdir.glob("*.json"):
        old.unlink()

    if not a.legacy_only:
        wanted, nstems = prefetch_textures(modelled, bases)
        print("  prefetch: %d texture paths over %d material stems, %d on disk" %
              (wanted, nstems, len(list(FROZEN.glob("textures/**/*.dds")))), flush=True)
    mesh_meta: dict[str, dict] = {}
    mesh_bins: dict[str, str] = {}
    instances = []
    failures: dict[str, int] = {}
    fail_examples: dict[str, list] = {}
    bases_done: dict[str, str] = {}
    base_draws: dict[str, list[dict]] = {}
    tris_total = 0
    draws_total = 0
    draws_identity = 0
    node_transform_bases = 0
    fallback_bases: list[str] = []
    pathA_failures: dict[str, int] = {}
    bases_with_texture = 0
    bases_with_constant = 0
    bases_with_stand_in = 0
    bases_with_alpha_cut = 0
    texture_skips: dict[str, int] = {}
    displacement_max = 0.0
    displaced_over_1 = 0
    last_print = 0.0

    def note_failure(reason: str, refr: str, base: str, extra: str = "") -> None:
        failures[reason] = failures.get(reason, 0) + 1
        fail_examples.setdefault(reason, [])
        if len(fail_examples[reason]) < 4:
            fail_examples[reason].append({"refr": refr, "base": base, "detail": extra})

    def ensure_mesh(logical: str) -> bool:
        if logical in mesh_meta:
            return True
        p = extract(logical)
        if p is None:
            return False
        dec = decode_mesh(p)
        if dec is None:
            return False
        verts: list[float] = []
        for pos in dec["positions"]:
            verts.extend(godot_pos(pos))
        uvs: list[float] = []
        for uv in dec["uvs"]:
            uvs.extend([float(uv[0]), float(uv[1])])
        if len(uvs) != len(verts) // 3 * 2:
            uvs = [0.0] * (len(verts) // 3 * 2)
        idx = [int(i) for i in dec["indices"]]
        name = hashlib.sha256(logical.encode()).hexdigest()[:16]
        write_bin(outdir / f"mesh_{name}.bin", verts, uvs, idx)
        mesh_meta[logical] = {"bin": f"mesh_{name}.bin", "vertices": len(verts) // 3,
                              "triangles": len(idx) // 3}
        mesh_bins[logical] = f"mesh_{name}.bin"
        return True

    tex_meta: dict[str, str] = {}

    def ensure_texture(logical: str) -> str | None:
        """Copy one base-color DDS into scene/textures so Godot can load it directly."""
        if logical in tex_meta:
            return tex_meta[logical]
        p = extract_texture(logical)
        if p is None:
            return None
        name = "tex_" + hashlib.sha256(logical.encode()).hexdigest()[:16] + ".dds"
        dest = outdir / "textures" / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(p.read_bytes())
        tex_meta[logical] = name
        return name

    for n, r in enumerate(modelled):
        base = r["base"]
        entry = bases[base]
        if base not in bases_done:
            nif = entry["modl"].replace("\\", "/").lower()
            if not nif.startswith("meshes/"):
                nif = "meshes/" + nif
            if extract(nif) is None:
                bases_done[base] = "nif_missing"
            else:
                draws: list[dict] = []
                how = "legacy_fallback"
                if not a.legacy_only:
                    rows, how = resolve_scene(nif)
                    for row in rows:
                        if ensure_mesh(row["mesh"]):
                            draws.append(row)
                        else:
                            how = "mesh_missing"
                if not draws:
                    pathA_failures[how] = pathA_failures.get(how, 0) + 1
                    meshes, legacy_how = resolve_meshes_legacy(nif)
                    draws = [{"mesh": m, "source_transform": None} for m in meshes]
                    how = "legacy_" + legacy_how
                    if draws:
                        fallback_bases.append(base)
                    for row in draws:
                        if not ensure_mesh(row["mesh"]):
                            draws = []
                            how = "mesh_missing"
                            break
                if draws:
                    base_draws[base] = draws
                    bases_done[base] = "ok"
                    stem = ""
                    if base in textured_bases:
                        stem = os.path.basename(str(draws[0].get("logical_material") or "")).rsplit(".", 1)[0].lower()
                    if base in textured_bases:
                        color, const_color, color_how = resolve_color_texture(nif, stem)
                    else:
                        color, const_color, color_how = None, None, "outside_shot_area"
                    tex_name = ensure_texture(color) if color else None
                    if tex_name:
                        for row in draws:
                            mesh_meta[row["mesh"]]["texture"] = tex_name
                        bases_with_texture += 1
                        alpha = _ALPHA_CACHE.get(nif.lower()) or {}
                        normal_name = ensure_texture(alpha["normal"]) if alpha.get("normal") else None
                        if normal_name:
                            for row in draws:
                                mesh_meta[row["mesh"]]["normal"] = normal_name
                        if alpha.get("alpha_test"):
                            opacity_name = ensure_texture(alpha["opacity"]) if alpha.get("opacity") else None
                            for row in draws:
                                row_meta = mesh_meta[row["mesh"]]
                                row_meta["alpha_test"] = True
                                row_meta["alpha_threshold"] = float(alpha.get("threshold", 0.5))
                                if opacity_name:
                                    row_meta["opacity"] = opacity_name
                            bases_with_alpha_cut += 1
                    elif const_color:
                        for row in draws:
                            mesh_meta[row["mesh"]]["color"] = const_color
                        bases_with_constant += 1
                    else:
                        texture_skips[color_how] = texture_skips.get(color_how, 0) + 1
                        # Neither a page nor an admitted Layer0 tint: name the colour from the
                        # NIF's own material so the surface does not fall back to the viewer's white.
                        stand_in, chosen = stand_in_constant(nif)
                        if stand_in is not None:
                            for row in draws:
                                row_meta = mesh_meta[row["mesh"]]
                                row_meta["color"] = stand_in
                                row_meta["color_source"] = "material_name_constant"
                                row_meta["color_material"] = chosen
                            bases_with_stand_in += 1
                    non_identity = False
                    for row in draws:
                        draws_total += 1
                        st = row["source_transform"]
                        if st is None or is_identity_affine(*std_affine(st)):
                            draws_identity += 1
                        else:
                            non_identity = True
                    if non_identity:
                        node_transform_bases += 1
                    for row in draws:
                        mesh_meta[row["mesh"]]["resolver"] = how
                else:
                    bases_done[base] = how
        status = bases_done[base]
        if status != "ok":
            note_failure(status, r["formID"], base)
            continue
        scale = float(r["xscl"]) if r["xscl"] is not None else 1.0
        m = ref_math.placement_matrix(r["pos"], r["rotation"], scale)
        pa, pt = refr_affine([float(v) for v in m])
        refr_only = to_godot(pa, pt)
        for row in base_draws.get(base, []):
            st = row["source_transform"]
            if st is None:
                gm = refr_only
            else:
                ra, rt = std_affine(st)
                gm = to_godot(*compose(pa, pt, ra, rt))
            shift = max(abs(gm[3] - refr_only[3]), abs(gm[7] - refr_only[7]),
                        abs(gm[11] - refr_only[11]))
            if shift > displacement_max:
                displacement_max = shift
            if shift > 1.0:
                displaced_over_1 += 1
            instances.append({"refr": r["formID"], "base": base, "mesh": row["mesh"],
                              "bin": mesh_bins[row["mesh"]], "matrix": gm})
            tris_total += mesh_meta[row["mesh"]]["triangles"]
        if (n + 1) % 120 == 0:
            (outdir / "meshes.json").write_text(json.dumps(mesh_meta, indent=1), encoding="utf-8")
            (outdir / "instances.json").write_text(json.dumps({"instances": instances}, indent=1), encoding="utf-8")
            print("  dump %d refs, %d instances, %d textured meshes, %.0fs" %
                  (n + 1, len(instances), sum(1 for m in mesh_meta.values() if m.get("texture")),
                   time.time() - t0), flush=True)
        if (n + 1) % 500 == 0:
            print("  %d/%d refs, %d instances, %d tris, %.0fs" %
                  (n + 1, len(modelled), len(instances), tris_total, time.time() - t0), flush=True)
        # A shard that dies must be visible as a stale log, so each one reports on a timer.
        now = time.time()
        if now - last_print >= 5.0:
            last_print = now
            print("  [shard %d/%d] ref %d/%d, %d bases ok, %d textured, %d instances, %.0fs" %
                  (shard_index, shard_count, n + 1, len(modelled),
                   sum(1 for v in bases_done.values() if v == "ok"), bases_with_texture,
                   len(instances), now - t0), flush=True)

    (outdir / "meshes.json").write_text(json.dumps(mesh_meta, indent=1), encoding="utf-8")
    (outdir / "instances.json").write_text(json.dumps({"instances": instances}, indent=1),
                                           encoding="utf-8")
    (outdir / "base_draws.json").write_text(json.dumps(base_draws, indent=1), encoding="utf-8")
    census = {
        "refsIn25Cells": len(inside),
        "refsOutsideVerticalShell": refs_outside_shell,
        "refsWithModelledBase": refs_total,
        "distinctBases": len({r["base"] for r in inside}),
        "distinctBasesWithModel": len({r["base"] for r in inside if bases.get(r["base"], {}).get("modl")}),
        "distinctMeshesDecoded": len(mesh_meta),
        "basesPlaced": sum(1 for v in bases_done.values() if v == "ok"),
        "geometryDraws": draws_total,
        "geometryDrawsIdentityTransform": draws_identity,
        "basesWithNonIdentityTransform": node_transform_bases,
        "basesOnLegacyFallback": len(fallback_bases),
        "pathAFailureReasons": pathA_failures,
        "basesWithColorTexture": bases_with_texture,
        "basesWithConstantColor": bases_with_constant,
        "basesWithMaterialNameConstant": bases_with_stand_in,
        "meshesWithConstantColor": sum(1 for m in mesh_meta.values() if m.get("color")),
        "meshesWithMaterialNameConstant": sum(1 for m in mesh_meta.values()
                                              if m.get("color_source") == "material_name_constant"),

        "meshesWithColorTexture": sum(1 for m in mesh_meta.values() if m.get("texture")),
        "basesWithAlphaCut": bases_with_alpha_cut,
        "meshesWithAlphaCut": sum(1 for m in mesh_meta.values() if m.get("alpha_test")),
        "colorTextureSkips": texture_skips,
        "instancesDisplacedOver1UnitByNodeChain": displaced_over_1,
        "maxDrawDisplacementFromRefrOnly": round(displacement_max, 3),
        "instancesPlaced": len(instances),
        "trianglesPlaced": tris_total,
        "refsNotPlaced": len(modelled) - len({i["refr"] for i in instances}),
        "failureReasons": failures,
        "failureExamples": fail_examples,
        "elapsedSeconds": round(time.time() - t0, 1),
    }
    if a.shard:
        (outdir / "census_part.json").write_text(json.dumps(census, indent=1), encoding="utf-8")
        print("  [shard %d/%d] DONE in %.0fs: %d instances, %d textured bases" %
              (shard_index, shard_count, time.time() - t0, len(instances), bases_with_texture),
              flush=True)
        return 0
    (WORK / "census.json").write_text(json.dumps(census, indent=1), encoding="utf-8")
    print(json.dumps(census, indent=1))
    return 0


# Aggregated shard census: structural counts are identical in every shard, the rest add up.
_CENSUS_MAX = {"refsIn25Cells", "refsWithModelledBase", "distinctBases", "distinctBasesWithModel",
               "elapsedSeconds"}
_CENSUS_DERIVED = {"distinctMeshesDecoded", "meshesWithColorTexture", "instancesPlaced",
                   "trianglesPlaced"}


def _merge_census(dst: dict, src: dict) -> None:
    for key, value in src.items():
        if key in _CENSUS_MAX:
            dst[key] = max(dst.get(key, 0), value)
        elif isinstance(value, dict):
            bucket = dst.setdefault(key, {})
            for k2, v2 in value.items():
                if isinstance(v2, list):
                    bucket.setdefault(k2, []).extend(v2)
                else:
                    bucket[k2] = bucket.get(k2, 0) + v2
        elif isinstance(value, list):
            dst.setdefault(key, []).extend(value)
        else:
            dst[key] = dst.get(key, 0) + value


def merge_shards(count: int) -> int:
    """Union the per-shard outputs into scene/: bins and textures dedupe by content hash name."""
    import shutil
    global _MERGE_T0
    _MERGE_T0 = time.time()
    t0 = _MERGE_T0
    scene = WORK / "scene"
    dirs = [scene / ("shard%d" % i) for i in range(count)]
    missing = [str(d) for d in dirs if not (d / "census_part.json").exists()]
    if missing:
        print("shard output missing, refusing to merge: %s" % ", ".join(missing), flush=True)
        return 2
    (scene / "textures").mkdir(parents=True, exist_ok=True)
    for old in list(scene.glob("*.bin")) + list(scene.glob("*.json")):
        old.unlink()
    meshes: dict[str, dict] = {}
    instances: list[dict] = []
    seen_inst: set[tuple] = set()
    base_draws: dict[str, list] = {}
    census: dict = {}
    moved_bins = moved_tex = 0
    for d in dirs:
        for f in sorted(d.glob("*.bin")):
            dest = scene / f.name
            if dest.exists():
                f.unlink()
            else:
                os.replace(f, dest)
                moved_bins += 1
        for f in sorted((d / "textures").glob("*.dds")) if (d / "textures").exists() else []:
            dest = scene / "textures" / f.name
            if dest.exists():
                f.unlink()
            else:
                os.replace(f, dest)
                moved_tex += 1
        for key, meta in (json.loads((d / "meshes.json").read_text(encoding="utf-8")) or {}).items():
            have = meshes.get(key)
            if have is None or ("texture" not in have and "texture" in meta):
                meshes[key] = meta
        for inst in json.loads((d / "instances.json").read_text(encoding="utf-8"))["instances"]:
            ident = (inst["refr"], inst["mesh"])
            if ident in seen_inst:
                continue
            seen_inst.add(ident)
            instances.append(inst)
        base_draws.update(json.loads((d / "base_draws.json").read_text(encoding="utf-8")))
        _merge_census(census, json.loads((d / "census_part.json").read_text(encoding="utf-8")))
    (scene / "meshes.json").write_text(json.dumps(meshes, indent=1), encoding="utf-8")
    (scene / "instances.json").write_text(json.dumps({"instances": instances}, indent=1),
                                          encoding="utf-8")
    (scene / "base_draws.json").write_text(json.dumps(base_draws, indent=1), encoding="utf-8")
    census["distinctMeshesDecoded"] = len(meshes)
    census["meshesWithColorTexture"] = sum(1 for m in meshes.values() if m.get("texture"))
    census["instancesPlaced"] = len(instances)
    census["trianglesPlaced"] = sum(meshes[i["mesh"]]["triangles"] for i in instances
                                    if i["mesh"] in meshes)
    census["refsNotPlaced"] = census.get("refsWithModelledBase", 0) - len({i["refr"] for i in instances})
    census["elapsedSeconds"] = max(round(time.time() - t0, 1), census.get("elapsedSeconds", 0))
    (WORK / "census.json").write_text(json.dumps(census, indent=1), encoding="utf-8")
    for d in dirs:
        shutil.rmtree(d, ignore_errors=True)
    print("  merged %d shards: %d bins, %d textures, %d meshes, %d instances, %d textured meshes" %
          (count, moved_bins, moved_tex, len(meshes), len(instances),
           census["meshesWithColorTexture"]), flush=True)
    print(json.dumps(census, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
