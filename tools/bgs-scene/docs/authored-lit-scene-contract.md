# Authored lit instance scene contract

This is a source implementation contract for a bounded reference preview. It does
not establish game-world placement, two qualified real NIFs, hardware instancing,
full shaders, continuous-integral convergence or a completed generic SceneIR.

## Request and admission

`inspect-lit-scene` and `render-lit-scene` are Starfield-only. Both require an
existing explicit `--root`, caller `--cdb`, one or more repeated model groups and
one or more repeated placement groups:

```text
--model MODEL_ID LOGICAL_NIF FOOTER_ROOT
--place INSTANCE_ID MODEL_ID TX TY TZ RX RY RZ SCALE
```

Groups use the existing diagnostic group token parser and preview placement
constructor. Rotation is in degrees. The placement convention is
`T * Rz * Ry * Rx * S` with positive uniform scale, finite affine matrices and
positive determinants. Each model ID and each instance ID is unique in its own
set. Every instance references a declared model and every model is used. Footer
roots are explicit non-sentinel indices, checked against the actual NIF by the
unchanged object reader. No implicit root, first draw or placement is supplied.

Scene commands reject selected-asset flags (`--input`, `--root-block`,
`--geometry-block`, `--mesh-slot`, `--instance`). Old commands retain their own
allowlists. Repeated `--json` and duplicate scalar options fail on scene commands.
The actual pure `validate_lit_scene_request` runs before provider creation, CDB
acquisition or staging. Its nested object validator is the actual shared
`validate_lit_object_limits`, not a permissive CLI substitute.

| Option | Effective field | Default / supported range |
|---|---|---|
| `--max-scene-models` | `max_models` | 64 / 1..64 |
| `--max-scene-instances` | `max_instances` | 64 / 1..64 |
| `--max-scene-draws` | `max_draws` | 4096 / 1..4096 |
| `--max-scene-input-bytes` | `max_unique_input_bytes` | 512 MiB / positive uint64 |
| `--max-scene-geometry-bytes` | `max_unique_geometry_bytes` | 512 MiB / positive uint64 |
| `--max-object-surfaces` | per-object `max_surfaces` | 4096 / 1..4096 |
| `--max-object-input-bytes` | per-object `max_input_bytes` | 512 MiB / positive uint64 |
| `--max-object-geometry-bytes` | per-object `max_geometry_bytes` | 512 MiB / positive uint64 |

Byte limits accept only complete positive decimal uint64 values. Count limits are
checked uint32 values with the real validator's controlled bounds. Settings carry
effective limits; CLI `limit_origins` identifies caller overrides versus defaults.
Scene and per-object budgets are distinct: unique input bytes include distinct
provider FileData and the caller CDB once, while unique geometry counts loaded
source Vertex20/Frame28/index32 payload. This is not a preallocation heap bound.

Rendering requires `--out` and accepts the same camera, studio, exposure, view,
diagnostic override and resource flags as the existing lit render commands. The
real shared settings admission (`lit_settings_to_json`) runs before IO. Inspection
has no device, output, camera, light or render-resource options. Unsupported
controller, material, transparency and other source features remain explicit
failures; this scene entry does not relax their policies.

## Ownership and draw views

`LitScene` owns models through `shared_ptr<const LitAsset>`. Models are loaded and
qualified completely before draw publication. A later failed model fails the
whole request with model/NIF/root/cause attribution. Aliases of one normalized
NIF/root share its immutable asset within the same request and provider object;
the provider scope string is not a cross-provider cache key. There is no persistent
scene database or cross-request cache.

Instances and source surfaces produce flat draw-source records. A temporary
`LitDrawView` borrows a source Surface and its typed inputs, and carries
`effective_world = instance.transform * source_surface.world`. Serialized source
root is already included once in source.world. The owning scene stays alive
through the complete render and evidence write. Geometry and shading arrays are
not baked with placement or copied into a fake aggregate LitAsset. Borrowed CPU
arrays do not imply GPU geometry caching or hardware instancing; actual per-draw
GPU work and uploads remain renderer evidence.

`lit_scene_to_json` consumes the typed scene and reports models, instances,
unique source assets, unique NIF identities, draw mappings, source/effective
matrices, required files, actual source counts, limits and cache scope. JSON is
never read back to decide which draw or transform to render.

## One shared writer and publication boundary

The existing selected/object wrapper still calls `render_lit_warp(asset, options)`.
The new scene path calls `render_lit_draws_warp(views, options)` on the same backend.
Both feed one output-result validator and one writer. Old selected/object schema,
surface naming and provenance fields remain separate from new scene metadata.
Scene responses and `frame.json` contain `scene`, not a forged aggregate `asset`.

The output guard protects the explicit provider root, CDB and its parent, every
scene-union required file, every model NIF/required file and every actually bound
texture FileData. A constant channel must not carry a fabricated texture. A
missing physical source is an error, not permission to omit it from protection.

Before staging, the writer checks nonempty aligned source arrays, finite raw
Vertex20/Frame28 values and checked per-draw evidence byte sums. A returned frame
must have the requested dimensions, complete RGBA8 and all four complete finite
RGBA32F maps within the numeric readback budget. Publication occurs only after the
entire metadata and stdout success envelope can be serialized. Any failed model,
draw, result, output guard or file write fails the whole request; only its owned
unpublished stage is cleaned. Existing outputs are never replaced.

Output files remain `frame.png`, `frame.rgba8`, `linear-hdr.rgba32f`,
`normal-roughness.rgba32f`, `diffuse.rgba32f` and `specular.rgba32f`. Each flat draw
adds `surface-N.vertices.f32le`, `surface-N.frames.f32le` and
`surface-N.indices.u32le`. Vertex20 contains source-local position.xyz/uv.xy;
Frame28 contains source normal.xyz/tangent.xyz/handedness; indices retain original
source order. Repeated instances may repeat these evidence files. The reported
geometry sidecar budget counts every written copy, not just unique source memory.

Each sidecar has a flat ordinal, model index/ID, instance index/ID, source surface,
NIF hash/root, original block, source matrix, placement matrix, actual effective
world, source binding and material provenance. Different NIFs may reuse a block
number without colliding in filenames or source identities.

## Acceptance scope

The current real positive case is one complete NIF placed three times. Fifteen
draws of that object still mean one unique NIF. Two distinct typed memory models
with the same block number test ownership and attribution, not two real qualified
NIFs. A second real model requires independent CPU resource/material eligibility.

The new memory CLI test exercises actual parsing, request/settings validators,
draw mapping, source protection collection and malformed-result failure using
typed acquisition/output/render doubles. It does not perform real wire IO or
prove a produced frame. Full native compilation, old-command regression, actual
atomic output protection, WARP numeric sidecars and independent instance-scene
readback are separate acceptance obligations. S64 remains finite reference
sampling. Caller preview transforms are not REFR/world or XLMS/LMSW semantics.
