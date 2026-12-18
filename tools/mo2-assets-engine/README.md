# mo2-assets-engine

Offline analyzer for MO2 profile state, loose files, and BA2/BSA archives.
Reads `modlist.txt` + `plugins.txt` + the profile's game INIs + `ModOrganizer.ini`
directly from disk; **MO2 does not need to be running**.

Computes the same conflict buckets as MO2's internal
`ModInfoWithConflictInfo::doConflictCheck()`:

- loose-vs-loose (decided by modlist priority)
- loose-vs-archive (loose always wins)
- archive-vs-archive (decided by archive load order)

Used by:
- `mo2-assets` CLI (this package)
- `mo2-assets-inspector` MO2 IPluginTool plugin (planned)
- the `mo2_assets_resolve` MCP tool (`include_archives: true`) through the sidecar

## Resolving assets by MO2 priority (`resolve-assets`)

This is the scene-exporter entry point: give it a portable instance root, a profile
name and logical Data paths, and it answers *which provider the game would actually
see* — a mod's loose file, a specific archive's entry, or nothing. With
`--materialize <dir>` it writes the winning bytes so the consumer can use that
directory as its asset root.

    mo2-assets resolve-assets \
      --root "<MO2_ROOT>" \
      --profile "JueLun V3" \
      --paths-file inn-hall-paths.txt \
      --collect-losers \
      --materialize .\materialized \
      --json-out resolve.json

Options:

- `--root` portable MO2 root (the directory with `ModOrganizer.ini`).
- `--profile` profile name; defaults to the instance's `selected_profile`.
- `--path` repeatable logical path (comma-separated values are split too), or
  `--paths-file` with one path per line (`#` comments allowed).
- `--materialize DIR` write the winning bytes under `DIR/<logical path>`.
- `--json-out FILE` write the same JSON report to a file as well.
- `--collect-losers` enumerate every losing provider (indexes more archives).
- `--include-nif-textures` read the DDS paths the resolved NIFs reference and resolve
  + materialize those too, in the same call (no caller-side NIF scanning). The
  standalone step is `mo2-assets nif-textures --paths-file <nif list> [--root DIR]`.
- `--cache-dir DIR` persist the mod/archive index and reuse it while nothing changed:
  cold Classic run 33 s, hot run 2 s (parse only) / 9 s with 1.2 GB materialized.
  The index checks profile inputs by content and file metadata, mod roots and nested
  directory timestamps, and archive size, mtime, file ID and change time. It retains
  stored path spelling and escapes glob metacharacters for literal extraction. Plugin
  order and loose precedence are evaluated again on each invocation. `--rebuild-cache`
  forces a rebuild. Managed scene lookups verify each cached member's SHA-256 before
  reuse. A preserved caller file is marked `kept_existing` in the report.
  Materialization groups exact winners by archive and reads dependencies from the
  bytes just staged; pre-existing output is not used to discover dependencies.
- `--frozen-root DIR` additionally report, per path, whether that frozen root also
  has the file and whether its bytes match the winner (`frozen_root.matches_winner`).
- `--game` override game detection (normally from `ModOrganizer.ini gameName`).

The game's own `Data` directory participates as the lowest-priority loose provider
(`<game data>`), so `Skyrim.esm`, `interface/*.swf` and other vanilla files resolve
too — a mod shipping the same path still wins.

## Resolving assets by MO2 priority

Under an MO2 instance the resolver reproduces the VFS precedence: mod loose files beat
archive members, and archives load in game-INI order then by plugin attachment, later
rank winning. `--root <instance> --profile <name>` is the MO2 mode; `--data-dir` is the
**stock / Data-only mode** (no MO2 at all), documented under "Two modes" below.

## Two modes

- **MO2 instance**: `--root <instance> [--profile <name>]` — mods, their loose files and
  their archives participate in precedence.
- **Bare game Data** (stock session, no MO2 at all): `--data-dir <game>\Data
  [--plugins plugins.txt]`. Data itself is the whole virtual file system: its loose
  files (`Skyrim.esm`, `interface/*.swf`) and its BSA/BA2 archives resolve, and
  plugin-named archives (`<plugin>.bsa`, `<plugin> - Textures.bsa`) are attached in
  the order the plugins file lists. Without a plugins file, archives rank by the game
  INI lists, then by name.

```
mo2-assets resolve-assets --data-dir "<SKYRIM_ROOT>\Data" \
    --plugins <profile>\plugins.txt --paths-file <paths> --materialize <dir>
```

## Archive-list fallbacks

Reading the archive inventory takes this order and stops at the first source that
enumerates anything:

1. profile INIs (`Skyrim.ini`, `SkyrimCustom.ini`, `Fallout4.ini`, …, `StarfieldCustom.ini`);
2. game install INIs (`<game>\Skyrim.ini`, `<game>\Starfield.ini`, …) and MO2's pristine
   copy (`<game>\Skyrim_Default.ini`, which a portable Stock Game carries);
3. `%USERPROFILE%\Documents\My Games\<game>\<game>.ini`;
4. plugin-named archives for the enabled plugins;
5. every archive in Data, by name.

Steps 2–3 matter because a bare profile (Classic `Default`) has no game INI of its own:
without the fallback it resolved 0 archives and therefore 0 assets.

## Games

| Game | Archive inventory source | Notes |
|---|---|---|
| Skyrim LE/SE/AE/VR | profile `Skyrim.ini` `[Archive]` | BSA v103/v104/v105 |
| Fallout 4 | profile `Fallout4.ini` + `Fallout4Custom.ini` | BA2 v1 GNRL/DX10; BA2s store mixed-case member names |
| Starfield | **`<game>\Starfield.ini`** `SResourceArchiveList` + `sResourceIndexFileList`, then the profile's `StarfieldCustom.ini` | BA2 v2 GNRL / v3 DX10 |

Two details that are easy to get wrong:

- **Archive list location**: Starfield keeps its archive inventory in the game root's
  `Starfield.ini`; the MO2 profile's `StarfieldCustom.ini` only carries `[Archive]`
  switches. Both are unioned, game root first (vanilla ranks lowest).
- **Member-name case**: `bgs-archive extract --filter` matches the *stored* path
  case-sensitively and FO4 BA2s store mixed case (`Meshes/Landscape/Grass/...`), so
  extraction uses the archive's own spelling while resolution stays lowercase.

`--include-nif-textures` follows each game's material convention:

- Skyrim / generic NIFs: DDS paths embedded in the model.
- Fallout 4: models reference `materials/**.bgsm|bgem`; those materials are resolved
  and their texture slots (also stored as path strings) are resolved in the same call.
- Starfield: `.mat` files are CDB-keyed, so the material -> texture step belongs to the
  Starfield scene tooling; here `.mesh` / `.dds` / `.mat` files themselves resolve and
  materialize.

Path normalization (input and output): lowercase, forward slashes, no `Data/`
prefix — `meshes/clutter/common/commontableround01.nif`. Backslashes, mixed case and
a leading `Data/` are accepted on input.

### Resolution rules

1. **Loose files beat archive entries.** Among loose files the enabled mod with the
   highest MO2 priority wins (`modlist.txt` top = highest).
2. Otherwise the winner is an archive entry. Archives are ranked by load order: the
   archives named in the profile's game INIs (`sResourceArchiveList`,
   `sResourceArchiveList2`, `sResourceIndexFileList`, ...) first, in listed order,
   then archives attached to enabled plugins by the runtime naming convention
   (`<Plugin>.bsa`, `<Plugin> - Textures.ba2`, ...) in plugin load order.
   Higher rank == loads later == wins.
3. A path nobody provides is reported in `missing`, never invented.

Archive members are read with the team's `bgs-archive` CLI (`--json list` /
`--json extract --filter`); loose files are only read. Override the executable with
`BGS_ARCHIVE_EXE` if it is not at `<WORKSPACE>\.dsh\tools\bgs-archive\bgs-archive.exe`.

### JSON contract (`schema: mo2-assets-resolve/v1`)

```json
{
  "schema": "mo2-assets-resolve/v1",
  "instance": {"root": "...", "profile": "...", "game": "skyrim",
               "game_path": "...", "mods": 522, "plugins": 438},
  "sources": [
    {
      "logical": "meshes/clutter/common/commontableround01.nif",
      "winner": {"kind": "loose", "mod": "…Vanilla Table Replacers",
                 "priority": {"mod_priority": 86},
                 "size": 320797, "path": "…\\mods\\…\\commontableround01.nif"},
      "losers": [{"kind": "archive", "mod": "<game data>",
                  "archive": "Skyrim - Meshes0.bsa",
                  "priority": {"archive_rank": 5, "origin": "ini"}}],
      "conflict": true,
      "bytes": 320797,
      "sha256": "…",            // after materialize (or for loose winners)
      "materialized": "…\\materialized\\meshes\\clutter\\common\\commontableround01.nif"
    }
  ],
  "materialized_root": "…\\materialized",
  "stats": {"requested": 8, "resolved": 4, "missing": 4, "from_loose": 4,
            "from_archive": 0, "overridden": 3, "materialized": 4, "errors": 0,
            "cache": {"hit": true, "mods_reused": 523, "archives_reused": 107, "load_seconds": 1.02}},
  "nif_textures": {"nifs": 151, "textures": 370, "per_nif": {"…": ["textures/…"]}},
  "missing": ["…"]
}
```

`winner.kind` is `loose` or `archive`; an archive winner also carries `archive` and
`entry`. `sha256` is the hash of the bytes a consumer reads (the materialized file,
or the loose source file); it lets a consumer pin "this came from a mod, not from a
same-named vanilla file". Exit code is non-zero only for a usage/instance error —
missing paths are data, not failure.

## Other subcommands

    mo2-assets summary             --profile <MO2_Root>/profiles/Default [--format json]
    mo2-assets mod-conflicts NAME  --profile <...> [--format json]
    mo2-assets resolve-file PATH   --profile <...>        # loose-only, single path
    mo2-assets archive-inventory NAME --profile <...>     # archive members per mod

## Tests

    cd tools/mo2-assets-engine && python -m pytest -q
