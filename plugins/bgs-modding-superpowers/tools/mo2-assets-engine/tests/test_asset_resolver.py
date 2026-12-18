"""Offline asset resolution: loose-vs-archive winners, archive load order, materialize."""

from __future__ import annotations

import json
from pathlib import Path

import pytest
from typer.testing import CliRunner

from mo2_assets_engine.asset_resolver import AssetResolver
from mo2_assets_engine.bgs_archive import ArchiveMember, normalize_logical_path
from mo2_assets_engine.cli.app import app
from mo2_assets_engine.instance import read_instance

runner = CliRunner()


class FakeArchiveReader:
    """Stands in for bgs-archive: members and payloads keyed by archive file name."""

    def __init__(self, archives: dict[str, dict[str, bytes]]) -> None:
        self.archives = {name.lower(): members for name, members in archives.items()}
        self.list_calls: list[str] = []
        self.extract_calls: list[tuple[str, str]] = []

    def list_members(self, archive_path: Path) -> list[ArchiveMember]:
        name = Path(archive_path).name.lower()
        self.list_calls.append(name)
        members = self.archives.get(name, {})
        return [ArchiveMember(path=member, size=len(payload)) for member, payload in members.items()]

    def extract_member(self, archive_path: Path, logical_path: str, out_dir: Path) -> Path:
        name = Path(archive_path).name.lower()
        self.extract_calls.append((name, logical_path))
        payload = self.archives[name][logical_path]
        destination = Path(out_dir) / logical_path.replace("/", "\\")
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(payload)
        return destination


@pytest.fixture()
def instance(tmp_path: Path) -> Path:
    """A portable MO2 instance: 2 stock archives, one plugin-attached archive, 2 mods."""
    root = tmp_path / "MO2"
    game_data = root / "game" / "Data"
    game_data.mkdir(parents=True)
    for archive in ("Skyrim - Meshes0.bsa", "Skyrim - Textures0.bsa"):
        (game_data / archive).write_bytes(b"stub")
    (root / "ModOrganizer.ini").write_text(
        "[General]\n"
        "gameName=Skyrim Special Edition\n"
        f"gamePath=@ByteArray({str(root / 'game').replace(chr(92), chr(92) * 2)})\n"
        "selected_profile=@ByteArray(Default)\n",
        encoding="utf-8",
    )

    profile = root / "profiles" / "Default"
    profile.mkdir(parents=True)
    (profile / "modlist.txt").write_text(
        "# generated\n"
        "+ModOverrides\n"
        "+ModPlugin\n",
        encoding="utf-8",
    )
    (profile / "plugins.txt").write_text("*ModPlugin.esp\n", encoding="utf-8")
    (profile / "Skyrim.ini").write_text(
        "[Archive]\n"
        "sResourceArchiveList=Skyrim - Meshes0.bsa\n"
        "sResourceArchiveList2=Skyrim - Textures0.bsa\n",
        encoding="utf-8",
    )

    # ModPlugin ships an archive attached by naming convention to ModPlugin.esp.
    plugin_mod = root / "mods" / "ModPlugin"
    plugin_mod.mkdir(parents=True)
    (plugin_mod / "ModPlugin.esp").write_bytes(b"TES4")
    (plugin_mod / "ModPlugin.bsa").write_bytes(b"stub")

    # ModOverrides ships loose files only (highest priority).
    overrides = root / "mods" / "ModOverrides"
    (overrides / "meshes" / "clutter").mkdir(parents=True)
    (overrides / "meshes" / "clutter" / "loose_only.nif").write_bytes(b"LOOSE-NIF")
    (overrides / "textures" / "clutter").mkdir(parents=True)
    (overrides / "textures" / "clutter" / "loose_beats_archive.dds").write_bytes(b"LOOSE-DDS")
    return root


def _resolver(root: Path, archives: dict[str, dict[str, bytes]] | None = None) -> AssetResolver:
    default = {
        "Skyrim - Meshes0.bsa": {
            "meshes/clutter/commontableround01.nif": b"VANILLA-NIF",
            "meshes/clutter/shared.nif": b"VANILLA-SHARED",
        },
        "Skyrim - Textures0.bsa": {
            "textures/clutter/common/dresser01.dds": b"VANILLA-DDS",
            "textures/clutter/loose_beats_archive.dds": b"VANILLA-OVERRIDDEN",
        },
        "ModPlugin.bsa": {
            "meshes/clutter/shared.nif": b"MOD-SHARED",
        },
    }
    reader = FakeArchiveReader(archives if archives is not None else default)
    return AssetResolver.from_instance(root=root, reader=reader)  # type: ignore[arg-type]


@pytest.mark.parametrize(('game', 'master', 'first', 'second', 'ccc', 'suffix'), [
    ('Fallout 4', 'Fallout4.esm', 'DLCRobot.esm', 'DLCworkshop02.esm', 'Fallout4.ccc', ' - Main.ba2'),
    ('Skyrim Special Edition', 'Skyrim.esm', 'Dawnguard.esm', 'Dragonborn.esm', 'Skyrim.ccc', '.bsa'),
])
def test_implicit_plugins_attach_only_present_dlc_and_ordered_ccc_before_user_mods(
        tmp_path, game, master, first, second, ccc, suffix):
    game_dir = tmp_path / 'game'
    data = game_dir / 'Data'
    profile = tmp_path / 'profiles' / 'Default'
    mod = tmp_path / 'mods' / 'Enabled'
    for folder in (data, profile, mod):
        folder.mkdir(parents=True)
    (tmp_path / 'ModOrganizer.ini').write_text(
        f'[General]\ngameName={game}\ngamePath={game_dir}\nselected_profile=Default\n', encoding='utf8')
    (profile / 'modlist.txt').write_text('+Enabled\n-Disabled\n')
    (profile / 'plugins.txt').write_text(f'*User.esp\n*{first.upper()}\nDisabled.esp\n')
    (profile / 'loadorder.txt').write_text('Disabled.esp\nUser.esp\n')
    (profile / 'Skyrim.ini').write_text('[Archive]\nsResourceArchiveList=Initial' + suffix + '\n')
    (game_dir / ccc).write_text('# installed creations\nCCLAST.ESL\nccFirst.esm\nccAbsent.esl\nccLast.esl\n',
                                encoding='utf-8-sig')
    for plugin in (master, second, first, 'ccFirst.esm', 'Disabled.esp'):
        (data / plugin).touch()
    for plugin in ('ccLast.esl', 'User.esp'):
        (mod / plugin).touch()
    inactive = tmp_path / 'mods' / 'Disabled'
    inactive.mkdir()
    (inactive / 'ccAbsent.esl').touch()
    stems = ['Initial', first[:-4], second[:-4], 'ccLast', 'ccFirst', 'User']
    logical = 'meshes/test.nif'
    archives = {}
    for stem in [*stems, 'ccAbsent', 'Disabled']:
        (data / (stem + suffix)).touch()
        archives[stem + suffix] = {logical: stem.encode()}
    (mod / (second[:-4] + suffix)).touch()  # same-name archive replacement
    def resolve():
        return AssetResolver.from_instance(root=tmp_path, reader=FakeArchiveReader(archives),
                                           cache_dir=tmp_path / 'cache')
    r = resolve()
    assert r.profile.enabled_plugins == [master, first, second, 'ccLast.esl', 'ccFirst.esm', 'User.esp']
    assert [s.name for s in r.archive_sources] == [stem + suffix for stem in stems]
    assert r.archive_sources[2].source_mod == 'Enabled'
    assert r.resolve([logical])[0].winner.archive == 'User' + suffix
    (profile / 'plugins.txt').write_text('Disabled.esp\n')
    assert resolve().resolve([logical])[0].winner.archive == 'ccFirst' + suffix
    (game_dir / ccc).write_text('ccFirst.esm\nccLast.esl\n')
    assert resolve().resolve([logical])[0].winner.archive == 'ccLast' + suffix
    (game_dir / ccc).unlink()
    assert resolve().resolve([logical])[0].winner.archive == second[:-4] + suffix


def test_instance_ini_bytearray_is_unwrapped(instance: Path) -> None:
    parsed = read_instance(instance)
    assert parsed.game_name == "Skyrim Special Edition"
    assert parsed.game_path == instance / "game"
    assert parsed.selected_profile == "Default"
    assert parsed.profile_dir() == instance / "profiles" / "Default"


def test_archive_rank_is_ini_then_plugin_load_order(instance: Path) -> None:
    resolver = _resolver(instance)
    ranks = [(source.name, source.rank, source.origin) for source in resolver.archive_sources]
    assert ranks == [
        ("Skyrim - Meshes0.bsa", 0, "ini"),
        ("Skyrim - Textures0.bsa", 1, "ini"),
        ("ModPlugin.bsa", 2, "plugin"),
    ]


def test_archive_member_comes_from_the_ini_listed_archive(instance: Path) -> None:
    resolver = _resolver(instance)
    [resolved] = resolver.resolve(["meshes/clutter/commontableround01.nif"])
    assert resolved.winner is not None
    assert resolved.winner.kind == "archive"
    assert resolved.winner.archive == "Skyrim - Meshes0.bsa"
    assert resolved.winner.mod == "<game data>"
    assert resolved.winner.size == len(b"VANILLA-NIF")


def test_loose_file_beats_archive_entry(instance: Path) -> None:
    resolver = _resolver(instance)
    [resolved] = resolver.resolve(["textures/clutter/loose_beats_archive.dds"])
    assert resolved.winner is not None
    assert resolved.winner.kind == "loose"
    assert resolved.winner.mod == "ModOverrides"
    assert resolved.winner.loose_path is not None
    assert resolved.winner.loose_path.read_bytes() == b"LOOSE-DDS"


def test_collect_losers_includes_archives_shadowed_by_loose_files(instance: Path) -> None:
    resolver = _resolver(instance)
    key = 'textures/clutter/loose_beats_archive.dds'
    [fast] = resolver.resolve([key])
    [chain] = resolver.resolve([key], collect_losers=True)
    assert fast.winner == chain.winner and not fast.losers
    assert [row['archive'] for row in chain.losers] == ['Skyrim - Textures0.bsa']


def test_later_plugin_attached_archive_wins_over_earlier(instance: Path) -> None:
    resolver = _resolver(instance)
    [resolved] = resolver.resolve(["meshes/clutter/shared.nif"])
    assert resolved.winner is not None
    assert resolved.winner.kind == "archive"
    assert resolved.winner.archive == "ModPlugin.bsa"
    assert resolved.winner.mod == "ModPlugin"


def test_collect_losers_reports_both_archives(instance: Path) -> None:
    resolver = _resolver(instance)
    [resolved] = resolver.resolve(["meshes/clutter/shared.nif"], collect_losers=True)
    assert resolved.winner is not None and resolved.winner.archive == "ModPlugin.bsa"
    assert [loser["archive"] for loser in resolved.losers] == ["Skyrim - Meshes0.bsa"]
    assert resolved.conflict is True


def test_missing_path_is_reported_not_invented(instance: Path) -> None:
    resolver = _resolver(instance)
    [resolved] = resolver.resolve(["meshes/does/not/exist.nif"])
    assert resolved.winner is None
    assert resolved.resolved is False


@pytest.mark.parametrize(
    "raw",
    [
        "Meshes\\Clutter\\CommonTableRound01.NIF",
        "Data/meshes/clutter/commontableround01.nif",
        "/meshes/clutter/commontableround01.nif",
    ],
)
def test_paths_are_normalized(instance: Path, raw: str) -> None:
    assert normalize_logical_path(raw) == "meshes/clutter/commontableround01.nif"
    resolver = _resolver(instance)
    [resolved] = resolver.resolve([raw])
    assert resolved.logical == "meshes/clutter/commontableround01.nif"
    assert resolved.winner is not None


def test_materialize_writes_loose_and_archive_bytes(instance: Path, tmp_path: Path) -> None:
    resolver = _resolver(instance)
    out_dir = tmp_path / "materialized"
    resolutions = resolver.resolve(
        ["textures/clutter/loose_beats_archive.dds", "meshes/clutter/commontableround01.nif"]
    )
    resolver.materialize(resolutions, out_dir)

    loose = out_dir / "textures" / "clutter" / "loose_beats_archive.dds"
    archived = out_dir / "meshes" / "clutter" / "commontableround01.nif"
    assert loose.read_bytes() == b"LOOSE-DDS"
    assert archived.read_bytes() == b"VANILLA-NIF"
    assert resolutions[0].materialized is not None
    assert resolutions[1].winner is not None and resolutions[1].winner.size == len(b"VANILLA-NIF")
    assert not (out_dir / ".extract-tmp").exists()


def test_stats_count_sources(instance: Path) -> None:
    resolver = _resolver(instance)
    resolutions = resolver.resolve(
        [
            "textures/clutter/loose_beats_archive.dds",
            "meshes/clutter/shared.nif",
            "meshes/nope.nif",
        ],
        collect_losers=True,
    )
    assert resolver.stats(resolutions) == {
        "requested": 3,
        "resolved": 2,
        "missing": 1,
        "from_loose": 1,
        "from_archive": 1,
        "overridden": 2,  # loose over vanilla, plus the two archives sharing a NIF
        "materialized": 0,
        "errors": 0,
    }


def test_cli_resolve_assets_json_and_materialize(instance: Path, tmp_path: Path) -> None:
    # The CLI builds its own bgs-archive reader, so point it at a runner-free fake
    # by injecting through the env-independent constructor patch used in tests.
    import mo2_assets_engine.asset_resolver as resolver_module

    original = resolver_module.BgsArchiveReader
    fake = FakeArchiveReader(
        {
            "Skyrim - Meshes0.bsa": {"meshes/clutter/commontableround01.nif": b"VANILLA-NIF"},
            "Skyrim - Textures0.bsa": {},
            "ModPlugin.bsa": {},
        }
    )
    resolver_module.BgsArchiveReader = lambda *args, **kwargs: fake  # type: ignore[assignment]
    try:
        out_dir = tmp_path / "cli-out"
        result = runner.invoke(
            app,
            [
                "resolve-assets",
                "--root",
                str(instance),
                "--path",
                "meshes\\clutter\\CommonTableRound01.nif",
                "--materialize",
                str(out_dir),
                "--json-out",
                str(tmp_path / "report.json"),
            ],
        )
    finally:
        resolver_module.BgsArchiveReader = original  # type: ignore[assignment]

    assert result.exit_code == 0, result.output
    payload = json.loads(result.output)
    assert payload["schema"] == "mo2-assets-resolve/v1"
    assert payload["instance"]["profile"] == "Default"
    assert payload["instance"]["game"] == "skyrim"
    assert payload["sources"][0]["winner"]["archive"] == "Skyrim - Meshes0.bsa"
    assert payload["stats"]["materialized"] == 1
    assert (out_dir / "meshes" / "clutter" / "commontableround01.nif").read_bytes() == b"VANILLA-NIF"
    written = json.loads((tmp_path / "report.json").read_text(encoding="utf-8"))
    assert written["sources"][0]["logical"] == "meshes/clutter/commontableround01.nif"


def test_cli_rejects_unknown_game(instance: Path) -> None:
    result = runner.invoke(app, ["resolve-assets", "--root", str(instance), "--path", "a.nif", "--game", "nope"])
    assert result.exit_code != 0


# --- NIF texture extraction, roster rows, and the disk index cache -----------

def test_nif_texture_extraction_reads_embedded_dds_paths(tmp_path: Path) -> None:
    from mo2_assets_engine.nif_textures import extract_texture_paths

    nif = tmp_path / "table.nif"
    # A minimal byte soup carrying the two shapes real NIFs use: a length-prefixed
    # BSShaderTextureSet slot and an older NiSourceTexture path.
    payload = (
        b"Gamebryo File Format, Version 20.2.0.7\\x00"
        + b"\\x00\\x2b\\x00textures\\\\clutter\\\\common\\\\table01.dds\\x00"
        + b"\\x1d\\x00textures\\\\clutter\\\\common\\\\table01_n.dds\\x00"
        + b"textures\\\\clutter\\\\common\\\\table01.dds\\x00"
    )
    nif.write_bytes(payload)
    assert extract_texture_paths(nif) == [
        "textures/clutter/common/table01.dds",
        "textures/clutter/common/table01_n.dds",
    ]


def test_paths_file_rows_keep_spaces_inside_the_path(tmp_path: Path) -> None:
    from mo2_assets_engine.cli.app import _collect_paths

    roster = tmp_path / "refr-list.txt"
    roster.write_text(
        "# comment\n"
        "refr-000DEC56 meshes/clutter/dining set/basictankard01.nif 223.0 872.0 1.0 0.0 0.0 0.0 1.0\n"
        "meshes/clutter/common/commontableround01.nif\n"
        "refr-0003327A meshes/clutter/common/barrel01.nif -1.0 2.0 3.0\n",
        encoding="utf-8",
    )
    assert _collect_paths(None, roster) == [
        "meshes/clutter/dining set/basictankard01.nif",
        "meshes/clutter/common/commontableround01.nif",
        "meshes/clutter/common/barrel01.nif",
    ]


def test_index_cache_reuses_unchanged_mods_and_archives(tmp_path: Path) -> None:
    root = tmp_path / "MO2"
    game_data = root / "game" / "Data"
    game_data.mkdir(parents=True)
    (game_data / "Skyrim - Meshes0.bsa").write_bytes(b"stub")
    (game_data / "Skyrim.esm").write_bytes(b"TES4-ESM")
    (root / "ModOrganizer.ini").write_text(
        "[General]\n"
        "gameName=Skyrim Special Edition\n"
        f"gamePath=@ByteArray({str(root / 'game').replace(chr(92), chr(92) * 2)})\n"
        "selected_profile=@ByteArray(Default)\n",
        encoding="utf-8",
    )
    profile = root / "profiles" / "Default"
    profile.mkdir(parents=True)
    (profile / "modlist.txt").write_text("+Replacer\n", encoding="utf-8")
    (profile / "plugins.txt").write_text("", encoding="utf-8")
    (profile / "Skyrim.ini").write_text(
        "[Archive]\nsResourceArchiveList=Skyrim - Meshes0.bsa\n", encoding="utf-8"
    )
    mod = root / "mods" / "Replacer"
    (mod / "textures" / "x").mkdir(parents=True)
    (mod / "textures" / "x" / "a.dds").write_bytes(b"DDS")

    archives = {"Skyrim - Meshes0.bsa": {"meshes/x/table.nif": b"NIF"}}
    reader = FakeArchiveReader(archives)
    cache_dir = tmp_path / "cache"

    cold = AssetResolver.from_instance(root=root, reader=reader, cache_dir=cache_dir)  # type: ignore[arg-type]
    # The game's own Data directory is a provider (Skyrim.esm is not a mod file).
    [esm] = cold.resolve(["Skyrim.esm"])
    assert esm.winner is not None and esm.winner.kind == "loose" and esm.winner.mod == "<game data>"
    [loose] = cold.resolve(["textures/x/a.dds"])
    assert loose.winner is not None and loose.winner.mod == "Replacer"
    [archived] = cold.resolve(["meshes/x/table.nif"])
    assert archived.winner is not None and archived.winner.archive == "Skyrim - Meshes0.bsa"
    assert cold.cache_stats.hit is False
    assert (cache_dir).exists()

    hot = AssetResolver.from_instance(root=root, reader=reader, cache_dir=cache_dir)  # type: ignore[arg-type]
    assert hot.cache_stats.hit is True
    assert hot.cache_stats.mods_rescanned == 0
    assert hot.cache_stats.archives_relisted == 0
    assert hot.cache_stats.mods_reused >= 2  # the mod plus the game Data pseudo-mod
    # Same answers from the cache.
    [esm_again] = hot.resolve(["Skyrim.esm"])
    assert esm_again.winner is not None and esm_again.winner.mod == "<game data>"

    # Touching the profile invalidates the index (a mod was enabled/disabled).
    (profile / "modlist.txt").write_text("+Replacer\n", encoding="utf-8")
    import os
    import time

    os.utime(profile / "modlist.txt", (time.time() + 5, time.time() + 5))
    rebuilt = AssetResolver.from_instance(root=root, reader=reader, cache_dir=cache_dir)  # type: ignore[arg-type]
    assert rebuilt.cache_stats.mods_rescanned >= 1

# --- multi-game specifics ----------------------------------------------------


def test_archive_stored_case_is_used_for_extraction(tmp_path: Path) -> None:
    """FO4 BA2s store mixed case; extract --filter matches the stored spelling."""
    from mo2_assets_engine.bgs_archive import BgsArchiveReader

    calls: list[list[str]] = []

    def runner(command: list[str]) -> str:
        calls.append(command)
        if command[1] == "list":
            return json.dumps(
                {"ok": True, "data": [{"path": "Meshes/Landscape/Grass/GSCrackedMudGrass01.nif", "size": 3387}]}
            )
        out_dir = Path(command[command.index("--out") + 1])
        stored = command[command.index("--filter") + 1]
        target = out_dir / stored.replace("/", "\\")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(b"NIF-CONTENT")
        return json.dumps({"ok": True, "data": {"extracted_count": 1, "paths": [stored]}})

    archive = tmp_path / "Test - Main.ba2"
    archive.write_bytes(b"stub")
    reader = BgsArchiveReader(runner=runner)
    extracted = reader.extract_member(
        archive, "meshes/landscape/grass/gscrackedmudgrass01.nif", tmp_path / "out"
    )
    assert extracted.read_bytes() == b"NIF-CONTENT"
    extract_call = next(call for call in calls if call[1] == "extract")
    assert extract_call[extract_call.index("--filter") + 1] == "Meshes/Landscape/Grass/GSCrackedMudGrass01.nif"


def test_material_references_are_extracted_from_fo4_models() -> None:
    from mo2_assets_engine.nif_textures import extract_asset_paths_from_bytes

    payload = (
        b"Gamebryo File Format, Version 20.2.0.7\x00"
        b"\x2b\x00materials\\landscape\\ground\\glowingseacrackedmud01.bgsm\x00"
        b"\x1d\x00textures\\landscape\\ground\\glowingseacrackedmud01_d.dds\x00"
    )
    refs = extract_asset_paths_from_bytes(payload)
    assert refs["materials"] == ["materials/landscape/ground/glowingseacrackedmud01.bgsm"]
    assert refs["textures"] == ["textures/landscape/ground/glowingseacrackedmud01_d.dds"]


def test_bgsm_texture_slots_are_extracted_from_the_material() -> None:
    from mo2_assets_engine.nif_textures import extract_texture_paths_from_bytes

    # A BGSM stores its slots as path strings; the versioned binary header is opaque.
    bgsm = (
        b"BGSM\x02\x00\x00\x00"
        + b"\x00" * 40
        + b"textures\\landscape\\ground\\glowingseacrackedmud01_d.dds\x00"
        + b"textures\\landscape\\ground\\glowingseacrackedmud01_n.dds\x00"
    )
    assert extract_texture_paths_from_bytes(bgsm) == [
        "textures/landscape/ground/glowingseacrackedmud01_d.dds",
        "textures/landscape/ground/glowingseacrackedmud01_n.dds",
    ]


def test_starfield_archives_come_from_game_root_ini(tmp_path: Path) -> None:
    """Starfield's archive inventory lives in <game>/Starfield.ini, not the profile."""
    root = tmp_path / "SFMO2"
    game = root / "game"
    data = game / "Data"
    data.mkdir(parents=True)
    for name in ("Starfield - MeshesPatch.ba2", "Starfield - Textures01.ba2", "Mod - Main.ba2"):
        (data / name).write_bytes(b"stub")
    (game / "Starfield.ini").write_text(
        "[Archive]\n"
        "SResourceArchiveList=Starfield - MeshesPatch.ba2\n"
        "sResourceIndexFileList=Starfield - Textures01.ba2\n",
        encoding="utf-8",
    )
    (root / "ModOrganizer.ini").write_text(
        "[General]\n"
        "gameName=Starfield\n"
        f"gamePath=@ByteArray({str(game).replace(chr(92), chr(92) * 2)})\n"
        "selected_profile=@ByteArray(Default)\n",
        encoding="utf-8",
    )
    profile = root / "profiles" / "Default"
    profile.mkdir(parents=True)
    (profile / "modlist.txt").write_text("+Mod\n", encoding="utf-8")
    (profile / "plugins.txt").write_text("*Mod.esm\n", encoding="utf-8")
    (profile / "StarfieldCustom.ini").write_text(
        "[Archive]\nAutomaticArchiveInvalidation=true\n", encoding="utf-8"
    )
    mod = root / "mods" / "Mod"
    mod.mkdir(parents=True)
    (mod / "Mod.esm").write_bytes(b"TES4")
    (mod / "Mod - Main.ba2").write_bytes(b"stub")

    reader = FakeArchiveReader(
        {
            "Starfield - MeshesPatch.ba2": {"meshes/rocks/rock01.nif": b"NIF"},
            "Starfield - Textures01.ba2": {"textures/rocks/rock01_d.dds": b"DDS"},
        }
    )
    resolver = AssetResolver.from_instance(root=root, reader=reader)  # type: ignore[arg-type]
    assert resolver.game.value == "starfield"
    names = [source.name for source in resolver.archive_sources]
    assert "Starfield - MeshesPatch.ba2" in names
    assert "Starfield - Textures01.ba2" in names
    [resolved] = resolver.resolve(["meshes/rocks/rock01.nif"])
    assert resolved.winner is not None and resolved.winner.archive == "Starfield - MeshesPatch.ba2"


def test_bytearray_values_are_decoded_from_qt_escapes() -> None:
    from mo2_assets_engine.instance import _decode_byte_array

    assert _decode_byte_array(r"\xe6\xb5\x8b\xe8\xaf\x95") == "测试"
    assert _decode_byte_array(r"C:\\Games\\Skyrim") == r"C:\Games\Skyrim"

# --- bare profiles and no-MO2 mode -----------------------------------------


def test_profile_without_inis_falls_back_to_game_default_ini(tmp_path: Path) -> None:
    """Classic `Default` has no profile INI; MO2 keeps the game's defaults in the install."""
    root = tmp_path / "MO2"
    game = root / "Stock Game" / "Skyrim Special Edition"
    (game / "Data").mkdir(parents=True)
    (game / "Data" / "Skyrim - Meshes0.bsa").write_bytes(b"stub")
    (game / "Data" / "Skyrim - Textures4.bsa").write_bytes(b"stub")
    (game / "Skyrim_Default.ini").write_text(
        "[Archive]\n"
        "sResourceArchiveList=Skyrim - Meshes0.bsa\n"
        "sResourceArchiveList2=Skyrim - Textures4.bsa\n",
        encoding="utf-8",
    )
    (root / "ModOrganizer.ini").write_text(
        "[General]\n"
        "gameName=Skyrim Special Edition\n"
        f"gamePath=@ByteArray({str(game).replace(chr(92), chr(92) * 2)})\n"
        "selected_profile=@ByteArray(Default)\n",
        encoding="utf-8",
    )
    profile = root / "profiles" / "Default"
    profile.mkdir(parents=True)
    (profile / "modlist.txt").write_text("", encoding="utf-8")
    (profile / "plugins.txt").write_text("", encoding="utf-8")
    # No Skyrim.ini / SkyrimCustom.ini at all, like the real Classic Default profile.

    reader = FakeArchiveReader(
        {
            "Skyrim - Meshes0.bsa": {"meshes/rubble/rock01.nif": b"NIF"},
            "Skyrim - Textures4.bsa": {"textures/dungeons/stone05.dds": b"DDS"},
        }
    )
    resolver = AssetResolver.from_instance(root=root, reader=reader)  # type: ignore[arg-type]
    names = [source.name for source in resolver.archive_sources]
    assert names == ["Skyrim - Meshes0.bsa", "Skyrim - Textures4.bsa"]
    resolved = resolver.resolve(["meshes/rubble/rock01.nif", "textures/dungeons/stone05.dds"])
    assert [item.winner.archive if item.winner else None for item in resolved] == [
        "Skyrim - Meshes0.bsa",
        "Skyrim - Textures4.bsa",
    ]


def test_data_dir_mode_resolves_loose_and_archives_without_mo2(tmp_path: Path) -> None:
    game = tmp_path / "Skyrim Special Edition"
    data = game / "Data"
    data.mkdir(parents=True)
    (data / "Skyrim.esm").write_bytes(b"TES4-ESM")
    (data / "Update.esm").write_bytes(b"TES4-UPD")
    (data / "Skyrim - Meshes0.bsa").write_bytes(b"stub")
    (data / "Unofficial Patch.bsa").write_bytes(b"stub")
    (data / "A Later Patch.bsa").write_bytes(b"stub")
    (game / "Skyrim_Default.ini").write_text(
        "[Archive]\nsResourceArchiveList=Skyrim - Meshes0.bsa\n", encoding="utf-8"
    )
    plugins = tmp_path / "plugins.txt"
    plugins.write_text("*Unofficial Patch.esp\n*A Later Patch.esp\n", encoding="utf-8")

    reader = FakeArchiveReader(
        {
            "Skyrim - Meshes0.bsa": {"meshes/vanilla/rock01.nif": b"NIF"},
            "Unofficial Patch.bsa": {"meshes/vanilla/rock01.nif": b"NIF-PATCH", "meshes/patched/x.nif": b"X"},
            "A Later Patch.bsa": {"meshes/vanilla/rock01.nif": b"LATER"},
        }
    )
    resolver = AssetResolver.from_data_dir(data_dir=data, plugins_file=plugins, reader=reader)  # type: ignore[arg-type]
    assert resolver.instance.game_name == "Skyrim Special Edition"
    names = [source.name for source in resolver.archive_sources]
    # INI list first, then the plugin-named archive (higher rank).
    assert names[:2] == ["Skyrim - Meshes0.bsa", "Unofficial Patch.bsa"]
    loose = resolver.resolve(["Skyrim.esm", "Update.esm"])
    assert all(item.winner is not None and item.winner.kind == "loose" for item in loose)
    [patched] = resolver.resolve(["meshes/vanilla/rock01.nif"], collect_losers=True)
    assert patched.winner is not None
    assert patched.winner.archive == "A Later Patch.bsa"
    assert len(patched.losers) == 2


def test_data_dir_cli_requires_exactly_one_mode(tmp_path: Path) -> None:
    from typer.testing import CliRunner

    from mo2_assets_engine.cli.app import app

    runner = CliRunner()
    neither = runner.invoke(app, ["resolve-assets", "--path", "a.nif"])
    assert neither.exit_code == 2
    assert "one of --root or --data-dir is required" in neither.output
    both = runner.invoke(
        app, ["resolve-assets", "--root", str(tmp_path), "--data-dir", str(tmp_path), "--path", "a.nif"]
    )
    assert both.exit_code == 2
    assert "use either --root" in both.output
