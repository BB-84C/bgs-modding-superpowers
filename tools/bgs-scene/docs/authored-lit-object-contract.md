# Authored lit object CLI contract

## Explicit object selection

`inspect-lit-object` and `render-lit-object` require `--game starfield --root
ROOT --input LOGICAL_NIF --cdb FILE --root-block N`. The caller must choose the
root. A complete supported normal-membership retained object is loaded from
one real NIF; it is not an aggregate of unrelated selected exports. Retained
order, member block identifiers and source transforms remain observable.

Both commands reject `--geometry-block`, `--mesh-slot`, instance groups and
diagnostic model/place groups. External mesh slot0 is fixed by this qualified
object path, not an engine LOD choice. Existing selected-lit commands retain
their separate explicit geometry/slot API and conservative material policy.

Inspection accepts only selectors, object limits and `--json`. It has no output
or graphics-device path. Rendering additionally requires `--out NEW_DIR` and
accepts the same camera, studio lighting, view, diagnostic override and render
resource options as `render-lit-geometry`.

## Shared pre-IO object limits

| Flag | Domain | Default |
|---|---|---|
| `--max-object-surfaces N` | Decimal integer 1 through4096 | 4096 |
| `--max-object-input-bytes N` | Positive decimal uint64 | 536870912 |
| `--max-object-geometry-bytes N` | Positive decimal uint64 | 536870912 |

Unknown/irrelevant flags, duplicates, incomplete groups, invalid integer values
and wrong game identifiers fail before provider/CDB/output acquisition. The CLI
calls the real pure `validate_lit_object_limits` from its separate translation
unit before any IO. Rendering also calls the existing real studio-settings
validator before IO; it does not bypass finite/range/work-budget qualification.

Input bytes count distinct actual provider FileData plus the caller's CDB once.
The aggregate counter is charged after provider return, before decoding/cache
insertion; the provider's independent per-file limit bounds its read allocation.
Geometry bytes count the actual Vertex20, ShadingFrame28 and index32 payload
held per binding, even when source file bytes are cached. Neither counter is a
claim about total heap use or CPU time. Actual limits and caller/default origins
are serialized in inspection/frame evidence.

## Authored colors without fake resources

A real nonempty color path always requires its actual DDS; decode/load failure
does not fall back to a replacement. A pathless enabled authored color constant
uses its qualified typed shader-domain value without a DDS, SourceFile or fake
physical path. Reference-default color is not promoted into authored input.

Object material tint is typed identity, Multiply or Lerp. Identity skips extra
color arithmetic. Float tint is not quantized into replacement RGBA8; Lerp
weight is not opacity. Existing texture sRGB sampling remains unchanged. The
reference viewer color polynomial and qualified replacement packing are applied
by the material consumer, not reverse-engineered from JSON in the CLI.

The narrow pathless slot9 constant qualification is explicitly recorded as
reference-viewer-unconsumed-curvature. It does not imply the game ignores that
slot or allow active unknown textures, animation, controllers, extra layers,
height, opacity or emissive semantics. These remain outside the reference subset.

## Atomic member and output behavior

All retained members must qualify. Hidden/controlled/inline/skin/alpha/ambiguous
or unsupported members fail explicitly rather than being skipped. A later
mesh/material/DDS failure fails the entire object and preserves member context;
it cannot publish a partial object as success. No output stage is acquired until
the complete typed loader returns.

The existing `OwnedOutput` contract protects the entire input root, CDB and its
parent, actual NIF, every required mesh/DDS/CDB file and every bound texture's
physical source. Constants add no fake file. For an object with five meshes and
twelve distinct DDS this includes nineteen physical inputs. Output must be a new
directory outside all protected paths; failure cleanup touches only unpublished
owned staging, reports residue and never overwrites an earlier output.

## Frame and source correspondence

The mode remains `reference-studio-ggx-v1` / `studio-lobes-v1`; this is not game
lighting, scene-object reflection, a complete game shader or world placement.
The frame schema and file descriptors remain `development-lit-frame-v1` with
path/size/SHA/encoding/count/stride. All existing PNG/RGBA8, four float32LE pixel
buffers and per-surface Vertex20/Frame28/index32 sidecars retain their layouts.

Object scope is `normal-membership-retained-object`, never `selected-geometry-only`.
`frame.json` and the response carry `root_block` and actual ordered
`retained_blocks`. Frame evidence includes `object_limits`; every sidecar record
adds retained ordinal, root and the actual surface loader/material evidence.
The complete typed asset serializer retains the real NIF, required-file closure,
source mesh/material identities, transforms and authored/default/raw provenance.
The CLI forwards that evidence intact without relying on private JSON key names
or using JSON to construct runtime input values.

Selected-lit callers use the same renderer/file-writer function with no object
scope parameter; their default schema/policy remains separate. No new shader or
lighting expression is implemented by the CLI.

## Verification boundary

The four new native target sources cover material batch projection, typed object
assembly, object rendering and actual parser/entrypoint wiring. Only the render
target takes one new-owned positional output directory; the other three are
memory tests. Object CLI tests link the real pure limits/settings validators and
use explicit acquisition/loader/output/render doubles. They check zero IO for
bad requests, lossless root/limit forwarding, atomic member failure, scoped
serialization and complete protected-input collection, not real decoding,
filesystem guard execution, compile/link or GPU correctness.

Actual native tests, complete prior regressions and independent object/source/
pixel readback are required before acceptance. A declared target, SOURCE hash,
memory double or successful inspection does not establish a complete rendered
object or game fidelity.
