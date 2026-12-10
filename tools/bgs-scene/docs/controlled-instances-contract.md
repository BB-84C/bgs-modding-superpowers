# Controlled asset-instance preview

Status: qualified bounded code/runtime acceptance, with existing representative
720p observation complete. Seal records and their current state live in the
[local acceptance index](../../../.opencode/artifacts/bgs-scene-inst/acceptance.md),
which is ignored development evidence and not distributed content. This is not
game-scene, installed-tool or project-completion acceptance.

## Scope

One already-loaded supported asset is placed repeatedly in caller-defined preview
coordinates. This separates source Surface identity from placement identity; it
does not introduce CELL/WRLD/REFR semantics, SceneIR, IPC, a scene file format,
incremental updates, a persistent cache or a scene service. Starfield still uses
an explicit selected geometry and the original external CDB.

The CPU seam consumes typed AssetPlacement values and returns an
InstancedAssetPreview. Each flattened Surface has an instance index and source
Surface index, with its source world matrix retained. Its world is
`placement * source_world`, using column vectors. Source vertices, UVs, indices,
materials, dependencies and source NIF identity are not rewritten. CPU draw
arrays are copied; texture pointers stay shared. This is not GPU instancing or
deduplicated GPU upload.

Every source, placement and composed world matrix is checked for finite affine
form and a finite strictly positive linear determinant before expansion.
Identity placement does not legitimize a singular or mirrored source. This does
not change the old path when no instance is requested.

## CLI extension

Existing `inspect`, `render-asset`, `inspect-geometry`, `render-geometry` commands
may receive repeated groups, each with exactly eight values:

```text
--instance ID TX TY TZ RX RY RZ SCALE
```

Translation uses caller preview units; rotation is in degrees with column-vector
`T * Rz * Ry * Rx * S`. Scale is uniform and positive. This is not a BGS Euler or
world-unit conversion. IDs are case-sensitive nonempty UTF-8, contain no control
characters, and have a 256-byte limit. IDs never become filenames.

Other value options remain unique. Only the instance group is repeatable; prior
JSON-flag behavior remains. CPU material/mesh commands and capabilities/help do
not accept the new option. All group admission occurs before opening inputs.

When no group is supplied, old responses have no implicit identity instance or new fields.
An explicit single identity group still records that user's ID and instance mode.
The source loader runs before composition, not once per placement. Existing
command rosters, asset games and selected-geometry support remain separate;
capabilities add an explicit controlled-instance sub-capability.
The eight-command roster, three asset games and Starfield selected-geometry
mapping are unchanged. `controlled_instances` identifies these four entrypoints,
four source input lines, same-source repetition and the 64-placement limit.

## Evidence and resource ownership

Instance-enabled responses and frames carry `instance_preview` from typed state,
with source Surface indices and placements. Sidecar names use flattened numeric
indices; repeated NIF block indices remain attributable rather than becoming
file collisions. Source asset metadata is preserved separately. The top scope
is `controlled-asset-instances`, while source scope stays available (including
Starfield's selected-only, non-whole-weapon boundary).

Admission is limited to 64 controlled instances, 4096 flattened Surfaces and the
existing 512 MiB aggregate upload budget. Texture mip upload bytes are charged
per draw, not deduplicated by shared pointer. Expansion is checked before array
copies, device creation or output effects. Over-budget and malformed requests
fail explicitly. These are preview resource policies, not game limits.

All output/root/actual dependency/CDB-parent protections and owned staging
semantics remain. The backend, HLSL, culling, sampling and camera algorithms do
not change. JSON is output evidence, never a source of runtime instance values.

## Acceptance boundary

Four actual input lines require independent source/readback and image evidence.
With a locked camera, moving one instance must leave the other instance's
nonoverlapping projection and pixels unchanged. Reordering must preserve IDs and
non-tied depth results; removing an instance must remove its draw/sidecars from
the new frame. Independent controlled overlap checks depth, not just counts or
PNG hashes. Source arrays, transforms and protected bytes must remain attributable.
The old no-instance same-executable acceptance remains mandatory. Independent
code/runtime review accepted the actual four-line loop, including right-instance
T/R/S with locked-camera left-region invariance, reorder equality, removal from
the new frame and near-first/far-second depth checks with distinguishable control
colors. The representative original-material FO4 and Starfield views each show
two complete separated subjects without obvious scatter or clipping; dark
Starfield fine detail and hidden faces are outside that observation.

This does not create persistent scene state: removal means omitting a placement
in the next request. Instance indices follow list order; stable IDs and explicit
source Surface attribution prevent reordering or repeated block IDs from
changing source identity. The acceptance does not imply GPU upload caching,
multiple assets, CELL/REFR data, game-world coordinates, a free perspective
camera, SceneIR, IPC, installation or publication.

The next data-plane work is real CELL/REFR typed in-memory readout and unsaved
consistency evidence, guided by this consumer seam. Exhaustive Starfield
materials or whole-weapon rendering are not prerequisites and are not claimed
by this capability.
