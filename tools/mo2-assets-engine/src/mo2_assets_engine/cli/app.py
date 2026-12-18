"""mo2-assets CLI app.

Subcommands:
    summary             mod attribution overview
    mod-conflicts NAME  attribution-filtered conflict report
    resolve-file PATH   winner + losers for one VFS path
    resolve-assets      resolve logical Data paths (loose + BSA/BA2), optionally materialize
    archive-inventory NAME  every BA2/BSA member contributed by a mod
"""

from __future__ import annotations

import json
from enum import StrEnum
from pathlib import Path
from time import perf_counter
from typing import Annotated, Any

import typer

from ..archive_order import Game
from ..asset_resolver import AssetResolutionError, AssetResolver
from ..bgs_archive import ArchiveExecutableUnavailable
from ..conflict_resolver import resolve_tree
from ..mod_enumerator import enumerate_archive_member_paths
from ..profile import read_profile
from ..types import Mod
from ..virtual_data_tree import SourceType, VirtualDataTree, build_virtual_data_tree
from .output import (
    mod_summary_to_dict,
    render_summary_human,
    resolved_file_to_dict,
)

app = typer.Typer(add_completion=False, no_args_is_help=True)


class OutputFormat(StrEnum):
    HUMAN = "human"
    JSON = "json"


ProfileOpt = Annotated[Path, typer.Option("--profile", help="MO2 profile directory")]
ModsOpt = Annotated[
    Path | None,
    typer.Option("--mods", help="MO2 mods root (default: <profile>/../../mods)"),
]
GameOpt = Annotated[Game, typer.Option("--game", help="Target game")]
FormatOpt = Annotated[OutputFormat, typer.Option("--format", help="Output format")]


def _resolve_mods_root(profile: Path, mods: Path | None) -> Path:
    if mods is not None:
        return mods
    return profile.parent.parent / "mods"


def _build_world(
    profile_dir: Path, mods_root: Path, game: Game
) -> VirtualDataTree:
    profile = read_profile(profile_dir=profile_dir, mods_root=mods_root)
    return build_virtual_data_tree(profile=profile, game=game)


def _providers_for_mod(tree: VirtualDataTree, mod_name: str) -> dict[str, list[Any]]:
    return {
        path: [provider for provider in providers if provider.source_mod == mod_name]
        for path, providers in tree.file_providers.items()
        if any(provider.source_mod == mod_name for provider in providers)
    }


def _report_for_mod(tree: VirtualDataTree, mod_name: str) -> dict[str, Any]:
    resolved = resolve_tree(tree)
    paths = sorted(_providers_for_mod(tree, mod_name))
    kept: list[dict[str, Any]] = []
    overwritten: list[dict[str, Any]] = []
    no_conflict: list[str] = []
    for path in paths:
        item = resolved[path]
        if not item.is_conflict:
            no_conflict.append(path)
        elif item.winner.source_mod == mod_name:
            kept.append(resolved_file_to_dict(item))
        else:
            overwritten.append(resolved_file_to_dict(item))
    return {
        "mod": mod_name,
        "kept": kept,
        "overwritten": overwritten,
        "no_conflict": no_conflict,
    }


@app.command()
def summary(
    profile: ProfileOpt,
    mods: ModsOpt = None,
    game: GameOpt = Game.SKYRIM,
    output_format: FormatOpt = OutputFormat.HUMAN,
) -> None:
    """Mod-vs-mod overview."""
    mods_root = _resolve_mods_root(profile, mods)
    tree = _build_world(profile, mods_root, game)
    resolved = resolve_tree(tree)

    rows: list[dict[str, Any]] = []
    mods_by_name: dict[str, Mod] = {mod.name: mod for mod in read_profile(profile_dir=profile, mods_root=mods_root).enabled_mods}
    for mod_name, mod in mods_by_name.items():
        paths = _providers_for_mod(tree, mod_name)
        conflicts = sum(1 for path in paths if resolved[path].is_conflict)
        rows.append(mod_summary_to_dict(mod, total_files=len(paths), total_conflicts=conflicts))

    if output_format is OutputFormat.JSON:
        typer.echo(json.dumps({"mods": rows}, indent=2))
    else:
        typer.echo(render_summary_human(rows))


@app.command("mod-conflicts")
def mod_conflicts(
    mod_name: Annotated[str, typer.Argument()],
    profile: ProfileOpt,
    mods: ModsOpt = None,
    game: GameOpt = Game.SKYRIM,
    output_format: FormatOpt = OutputFormat.HUMAN,
) -> None:
    """3-section conflict report for one mod."""
    mods_root = _resolve_mods_root(profile, mods)
    tree = _build_world(profile, mods_root, game)
    payload = _report_for_mod(tree, mod_name)

    if output_format is OutputFormat.JSON:
        typer.echo(json.dumps(payload, indent=2))
    else:
        typer.echo(f"== {mod_name} ==")
        typer.echo(f"kept ({len(payload['kept'])}):")
        for k in payload["kept"]:
            typer.echo(
                f"  + {k['path']}  (vs {', '.join(loser['mod'] for loser in k['losers'])})"
            )
        typer.echo(f"overwritten ({len(payload['overwritten'])}):")
        for o in payload["overwritten"]:
            typer.echo(f"  - {o['path']}  (by {o['winner']['mod']})")
        typer.echo(f"no_conflict ({len(payload['no_conflict'])}):")
        for path in payload["no_conflict"]:
            typer.echo(f"    {path}")


@app.command("resolve-file")
def resolve_file(
    path: Annotated[str, typer.Argument()],
    profile: ProfileOpt,
    mods: ModsOpt = None,
    game: GameOpt = Game.SKYRIM,
    output_format: FormatOpt = OutputFormat.HUMAN,
) -> None:
    """Resolve the winner for a single VFS path."""
    mods_root = _resolve_mods_root(profile, mods)
    tree = _build_world(profile, mods_root, game)
    winners = resolve_tree(tree)
    normalized = path.replace("\\", "/").lower()
    winner = winners.get(normalized)
    if winner is None:
        if output_format is OutputFormat.JSON:
            typer.echo(json.dumps({"path": normalized, "winner": None, "losers": []}))
        else:
            typer.echo(f"{normalized}: not contributed by any enabled mod")
        return
    payload = resolved_file_to_dict(winner)
    if output_format is OutputFormat.JSON:
        typer.echo(json.dumps(payload, indent=2))
    else:
        typer.echo(f"{payload['path']} -> {payload['winner']['mod']}")
        for loser in payload["losers"]:
            typer.echo(f"  loses: {loser['mod']}")


@app.command("archive-inventory")
def archive_inventory(
    mod_name: Annotated[str, typer.Argument()],
    profile: ProfileOpt,
    mods: ModsOpt = None,
    game: GameOpt = Game.SKYRIM,
    output_format: FormatOpt = OutputFormat.HUMAN,
) -> None:
    """List every BA2/BSA member a mod contributes."""
    mods_root = _resolve_mods_root(profile, mods)
    tree = _build_world(profile, mods_root, game)
    loaded_archive_names = {
        provider.archive_name
        for providers in tree.file_providers.values()
        for provider in providers
        if provider.source_type is SourceType.ARCHIVE and provider.archive_name is not None
    }
    archives: dict[str, dict[str, Any]] = {}
    for archive in tree.archives:
        if archive.source_mod != mod_name or archive.name not in loaded_archive_names:
            continue
        archive_path = mods_root / archive.source_mod / archive.name
        archives[archive.name] = {
            "name": archive.name,
            "members": enumerate_archive_member_paths(archive_path),
        }

    archive_rows: list[dict[str, Any]] = list(archives.values())
    payload: dict[str, Any] = {"mod": mod_name, "archives": archive_rows}
    if output_format is OutputFormat.JSON:
        typer.echo(json.dumps(payload, indent=2))
    else:
        if not payload["archives"]:
            typer.echo(f"{mod_name}: no archives")
            return
        for arc in payload["archives"]:
            typer.echo(f"-- {arc['name']} --")
            for member in arc["members"]:
                typer.echo(f"  {member}")


RESOLVE_SCHEMA = "mo2-assets-resolve/v1"


_MODEL_OR_TEXTURE_SUFFIXES = (".nif", ".dds", ".kf", ".hkx", ".tga", ".png", ".bgsm", ".bgem", ".mat")


def _path_from_row(line: str) -> str | None:
    """Pick the asset path out of a row that may carry extra columns.

    Reference rosters look like
    `refr-000ABCDE meshes/clutter/dining set/basictankard01.nif 223.0 872.0 ...`
    so the logical path can itself contain spaces ("dining set") and is followed by
    placement numbers. Find the first token that starts like an asset path and join
    through the first token that ends with an asset suffix; a line without either
    (a plain single path) is taken verbatim.
    """
    tokens = line.split()
    if not tokens:
        return None
    prefixes = ("meshes/", "meshes\\", "textures/", "textures\\", "sound/", "sound\\", "interface/", "interface\\")
    start: int | None = None
    for index, token in enumerate(tokens):
        lowered = token.lower()
        if lowered.startswith(prefixes):
            start = index
            break
    if start is None:
        if any(token.lower().endswith(_MODEL_OR_TEXTURE_SUFFIXES) for token in tokens):
            start = 1 if len(tokens) > 1 and not tokens[0].lower().endswith(_MODEL_OR_TEXTURE_SUFFIXES) and _looks_like_identifier(tokens[0]) else 0
        else:
            return tokens[0] if len(tokens) == 1 else None
    for index in range(start, len(tokens)):
        if tokens[index].lower().endswith(_MODEL_OR_TEXTURE_SUFFIXES):
            return " ".join(tokens[start : index + 1])
    return " ".join(tokens[start:])


def _looks_like_identifier(token: str) -> bool:
    return token.lower().startswith(("refr-", "ref-", "ac-", "reft-")) or token.replace("0", "").lower().startswith("refr")


def _collect_paths(paths: list[str] | None, paths_file: Path | None) -> list[str]:
    collected: dict[str, None] = {}
    for raw in paths or []:
        for part in (piece.strip() for piece in raw.split(",")):
            if part:
                collected.setdefault(part, None)
    if paths_file is not None:
        for line in paths_file.read_text(encoding="utf-8-sig").splitlines():
            stripped = line.strip()
            if not stripped or stripped.startswith("#"):
                continue
            picked = _path_from_row(stripped)
            if picked:
                collected.setdefault(picked, None)
    if not collected:
        raise typer.BadParameter("nothing to resolve: pass --path and/or --paths-file")
    return list(collected)


@app.command("resolve-assets")
def resolve_assets(
    root: Annotated[
        Path | None,
        typer.Option("--root", help="MO2 instance root (contains ModOrganizer.ini); omit with --data-dir"),
    ] = None,
    profile: Annotated[str | None, typer.Option("--profile", help="profile name (default: selected_profile)")] = None,
    data_dir: Annotated[
        Path | None,
        typer.Option(
            "--data-dir",
            help="resolve straight from this game Data directory instead of an MO2 instance (stock mode)",
        ),
    ] = None,
    plugins: Annotated[
        Path | None,
        typer.Option("--plugins", help="plugins.txt used to attach plugin-named archives in --data-dir mode"),
    ] = None,
    path_option: Annotated[
        list[str] | None,
        typer.Option("--path", help="logical Data path (repeatable; comma-separated accepted)"),
    ] = None,
    paths_file: Annotated[Path | None, typer.Option("--paths-file", help="file with one logical path per line")] = None,
    materialize: Annotated[
        Path | None,
        typer.Option("--materialize", help="write the winning bytes under this directory"),
    ] = None,
    json_out: Annotated[Path | None, typer.Option("--json-out", help="also write the JSON report here")] = None,
    frozen_root: Annotated[
        Path | None,
        typer.Option("--frozen-root", help="also report whether this frozen root provides each path"),
    ] = None,
    game: Annotated[str | None, typer.Option("--game", help="override the game detected from ModOrganizer.ini")] = None,
    collect_losers: Annotated[
        bool,
        typer.Option("--collect-losers", help="enumerate every losing provider (indexes more archives)"),
    ] = False,
    include_nif_textures: Annotated[
        bool,
        typer.Option(
            "--include-nif-textures",
            help="also resolve the DDS textures the resolved NIFs reference (one pass, same directory)",
        ),
    ] = False,
    cache_dir: Annotated[
        Path | None,
        typer.Option(
            "--cache-dir",
            help="persist the mod/archive index here and reuse it while nothing changed (hot start < 3 s)",
        ),
    ] = None,
    rebuild_cache: Annotated[
        bool,
        typer.Option("--rebuild-cache", help="ignore any cached index and rebuild it"),
    ] = False,
    scene_cache: Annotated[bool, typer.Option('--scene-cache', hidden=True)] = False,
    output_format: FormatOpt = OutputFormat.JSON,
) -> None:
    """Resolve logical Data paths to their winning mod/archive, offline.

    Two modes: an MO2 instance (`--root` + optional `--profile`, mods and their
    archives participate) or a bare game Data directory (`--data-dir`, optional
    `--plugins`), which is what a stock session without MO2 needs.
    """
    if data_dir is not None and root is not None:
        raise typer.BadParameter("use either --root (MO2 instance) or --data-dir, not both")
    if data_dir is None and root is None:
        raise typer.BadParameter("one of --root or --data-dir is required")
    logical_paths = _collect_paths(path_option, paths_file)
    start = perf_counter()
    try:
        if data_dir is not None:
            resolver = AssetResolver.from_data_dir(
                data_dir=data_dir,
                plugins_file=plugins,
                game=game,
                cache_dir=cache_dir,
                use_cache=not rebuild_cache,
            )
        else:
            resolver = AssetResolver.from_instance(
                root=root,  # type: ignore[arg-type]
                profile=profile,
                game=game,
                cache_dir=cache_dir,
                use_cache=not rebuild_cache,
                compact_index=scene_cache and not rebuild_cache,
            )
    except (ArchiveExecutableUnavailable, AssetResolutionError, FileNotFoundError, ValueError) as error:
        raise typer.BadParameter(str(error)) from error

    if scene_cache and cache_dir and root and not rebuild_cache:
        resolver.member_store = cache_dir / 'members'
    indexed = perf_counter()
    resolutions = resolver.resolve(logical_paths, collect_losers=collect_losers)
    texture_report: dict[str, Any] | None = None
    if include_nif_textures:
        # Level 1: models (NIF / Starfield .mesh) reference textures directly, or a
        # material file (FO4 BGSM/BGEM, Starfield .mat). Level 2: those materials
        # reference their own texture slots. Starfield materials are CDB-keyed, so
        # their texture resolution belongs to starfield-world; we only carry the file.
        first = resolver.referenced_assets(resolutions, materialize=materialize)
        extra_paths: list[str] = [*first["textures"], *first["materials"]]  # type: ignore[list-item]
        per_file: dict[str, Any] = dict(first["per_file"])  # type: ignore[arg-type]
        material_files: list[str] = list(first["materials"])  # type: ignore[arg-type]
        if material_files:
            material_resolutions = resolver.resolve(material_files, collect_losers=collect_losers)
            resolutions = [*resolutions, *material_resolutions]
            second = resolver.referenced_assets(material_resolutions, materialize=materialize)
            per_file.update(second["per_file"])  # type: ignore[arg-type]
            extra_paths.extend(second["textures"])  # type: ignore[arg-type]
        texture_paths = sorted({path for path in extra_paths if path.endswith(".dds")})
        other_paths = sorted({path for path in extra_paths if not path.endswith(".dds")})
        referenced = [*other_paths, *texture_paths]
        if referenced:
            referenced_resolutions = resolver.resolve(referenced, collect_losers=collect_losers)
            resolutions = [*resolutions, *referenced_resolutions]
        texture_report = {
            "nifs": len(per_file),
            "textures": len(texture_paths),
            "materials": len(material_files),
            "per_nif": per_file,
        }
    # A path can be reached twice (a model reference and an explicit request); keep
    # the first occurrence so the report has one row per logical path.
    if resolutions:
        unique: dict[str, Any] = {}
        for resolution in resolutions:
            unique.setdefault(resolution.logical, resolution)
        resolutions = list(unique.values())
    if frozen_root is not None:
        resolver.frozen_root = frozen_root
        resolver.compare_frozen_root(resolutions)
    resolved = perf_counter()
    if materialize is not None:
        resolver.materialize([r for r in resolutions if not r.materialized], materialize)
    elif frozen_root is not None:
        for resolution in resolutions:
            resolution.finalize_hashes()

    payload: dict[str, Any] = {
        "schema": RESOLVE_SCHEMA,
        "instance": {
            "root": str(resolver.instance.root),
            "profile": (profile or resolver.instance.selected_profile or ""),
            "game": resolver.game.value,
            "game_path": str(resolver.instance.game_path) if resolver.instance.game_path else None,
            "mods": len(resolver.profile.enabled_mods),
            "plugins": len(resolver.profile.enabled_plugins),
        },
        "sources": [resolution.to_wire() for resolution in resolutions],
        "stats": {
            **resolver.stats(resolutions),
            'timings_s': {'index': round(indexed - start, 3),
                          'resolve_and_dependencies': round(resolved - indexed, 3),
                          'freeze_remaining': round(perf_counter() - resolved, 3)},
            'archive_probes': resolver.archive_probes,
            'archive_members_reused': resolver.members_reused,
            'archive_extract_calls': getattr(resolver.reader, 'extract_calls_count', None),
            "cache": {
                'loose_seconds': round(resolver.cache_stats.loose_seconds, 3),
                'archive_seconds': round(resolver.cache_stats.archive_seconds, 3),
                "hit": resolver.cache_stats.hit,
                "mods_reused": resolver.cache_stats.mods_reused,
                "mods_rescanned": resolver.cache_stats.mods_rescanned,
                "archives_reused": resolver.cache_stats.archives_reused,
                "archives_relisted": resolver.cache_stats.archives_relisted,
                "load_seconds": round(resolver.cache_stats.load_seconds, 2),
                "save_seconds": round(resolver.cache_stats.save_seconds, 2),
            },
        },
        "missing": [resolution.logical for resolution in resolutions if not resolution.resolved],
    }
    if materialize is not None:
        payload["materialized_root"] = str(materialize)
    if texture_report is not None:
        payload["nif_textures"] = texture_report

    if output_format is OutputFormat.JSON:
        typer.echo(json.dumps(payload, indent=2))
    else:
        for resolution in resolutions:
            winner = resolution.winner
            if winner is None:
                typer.echo(f"MISSING  {resolution.logical}")
            elif winner.kind == "archive":
                typer.echo(f"ARCHIVE  {resolution.logical}  <- {winner.archive} ({winner.mod})")
            else:
                typer.echo(f"LOOSE    {resolution.logical}  <- {winner.mod}")
            if resolution.materialized:
                typer.echo(f"         materialized {resolution.materialized}")
            if resolution.error:
                typer.echo(f"         error {resolution.error}")
        typer.echo(json.dumps(payload["stats"], sort_keys=True))

    if json_out is not None:
        json_out.parent.mkdir(parents=True, exist_ok=True)
        json_out.write_text(json.dumps(payload, indent=2), encoding="utf-8")


@app.command("nif-textures")
def nif_textures(
    path_option: Annotated[
        list[str] | None,
        typer.Option("--path", help="NIF logical path or file path (repeatable)"),
    ] = None,
    paths_file: Annotated[Path | None, typer.Option("--paths-file", help="file with NIF paths (roster rows accepted)")] = None,
    root: Annotated[
        Path | None,
        typer.Option("--root", help="directory the logical paths are relative to (e.g. a materialized root)"),
    ] = None,
    json_out: Annotated[Path | None, typer.Option("--json-out", help="also write the JSON report here")] = None,
    output_format: FormatOpt = OutputFormat.JSON,
) -> None:
    """List the DDS textures referenced by NIF files (no resolver needed)."""
    from ..nif_textures import extract_textures_from_files

    requested = _collect_paths(path_option, paths_file)
    files: list[Path] = []
    missing: list[str] = []
    for entry in requested:
        candidate = Path(entry)
        if not candidate.is_absolute() and root is not None:
            candidate = Path(root) / entry.replace("\\", "/")
        if candidate.is_file():
            files.append(candidate)
        else:
            missing.append(entry)
    per_file = extract_textures_from_files(files)
    textures: dict[str, None] = {}
    for referenced in per_file.values():
        for texture in referenced:
            textures.setdefault(texture, None)
    payload = {
        "schema": "mo2-nif-textures/v1",
        "nifs": [
            {"nif": str(path), "textures": referenced} for path, referenced in per_file.items()
        ],
        "textures": list(textures),
        "missing": missing,
        "stats": {"nifs": len(files), "textures": len(textures), "missing": len(missing)},
    }
    if output_format is OutputFormat.JSON:
        typer.echo(json.dumps(payload, indent=2))
    else:
        for path, referenced in per_file.items():
            typer.echo(f"{path}: {len(referenced)} texture(s)")
            for texture in referenced:
                typer.echo(f"  {texture}")
        typer.echo(json.dumps(payload["stats"], sort_keys=True))

    if json_out is not None:
        json_out.parent.mkdir(parents=True, exist_ok=True)
        json_out.write_text(json.dumps(payload, indent=2), encoding="utf-8")


def main() -> None:
    app()


if __name__ == "__main__":
    main()
