"""Disk cache for the resolver's two expensive scans.

Cold resolution on the Classic pack costs ~30 s: walking 522 mod directories and
listing every member of 107 BSA/BA2 archives through `bgs-archive`. Both are stable
between runs, so they are cached and revalidated cheaply:

- the profile signature (modlist.txt / plugins.txt / game INIs: size + mtime) must
  match, otherwise the whole cache is rebuilt;
- each mod is re-scanned only when its directory mtime changed (a mod gaining or
  losing files touches its directory; enabling/disabling it changes modlist.txt);
- each archive is re-listed only when its file size or mtime changed. Archives are
  large (gigabytes) so hashing them every run is not an option; size+mtime is the
  same evidence MO2 itself uses to notice a changed download.

The cache is a single JSON document per (instance root, profile) inside the caller's
`--cache-dir`. It is a pure accelerator: deleting it, or failing to parse it, simply
falls back to the cold path.
"""

from __future__ import annotations

import hashlib
import json
import os
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Iterable

from .bgs_archive import ArchiveExecutableUnavailable, ArchiveMember, BgsArchiveReader
from .mod_enumerator import enumerate_projected_loose_paths
from .profile import MO2Profile

CACHE_VERSION = 1
_PROFILE_FILES = (
    "modlist.txt",
    "plugins.txt",
    "Skyrim.ini",
    "SkyrimCustom.ini",
    "Fallout4.ini",
    "Fallout4Custom.ini",
    "Fallout.ini",
    "FalloutCustom.ini",
)


@dataclass
class CacheStats:
    hit: bool = False
    profile_changed: bool = False
    mods_rescanned: int = 0
    mods_reused: int = 0
    archives_relisted: int = 0
    archives_reused: int = 0
    load_seconds: float = 0.0
    save_seconds: float = 0.0


def cache_file_for(cache_dir: Path, root: Path, profile_dir: Path) -> Path:
    key = hashlib.sha256(f"{str(root).lower()}|{str(profile_dir).lower()}".encode()).hexdigest()[:16]
    return Path(cache_dir) / f"mo2-assets-index-{key}.json"


def _stat_tuple(path: Path) -> list[int] | None:
    try:
        stat = path.stat()
    except OSError:
        return None
    return [stat.st_size, stat.st_mtime_ns]


def _profile_signature(profile_dir: Path) -> dict[str, list[int] | None]:
    return {name: _stat_tuple(profile_dir / name) for name in _PROFILE_FILES}


def load_index(cache_dir: Path | None, root: Path, profile_dir: Path) -> dict | None:
    if cache_dir is None:
        return None
    path = cache_file_for(cache_dir, root, profile_dir)
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return None
    if not isinstance(payload, dict) or payload.get("version") != CACHE_VERSION:
        return None
    return payload


def save_index(cache_dir: Path | None, root: Path, profile_dir: Path, payload: dict) -> float:
    if cache_dir is None:
        return 0.0
    import time

    started = time.monotonic()
    path = cache_file_for(cache_dir, root, profile_dir)
    path.parent.mkdir(parents=True, exist_ok=True)
    temp = path.with_suffix(".json.tmp")
    temp.write_text(json.dumps(payload, separators=(",", ":")), encoding="utf-8")
    os.replace(temp, path)
    return time.monotonic() - started


@dataclass
class RebuiltIndex:
    loose_index: dict[str, list[tuple[str, int, Path]]] = field(default_factory=dict)
    members: dict[str, dict[str, int | None]] = field(default_factory=dict)
    stats: CacheStats = field(default_factory=CacheStats)
    payload: dict = field(default_factory=dict)


def rebuild_index(
    *,
    root: Path,
    profile_dir: Path,
    profile: MO2Profile,
    archives: Iterable[tuple[str, Path]],
    extra_roots: Iterable[tuple[str, int, Path]] = (),
    reader: BgsArchiveReader,
    cache_dir: Path | None,
    reuse: dict | None = None,
    force: bool = False,
) -> RebuiltIndex:
    """Build (or refresh) the loose + archive-member index, reusing what is unchanged."""
    import time

    started = time.monotonic()
    result = RebuiltIndex()
    signature = _profile_signature(profile_dir)
    signature_ok = (
        not force
        and reuse is not None
        and reuse.get("profile_signature") == signature
    )
    result.stats.hit = reuse is not None
    result.stats.profile_changed = not signature_ok

    cached_mods: dict[str, dict] = {}
    if signature_ok and isinstance(reuse.get("mods"), dict):
        cached_mods = reuse["mods"]  # type: ignore[index]

    mod_state: dict[str, dict] = {}
    for mod in profile.enabled_mods:
        root_stat = _stat_tuple(mod.root)
        key = mod.name
        cached = cached_mods.get(key)
        files: list[str]
        if (
            not force
            and cached is not None
            and cached.get("priority") == mod.priority
            and cached.get("root_stat") == root_stat
            and isinstance(cached.get("files"), list)
        ):
            files = cached["files"]  # type: ignore[assignment]
            result.stats.mods_reused += 1
        else:
            files = enumerate_projected_loose_paths(mod)
            result.stats.mods_rescanned += 1
        mod_state[key] = {"priority": mod.priority, "root_stat": root_stat, "files": files}
        for relative in files:
            result.loose_index.setdefault(relative, []).append(
                (mod.name, mod.priority, mod.root / relative)
            )

    # The game's own Data directory is a real loose-file provider too: `.esm`,
    # `.esp`, `interface/*.swf`, ... live there and mods must be able to override
    # them. It is modelled as a pseudo-mod with priority -1 so every mod wins.
    for name, priority, root_path in extra_roots:
        root_stat = _stat_tuple(root_path)
        cached = cached_mods.get(name)
        files: list[str]
        if (
            not force
            and cached is not None
            and cached.get("priority") == priority
            and cached.get("root_stat") == root_stat
            and isinstance(cached.get("files"), list)
        ):
            files = cached["files"]  # type: ignore[assignment]
            result.stats.mods_reused += 1
        else:
            files = [
                path.relative_to(root_path).as_posix().lower()
                for path in sorted(root_path.rglob("*"))
                if path.is_file()
            ]
            result.stats.mods_rescanned += 1
        mod_state[name] = {"priority": priority, "root_stat": root_stat, "files": files}
        for relative in files:
            result.loose_index.setdefault(relative, []).append((name, priority, root_path / relative))

    cached_archives: dict[str, dict] = {}
    if signature_ok and isinstance(reuse.get("archives"), dict):
        cached_archives = reuse["archives"]  # type: ignore[index]

    archive_state: dict[str, dict] = {}
    for name, archive_path in archives:
        key = str(archive_path).lower()
        stat = _stat_tuple(archive_path)
        cached = cached_archives.get(key)
        members: dict[str, int | None]
        if (
            not force
            and cached is not None
            and cached.get("stat") == stat
            and isinstance(cached.get("members"), dict)
        ):
            members = cached["members"]  # type: ignore[assignment]
            result.stats.archives_reused += 1
        else:
            try:
                members = {member.path: member.size for member in reader.list_members(archive_path)}
            except ArchiveExecutableUnavailable:
                raise
            except Exception:  # noqa: BLE001 - an unreadable archive contributes nothing
                members = {}
            result.stats.archives_relisted += 1
        archive_state[key] = {"name": name, "stat": stat, "members": members}
        result.members[key] = members

    result.payload = {
        "version": CACHE_VERSION,
        "profile_signature": signature,
        "mods": mod_state,
        "archives": archive_state,
        "built_at": time.time(),
    }
    result.stats.load_seconds = time.monotonic() - started
    return result


def member_index_from_cache(reuse: dict | None) -> dict[str, dict[str, int | None]]:
    if not reuse or not isinstance(reuse.get("archives"), dict):
        return {}
    members: dict[str, dict[str, int | None]] = {}
    for key, entry in reuse["archives"].items():
        if isinstance(entry, dict) and isinstance(entry.get("members"), dict):
            members[key] = entry["members"]
    return members
