# Controlled lit material CLI contract

## Scope and typed boundaries

`inspect-lit-geometry` and `render-lit-geometry` are additive Starfield-only
entrypoints. Both require `--game starfield --root ROOT --input LOGICAL_NIF
--cdb FILE --geometry-block N --mesh-slot 0`. Selection is explicit, not the
first geometry or an engine LOD decision. The raw NIF model transform is retained;
there is no REFR/world placement or instance semantic. Whole-asset adapter
support remains Fallout 4, Skyrim SE classic and Skyrim NG.

The loader returns one `LitAsset` whose `base` retains the real selected NIF.
`inputs` aligns with its surfaces. Vertex20 remains position.xyz/uv.xy;
ShadingFrame28 independently carries source normal.xyz/tangent.xyz/handedness.
Typed material bindings are ordered color, normal, roughness, metalness,
occlusion. Each binding is an actual texture, an authored constant, or an
explicit reference default. There is no synthesized physical file for constants.
The CLI forwards `lit_asset_to_json` without extracting runtime inputs from JSON.

The lit material subset requires layer mask exactly 1 and qualified opaque,
static external slot-0 geometry. It does not broaden the old material consumer
or silently replace unsupported/absent required files. Controller, layer blend,
alpha, animation, skin and other unsupported shader semantics remain refusals.

## CLI admission

Every flag is unique, including `--json` on these two commands. Unknown and
cross-command flags fail. Groups must be complete before provider/CDB IO.
Inspection accepts only the required selectors and `--json`; it loads typed
assets without an output stage or graphics device. Rendering additionally
requires `--out NEW_DIR` and accepts the old WARP, camera and size flags.

| Render flag | Domain | Default |
|---|---|---|
| `--light-direction X Y Z` | Finite vector with length at least 1e-12, points toward light | 0.4, -0.6, 0.8 |
| `--light-radiance R G B` | Each finite linear component in [0,10000] | 3, 3, 3 |
| `--direct-strength S` | Finite in [0,10000] | 1 |
| `--environment-strength S` | Finite in [0,10000] | 1 |
| `--environment-yaw-deg D` | Finite degrees | 0 |
| `--exposure-ev EV` | Finite in [-32,32] | 0 |
| `--environment-samples N` | Integer 1 through 512 | 64 |
| `--view NAME` | final, base-color, world-normal, roughness, metalness | final |
| `--normal-strength N` | Diagnostic override, finite 0 through 1 | typed material |
| `--roughness R` | Diagnostic override, finite 0 through 1 | typed material |
| `--metalness M` | Diagnostic override, finite 0 through 1 | typed material |
| `--occlusion A` | Diagnostic override, finite 0 through 1 | typed material |
| `--max-upload-bytes N` | Positive decimal uint64 | 536870912 |
| `--max-target-readback-bytes N` | Positive decimal uint64 | 536870912 |
| `--max-environment-evaluations N` | Positive decimal uint64 | 268435456 |

Runtime receipts include actual settings from `lit_settings_to_json`, renderer
metadata and caller/default/diagnostic-override origins. The effective roughness
used in shading is clamped to 0.045 through 0.95. Authored values and diagnostic
overrides are not relabelled as each other. Sample counts are not silently reduced.
The CLI calls this pure shared settings validator before work-budget admission
and before input/output IO, including for finite values outside these bounds.

## Lighting expression and budgets

Mode `reference-studio-ggx-v1` uses GGX/Smith/Schlick direct lighting plus diffuse
and specular integrals over `studio-lobes-v1`, a fixed program-defined far-field
radiance environment with configurable yaw and strength. It does not use a game
cube/probe, screen-space or scene-object reflection. Game/engine lighting,
full-shader and complete-PBR claims are false in frame evidence.

Geometry writes a depth-selected linear G-buffer without environment integration.
One fullscreen lighting triangle consumes the final coverage and performs two
integrals of S samples. The logical environment-evaluation bound is
`2 * align2(width) * align2(height) * S`. It relies on one single-sample lighting
draw; it is not a forward-overdraw bound, hardware-operation bound or time budget.
Renderer metadata records actual passes, draws, resources and effective limits.
Upload, G-buffer, depth, output targets, staging and CPU readbacks must be admitted
before device allocation. The CLI separately bounds serialized geometry and
numeric output buffers before allocating writer buffers. All float sidecars must
be finite; count/stride arithmetic is checked.

Final display applies fixed exposure, Reinhard and one sRGB encoding. Raw HDR is
before exposure/tone mapping. Base-color debug preserves decoded source color;
normal/scalar debug uses data visualization encoding rather than double sRGB.

## Owned output and evidence

`NEW_DIR` must not exist and must have a valid existing parent. `OwnedOutput`
protects the input root, CDB and its parent, actual NIF and required files, and
every actually bound physical DDS independently of the required-file roster.
Constant bindings never add a fake input. Overlap, reparse and publication race
checks use the existing output ownership contract. Failure cleans only unpublished
owned staging; cleanup residue is reported. Existing output is never overwritten.
The complete success envelope is serialized before publication.

`frame.json` records actual typed asset evidence, actual settings, origin labels,
renderer/display metadata, viewport, own PID/image/module audit, sidecar byte
counts and output descriptors. Descriptors contain path, byte length, SHA-256,
encoding, element count and stride. Pixel data are binary, not JSON float arrays.

| File | Encoding and meaning |
|---|---|
| `frame.png` | Display sRGB RGB, opaque alpha |
| `frame.rgba8` | Top-down tightly packed RGBA8, stride 4 |
| `linear-hdr.rgba32f` | Four little-endian IEEE float32 values per pixel; total linear RGB, covered alpha 1 |
| `normal-roughness.rgba32f` | World shading normal XYZ; effective roughness W |
| `diffuse.rgba32f` | Total linear diffuse RGB; effective metalness W |
| `specular.rgba32f` | Total linear specular RGB; effective AO W |
| `surface-I.vertices.f32le` | Source-local position.xyz/uv.xy; stride 20 |
| `surface-I.frames.f32le` | Source normal.xyz/tangent.xyz/handedness; stride 28 |
| `surface-I.indices.u32le` | Original triangle order as little-endian uint32; stride 4 |

Numeric background is all zero. Display background is black with alpha 255.
Numeric targets preserve the original GPU readback order; float-to-byte writing
explicitly emits little-endian words rather than copying host object memory.

## Verification boundary

The source parser/wiring tests use typed memory doubles, including a CDB identity
token that is never parsed. They verify pre-IO rejection, typed selector/settings
forwarding, cleanup wiring, physical-provenance collection and finite float32 LE
serialization. They do not verify actual asset loading, device admission, PNGs,
BRDF pixels, filesystem guards or integration build/link success.

Six integrated native targets exercise shading meshes, lit DDS, lit materials,
lit assembly, lit renderer and lit CLI. The renderer target takes one new-owned
positional output directory. All other new targets are pure-memory/no-argv.
Independent actual-input CPU/GPU numeric controls, old unlit pixel regressions,
and fresh process/resource evidence are required before runtime acceptance.
