"""Enumerate projected loose files.

Hidden-file convention: any subdirectory whose name ends with `.mohidden`
(MO2's hide-this-folder marker) is skipped, including its descendants.

Mod-root metadata exclusion: `meta.ini` at the immediate mod-root level is
MO2 mod metadata, NOT a game asset. MO2's USVFS does not overlay it into
the game directory. We skip it here so every mod's `meta.ini` does not
appear as a phantom conflict against every other mod's `meta.ini`. A
nested `meta.ini` (e.g. inside `Data/`) IS a real asset and is kept.

Archive treatment: `.ba2` / `.bsa` files at the mod-root level are projected
by MO2's USVFS into `Data/<archive_name>.{ba2,bsa}` just like any other
file. We treat them as projected loose paths so that two mods shipping
the same archive name (e.g. two replacers of `Foo.ba2`) produce a clean
file-to-file conflict on the archive path itself — the higher-priority
mod's archive wins, the other is hidden. We deliberately do NOT open
the archive to enumerate its members; that's a separate, opt-in
analysis the conflict-preview substrate is not asked to do today.
"""

from __future__ import annotations

import os
from collections.abc import Iterator
from pathlib import Path

from .archives.ba2 import BA2Archive
from .archives.bsa import BSAArchive
from .types import Mod


def enumerate_projected_loose_paths(mod: Mod, *, directories: dict[str, int] | None = None) -> list[str]:
    """Return normalized paths; optionally retain nested directory stamps for invalidation."""
    if not mod.root.exists():
        return []
    return list(_walk_visible_files(mod.root, '', directories, projected=True))


def enumerate_data_loose_paths(root: Path, directories: dict[str, int]) -> list[str]:
    """Physical Data is not a mod; retain all files and stamp its nested directories."""
    return list(_walk_visible_files(root, '', directories, projected=False))


def enumerate_archive_member_paths(archive_path: Path) -> list[str]:
    suffix = archive_path.suffix.lower()
    if suffix == ".ba2":
        return BA2Archive.open(archive_path).list_member_names()
    if suffix == ".bsa":
        return BSAArchive.open(archive_path).list_member_names()
    return []


def _walk_visible_files(current: Path | str, prefix: str, directories: dict[str, int] | None,
                        *, projected: bool) -> Iterator[str]:
    """Walk loose-file content under `current`, applying mod-root filters
    only at the immediate `mod_root` level (not at recursive sub-levels).

    Mod-root `.ba2`/`.bsa` archives ARE yielded — they're projected by
    USVFS into Data/ as files. The conflict engine treats them as
    file-to-file conflicts (same archive name from two mods = collision)
    without opening them.
    """
    # Windows already supplies type and timestamps during enumeration. Avoid two
    # extra opens per file on a mod volume with hundreds of thousands of entries.
    with os.scandir(current) as entries:
        children = sorted(entries, key=lambda e: os.path.normcase(e.name))
    for child in children:
        name = child.name.lower()
        if child.is_dir():
            if (projected and name.endswith('.mohidden')) or (not projected and child.is_symlink()):
                continue
            relative = prefix + child.name
            if directories is not None:
                # On NTFS the parent listing can lag a nested write. Read the
                # directory itself, just as warm validation does; never stat each file.
                directories[relative] = os.stat(child.path).st_mtime_ns
            yield from _walk_visible_files(child.path, relative + '/', directories, projected=projected)
        elif child.is_file() and (not projected or prefix or name != 'meta.ini'):
            yield (prefix + name).lower()
