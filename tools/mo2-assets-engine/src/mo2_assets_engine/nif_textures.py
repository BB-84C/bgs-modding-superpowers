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

_DDS_IN_BYTES = re.compile(rb"[ -~]{4,260}?\.dds", re.IGNORECASE)
_PATH_PREFIX = "textures"
# A NIF string can carry a stray leading character from the surrounding length
# prefix; keep only the part starting at `textures` (case-insensitive).
_TEXTURES_MARKER = re.compile(r"textures[\\/]", re.IGNORECASE)


def extract_texture_paths(nif_path: Path) -> list[str]:
    """Return the normalized DDS paths a NIF references, in first-seen order."""
    data = Path(nif_path).read_bytes()
    return extract_texture_paths_from_bytes(data)


def extract_texture_paths_from_bytes(data: bytes) -> list[str]:
    seen: dict[str, None] = {}
    for match in _DDS_IN_BYTES.finditer(data):
        raw = match.group(0).decode("ascii", errors="ignore")
        marker = _TEXTURES_MARKER.search(raw)
        if marker is None:
            continue
        candidate = raw[marker.start() :].strip()
        if not candidate.lower().endswith(".dds"):
            continue
        logical = normalize_logical_path(candidate)
        if not logical.startswith(f"{_PATH_PREFIX}/"):
            continue
        seen.setdefault(logical, None)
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
