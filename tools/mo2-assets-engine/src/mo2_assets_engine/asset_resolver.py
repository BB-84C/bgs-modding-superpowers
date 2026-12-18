"""Resolve virtual Data paths to their winning provider, offline.

The rules mirror what the BGS engine actually loads, in this order:

1. Loose files always beat archive entries. Among loose files the enabled mod with
   the highest MO2 priority wins (MO2's modlist.txt top = highest).
2. Otherwise the file comes from an archive. Archives are ranked by load order:
   the archives listed in the profile's game INIs come first (in the order the INI
   lists them), then archives attached to enabled plugins by the runtime naming
   convention (`<Plugin>.bsa`, `<Plugin> - Textures.ba2`, ...) in plugin load
   order. Later == higher priority, which is how the engine layers archives.
3. A path contributed by nobody inside the instance is reported as missing; the
   caller can then decide whether the game itself would have it.

Archive members come from `bgs-archive` (`bgs_archive.BgsArchiveReader`), loose
files are only read, never modified. No MO2 process is required: everything is
derived from `ModOrganizer.ini`, `profiles/<name>/modlist.txt`, `plugins.txt` and
the profile's game INIs.
"""

from __future__ import annotations

import fnmatch
import hashlib
import os
import shutil
import tempfile
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field, replace
from pathlib import Path

from .archive_ini import IniArchiveLists, read_archive_lists
from .archive_order import Game, discover_archives_for_plugins
from .bgs_archive import BgsArchiveReader, archive_stamp, normalize_logical_path
from .index_cache import CacheStats, load_index, rebuild_index, save_index
from .instance import MO2Instance, read_instance
from .mod_enumerator import enumerate_projected_loose_paths
from .profile import MO2Profile, read_profile

_GAME_BY_NAME = {
    "skyrim special edition": Game.SKYRIM,
    "skyrim": Game.SKYRIM,
    "skyrim se": Game.SKYRIM,
    "skyrim ae": Game.SKYRIM,
    "skyrimvr": Game.SKYRIM,
    "fallout4": Game.FALLOUT4,
    "fallout 4": Game.FALLOUT4,
    "fallout4vr": Game.FALLOUT4,
    "fallout3": Game.FALLOUT3_FNV,
    "fallout new vegas": Game.FALLOUT3_FNV,
    "starfield": Game.STARFIELD,
}

_ARCHIVE_SUFFIXES = (".bsa", ".ba2")
_PROFILE_INIS = ("Skyrim.ini", "Fallout4.ini", "Fallout4Custom.ini", "Starfield.ini", "Fallout.ini")
_INI_ARCHIVE_NAMES = (
    "Skyrim.ini",
    "SkyrimCustom.ini",
    "Fallout4.ini",
    "Fallout4Custom.ini",
    "Fallout.ini",
    "FalloutCustom.ini",
    "StarfieldCustom.ini",
)
_GAME_DATA_LABEL = "<game data>"


class AssetResolutionError(RuntimeError):
    """The instance cannot be read, or resolution was asked for something impossible."""


@dataclass(frozen=True)
class ArchiveSource:
    """An archive the game would load, with the load-order rank it gets."""

    name: str
    path: Path
    source_mod: str
    rank: int
    origin: str  # "ini" | "plugin"


@dataclass(frozen=True)
class LooseCandidate:
    mod: str
    mod_priority: int
    path: Path


@dataclass(frozen=True)
class AssetWinner:
    kind: str  # "loose" | "archive"
    mod: str
    priority: dict[str, int | str]
    size: int | None = None
    loose_path: Path | None = None
    archive: str | None = None
    archive_path: Path | None = None
    entry: str | None = None

    def to_wire(self) -> dict[str, object]:
        payload: dict[str, object] = {"kind": self.kind, "mod": self.mod, "priority": self.priority}
        if self.size is not None:
            payload["size"] = self.size
        if self.kind == "loose" and self.loose_path is not None:
            payload["path"] = str(self.loose_path)
        if self.kind == "archive":
            payload["archive"] = self.archive
            payload["entry"] = self.entry
        return payload


@dataclass
class AssetResolution:
    logical: str
    winner: AssetWinner | None
    losers: list[dict[str, object]] = field(default_factory=list)
    materialized: str | None = None
    kept_existing: bool = False
    error: str | None = None
    sha256: str | None = None
    bytes: int | None = None
    frozen_root: dict[str, object] | None = None

    def finalize_hashes(self) -> None:
        """`bytes`/`sha256` describe the bytes a consumer would actually read."""
        if self.winner is not None and self.winner.size is not None:
            self.bytes = self.winner.size
        target: Path | None = None
        if self.materialized:
            target = Path(self.materialized)
        elif self.winner is not None and self.winner.kind == "loose" and self.winner.loose_path:
            target = self.winner.loose_path
        if target is not None and target.is_file():
            self.bytes = target.stat().st_size
            self.sha256 = _sha256_of(target)

    @property
    def resolved(self) -> bool:
        return self.winner is not None

    @property
    def conflict(self) -> bool:
        return self.winner is not None and bool(self.losers)

    def to_wire(self) -> dict[str, object]:
        payload: dict[str, object] = {
            "logical": self.logical,
            "winner": self.winner.to_wire() if self.winner else None,
            "losers": self.losers,
            "conflict": self.conflict,
        }
        size = self.bytes if self.bytes is not None else (self.winner.size if self.winner else None)
        if size is not None:
            payload["bytes"] = size
        if self.sha256 is not None:
            payload["sha256"] = self.sha256
        if self.materialized is not None:
            payload["materialized"] = self.materialized
        if self.kept_existing:
            payload["kept_existing"] = True
        if self.frozen_root is not None:
            payload["frozen_root"] = self.frozen_root
        if self.error is not None:
            payload["error"] = self.error
        return payload


def game_for_instance(instance: MO2Instance, override: str | None = None) -> Game:
    if override:
        return Game(override)
    name = (instance.game_name or "").strip().lower()
    if name in _GAME_BY_NAME:
        return _GAME_BY_NAME[name]
    for key, game in _GAME_BY_NAME.items():
        if name.startswith(key):
            return game
    raise AssetResolutionError(
        f"cannot infer the game for {instance.root} (gameName={instance.game_name!r}); pass --game"
    )


# `<game>.ini` is the live one, `<game>_Default.ini` is MO2's pristine copy of the
# game's defaults (present in a portable Stock Game even when the live INI is not).
_GAME_ROOT_INIS = ("Starfield.ini", "Fallout4.ini", "Skyrim.ini", "Fallout.ini")
_GAME_DEFAULT_INIS = (
    "Starfield_Default.ini",
    "Fallout4_Default.ini",
    "Skyrim_Default.ini",
    "Fallout_Default.ini",
)
# The game also loads `%USERPROFILE%\Documents\My Games\<game>\<game>.ini`; MO2 users
# often run with profile INIs only, so this is the last INI fallback when the install
# tree carries no archive list at all (e.g. the Classic `Default` profile).
_DOCUMENTS_GAME_DIRS = {
    "Skyrim Special Edition": "Skyrim Special Edition",
    "Skyrim": "Skyrim",
    "Fallout4": "Fallout4",
    "Fallout 4": "Fallout4",
    "Starfield": "Starfield",
}


def _documents_game_inis(game_name: str | None) -> list[Path]:
    if not game_name:
        return []
    folder = _DOCUMENTS_GAME_DIRS.get(game_name, game_name)
    base = Path.home() / "Documents" / "My Games" / folder
    return [base / f"{folder}.ini", base / f"{folder}Custom.ini"]


def read_profile_archive_lists(
    profile_dir: Path, game_path: Path | None = None, game_name: str | None = None
) -> IniArchiveLists:
    """Union the [Archive] archive lists this profile would load, in load order.

    Starfield is the reason this cannot be profile-only: its archive inventory lives
    in `<game>/Starfield.ini` (`SResourceArchiveList` for meshes/materials, and
    `sResourceIndexFileList` for the texture archives), while the MO2 profile's
    `StarfieldCustom.ini` only carries `[Archive]` switches. Game-root INIs therefore
    come first (vanilla archives, lowest rank), then the profile INIs (which list any
    override/patch archives a mod asked the user to register).
    """
    ini_paths: list[Path] = []
    if game_path is not None:
        for name in (*_GAME_ROOT_INIS, *_GAME_DEFAULT_INIS):
            candidate = game_path / name
            if candidate.exists():
                ini_paths.append(candidate)
    ini_paths.extend(profile_dir / name for name in _INI_ARCHIVE_NAMES if (profile_dir / name).exists())
    if not ini_paths:
        # Fall back to any *.ini in the profile that has an [Archive] section.
        ini_paths = sorted(profile_dir.glob("*.ini"))
    lists = read_archive_lists(ini_paths)
    if not lists.explicit_archives:
        # Nothing in the install tree or profile enumerated archives: consult the
        # game's own Documents INI before giving up. MO2 portable installs keep the
        # game INIs in the profile, so a bare profile (Classic `Default`) lands here.
        docs_lists = read_archive_lists(_documents_game_inis(game_name))
        if docs_lists.explicit_archives:
            return docs_lists
    return lists


@dataclass
class AssetResolver:
    instance: MO2Instance
    profile: MO2Profile
    game: Game
    archive_sources: list[ArchiveSource]
    loose_index: dict[str, list[LooseCandidate]]
    reader: BgsArchiveReader
    _member_cache: dict[str, dict[str, int | None]] = field(default_factory=dict)
    frozen_root: Path | None = None
    scratch_dir: Path | None = None
    cache_stats: CacheStats = field(default_factory=CacheStats)
    archive_probes: int = 0
    # Only a managed read-only scene snapshot may share extracted member bytes.
    member_store: Path | None = None
    members_reused: int = 0

    def compare_frozen_root(self, resolutions: list[AssetResolution]) -> None:
        """Annotate each resolution with whether a frozen root also provides the path."""
        if self.frozen_root is None:
            return
        for resolution in resolutions:
            candidate = self.frozen_root / resolution.logical
            if not candidate.is_file():
                resolution.frozen_root = {"present": False}
                continue
            resolution.frozen_root = {
                "present": True,
                "path": str(candidate),
                "bytes": candidate.stat().st_size,
                "sha256": _sha256_of(candidate),
                "matches_winner": bool(
                    resolution.sha256 and resolution.sha256 == _sha256_of(candidate)
                ),
            }

    # -- construction ---------------------------------------------------
    @classmethod
    def from_instance(
        cls,
        *,
        root: Path | str,
        profile: str | None = None,
        profile_dir: Path | None = None,
        game: str | None = None,
        reader: BgsArchiveReader | None = None,
        cache_dir: Path | None = None,
        use_cache: bool = True,
        compact_index: bool = False,
    ) -> AssetResolver:
        instance = read_instance(Path(root))
        resolved_profile_dir = Path(profile_dir) if profile_dir else instance.profile_dir(profile)
        if not resolved_profile_dir.exists():
            raise AssetResolutionError(f"profile directory does not exist: {resolved_profile_dir}")
        profile_state = read_profile(profile_dir=resolved_profile_dir, mods_root=instance.mods_root)
        engine_game = game_for_instance(instance, game)
        profile_state, archive_sources = _rank_archives(
            instance=instance,
            profile=profile_state,
            game=engine_game,
            ini_lists=read_profile_archive_lists(
                resolved_profile_dir, instance.game_path, instance.game_name
            ),
        )
        archive_reader = reader or BgsArchiveReader()
        reuse = load_index(cache_dir, instance.root, resolved_profile_dir, compact=compact_index) if use_cache else None
        rebuilt = rebuild_index(
            root=instance.root,
            profile_dir=resolved_profile_dir,
            profile=profile_state,
            archives=[(source.name, source.path) for source in archive_sources],
            extra_roots=_game_data_roots(instance),
            reader=archive_reader,
            cache_dir=cache_dir,
            reuse=reuse,
            force=not use_cache,
        )
        if cache_dir is not None and (not rebuilt.stats.hit or rebuilt.stats.mods_rescanned or rebuilt.stats.archives_relisted):
            rebuilt.stats.save_seconds = save_index(
                cache_dir, instance.root, resolved_profile_dir, rebuilt.payload, compact=compact_index
            )
        resolver = cls(
            instance=instance,
            profile=profile_state,
            game=engine_game,
            archive_sources=archive_sources,
            loose_index={
                logical: [
                    LooseCandidate(mod=mod_name, mod_priority=priority, path=path)
                    for mod_name, priority, path in candidates
                ]
                for logical, candidates in rebuilt.loose_index.items()
            },
            reader=archive_reader,
            cache_stats=rebuilt.stats,
        )
        resolver._member_cache = dict(rebuilt.members)
        resolver.scratch_dir = cache_dir or (instance.root / ".mo2-mcp" / "asset-scratch")
        return resolver

    # -- queries --------------------------------------------------------
    def loose_candidates(self, logical: str) -> list[LooseCandidate]:
        return self.loose_index.get(normalize_logical_path(logical), [])

    def archive_members(self, source: ArchiveSource) -> dict[str, int | None]:
        """Member logical path -> uncompressed size, cached per archive file."""
        key = str(source.path).lower()
        cached = self._member_cache.get(key)
        if cached is not None:
            return cached
        members = {member.path: member.size for member in self.reader.list_members(source.path)}
        self._member_cache[key] = members
        return members

    def resolve(self, logical_paths: list[str], *, collect_losers: bool = False) -> list[AssetResolution]:
        requested = [normalize_logical_path(path) for path in logical_paths]
        results: list[AssetResolution] = []
        # Highest rank first so the first archive that has the member wins.
        ranked = sorted(self.archive_sources, key=lambda source: source.rank, reverse=True)
        for logical in requested:
            resolution = AssetResolution(logical=logical, winner=None)
            loose = sorted(self.loose_candidates(logical), key=lambda candidate: candidate.mod_priority, reverse=True)
            if loose:
                best = loose[0]
                resolution.winner = AssetWinner(
                    kind="loose",
                    mod=best.mod,
                    priority={"mod_priority": best.mod_priority},
                    size=_size_of(best.path),
                    loose_path=best.path,
                )
                resolution.losers = [
                    {"kind": "loose", "mod": other.mod, "priority": {"mod_priority": other.mod_priority}}
                    for other in loose[1:]
                ]
            # A loose file wins independently of archive load order. A full
            # conflict chain must still include the archive members behind it.
            if not loose or collect_losers:
                for source in ranked:
                    self.archive_probes += 1
                    try:
                        members = self.archive_members(source)
                    except Exception as error:
                        resolution.error = f"{source.name}: {error}"
                        continue
                    if logical not in members:
                        continue
                    if resolution.winner is None:
                        resolution.winner = AssetWinner(
                            kind="archive",
                            mod=source.source_mod,
                            priority={"archive_rank": source.rank, "origin": source.origin},
                            size=members[logical],
                            archive=source.name,
                            archive_path=source.path,
                            entry=logical,
                        )
                        if not collect_losers:
                            break
                    else:
                        resolution.losers.append(
                            {
                                "kind": "archive",
                                "mod": source.source_mod,
                                "archive": source.name,
                                "priority": {"archive_rank": source.rank, "origin": source.origin},
                            }
                        )
            results.append(resolution)
        return results

# --- no-MO2 mode -------------------------------------------------------

    @classmethod
    def from_data_dir(
        cls,
        *,
        data_dir: Path | str,
        plugins_file: Path | str | None = None,
        game: str | None = None,
        reader: BgsArchiveReader | None = None,
        cache_dir: Path | None = None,
        use_cache: bool = True,
    ) -> AssetResolver:
        """Resolve straight from a game `Data` directory, with no MO2 instance.

        This is the "stock session" path: the game's own Data is the whole virtual
        file system. Archive order comes from the game INI lists when they exist
        (`<game root>/<game>.ini`, `<game>_Default.ini`, the Documents copy), then any
        plugin-named archives for the plugins named in `plugins_file`, and finally -
        when nothing enumerated them - every archive in Data sorted by name. Without
        an MO2 instance there is no mod layer, so every provider is `<game data>`.
        """
        data_path = Path(data_dir)
        if not data_path.is_dir():
            raise AssetResolutionError(f"Data directory does not exist: {data_path}")
        game_root = data_path.parent
        detected = game or _detect_game_from_data_dir(data_path)
        instance = _shim_instance(game_root, detected)
        engine_game = game_for_instance(instance, None)
        plugins = _read_plugins_file(Path(plugins_file)) if plugins_file else []
        profile = MO2Profile(
            profile_dir=data_path,
            mods_root=data_path,
            enabled_mods=[],
            enabled_plugins=plugins,
        )
        ini_lists = read_profile_archive_lists(data_path, game_root, detected)
        archive_sources = _rank_data_dir_archives(
            data_dir=data_path, game=engine_game, plugins=plugins, ini_lists=ini_lists
        )
        archive_reader = reader or BgsArchiveReader()
        rebuilt = rebuild_index(
            root=instance.root,
            profile_dir=data_path,
            profile=profile,
            archives=[(source.name, source.path) for source in archive_sources],
            # In this mode Data itself is the whole virtual file system, so its loose
            # files are providers too (`Skyrim.esm`, `interface/*.swf`, ...).
            extra_roots=[(_GAME_DATA_LABEL, -1, data_path)],
            reader=archive_reader,
            cache_dir=cache_dir,
            reuse=load_index(cache_dir, instance.root, data_path) if use_cache else None,
            force=not use_cache,
        )
        if cache_dir is not None and (
            not rebuilt.stats.hit or rebuilt.stats.mods_rescanned or rebuilt.stats.archives_relisted
        ):
            rebuilt.stats.save_seconds = save_index(cache_dir, instance.root, data_path, rebuilt.payload)
        resolver = cls(
            instance=instance,
            profile=profile,
            game=engine_game,
            archive_sources=archive_sources,
            loose_index={
                logical: [
                    LooseCandidate(mod=name, mod_priority=priority, path=path)
                    for name, priority, path in candidates
                ]
                for logical, candidates in rebuilt.loose_index.items()
            },
            reader=archive_reader,
            cache_stats=rebuilt.stats,
        )
        resolver._member_cache = dict(rebuilt.members)
        resolver.scratch_dir = cache_dir or (game_root / ".mo2-mcp" / "asset-scratch")
        return resolver

    def materialize(
        self,
        resolutions: list[AssetResolution],
        out_dir: Path,
        *,
        overwrite: bool = False,
    ) -> list[AssetResolution]:
        out_dir = Path(out_dir)
        out_dir.mkdir(parents=True, exist_ok=True)
        # One extraction process per bounded group of winning members, not per
        # file. Keep separate staging roots so a partial/malformed group cannot
        # overwrite another provider. Custom readers retain their single-file API.
        archives: dict[Path, list[AssetResolution]] = {}
        for resolution in resolutions:
            winner = resolution.winner
            if winner is None:
                continue
            destination = out_dir / resolution.logical
            resolution.kept_existing = False
            resolution.materialized = None
            resolution.sha256 = None
            if destination.exists() and not overwrite:
                resolution.kept_existing = True
                resolution.materialized = str(destination)
                continue
            destination.parent.mkdir(parents=True, exist_ok=True)
            if winner.kind == "loose" and winner.loose_path is not None:
                # Never open an existing destination for write: it may still
                # share its inode with an earlier read-only archive snapshot.
                with tempfile.TemporaryDirectory(dir=out_dir) as stage:
                    private = Path(stage) / 'loose'
                    shutil.copy2(winner.loose_path, private)
                    os.replace(private, destination)
                resolution.materialized = str(destination)
                continue
            if winner.archive_path is None or winner.entry is None:
                resolution.error = "archive winner without a source path"
                continue
            archives.setdefault(winner.archive_path, []).append(resolution)

        def publish(row: AssetResolution, path: Path) -> None:
            destination = out_dir / row.logical
            if overwrite or not destination.exists():
                os.replace(path, destination)
            row.materialized = str(destination)
            assert row.winner is not None
            row.winner = replace(row.winner, size=destination.stat().st_size)

        def extract(archive: Path, group: list[AssetResolution]) -> None:
            if len(group) > 1 and hasattr(self.reader, 'extract_members'):
                try:
                    with tempfile.TemporaryDirectory(dir=out_dir) as stage:
                        files = self.reader.extract_members(archive, [r.logical for r in group], Path(stage))
                        for row in group:
                            publish(row, files[row.logical])
                    return
                except Exception:  # A bad group must not hide its healthy neighbours.
                    pass
            for row in group:
                if row.materialized:
                    continue
                try:
                    with tempfile.TemporaryDirectory(dir=out_dir) as stage:
                        publish(row, self.reader.extract_member(archive, row.logical, Path(stage)))
                except Exception as error:
                    row.error = f'extract failed: {error}'

        store = self.member_store if not overwrite else None
        stored: dict[str, Path] = {}
        if store is not None:
            store.mkdir(parents=True, exist_ok=True)
            # Each immutable leaf is <source revision and path hash>.<output SHA-256>.
            # Do not trust old unpinned leaves or a file modified via an output link.
            stored = {p.stem: p for p in store.iterdir() if len(p.stem) == 64 and len(p.suffix) == 65}

        def freeze_archive(archive: Path, rows: list[AssetResolution]) -> int:
            reused = 0
            group: list[AssetResolution] = []
            length = 0
            entries: dict[str, str] = {}
            if store is not None:
                # Re-evaluate precedence first: a new loose winner must supersede
                # this cache even when the underlying BA2 itself has not changed.
                try:
                    revision = f'{archive}\0{archive_stamp(archive)}\0'
                except OSError:
                    pass  # extraction below still reports errors by logical path
                else:
                    for row in rows:
                        entries[row.logical] = hashlib.sha256((revision + row.logical).encode()).hexdigest()
            for row in rows:
                member = stored.get(entries.get(row.logical, ''))
                if member is not None and member.is_file() and not member.is_symlink():
                    try:
                        if member.suffix[1:] == _sha256_of(member):
                            os.link(member, out_dir / row.logical)
                            row.materialized = str(out_dir / row.logical)
                            assert row.winner is not None
                            row.winner = replace(row.winner, size=member.stat().st_size)
                            # Eviction ranks cache leaves by their last verified use.
                            # Touch metadata only, never write through a hard link.
                            try:
                                os.utime(member, None)
                            except OSError:
                                pass  # keep the verified bytes even when timestamp refresh fails
                            del entries[row.logical]
                            reused += 1
                            continue
                    except OSError:
                        pass  # A missing, damaged or cross-volume entry is a miss.
                # Leave room for Windows argv escaping, archive and root paths.
                cost = len(row.logical.encode('utf-16-le')) // 2 + 1
                if group and (length + cost > 12000 or len(group) == 160):
                    extract(archive, group)
                    group, length = [], 0
                group.append(row)
                length += cost
            if group:
                extract(archive, group)
            for row in rows:
                row.finalize_hashes()
                key = entries.get(row.logical)
                if store is not None and key and row.materialized and row.sha256:
                    member = store / f'{key}.{row.sha256}'
                    try:
                        if key in stored:
                            # Repair the cache by replacing only its directory entry,
                            # not by writing through any earlier consumer's link.
                            with tempfile.TemporaryDirectory(dir=store) as stage:
                                fresh = Path(stage) / 'member'
                                os.link(row.materialized, fresh)
                                os.replace(fresh, member)
                        else:
                            os.link(row.materialized, member)
                    except OSError:
                        pass  # cache is optional
            return reused

        if len(archives) > 1 and self.member_store is not None:
            # The winners are disjoint. Avoid competing readers of one archive;
            # process large groups first to overlap decompression with other I/O.
            ordered = sorted(archives, key=lambda path: len(archives[path]), reverse=True)
            with ThreadPoolExecutor(max_workers=4) as pool:
                self.members_reused += sum(pool.map(freeze_archive, ordered, map(archives.__getitem__, ordered)))
        else:
            for archive, rows in archives.items():
                self.members_reused += freeze_archive(archive, rows)
        for resolution in resolutions:
            if not resolution.sha256:
                resolution.finalize_hashes()
        return resolutions

    def read_winner_bytes(self, resolution: AssetResolution) -> bytes | None:
        """Bytes the game would serve for this resolution (loose read or extraction)."""
        winner = resolution.winner
        if winner is None:
            return None
        if winner.kind == "loose" and winner.loose_path is not None:
            try:
                return winner.loose_path.read_bytes()
            except OSError:
                return None
        if winner.archive_path is None or winner.entry is None:
            return None
        # Never use the system temp tree: scratch lives inside the instance (or the
        # caller-provided cache dir), the same place the rest of the tooling keeps its
        # state, and is removed immediately.
        scratch_root = self.scratch_dir or (self.instance.root / ".mo2-mcp" / "asset-scratch")
        scratch_root.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="read-", dir=scratch_root) as temp_dir:
            try:
                extracted = self.reader.extract_member(winner.archive_path, winner.entry, Path(temp_dir))
            except Exception:
                return None
            try:
                return extracted.read_bytes()
            except OSError:
                return None

    def referenced_assets(
        self,
        resolutions: list[AssetResolution],
        *,
        model_suffixes: tuple[str, ...] = (".nif", ".mesh"),
        material_suffixes: tuple[str, ...] = (".bgsm", ".bgem", ".mat"),
        materialize: Path | None = None,
    ) -> dict[str, object]:
        """Assets referenced by the model/material files in this resolution batch.

        Fallout 4 models point at `materials/**.bgsm|bgem` instead of texture slots, so
        a single pass over the models is not enough there; the caller resolves the
        materials, then calls this again with those resolutions to collect the DDS the
        materials reference (BGSM/BGEM store their texture slots as path strings, the
        same extraction works for any version).
        """
        from .nif_textures import extract_asset_paths_from_bytes

        # A freeze needs these bytes anyway. Read only files we just wrote, not
        # pre-existing destinations which might belong to an older profile.
        staged: dict[str, str] = {}
        if materialize is not None:
            fresh = [r for r in resolutions if r.winner and r.logical.endswith(model_suffixes + material_suffixes)
                     and not (materialize / r.logical).exists()]
            for row in self.materialize(fresh, materialize):
                if row.materialized:
                    staged[row.logical] = row.materialized
        per_file: dict[str, dict[str, list[str]]] = {}
        textures: dict[str, None] = {}
        materials: dict[str, None] = {}
        for resolution in resolutions:
            if resolution.winner is None:
                continue
            logical = resolution.logical
            if logical.endswith(model_suffixes):
                kind = "models"
            elif logical.endswith(material_suffixes):
                kind = "materials"
            else:
                continue
            data = Path(staged[logical]).read_bytes() if logical in staged else self.read_winner_bytes(resolution)
            if data is None:
                continue
            found = extract_asset_paths_from_bytes(data)
            per_file[logical] = found
            for texture in found["textures"]:
                textures.setdefault(texture, None)
            if kind == "models":
                for material in found["materials"]:
                    materials.setdefault(material, None)
        return {
            "per_file": per_file,
            "textures": list(textures),
            "materials": list(materials),
        }

    def nif_texture_paths(self, resolutions: list[AssetResolution]) -> tuple[list[str], dict[str, list[str]]]:
        """DDS paths the NIF winners reference (kept for the simple single-level API)."""
        referenced = self.referenced_assets(resolutions)
        per_file = referenced["per_file"]
        return list(referenced["textures"]), {  # type: ignore[arg-type]
            logical: found["textures"] for logical, found in per_file.items()  # type: ignore[union-attr]
        }

    def stats(self, resolutions: list[AssetResolution]) -> dict[str, int]:
        return {
            "requested": len(resolutions),
            "resolved": sum(1 for item in resolutions if item.resolved),
            "missing": sum(1 for item in resolutions if not item.resolved),
            "from_loose": sum(1 for item in resolutions if item.winner and item.winner.kind == "loose"),
            "from_archive": sum(1 for item in resolutions if item.winner and item.winner.kind == "archive"),
            "overridden": sum(1 for item in resolutions if item.conflict),
            "materialized": sum(1 for item in resolutions if item.materialized),
            "errors": sum(1 for item in resolutions if item.error),
        }


GAME_DATA_MOD_LABEL = "<game data>"


def _game_data_roots(instance: MO2Instance) -> list[tuple[str, int, Path]]:
    """The game's own Data directory as a lowest-priority loose provider."""
    if instance.game_path is None:
        return []
    data_dir = instance.game_path / "Data"
    if not data_dir.is_dir():
        return []
    return [(GAME_DATA_MOD_LABEL, -1, data_dir)]


_DATA_DIR_GAME_MARKERS = (
    ("Starfield", "Starfield.esm"),
    ("Fallout 4", "Fallout4.esm"),
    ("Skyrim Special Edition", "Skyrim.esm"),
)


def _detect_game_from_data_dir(data_dir: Path) -> str:
    for game_name, marker in _DATA_DIR_GAME_MARKERS:
        if (data_dir / marker).exists():
            return game_name
    if any(child.suffix.lower() == ".ba2" for child in data_dir.iterdir() if child.is_file()):
        return "Fallout 4"
    return "Skyrim Special Edition"


def _shim_instance(game_root: Path, game_name: str) -> MO2Instance:
    return MO2Instance(
        root=game_root,
        game_name=game_name,
        game_path=game_root,
        selected_profile=None,
        mods_root=game_root / "Data",
    )


def _read_plugins_file(path: Path) -> list[str]:
    """Plugins from a `plugins.txt`-style file (`*Name.esp` = enabled)."""
    plugins: list[str] = []
    for raw in path.read_text(encoding="utf-8-sig", errors="replace").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("*"):
            line = line[1:].strip()
        if line.lower().endswith((".esm", ".esp", ".esl")):
            plugins.append(line)
    return plugins


def _rank_data_dir_archives(
    *, data_dir: Path, game: Game, plugins: list[str], ini_lists: IniArchiveLists
) -> list[ArchiveSource]:
    """Archive order for a bare Data directory (no MO2, no mods)."""
    candidates: dict[str, Path] = {}
    for path in sorted(data_dir.iterdir()):
        if path.is_file() and path.suffix.lower() in _ARCHIVE_SUFFIXES:
            candidates[path.name.lower()] = path

    ordered: list[ArchiveSource] = []
    ranked: set[str] = set()

    def _push(name: str, origin: str) -> None:
        key = name.lower()
        path = candidates.get(key)
        if path is None or key in ranked:
            return
        ordered.append(
            ArchiveSource(
                name=path.name, path=path, source_mod=_GAME_DATA_LABEL, rank=len(ordered), origin=origin
            )
        )
        ranked.add(key)

    for listed in ini_lists.explicit_archives:
        if "*" in listed or "?" in listed:
            for key in sorted(candidates):
                if fnmatch.fnmatchcase(key, listed.lower()):
                    _push(candidates[key].name, "ini")
            continue
        _push(listed, "ini")

    attachments = discover_archives_for_plugins(
        plugins=plugins,
        candidate_archives=[path.name for path in candidates.values()],
        game=game,
    )
    # Attachments follow the live plugin roster, not archive-name order. The
    # resolver walks higher archive ranks first (later plugins override earlier).
    plugin_rank = {name.casefold(): index for index, name in enumerate(plugins)}
    for archive_key in sorted(attachments, key=lambda key: (plugin_rank[attachments[key].casefold()], key)):
        _push(archive_key, "plugin")

    # Last resort: nothing enumerated the archives (a bare Data tree without game
    # INIs), so take every archive in name order - the load order is then arbitrary
    # but resolution still works, and plugin-named ones already ranked above.
    for key in sorted(candidates):
        if key not in ranked:
            _push(candidates[key].name, "data-dir")
    return ordered


def _sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _size_of(path: Path) -> int | None:
    try:
        return path.stat().st_size
    except OSError:
        return None


def _build_loose_index(profile: MO2Profile) -> dict[str, list[LooseCandidate]]:
    index: dict[str, list[LooseCandidate]] = {}
    for mod in profile.enabled_mods:
        if not mod.root.exists():
            continue
        for relative in enumerate_projected_loose_paths(mod):
            index.setdefault(relative, []).append(
                LooseCandidate(mod=mod.name, mod_priority=mod.priority, path=mod.root / relative)
            )
    return index


def _with_implicit_plugins(instance: MO2Instance, profile: MO2Profile, game: Game,
                           installed: dict[str, str]) -> MO2Profile:
    """MO2 omits early loaders from plugins.txt. loadorder.txt also lists disabled mods."""
    edition = (instance.game_name or '').casefold()
    if game == Game.FALLOUT4 and edition in ('fallout 4', 'fallout4'):
        early = ['Fallout4.esm', 'DLCRobot.esm', 'DLCworkshop01.esm', 'DLCCoast.esm',
                 'DLCworkshop02.esm', 'DLCworkshop03.esm', 'DLCNukaWorld.esm', 'DLCUltraHighResolution.esm']
        ccc = 'Fallout4.ccc'
    elif game == Game.SKYRIM and edition in ('skyrim special edition', 'skyrim se', 'skyrim ae'):
        early = ['Skyrim.esm', 'Update.esm', 'Dawnguard.esm', 'HearthFires.esm', 'Dragonborn.esm']
        ccc = 'Skyrim.ccc'
    else:
        return profile
    if instance.game_path and (instance.game_path / ccc).is_file():
        early.extend(_read_plugins_file(instance.game_path / ccc))
    # Order comes from the game and CCC, spelling and existence from the actual
    # projected Data tree. An unattached archive alone never activates a plugin.
    ordered = {key: installed[key] for name in early if (key := name.casefold()) in installed}
    for name in profile.enabled_plugins:
        ordered.setdefault(name.casefold(), name)
    return replace(profile, enabled_plugins=list(ordered.values()))


def _rank_archives(
    *,
    instance: MO2Instance,
    profile: MO2Profile,
    game: Game,
    ini_lists: IniArchiveLists,
) -> tuple[MO2Profile, list[ArchiveSource]]:
    """Order every archive the instance would load, lowest rank first."""
    candidates: dict[str, tuple[Path, str, int]] = {}
    installed: dict[str, str] = {}
    # One pass over the roots finds both plugin and archive winners. An enabled
    # mod can replace a game's archive without shipping the associated plugin.
    roots = _game_data_roots(instance) + [(m.name, m.priority, m.root) for m in profile.enabled_mods]
    for mod_name, priority, root in sorted(roots, key=lambda item: item[1]):
        if not root.is_dir():
            continue
        for path in root.iterdir():
            suffix = path.suffix.lower()
            if suffix in _ARCHIVE_SUFFIXES and path.is_file():
                candidates[path.name.lower()] = (path, mod_name, priority)
            elif suffix in ('.esp', '.esl', '.esm') and path.is_file():
                installed[path.name.casefold()] = path.name
    profile = _with_implicit_plugins(instance, profile, game, installed)

    ordered: list[ArchiveSource] = []
    ranked_names: dict[str, int] = {}

    def _push(name: str, origin: str) -> None:
        key = name.lower()
        entry = candidates.get(key)
        if entry is None:
            # INI lists may name archives living in the game's install dir; a
            # missing one is not an error, it simply contributes nothing.
            return
        rank = len(ordered)
        ordered.append(
            ArchiveSource(name=name, path=entry[0], source_mod=entry[1], rank=rank, origin=origin)
        )
        ranked_names[key] = rank

    for listed in ini_lists.explicit_archives:
        if "*" in listed or "?" in listed:
            for key in sorted(candidates):
                if fnmatch.fnmatchcase(key, listed.lower()) and key not in ranked_names:
                    _push(candidates[key][0].name, "ini")
            continue
        if listed.lower() in ranked_names:
            continue
        _push(listed, "ini")

    attachments = discover_archives_for_plugins(
        plugins=list(profile.enabled_plugins),
        candidate_archives=[entry[0].name for entry in candidates.values()],
        game=game,
    )
    load_order = {name.lower(): index for index, name in enumerate(profile.enabled_plugins)}
    attached = sorted(
        attachments.items(),
        key=lambda item: (load_order.get(item[1].lower(), 10**6), item[0]),
    )
    for archive_key, _plugin in attached:
        entry = candidates.get(archive_key)
        if entry is None:
            continue
        # A plugin-attached archive loads later than the INI list, so it ranks higher.
        if archive_key in ranked_names:
            ranked_names.pop(archive_key)
            ordered = [source for source in ordered if source.name.lower() != archive_key]
        rank = len(ordered)
        ordered.append(
            ArchiveSource(
                name=entry[0].name,
                path=entry[0],
                source_mod=entry[1],
                rank=rank,
                origin="plugin",
            )
        )
        ranked_names[archive_key] = rank

    for position, source in enumerate(ordered):
        if source.rank != position:
            ordered[position] = ArchiveSource(
                name=source.name,
                path=source.path,
                source_mod=source.source_mod,
                rank=position,
                origin=source.origin,
            )
    return profile, ordered
