"""Disk cache for the resolver's two expensive scans.

Cold resolution on the Classic pack costs ~30 s: walking 522 mod directories and
listing every member of 107 BSA/BA2 archives through `bgs-archive`. Both are stable
between runs, so they are cached and revalidated cheaply:

- the profile signature (modlist.txt / plugins.txt / game INIs: SHA-256 + stat)
  controls reuse of mod projections; archive precedence is always recomputed;
- a mod is re-scanned when its root or any visible subdirectory changes (adding
  or deleting a nested override does not change the root directory mtime);
- each archive table is keyed by file ID, size, mtime and change time. Verify the
  individual frozen members rather than hashing gigabytes of unused archive data.

The cache is a single JSON document per (instance root, profile) inside the caller's
`--cache-dir`. It is a pure accelerator: deleting it, or failing to parse it, simply
falls back to the cold path.
"""

from __future__ import annotations

import gzip
import hashlib
import json
import os
import tempfile
import zlib
from collections.abc import Iterable
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

from .bgs_archive import ArchiveExecutableUnavailable, BgsArchiveReader, archive_stamp
from .mod_enumerator import enumerate_data_loose_paths, enumerate_projected_loose_paths
from .profile import MO2Profile

CACHE_VERSION = 2
_PROFILE_FILES = (
    "modlist.txt",
    "plugins.txt",
    "Skyrim.ini",
    "SkyrimCustom.ini",
    "Fallout4.ini",
    "Fallout4Custom.ini",
    "Fallout.ini",
    "FalloutCustom.ini",
    "Starfield.ini",
    "StarfieldCustom.ini",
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
    loose_seconds: float = 0.0
    archive_seconds: float = 0.0


def cache_file_for(cache_dir: Path, root: Path, profile_dir: Path) -> Path:
    key = hashlib.sha256(f"{str(root).lower()}|{str(profile_dir).lower()}".encode()).hexdigest()[:16]
    return Path(cache_dir) / f"mo2-assets-index-{key}.json"


def _stat_tuple(path: Path) -> list[int] | None:
    try:
        stat = path.stat()
    except OSError:
        return None
    return [stat.st_size, stat.st_mtime_ns]


def _profile_signature(profile_dir: Path) -> dict[str, object]:
    signature: dict[str, object] = {}
    for name in _PROFILE_FILES:
        path = profile_dir / name
        stamp = _stat_tuple(path)
        signature[name] = [stamp, hashlib.sha256(path.read_bytes()).hexdigest()] if stamp else None
    return signature


def _directories_unchanged(root: Path, directories: dict[str, int]) -> bool:
    try:
        return all((root / path).stat().st_mtime_ns == stamp for path, stamp in directories.items())
    except OSError:
        return False


# A corrupt compressed cache must not expand without bound. Oversized indices
# are not required for correctness; they can be rebuilt from local providers.
_MAX_INDEX_BYTES = 256 * 1024 * 1024


def load_index(cache_dir: Path | None, root: Path, profile_dir: Path, *, compact: bool = False) -> dict | None:
    if cache_dir is None:
        return None
    path = cache_file_for(cache_dir, root, profile_dir)
    try:
        if compact:
            with gzip.open(path.with_suffix('.json.gz'), 'rb') as stream:
                raw = stream.read(_MAX_INDEX_BYTES + 1)
            if len(raw) > _MAX_INDEX_BYTES:
                return None
            payload = json.loads(raw)
        else:
            payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, EOFError, zlib.error, json.JSONDecodeError, UnicodeDecodeError):
        return None
    if not isinstance(payload, dict) or payload.get("version") != CACHE_VERSION:
        return None
    return payload


def save_index(cache_dir: Path | None, root: Path, profile_dir: Path, payload: dict,
               *, compact: bool = False) -> float:
    if cache_dir is None:
        return 0.0
    import time

    started = time.monotonic()
    path = cache_file_for(cache_dir, root, profile_dir)
    raw = json.dumps(payload, separators=(',', ':')).encode('utf-8')
    if compact:
        if len(raw) > _MAX_INDEX_BYTES:
            return 0.0
        path = path.with_suffix('.json.gz')
        raw = gzip.compress(raw, compresslevel=1, mtime=0)
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile('wb', dir=path.parent, delete=False) as stream:
        temp = Path(stream.name)
        try:
            stream.write(raw)
        except BaseException:
            stream.close()
            temp.unlink(missing_ok=True)
            raise
    try:
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)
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
        directories: dict[str, int] = {}
        if (
            not force
            and cached is not None
            and cached.get('root') == str(mod.root)
            and cached.get("priority") == mod.priority
            and cached.get("root_stat") == root_stat
            and isinstance(cached.get("files"), list)
            and isinstance(cached.get('directories'), dict)
            and _directories_unchanged(mod.root, cached['directories'])
        ):
            files, directories = cached['files'], cached['directories']
            result.stats.mods_reused += 1
        else:
            files = enumerate_projected_loose_paths(mod, directories=directories)
            result.stats.mods_rescanned += 1
        mod_state[key] = {'root': str(mod.root), 'priority': mod.priority, 'root_stat': root_stat,
                          'directories': directories, 'files': files}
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
        if (
            not force
            and cached is not None
            and cached.get('root') == str(root_path)
            and cached.get("priority") == priority
            and cached.get("root_stat") == root_stat
            and isinstance(cached.get("files"), list)
            and isinstance(cached.get('directories'), dict)
            and _directories_unchanged(root_path, cached['directories'])
        ):
            files, directories = cached['files'], cached['directories']
            result.stats.mods_reused += 1
        else:
            directories = {}
            files = enumerate_data_loose_paths(root_path, directories)
            result.stats.mods_rescanned += 1
        mod_state[name] = {'root': str(root_path), 'priority': priority, 'root_stat': root_stat,
                           'directories': directories, 'files': files}
        for relative in files:
            result.loose_index.setdefault(relative, []).append((name, priority, root_path / relative))

    index_started = time.monotonic()
    result.stats.loose_seconds = index_started - started
    # Rank is recomputed from the current profile. Physical archive directories
    # remain valid across a change in priority if the archive itself is unchanged.
    cached_archives = (reuse or {}).get('archives', {})
    archive_state: dict[str, dict] = {}

    def index_archive(source: tuple[str, Path]) -> tuple[str, dict, bool]:
        name, path = source
        key = str(path).lower()
        try:
            stamp = list(archive_stamp(path))
        except OSError:
            stamp = None
        cached = cached_archives.get(key) if isinstance(cached_archives, dict) else None
        if (not force and stamp and isinstance(cached, dict) and cached.get('stat') == stamp
                and isinstance(cached.get('members'), dict) and isinstance(cached.get('spellings'), dict)
                and cached.get('count') == len(cached['members'])
                and cached.get('spelling_count') == len(cached['spellings'])):
            if hasattr(reader, 'seed_spellings'):
                reader.seed_spellings(path, stamp, cached['spellings'])
            return key, cached, True
        try:
            rows = reader.list_members(path)
        except ArchiveExecutableUnavailable:
            raise
        except Exception:  # A transient read failure must not poison the next run.
            return key, {'members': {}}, False
        members = {member.path: member.size for member in rows}
        spellings = {m.path: m.original_path for m in rows if m.original_path and m.original_path != m.path}
        return key, {'name': name, 'stat': stamp, 'members': members, 'spellings': spellings,
                     'count': len(members), 'spelling_count': len(spellings)}, False

    # Keep index publication in load order even when small and large BA2s finish out of order.
    with ThreadPoolExecutor(max_workers=4) as pool:
        for key, entry, reused in pool.map(index_archive, archives):
            if reused:
                result.stats.archives_reused += 1
            else:
                result.stats.archives_relisted += 1
            if 'stat' in entry:
                archive_state[key] = entry
            result.members[key] = entry['members']
    result.stats.archive_seconds = time.monotonic() - index_started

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
