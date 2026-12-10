# Starfield exterior build (placed objects + terrain surface)

Two scripts that turn a solved exterior worldspace into the files a Godot scene reads:

| script | role |
|---|---|
| `scripts/starfield_exterior_build.py` | per-base scene build: geometry, node-chain matrices, base colour; `--shard i/N` / `--merge N` / `--prepare` |
| `scripts/starfield_exterior_shards.py` | run N shards in parallel with a stall watchdog, then merge |
| `scripts/starfield_exterior_bases.py` | index static base records (formID → signature, EDID, MODL) into the `--bases` input |

Nothing about a particular machine is baked in: every input is an argument or an environment
variable (`BGS_STARFIELD_DATA`, `BGS_SCENE_BIN`, `BGS_ARCHIVE_BIN`, `BGS_EXTERIOR_WORK`,
`BGS_STARFIELD_ESM`). Archives — mesh, material and texture — are read through `bgs-archive`, the
repository's single archive front end; no second BA2 reader is vendored beside these scripts.

## Inputs

- `--refs` — reference placements: `{"refs": [{formID, base, pos[3], rotation[3], xscl}]}`, one row
  per placed reference of the worldspace. Produced by the caller's own record source (xEdit
  automation in this repository; the artifact-era scanner that first produced it is not shipped
  here).
- `--bases` — static base records: `{"bases": {formID: {sig, edid, modl}}}`; `starfield_exterior_bases.py`
  writes this shape.
- `--data` — the game's `Data` directory, read-only.

## What one base resolves to

Path A (preferred) asks `inspect-diagnostic-scene` for one draw per `(geometry_block, mesh_slot)`
plus the `source_transform` chain, so the instance matrix is
`placement_matrix × serialized_root × retained_ancestor_locals × geometry_local`. Path B falls back
to `inspect-lit-object` mesh paths with the REFR pose alone; the census counts which bases needed it.

Every base's base colour comes from the same `inspect-lit-object` projection:

- a `*_color.dds` binding → the texture is copied into `scene/textures/` and referenced by name;
- a `constant_color_surface` (no DDS, no authored replacement, admitted by the material projection)
  → the material's own Layer0 linear tint is emitted as `"color": [r,g,b]`, so the renderer paints
  the real colour instead of a diagnostic stand-in;
- neither → counted under `colorTextureSkips` and drawn with a diagnostic shader.

## Outputs under `--work`

- `scene/meshes.json`, `scene/mesh_<id>.bin` (Godot axes), `scene/instances.json`
- `census.json` — coverage, failure classification, colour/texture counts, wall-clock
- `stall.json` / `run_summary.json` from the launcher

## Parallelism and its failure mode

Measured on a 25-cell exterior (6,705 references, 5,968 with a modelled base): **1,297 s wall with
six shards** after the fixes below, against 2–3 hours single-threaded.

Two throughput defects were found by timing one base at a time, not by adding workers:

1. the asset-supply retry loop counted *an already present file* as "supplied", so a material-level
   refusal retried its full 24 rounds (~3.5 s each) and then failed anyway — 97.7 s → 5.2 s per
   base once the loop only retries when a genuinely new file appears;
2. `extract_texture_dir` reported success for any member of an already-extracted stem family
   whether or not that member existed — the same class of endless retry.

Shards share one extraction cache safely: writes are temp-file + rename with retry (Windows refuses
the rename while a sibling's child process holds the target open), and archive extraction lands in
a private per-process staging directory before atomic placement. `--prepare` pays the fixed costs
once — the 105 MB material database and the texture index — because running those six times
concurrently is slower than serial.

## Terrain surface

The terrain albedo is a separate step (`starfield_exterior_terrain.py` in the artifact tree for now):

    BTD surface plane → per sample (palette slot, 12-bit weight) + per-cell LTEX FormID table
    LTEX (plugin)      → BNAM "Materials/Terrain/<Name>.mat"
    material (CDB)     → TextureSet slot 0 = *_color.dds

The builder emits `terrain_index.bin` (640×640 u8, one texel per BTD sample, value = material
index) plus `terrain.json` (material table, grid geometry, tiling); the Godot terrain shader samples
the index grid at the world position and picks the matching texture. Dominant layer only — the
second layer and per-quadrant palettes are recorded but not blended yet.
