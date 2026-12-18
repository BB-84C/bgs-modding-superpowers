# bgs-scene (development)

## Current development route: Godot primary backend

**Owner decision, 2026-11-13:** develop an independent Godot worker as the shared
main renderer. Retain the BGS resource parsers, xEdit native in-memory record
export, and game-specific material and scene adapters. The renderer must run
without Creation Kit or a game process; this does not require writing another
GPU engine, and Godot does not natively interpret BGS formats.

See [development-route.md](docs/development-route.md) for responsibilities,
bounded prototype evidence, capability status and the transition sequence.

The source-level [managed developer guide](docs/godot-managed-entry.md)
documents explicit inputs, session control and layer-specific exits.
Controlled local end-to-end measurements and an independent runtime review
are complete; final acceptance and distribution remain separate.
The CPU exporter and finite Godot package consumer are now implemented for an
internal Starfield development slice. **Bounded acceptance, 2026-11-14:
`ACCEPT_BOUNDED_G2A_CPU_PACKAGE_GODOT_ENTRY`.**
The new [scene-package developer guide](docs/scene-package.md) documents the
separate `bgs-scene-export export-scene-package` command, internal v1 data and
finite four-frame Godot invocation. This is not a shipped API, installed product,
persistent worker or production IPC. The earlier fresh unsaved xEdit-to-Godot
research loop remains accepted in its own scope; it does not qualify a fresh
live-editor connection to the new package exporter. FO4, TES5 classic and TES5 NG
remain unqualified on Godot, and full CELL/world assembly is not implemented.

The native CLI below is the currently implemented tool. Its D3D11/WARP renderer
is frozen for reference and regression use, not continued generic-engine
development. Existing commands, examples and contracts still describe that
native tool, not the future Godot worker. Historical source-stage instructions
below do not authorize reopening accepted slices or building a second engine.

## CPU package and finite Godot consumer (development)

The CPU-only exporter loads qualified frozen-root NIF/mesh/CDB/DDS resources
through the retained typed parsers and publishes a complete owned scene package.
The independent Godot consumer reads that package, not the original resources,
old WARP outputs or a session database. The package's physical source receipts
are not current MO2 VFS or resource-winner evidence.

Recorded CPU qualification built 13 targets and completed 17 planned root
operations with exit zero. The real mixed package contains 2 assets, 6 shared
surfaces, 3 instances, 11 draws and 17 textures with 187 original mips. The actual
software D3D12/Mobile capture has four 640x360 frames; camera and target-placement
controls change pixels, and restoration is raw-RGBA identical to baseline.
The supplementary generated typed fixture also executed actual software GPU
capture with 4 textures / 10 mips (3/1/3/3), including color 4x2 and normal 1x1.
It is synthetic typed data with no NIF parsing, not another real-game asset.
The controller accepted this bounded CPU-package-to-finite-Godot entry after
fresh whole-change review. This is not full G2 acceptance or a hardware baseline.
Sampler mip-count assignments are source-bound with actual upload guards, not
direct GPU uniform queries. See the [development route](docs/development-route.md)
for the evidence boundaries and [scene-package.md](docs/scene-package.md) for
build, ownership, budgets, invocation and readback.

## CPU-only Skyrim terrain inspection (development)

Build only the `bgs-scene-terrain` target (and optionally
`bgs_scene_skyrim_terrain_tests`); it does not compile or link the legacy GPU
renderer. The CLI accepts an explicit version-specific frozen Data directory
containing a previously extracted BTR, and writes one JSON envelope to stdout:

```text
bgs-scene-terrain inspect-land --game skyrim-se-classic|skyrim-ng --root ABS_FROZEN_DATA --input meshes/terrain/.../TILE.btr
```

`data` contains stored object-space XYZ, widened stored half UV, flat triangle
indices in original order, the source row-major `parent*local` matrix (column
vectors), the linked subtype-18 shader and all nine authored `BSShaderTextureSet`
strings and normalized logical keys. Empty slots have null normalized keys.
`ignored_water` reports any reachable authored WATER branch without decoding
its geometry. The fourth vertex word remains uninterpreted and unexported.
The tool does not open DDS files, evaluate a shader, infer tile or CELL placement,
read plugins, or assemble/render a world. This opt-in path does not change
which lighting shaders/water blocks the ordinary asset renderer accepts.

`inspect-water --game skyrim-se-classic|skyrim-ng` explicitly exports the
qualified BS100 WATER mesh; it does not change `inspect-land`. See the
[BS100 water geometry contract](docs/skyrim-btr-water-export.md).

All following native command examples and target/command rosters retain their
original reference-stage meaning. They describe `bgs-scene`, not the separate
CPU exporter, terrain inspector or Godot executable, and remain frozen historical procedures.

## Frozen native CLI reference

Version `0.1.0-dev`. Windows x64, C++20, MSVC and the installed Windows SDK.
This local development CLI reads raw linked legacy Fallout 4, Skyrim SE classic
and qualified Skyrim NG static assets and draws a local base-color preview with
D3D11 WARP.
It also provides qualified CPU-only Starfield material-database and external-mesh
inspection. Those commands do not produce a Starfield frame or bind a scene.
Separate selected-geometry commands now provide a runtime-accepted, checked
reference base-map preview for a qualified Starfield static geometry. This is
not a whole-asset, PBR, game-image-fidelity or world-scene renderer.
Controlled instance placement is now runtime-accepted for each of those four
source input lines. It repeats one loaded source, not multiple different assets.
It does not launch a game or Creation Kit. A relocated executable is not an
installed plugin or a portable installer.

The bounded authored-lit object and instance-scene paths have separate runtime
verification; that does not establish REFR or game-world placement. A new
SOURCE-stage reference-ingress preparation route is described below. It uses
fresh MCP captures and a Python standard-library adapter to prepare explicit
matrix arguments for the same native renderer. It is not an xEdit client,
plugin-file parser, JSON-input renderer or hidden CK/game worker.

Implemented CLI commands:

```text
bgs-scene capabilities [--json]
bgs-scene help [--json]
bgs-scene inspect --game GAME --root ROOT --input LOGICAL_NIF
bgs-scene render-asset --game GAME --root ROOT --input LOGICAL_NIF --out NEW_DIR
                      [--device warp] [--width 1280] [--height 720]
                      [--yaw-deg 35] [--pitch-deg 25]
                       [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN]
bgs-scene inspect-material --game starfield --cdb FILE --material LOGICAL_MAT [--json]
bgs-scene inspect-mesh --game starfield --mesh FILE [--json]
bgs-scene inspect-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N [--mesh-slot 0] [--json]
bgs-scene render-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N --out NEW_DIR [--mesh-slot 0] [--device warp] [--width 1280] [--height 720] [--yaw-deg 35] [--pitch-deg 25] [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN] [--json]
bgs-scene inspect-membership --game starfield --root ROOT --input LOGICAL_NIF --root-block N [--json]
bgs-scene inspect-diagnostic-scene --game starfield --root ROOT --model MODEL_ID LOGICAL_NIF ROOT_BLOCK --place INSTANCE_ID MODEL_ID TX TY TZ RX RY RZ SCALE [--model ...] [--place ...] [--json]
bgs-scene render-diagnostic-scene --game starfield --root ROOT --model MODEL_ID LOGICAL_NIF ROOT_BLOCK --place INSTANCE_ID MODEL_ID TX TY TZ RX RY RZ SCALE --out NEW_DIR [--model ...] [--place ...] [--device warp] [--width 1280] [--height 720] [--yaw-deg 35] [--pitch-deg 25] [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN] [--json]
```

`caps` aliases `capabilities`; `--help` and `-h` alias `help`. All responses,
including usage errors, are one UTF-8 JSON envelope on stdout. Usage errors exit
nonzero with a typed error. Unknown or irrelevant options, repeated value
options, missing values, malformed numbers and nonfinite floats are rejected.
Repeated `--json` remains idempotent on the four legacy commands; the thirteen
Starfield-specific commands reject a repeated `--json`. Target coordinates are all-or-none.
`inspect` and `capabilities` do not create a graphics device. Linked system GPU
DLL imports are not evidence of device creation. Hardware is not selected as a
fallback. `GAME` is `fallout4`, `skyrim-se-classic` or `skyrim-ng`, within the
limited asset-preview formats below. These are three input lines for two games;
Starfield whole-asset binding/rendering is not part of that adapter table. In `capabilities`,
`formats_by_adapter` describes each adapter; the legacy `formats` field remains
FO4-scoped, as stated by `formats_compatibility_scope`. `games` remains the three
asset adapters. `command_game_support` separately restricts `inspect-material`
and `inspect-mesh` to Starfield; it does not add Starfield to `render-asset`.
`selected_geometry_games` separately lists `starfield`, with per-command support
for `inspect-geometry` and `render-geometry`. Capabilities describe implemented
entrypoints, not an acceptance receipt; selected-preview acceptance is recorded
separately from the earlier CPU-only milestone.
`controlled_instances` is a sub-capability of the existing inspect/render commands, not
a new command or scene protocol. It lists the four input lines and the four
inspect/render entrypoints that accept explicit placement groups, with a limit
of 64. The three asset `games` and separate Starfield selected mapping are unchanged.

## Native module boundary

The interface authority is [first-slice-contract.md](docs/first-slice-contract.md).
Concrete helpers are documented in `include/bgs_scene/core.hpp` and `asset.hpp`.

- `json.hpp`: output-only variant builder. Invalid UTF-8 and nonfinite numbers
  are rejected. It is not a JSON input parser.
- `core.hpp`: bounded little-endian `Reader`, binary16 conversion, BCrypt
  SHA-256, strict Windows UTF-8 paths, `FrozenRootProvider`, `OwnedOutput`.
- `asset.hpp`: geometry/material/texture DTOs, identity-default matrices and
  `T*R*S` helpers. Native loaders read NIF and DDS, plus external BGSM for FO4
  or embedded NIF lighting material for classic/NG. Generic draw DTOs are unchanged.
- `render.hpp`: camera/frame DTOs. The renderer consumes `LoadedAsset`, uploads
  actual vertices/UV/indices and texture mips, and returns tightly packed RGBA.
- `starfield_material.hpp`, `starfield_mesh.hpp`: separate CPU inspection APIs.
  Their two static libraries depend only on core, using the existing C++20,
  Windows SDK and static-CRT build. Generic `Vertex` (20 bytes), `Surface`,
  renderer/HLSL and CCW behavior are unchanged. The separate selected extension
  adds typed binding/base-map context and bounded DX10 format 72 support while
  preserving legacy DDS behavior.

`FrozenRootProvider` accepts an explicit existing physical root, bounds file
sizes and rejects traversal, DOS aliases, ADS and reparse paths. Its source
records contain runtime physical paths and hashes, not a VFS winner claim.
FO4 authored material paths are converted by `normalize_authored_material_path`
before any filesystem operation. The prefix is discarded at the `materials`
component boundary, not opened. Classic/NG follow the embedded shader's texture-set
reference and do not open the shader Name as an external material path.

`OwnedOutput(destination, protected_inputs)` rejects existing destinations and
overlap in either direction with protected inputs. Callers must pass every input
root/file. It writes into a random owned sibling and publishes by a non-replacing
rename. Its destructor makes best-effort cleanup; failure handlers should call
`cleanup()` explicitly to include any residue in their typed error response.
Consumers must not modify the staging tree concurrently or create reparse links
inside it. Staging is a local ownership mechanism, not a hostile-writer sandbox.

The CLI passes the explicit root itself and every consumed input file to that
guard. Outputs cannot be inside, equal to, or ancestors of the input root, even
if the destination does not exist. Use a separate owned output tree, not the
game's Data directory. A failure cleans only its own unpublished sibling stage;
any cleanup residue is named in the error. Existing results are never removed.

## Preview scope and readback

`base-color-local-v1` exposes three input lines over two static tree-shaped
NIF 20.2.0.7/User12 wire profiles:

- `fallout4`: BS130 with opaque local BGSM version 2.
- `skyrim-se-classic`: BS100 with default embedded lighting shader and a
  nine-slot texture set. `material.source` is the NIF. The empty `root_template`
  represents a field absent from that BS100 material, not resolved inheritance
  or a missing BGSM. Only diffuse slot 0 is loaded; other slots retain their
  source offsets and consumed/unconsumed status.
- `skyrim-ng`: the independently qualified NG input uses the same BS100 loader
  and embedded-material rules. `asset.game` retains the selected ID. Selection
  is the caller's explicit source declaration backed by separate qualification,
  not automatic installation-version detection from a BS100 header.

For the qualified object only, classic and NG NIF bytes match, but their actual
diffuse DDS bytes differ in mips 1 through 5. NG must consume its own qualified
DDS, not a classic substitution. This does not establish that all NG assets
share the classic layout or bytes.

The three `render-asset` lines accept legacy BC1/BC3 or explicitly laid out RGBA8 DDS. A declared mip chain
need not reach 1x1; the qualified classic BC1 chain has ten levels ending at 2x2.
The shared renderer, CCW source-front convention and camera/UV algorithms remain
unchanged. Diffuse-role sRGB sampling is a declared preview policy, not an sRGB
fact inferred from a legacy DDS header.

This is not a full engine shader. Adapter-specific material dependencies,
normal/specular slots, lighting and weather remain metadata with neutral
unconsumed warnings. FO4 root/wet-template references are not evaluated. Unsupported
draw features are rejected before creating a device. No substitute textures,
skin/controller defaults, implicit V flip or specular/hair tint are applied.
The frozen root is an explicit extracted resource tree, not a MO2 VFS winner.

The new output directory contains `frame.png`, `frame.rgba8`, `frame.json`, and
one `.vertices.f32le`/`.indices.u32le` pair per surface. Metadata carries source
hashes, raw decoder fields and offsets, material/dependency state, world/camera
matrices, mode/color policies, software device identity, own-process module
hashes and executable identity. Binary descriptors give relative path, byte
count, SHA-256, count, stride and encoding. Vertex buffers are source-local
position.xyz/uv.xy (20 bytes), not pretransformed positions. Index buffers widen
source u16 indices to u32 without reordering. `frame.json` records PNG/raw hashes;
the stdout envelope records `frame.json`'s hash without a circular self-hash.
These files are development evidence, not a frozen SceneIR or IPC protocol.
See [format-notes.md](docs/format-notes.md) for the precise limits.

## Starfield CPU inspection scope

`FILE` is an explicit physical CDB or external-mesh file read through the guarded
file/provider path. `LOGICAL_MAT` is the material's full logical identity, not a
basename or fixed database ID. The commands accept only their documented flags,
require all shown value arguments, and have no `--out`. They do not discover a
game, copy the CDB, accept predecoded JSON or create a graphics device. Results
use `data.inspection`, `data.native_process` and
`data.graphics_device_created=false` in the existing machine envelope.

Material inspection resolves the full three-word identity from raw CDB schema,
index and event data, replays selected inheritance in source order and follows
typed links. Raw null/zero, local/inherited values and source-constructor-derived
values retain separate authority. Derived texture read paths and packed RGBA8
are policies, not evaluated shaders. Selected unsupported USER/List/Map/controller
semantics fail explicitly; prior-database composition, JSON overrides and VFS
winner resolution are not implemented.

Static external-mesh v2 inspection retains original arrays, indices, packed
attributes, section ranges and LOD/meshlet/cull data. It does not bind a NIF,
choose a geometry LOD, animate, establish world units or render. Module-specific
typed errors such as `unsupported_version`, `unsupported_weights` and
`index_out_of_range` are preserved, not flattened into a claim of general format
support. See [starfield-inspection-contract.md](docs/starfield-inspection-contract.md).

## Starfield conditional membership inspection

`inspect-membership` requires an explicit decimal `--root-block N` declared by
the NIF footer. It reads one NIF through the frozen-root provider with a 32 MiB
file limit and returns `data.raw_graph` plus a separate `data.membership` view.
The qualified BS173/175 structural-prefix reader preserves raw bytes and opaque
ranges; the normal/stable-mode adapter derives member relationships without
changing the raw graph. Its matching assumptions are canonical ASCII interning
and ASCII case-insensitive substring matching. Necessary unknown objects or
unsupported matching inputs fail explicitly, not as silent no-matches.

No CDB, external mesh or DDS is consumed. No device or output directory is
created. The result declares `scope=conditional-membership`,
`world_transform_computed=false`, `render_qualified=false` and own-process
`audit(false)`. This is not full-scene/world support or rendering eligibility.
BS175 prefix inspection does not broaden the separate BS173 selected preview,
legacy whole-asset adapter roster or instance-command support. See the
[membership contract](docs/starfield-membership-contract.md).

## Starfield multi-model diagnostic scene

`inspect-diagnostic-scene` and `render-diagnostic-scene` accept repeatable
three-value `--model` and nine-value `--place` groups. Every placement names a
declared model; every model must be used. Complete request admission precedes
provider IO. The loader consumes all retained qualified static external slot-0
geometries, not one selected draw, and retains empty models. Unsupported necessary
members fail rather than becoming a silent subset.

The coordinates are caller-defined preview space. Each serialized NIF root is
included once before caller placement; there is no root reset, automatic
recentering or REFR/game-world mapping. Color comes from explicitly generated
valid DDS resources in `geometry-diagnostic-v1`, not original material evaluation
or a missing-texture fallback. The existing `base-color-local-v1` backend consumes
the Surface span without fabricating an aggregate source NIF.

Inspection returns a typed `scene` and CPU audit. Render writes PNG/RGBA, scene
metadata and flat-ordinal sidecars with model/NIF/root/block/slot/instance/matrix
attribution. Reused block numbers across NIFs cannot collide in sidecar names.
An overall zero-draw render fails before staging/device creation. The explicit
root and every actual required physical input remain protected. Material/GPU
fidelity, engine LOD/visibility and world-scene qualification are not implied;
legacy whole-asset, selected-preview and membership scopes stay separate. See
the [diagnostic scene contract](docs/diagnostic-scene-contract.md).

## Starfield selected-geometry preview

`inspect-geometry` and `render-geometry` require an explicit `--geometry-block N`;
there is no default-first or whole-model selection. `--mesh-slot` defaults to
zero and the effective slot is recorded. Slots are source presence declarations,
not automatically LODs. The source NIF supplies the unique static parent path,
root transform, material and external-mesh references. `ROOT` supplies the
logical resources and `FILE` supplies one external CDB. Material and texture
override flags are not accepted; inputs are not silently rebound.

The expression is `checked-reference-base-map-v1`, rendered by the existing
`base-color-local-v1` WARP backend. It proves the effective later-layer RGB
gates, identity first-layer tint, supported UV/addressing, constructor-default
authority and opaque/static draw state before reducing the selected material.
It is not a raw first-layer texture relabeled as a complete shader. Unsupported
effective dependencies fail explicitly; non-RGB channels remain unconsumed.
The CDB is read once without a per-surface or fixture copy. Raw NIF, mesh, CDB
and evaluated diffuse DDS are runtime inputs; research JSON is not.

The added DDS subset is DX10 `BC1_UNORM_SRGB` / DXGI 72, 2D, one resource,
non-cube. It uses the actual extended header and observed sRGB tag. Untagged
legacy diffuse sampling remains an explicit preview policy. No other DX10
format, texture array, PBR channel or full material evaluation is implied.

Inspection remains CPU-only. Rendering uses a new output directory and records
`preview_expression`, `scene_scope=selected-geometry-only`,
`whole_weapon_claim=false`, selected path/slot, unselected draws and material
guard evidence. Output protection covers the root, actual inputs and explicit
CDB parent. Raw source indices, including degenerate faces, remain intact.

Independent runtime/readback acceptance, two existing 720p observations and
pre-documentation mechanical checks are complete for the qualified selection.
The original material preview is dark but coherent; its checker/camera control
also shows a complete shape without obvious scattered triangles or edge
clipping. Those observations do not establish engine fidelity or resolve fine
dark-texture details. Checker, UV, TRS and camera samples provide the separate
numerical evidence. The controller's post-documentation audit passed with
unchanged non-documentation code and protected inputs. See the
[selected-preview contract](docs/starfield-selected-preview-contract.md) and
[development evidence index](../../.opencode/artifacts/bgs-scene-sf-p/acceptance.md).
The latter is ignored local evidence, not distributed product content.

## Controlled asset-instance preview

Only `inspect`, `render-asset`, `inspect-geometry` and `render-geometry` accept
the repeatable eight-value group:

```text
--instance ID TX TY TZ RX RY RZ SCALE
```

For example, a caller can request two placements of one supported asset:

```text
bgs-scene render-asset --game GAME --root ROOT --input LOGICAL_NIF --out NEW_DIR --instance left -2 0 0 0 0 0 1 --instance right 2 0 0 0 0 45 1
```

Starfield uses `render-geometry` with its required CDB and geometry-block flags
and recorded mesh slot, plus the same instance groups. IDs are unique,
case-sensitive, nonempty UTF-8, contain no control characters and are limited
to 256 bytes; they never become filenames. Translation uses caller-defined
preview units. Column-vector placement is `T * Rz * Ry * Rx * S`, rotations are
degrees and scale is uniform and positive. This is not BGS Euler, REFR or
game-world/unit interpretation.

Without `--instance`, existing source scope, fields and behavior are preserved:
there is no implicit identity placement or instance metadata. One explicit
identity group does opt in and retains the caller's ID. Other value options
remain unique, and prior `--json` behavior is unchanged. CPU material/mesh,
capabilities and help commands reject instance groups. List admission happens
before opening source files.

The loader runs once, then typed CPU composition flattens each placement's
source Surfaces with `world = placement * source_world`. Source, placement and
composed matrices must all be finite affine transforms with finite positive
linear determinants. Source identities/local arrays and placement identities
stay separate. CPU arrays are copied; texture pointers are shared, but there
is no GPU instancing, deduplicated upload or persistent resource cache.

Explicit mode returns `instance_preview` and per-Surface/sidecar attribution
through instance index/ID and source Surface index. Flattened numeric indices
name sidecars; repeated source block IDs are valid. Top-level scope becomes
`controlled-asset-instances`; source scope remains separate, including
Starfield's selected-only expression and `whole_weapon_claim=false`.

Shared admission constants bound the request to 64 placements, 4096 flattened
Surfaces and the existing 512 MiB aggregate upload budget. Texture mip bytes
are charged per draw despite shared pointers. Admission precedes array copies,
device creation and output effects. Backend algorithms, shader, source front,
sampler and camera are unchanged, as are protected inputs and output ownership.

Independent code/runtime review and existing representative 720p observations
accept this bounded capability. Locked-camera tests cover independent T/R/S,
unchanged other-instance pixels, reorder, omission in the next request and
near/far depth controls. Omitting a placement is not a persistent scene-edit
operation. The original-material representative views each show two complete,
separate subjects without obvious scatter or clipping; dark Starfield fine
detail remains unresolved. There is no CELL/world provider, multiple-asset
scene, free perspective camera, SceneIR/IPC or installed/portable service here.
See [controlled-instances-contract.md](docs/controlled-instances-contract.md)
and the [local evidence index](../../.opencode/artifacts/bgs-scene-inst/acceptance.md).
The latter is ignored development evidence, not distributed product content.

## Frozen native reference: offline build and tests

For the existing native reference only, no dependency downloads or third-party
runtime are required. This is not a requirement for the Godot product route.
The native build instructions use an installed CMake 3.27+ and Visual Studio 2022
developer environment. The optional `BGS_SCENE_BUILD_STARFIELD_BTD` / `BGS_SCENE_BUILD_FO4_CSG` targets additionally need a complete x64 zlib (headers and import library from one install), so pass `-DZLIB_ROOT=<zlib-prefix>` for those:

```text
cmake -S tools/bgs-scene -B <owned-build-dir> -G "Visual Studio 17 2022" -A x64
cmake --build <owned-build-dir> --config Release --parallel 2 -- /nodeReuse:false
<owned-build-dir>/Release/bgs_scene_core_tests.exe --work-root <existing-owned-test-dir>
<owned-build-dir>/tests/integration/Release/bgs_scene_asset_tests.exe <new-owned-test-dir>
<owned-build-dir>/tests/integration/Release/bgs_scene_classic_asset_tests.exe <new-owned-classic-test-dir>
<owned-build-dir>/tests/integration/Release/bgs_scene_render_tests.exe <new-owned-frame-dir>
<owned-build-dir>/native-tests/Release/bgs_scene_starfield_material_tests.exe
<owned-build-dir>/native-tests/Release/bgs_scene_starfield_material_contract.exe
<owned-build-dir>/native-tests/Release/bgs_scene_starfield_mesh_tests.exe --work-root <existing-owned-test-dir>
<owned-build-dir>/native-tests/Release/bgs_scene_starfield_graph_tests.exe
<owned-build-dir>/native-tests/Release/bgs_scene_starfield_membership_tests.exe
<owned-build-dir>/native-tests/Release/bgs_scene_membership_cli_tests.exe
<owned-build-dir>/native-tests/Release/bgs_scene_starfield_diagnostic_geometry_tests.exe
<owned-build-dir>/native-tests/Release/bgs_scene_diagnostic_scene_tests.exe
<owned-build-dir>/native-tests/Release/bgs_scene_diagnostic_scene_cli_tests.exe
<owned-build-dir>/native-tests/Release/bgs_scene_surface_span_tests.exe <new-owned-span-test-dir>
python -B tools/bgs-scene/tests/render/test_source_front_oracle.py
python -B tools/bgs-scene/tests/integration/test_job_observation.py
python -B tools/bgs-scene/tests/integration/test_job_lifecycle.py
python -B tools/bgs-scene/tests/integration/test_classic_cli_acceptance.py
python -B tools/bgs-scene/tests/integration/test_ng_cli_acceptance.py
python -B tools/bgs-scene/tests/integration/test_starfield_inspection_acceptance.py
```

Run these commands from the repository root. The Python commands are test-only:
five CPU-only source-front oracle regressions, eight mock-only Job identity
observer cases, eight fake lifecycle/ledger cases, BS100 CPU metadata/raw oracle
checks, NG lower-mip control checks and Starfield inspection-control/roster
checks. They do not launch a native child or
create a graphics device.
The standalone native CLI does not require Python; decoding and rendering stay
native. The optional reference-ingress preparation route requires Python's
standard library and does not execute the native CLI itself.
The BS100 and NG CPU checks can additionally read qualified raw inputs when all three
optional arguments are supplied:

```text
python -B tools/bgs-scene/tests/integration/test_classic_cli_acceptance.py --fixture <frozen-extracted-root> --input <logical-NIF> --oracle-root <private-qualification-oracle-directory>
python -B tools/bgs-scene/tests/integration/test_ng_cli_acceptance.py --fixture <qualified-NG-root> --input <logical-NIF> --oracle-root <private-NG-qualification-oracle-directory>
```

The shared classic-family CPU check accepts `--game skyrim-ng`; its default is
`skyrim-se-classic`. Keep each raw input's source/version qualification and
private paths in an ignored instance, not tracked fixtures or product defaults.

The six native source-front regression cases exercise a single-sided authored
front, reversed indices, both two-sided orders and both camera-side reversals.
The CPU oracle checks
the source-side expectation independently of renderer winding metadata and
rejects missing front pixels or painted back faces. Real linked-asset acceptance
also decodes raw source normals and checks their alignment with index cross
products before checking wall coverage. It preserves all source shapes and
triangles; camera-dependent back-face culling is not geometry removal. This is
source-front proof within the documented preview scope, not an engine-image
comparison or a negative-determinant mirror validation.

Set `TEMP`/`TMP` to an owned artifact directory before configuring or compiling.
Run build/test processes hidden with file-backed stdio and finite timeouts.
All local build/test artifacts belong beneath the repository's ignored
`.opencode/artifacts/` directory. No fixtures or machine layouts belong in source.
Filesystem-writing native tests require their work root explicitly, create a unique child, and remove that
child. A symlink containment case reports unavailable if Windows denies creating
the link. This is a capability gap, not a passing symlink test.

For developer CTest registration, configure
`-DBGS_SCENE_TEST_WORK_ROOT=<existing-owned-test-dir>` then use
`ctest --test-dir <owned-build-dir> -C Release --output-on-failure` inside a
supervised hidden process. Direct native execution is the first verification
path; no implicit temporary-directory lookup is used.

The graph, membership and membership-CLI tests above require no work root and
are always registered with CTest when tests are enabled. The CLI test exercises
the actual parser/entrypoint with synthetic typed doubles, not real NIF parsing
or real-file membership acceptance. Its own-process audit reads image/module
files without creating output files or a graphics device.

Standalone asset/render test projects can include `cmake/BgsSceneCore.cmake`,
call `bgs_scene_add_core(target_name)`, and link that target. Apply
`bgs_scene_native_settings(test_executable)` to their own test driver. They do
not need to edit root CMake or share one build directory.

The integrated build reuses their test drivers without editing the owning test
projects. Synthetic tests establish parser/render mechanisms only. For linked
raw fixture acceptance, run the independent development harness in a supervised
hidden child, using a new work root outside the input tree:

```text
python -B tools/bgs-scene/tests/integration/cli_acceptance.py --exe <Release-exe>
  --work-root <existing-owned-work-root> --fixture <frozen-extracted-root>
  --input <logical-NIF> --oracle-root <private-qualification-oracle-directory>
python -B tools/bgs-scene/tests/integration/classic_cli_acceptance.py --exe <Release-exe> --work-root <existing-owned-work-root> --fixture <frozen-extracted-root> --input <logical-NIF> --oracle-root <private-qualification-oracle-directory>
python -B tools/bgs-scene/tests/integration/ng_cli_acceptance.py --exe <Release-exe> --work-root <existing-owned-work-root> --fixture <qualified-NG-root> --input <logical-NIF> --oracle-root <private-NG-qualification-oracle-directory>
```

`classic_cli_acceptance.py` also accepts `--game skyrim-ng` for shared BS100
checks, with classic as the default. Use `ng_cli_acceptance.py` for NG acceptance
including its additional lower-mip causal control. Run all input sets with the
same executable and their own independently qualified raw resources.

For the Starfield CLI suite, supply all three raw-input arguments to include
the actual CDB/material and mesh checks, in addition to synthetic controls and
typed failures:

```text
python -B tools/bgs-scene/tests/integration/starfield_inspection_acceptance.py --exe <Release-exe> --work-root <existing-owned-work-root> --cdb <raw-CDB-file> --material <logical-material> --mesh <raw-mesh-file>
```

The suite tests Unicode physical inputs, exe-only relocation under a system-only
PATH, CPU process/device evidence and owned-Job completion. Reference readbacks
are test evidence, not native inputs or runtime dependencies. This suite creates
no Starfield frame; the existing three asset-preview suites remain separate
same-executable regressions. Source/binary artifacts alone do not establish an
installed package, portable distribution or MCP service.

The asset-preview acceptance harnesses need already-installed Pillow; nothing is
installed by the scripts. Python launches the native CLI, then independently
decodes the PNG, compares every RGBA byte, checks source/readback fields and
projects the actual triangles. Oracle JSON is never passed to the product. The
harness retains raw stdout/stderr, commands, exit status and Job accounting. It
modifies only owned copies for UV/checker/transform tests, verifies original
hashes around each operation, checks typed failures, and tests an exe-only Unicode
relocation with a system-only PATH. No image attachment or desktop input is used.

Classic/NG acceptance allows valid black diffuse texels. Its independent front-side
coverage and causal color/UV checks use an owned checker control. Equality of
PNG and raw RGBA is checked for every pixel, but the original BC1 trilinear
render is not scored against an independent all-pixel color reference. Texture
color diversity is not a fidelity metric. Original and relocated previews are
same-camera relocation checks; the camera intervention uses the checker control.

The NG lower-mip control changes only mips 1 through 5 in an owned raw DDS copy
to constant magenta. Header, outer mips, geometry, material state and camera are
held fixed. Guarded projected UV-gradient samples must read the expected RGBA,
not merely produce a different image hash. This is not an exact GPU LOD or full
BC1 trilinear reference check; the magenta image is a control, not a real asset.

Keep output staging and sidecar paths within the tested Windows path envelope.
Exe-only Unicode relocation demonstrates the exercised layout, not arbitrary
long-output-path support. The accepted rerun used a shorter owned harness layout
with a pre-launch UTF-16 path-length check; it did not repair or broaden native
long-output behavior. Installation, portable distribution, MCP/scene assembly,
full shaders, mirrored transforms and full-game fidelity remain outside scope.

## Controlled lit material preview (source implementation)

Two additive Starfield-only commands select one static external geometry at
explicit mesh slot 0. They do not change the older unlit commands or whole-asset
adapter roster. This source addition still requires independent build, numeric,
pixel, resource and process acceptance; old unlit acceptance does not qualify it.

```text
bgs-scene inspect-lit-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N --mesh-slot 0 [--json]
bgs-scene render-lit-geometry --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --geometry-block N --mesh-slot 0 --out NEW_DIR [--device warp] [--width W --height H] [--light-direction X Y Z] [--light-radiance R G B] [--direct-strength S] [--environment-strength S] [--environment-yaw-deg D] [--exposure-ev EV] [--environment-samples N] [--view final|base-color|world-normal|roughness|metalness] [--normal-strength N] [--roughness R] [--metalness M] [--occlusion A] [--max-upload-bytes N] [--max-target-readback-bytes N] [--max-environment-evaluations N] [--json]
```

Rendering also accepts the existing camera flags `--yaw-deg`, `--pitch-deg`,
`--target-x/--target-y/--target-z` and `--span`. Lighting groups contain exactly
three finite values. Diagnostic overrides are labelled separately from authored
bindings. Inspection has no lighting options or output/device path. Neither
command accepts instance, diagnostic scene model/place or membership root groups.

The new mode is `reference-studio-ggx-v1` with a program-defined far-field
`studio-lobes-v1` environment. It is not game lighting, screen-space reflection,
scene-object reflection or a complete game shader. See the
[lit material contract](docs/lit-material-contract.md) for settings, budgets,
physical input protection and binary sidecar layouts.

The integrated source defines six additional native test targets under
`native-tests/Release`: `bgs_scene_shading_mesh_tests`, `bgs_scene_lit_dds_tests`,
`bgs_scene_lit_material_tests`, `bgs_scene_lit_assembly_tests`,
`bgs_scene_lit_render_tests` and `bgs_scene_lit_cli_tests`. The first four and the
CLI test take no arguments. The renderer test requires one positional **new
owned directory**, outside input trees. Pure-memory tests are registered with
CTest; the writer test is direct-only. CLI/assembly doubles prove wiring, not
real-file decoding or a produced frame. Run the complete existing native suite
and the existing unlit pixel regressions separately; a partial CTest roster is
not a substitute.

## Authored lit objects (source implementation)

Two additive commands request the complete supported normal-membership object
retained below one explicit NIF root. They do not silently select the first
geometry or omit a member whose mesh/material fails qualification.

```text
bgs-scene inspect-lit-object --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --root-block N [--max-object-surfaces N] [--max-object-input-bytes N] [--max-object-geometry-bytes N] [--json]
bgs-scene render-lit-object --game starfield --root ROOT --input LOGICAL_NIF --cdb FILE --root-block N --out NEW_DIR [--max-object-surfaces N] [--max-object-input-bytes N] [--max-object-geometry-bytes N] [--json]
```

Rendering accepts the existing lit camera, lighting, view, diagnostic override
and render-resource flags. Object commands reject `--geometry-block` and
`--mesh-slot`; supported members use external slot0. Existing selected-lit
commands retain their old policy and reject object root/budget flags.

Object color qualification adds authored constant color and typed Multiply/Lerp
tint in the reference expression, not fabricated DDS files or game shaders.
The same two-pass renderer and binary output descriptors are used. Object
frames explicitly identify their root, retained order, member source evidence,
limit settings and `normal-membership-retained-object` scope. See the
[authored object contract](docs/authored-lit-object-contract.md).

Four additional integrated native test targets are declared under
`native-tests/Release`: `bgs_scene_object_lit_material_tests`,
`bgs_scene_lit_object_tests`, `bgs_scene_lit_object_render_tests` and
`bgs_scene_lit_object_cli_tests`. Only the render target takes one positional new
owned output directory. The prior executable targets remain; CLI/assembly
memory doubles and SOURCE checks do not establish runtime or pixel acceptance.

The object-reference material consumer additionally opts into the bounded
`empty-controller-static-v1` replay profile. Its dedicated codec recognizes only
the declared empty controller wire shape, retains the source event and records
fresh reference-copy resets separately. It does not evaluate animation or infer
constructor defaults. Strict inspection, selected geometry and base-map consumers
keep their existing policy; material swaps remain unsupported. Controller-free
success JSON does not acquire empty controller-audit fields. This is a source
extension, not acceptance of a new asset, frame or numerical precision.

The integrated and standalone material builds register
`bgs_scene_empty_controller_tests`, linked to their actual material library.
It takes no arguments and is registered with CTest; compiler, native test and
real-asset readbacks remain separate verification steps. See the
[empty controller static-reference contract](docs/empty-controller-static-reference-contract.md).

<!-- empty-controller-static-v2-source -->
The preceding version 1 description is retained for that profile. Current
object-reference consumption selects `empty-controller-static-v2`, which adds
only zero-field Controller DIFF replay with a qualified existing basis. Its OBJT
events still use the unchanged version 1 codec. Strict inspection, selected
geometry and base-map consumers retain their policy. A DIFF source event records
its six bytes and zero field writes separately from the unchanged effective
basis, including unknown reference defaults. No native COW or allocator claim
follows from this semantic snapshot. This is not complete asset or frame
acceptance. See the version 2 section of the
[static-reference contract](docs/empty-controller-static-reference-contract.md).

## Authored lit instance scenes (source implementation)

Two additive Starfield-only commands consume explicit model and instance groups.
Every model names its NIF and footer root; every instance names a declared model.
No root, first geometry, unused model or identity placement is inferred.

```text
bgs-scene inspect-lit-scene --game starfield --root ROOT --cdb FILE --model ID LOGICAL_NIF FOOTER_ROOT --place INSTANCE MODEL TX TY TZ RX RY RZ SCALE [--model ...] [--place ...] [--json]
bgs-scene render-lit-scene --game starfield --root ROOT --cdb FILE --model ID LOGICAL_NIF FOOTER_ROOT --place INSTANCE MODEL TX TY TZ RX RY RZ SCALE --out NEW_DIR [--model ...] [--place ...] [--json]
```

Both commands accept `--max-scene-models`, `--max-scene-instances`,
`--max-scene-draws`, `--max-scene-input-bytes`, `--max-scene-geometry-bytes` and
the existing `--max-object-*` limits for each complete object. Rendering accepts
the existing lit camera, lighting, view, override and resource options. Inspection
rejects render options. Scene commands reject `--input`, `--root-block`,
`--geometry-block`, `--mesh-slot` and `--instance`. Older commands do not acquire
these scene options.

The scene owns immutable complete object assets. Draw views borrow source arrays
and carry `placement * source.world` in caller-preview coordinates, not REFR or
game-world coordinates. One source object repeated three times is one unique NIF,
not three different models. The bounded real scene verification uses one complete
NIF with three caller instances. It does not itself qualify a fresh
native-reference capture pipeline.
Independent multi-NIF identity fixtures do not establish two real qualified NIFs.
Scene SOURCE is not a new runtime acceptance receipt.

Selected/object and scene output share one result validator and writer. Flat draw
ordinals name local Vertex20, Frame28 and index32 sidecars; per-instance evidence
copies are charged per written draw. Scene output contains a `scene` object and
stable model/instance/source mappings, not a fabricated aggregate NIF. All actual
model inputs, bound textures, the explicit resource root, CDB and CDB parent are
protected by the existing atomic publication guard. No hardware instancing, GPU
geometry cache, game lighting or complete SceneIR is claimed. See the
[authored lit scene contract](docs/authored-lit-scene-contract.md).

The integrated declarations retain all 33 prior executable targets and add three:
`bgs_scene_lit_scene_tests`, `bgs_scene_lit_draw_render_tests` and
`bgs_scene_lit_scene_cli_tests`. Scene CPU tests combine one main with an additional
view-test translation unit and isolated object/JSON doubles; they do not link real
wire parsers to satisfy those doubles. The draw-render target takes one positional
new owned directory; the two memory targets take no arguments. All three integrated
outputs are under `native-tests/Release`; the older asset/render/classic targets
retain their actual integration output layout. Build, all old/new native tests,
atomic file-output checks and independent scene-frame acceptance remain required.

## Starfield reference-ingress preparation (SOURCE-stage)

The optional preparation pipeline connects a fresh, explicitly selected native
REFR source package to the existing lit-scene commands. Its separate authority
is `REFR-native-node-affine-preview`, not a game-world, complete CELL or resource
winner claim. Fresh-session and unsaved-edit integration require their own
verification; older binaries do not acquire a new flag from documentation.

```text
python -B tools/bgs-scene/scripts/starfield_ref_preview.py exporter-source --max-members N
python -B tools/bgs-scene/scripts/starfield_ref_preview.py prepare --snapshot SNAPSHOT --bindings BINDINGS --renderer EXE --out NEW_DIR [existing-render-options]
```

`exporter-source` prints the parameterized metadata Pascal source. The caller
registers and runs it through the bundled xEdit MCP. `prepare` validates already
captured files and prints JSON containing provenance and the exact native argv;
it makes no MCP calls, starts no subprocess and creates no output directory.
Capture collection and managed execution are caller responsibilities. Native
code still receives arguments and reads physical NIF/mesh/CDB/DDS resources,
not the snapshot JSON.

Only `inspect-lit-scene` and `render-lit-scene` gain the generic matrix group:

```text
--place-matrix INSTANCE MODEL M00 M01 M02 M03 M10 M11 M12 M13 M20 M21 M22 M23 M30 M31 M32 M33
```

There are 18 values after the flag: two IDs and 16 row-major finite f32 elements.
A request cannot mix this group with `--place`. Existing finite-affine,
positive-determinant, unique-ID and count admission still applies; the other
15 commands reject the flag. Command names remain 17 and native targets remain
36; the new Python/Pascal source tests are separate from that native roster.

Six DATA leaves and explicit XSCL must come from seven
`elements.get(includeValueDetails=true)` current-element-payload captures per
selected winning REFR. Ordinary angle getters can normalize, convert and round;
displayed values cannot recover the original f32 radians or signed zero.
Status/session captures bracket the source collection; they do not turn it into
an atomic transaction or authenticate each individual call.

The adapter's node-affine policy uses raw-position T without unit conversion and
`S * transpose(Rz(rz) * Ry(ry) * Rx(rx))` from raw radians, then rounds matrix
elements to f32. This is distinct from the existing caller degree/Euler path.
Serialized NIF source roots remain included once; generic NIF mathematics is
not globally transposed. A selected row still needs a qualified STAT base,
explicit positive scale, no XLMS and an explicit resource/root binding. All
physical members, including unselected and unsupported rows, stay in the report.
No Controller, material or shader eligibility rule is relaxed.

See [starfield-ref-preview-contract.md](docs/starfield-ref-preview-contract.md)
for exact capture/snapshot shapes, rejection rules, ownership and verification
boundaries. Source freezes must include `scripts/` as well as native code,
tests, docs, CMake and top-level files; the integrated source count is measured
after integration, never inferred from the previous native-only closure.

## Fixed two-layer reference integration (historical procedure)

The bounded authored-lit object/scene extension has a separate
[fixed two-layer reference contract](docs/two-layer-reference-contract.md).
It preserves the flat material API and old single-layer geometry/lighting path.
The new typed arm describes two opaque PBR layers, PositionContrast blending,
independent scalar masks and owned color/UV2 streams. It is not an arbitrary
shader graph, a new public CLI mode or a claim of original-game image fidelity.

The bounded native two-layer slice is accepted as recorded in the
[owning roadmap](../../docs/internal/roadmap.md). That acceptance does not cover
arbitrary material graphs, full-game appearance or Godot integration.

The source-integration procedure is retired from the active queue as of
2026-11-13. It required completion of the owning modules and isolated typed
doubles before the integrated build, measurement of the actual target roster,
then CPU/native controls followed by small GPU semantics and real-asset/legacy
frame comparisons. Missing dependencies or an unavailable private G-buffer seam
were prerequisites, not successful renders. These are historical verification
steps, not instructions to finish the already accepted slice. New renderer work
follows the [Godot development route](docs/development-route.md); the native
reference is frozen subject only to the bounded validity-repair exception there.
