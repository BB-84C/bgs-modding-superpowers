"""Extract texture paths referenced by a NIF model file.

The scene exporter asks the resolver for the model NIFs of a cell; those NIFs point
at DDS textures, which the resolver must also materialize or the renderer sees a
model without its surfaces. Parsing the whole NIF block graph is the renderer's job
(`bgs-scene`); here we only need the texture references, and every Bethesda NIF
generation stores them as plain path strings (`textures\\...\\foo.dds`) inside
`BSShaderTextureSet` / `NiSourceTexture` records.

So the extractor reads the file once and picks out printable `.dds` path strings,
which is version independent (TES4/FO4/Starfield NIF versions store the same strings
even though their block layouts differ). A caller that needs the material semantics
reads the NIF through the renderer's parser instead.
"""

from __future__ import annotations

import re
from pathlib import Path

from .bgs_archive import normalize_logical_path

_ASSET_IN_BYTES = re.compile(rb"[ -~]{4,260}?\.(dds|bgsm|bgem|mat)", re.IGNORECASE)
_PATH_PREFIX = "textures"
_MATERIAL_PREFIXES = ("materials/",)
# A record string can carry a stray leading character from the surrounding length
# prefix; keep only the part starting at the expected root directory.
_TEXTURES_MARKER = re.compile(r"textures[\\/]", re.IGNORECASE)
_MATERIAL_MARKER = re.compile(r"materials[\\/]", re.IGNORECASE)
_MATERIAL_SUFFIXES = (".bgsm", ".bgem", ".mat")


def extract_texture_paths(nif_path: Path) -> list[str]:
    """Return the normalized DDS paths a NIF references, in first-seen order."""
    data = Path(nif_path).read_bytes()
    return extract_texture_paths_from_bytes(data)


def extract_texture_paths_from_bytes(data: bytes) -> list[str]:
    return _extract_by_kind(data, _TEXTURES_MARKER, (".dds",), _PATH_PREFIX)


def extract_material_paths_from_bytes(data: bytes) -> list[str]:
    """Material files a model references (`.bgsm` / `.bgem` / `.mat`).

    Fallout 4 models carry a `materials\\\\...\\\\foo.bgsm` reference instead of texture
    slots; Skyrim models can also reference `.mat`-style materials in newer versions,
    and Starfield's `.mat` files are JSON keyed by GUID.
    """
    return _extract_by_kind(data, _MATERIAL_MARKER, _MATERIAL_SUFFIXES, "materials")


def extract_material_paths(path: Path) -> list[str]:
    return extract_material_paths_from_bytes(Path(path).read_bytes())


def extract_asset_paths_from_bytes(data: bytes) -> dict[str, list[str]]:
    """Everything a model or material file references, split by kind."""
    return {
        "textures": extract_texture_paths_from_bytes(data),
        "materials": extract_material_paths_from_bytes(data),
    }


def _extract_by_kind(
    data: bytes,
    marker: re.Pattern[str],
    suffixes: tuple[str, ...],
    required_prefix: str,
) -> list[str]:
    seen: dict[str, None] = {}
    for match in _ASSET_IN_BYTES.finditer(data):
        raw = match.group(0).decode("ascii", errors="ignore")
        found = marker.search(raw)
        if found is None:
            continue
        candidate = raw[found.start() :].strip()
        lowered = candidate.lower()
        suffix = next((item for item in suffixes if lowered.endswith(item)), None)
        if suffix is None:
            continue
        if not lowered.startswith(required_prefix):
            continue
        seen.setdefault(normalize_logical_path(candidate), None)
    return list(seen)


def extract_textures_from_files(nif_paths: list[Path]) -> dict[str, list[str]]:
    """Map each NIF to the DDS paths it references (skipping unreadable files)."""
    result: dict[str, list[str]] = {}
    for nif_path in nif_paths:
        try:
            result[str(nif_path)] = extract_texture_paths(nif_path)
        except OSError:
            result[str(nif_path)] = []
    return result
