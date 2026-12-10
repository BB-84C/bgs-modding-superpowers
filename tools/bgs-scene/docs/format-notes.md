# Native first-slice format and output notes

## Asset-preview resource interpretation

The only provider is `FrozenRootProvider`. Logical resource tokens must be safe
relative paths. It reads raw files under the explicit root and records SHA-256
and physical/logical identity. It does not resolve archive precedence, discover
a game installation or claim a mod winner. A FO4 authored material Name is reduced
at a `materials/` component boundary before filesystem access. Build-machine
prefixes are never opened as physical dependencies.

The three native input lines cover NIF 20.2.0.7/User12, reachable static BSTriShape
geometry and a tree of NiNode/BSFadeNode transforms. Their wire profiles stay
separate:

- FO4 BS130 uses its own header, u32 triangle count and descriptor-selected
  f16/f32 positions.
- Skyrim SE classic and the qualified NG input share BS100: three export strings, u16 triangle count and f32
  positions even when the full-precision flag is clear. Stride and half-UV
  offsets remain descriptor-driven. Node children are followed by counted
  effect references, and shapes include an explicit particle-data tail.

Both wire profiles use u16 source triangle indices. Nonempty BS100 effects and particle
geometry are unsupported, not rendered as static defaults. Missing or truncated
declared payload is `malformed_input`, not evidence of particle support.
Local matrices use T*R*S; a child's world matrix is parent*local. Row-major
storage and column-vector algebra apply throughout. Skinning, controllers,
AlphaProperty, DAG instancing, palette and unknown draw layouts are not silently
converted into static opaque geometry. Collision/physics blocks may remain
explicitly unconsumed in this visual preview.

For FO4, local BGSM version 2 supplies the serialized UV scale/offset, U/V wrap/clamp,
alpha, two-sided and depth state. All nine texture slots and conditional fields
are retained in decoder metadata. Only local diffuse slot 0 is consumed as a
required texture. Nonempty root/wet-template and normal/specular dependencies
remain unconsumed, not resolved inheritance. BGSMv2 has no diffuse RGB tint;
specular/hair color is not multiplied into albedo.

Classic/NG read default `BSLightingShaderProperty` and its referenced
`BSShaderTextureSet` from the NIF. Each loader preserves all nine slots and field
offsets, projects local UV/wrap/opaque/depth/two-sided state, and loads only diffuse slot
0. `material.source` identifies the NIF itself. Its generic `root_template`
string is empty because the BS100 default lighting record has no such field,
as recorded in material metadata. No external BGSM is fabricated or read, and
the shader Name is not an external dependency path. Other texture slots and
lighting fields remain explicitly unconsumed. Generic draw DTOs do not change.

`load_skyrim_ng_asset` shares internal BS100 loading with classic and retains
`asset.game = skyrim-ng`; it does not detect an installed version from the NIF.
The caller declares the input line and supplies independently qualified source
resources. For the measured object, the 1,408-byte NIF is identical to classic,
but 15,489 DDS bytes differ, all in mips 1 through 5. The header, mip 0 and mips
6 through 9 match. These are observations about that object, not all NG assets.
The actual NG DDS remains required even when geometry or resource names match.
No parser, DDS decoding, draw DTO, renderer, CCW, UV or camera behavior changes
are implied by adding the input-line selector.

Legacy 2D BC1, BC3 and explicitly byte-ordered RGBA8 DDS are accepted with their
declared mip chain. The original legacy subset excludes cube, arrays and other
encodings. The separate selected-preview extension below adds only DX10 format
72; it does not broaden the legacy adapter scope. Declared dimensions, pitch,
mip ranges and EOF are checked. A chain need
not reach 1x1; the qualified classic BC1 texture declares ten mips ending at
2x2. Untagged legacy DDS has no header sRGB fact. Diffuse-role sRGB sampling and sRGB render
target encoding are explicit preview policies. Source alpha does not enable
blending. Active alpha blend/test or alpha other than one is unsupported here.

## Camera and drawing

The orthographic camera uses asset-local coordinates, not validated game-world
units. Defaults are 1280 by 720, yaw 35 degrees and pitch 25 degrees. Automatic
framing fits transformed projected extents with padding. Target coordinates
must be supplied together; positive span may be locked independently. Metadata
records the chosen values and view, projection, view-clip and per-draw
local-to-clip matrices. This allows a consumer to distinguish source movement
from automatic reframing.

WARP is the only device. There is no HWND, swapchain or desktop input path.
Rasterization records target-space counterclockwise front-face policy, culling, LESS_EQUAL depth,
linear mip sampling, wrap/clamp and opaque output. There is no pseudo-lighting,
height ramp, hidden V flip or engine-final shading claim.

For source indices `(i0, i1, i2)`, the front is the side pointed to by
`cross(p1 - p0, p2 - p0)`. Under the current column-vector algebra, reflected
view basis and viewport Y mapping, that source front facing the camera is
counterclockwise in the render target (`FrontCounterClockwise=TRUE`). Raw indices
and UV are not reversed. Single-sided materials retain back-face culling;
only an authored two-sided material disables it. Culling does not remove source
surfaces or triangles from the decoded asset or readback buffers.

Acceptance derives the front independently from raw source positions, indices
and packed normals, not the renderer's front-face metadata. The qualified inputs
have positive-determinant world transforms. The classic default view has six
front-facing and six back-facing triangles; all source geometry remains in the
decoded asset. An owned nonblack checker supplies its coverage control because
black texels in the original diffuse are valid. PNG/raw equality is byte-exact;
the original BC1 trilinear colors have no independent all-pixel reference check.
The shared WARP/CCW/camera/UV baseline is unchanged. Negative-determinant mirrored
transforms and full-game rendering fidelity have not been validated.

## NG lower-mip control

Only an owned raw DDS copy has mips 1 through 5 replaced with constant magenta.
The measured edit changes 173,687 bytes; that is not the 15,489-byte difference
between the original classic and NG textures. Header, mip 0, mips 6 through 9,
NIF, geometry, UV, world/material state, camera and draw state remain unchanged.
Independent source-projected UV gradients select interior samples for the
orthographic isotropic filtering case, with a +/-0.25 mip LOD guard and a
three-pixel edge margin. All 10,005 selected points were checked and changed to
RGBA `[255, 0, 255, 255]`. This supports consumption of the edited lower mips,
not exact GPU LOD or a full BC1 trilinear color reference. A same-executable
classic/NG original-frame difference is an observation, not this causal proof.
Original black texels remain valid; checker images supply the coverage control.

## Asset-preview publication and binary evidence

An output is a new directory under an existing parent. The entire explicit
input root and all consumed source files are protected in both overlap
directions. Files are written exclusively in a random owned sibling stage.
Only after PNG, raw frame, sidecars, metadata and the final response have been
serialized does a non-replacing directory rename publish the result. Failure
does not return an older image or erase an existing destination. Explicit owned
cleanup reports residue; no success marker is written.

- `frame.png`: WIC PNG, independently decodable as the returned RGBA bytes.
- `frame.rgba8`: width*height*4 top-to-bottom bytes, RGB encoded as sRGB, alpha
  always 255, no row padding.
- `surface-N.vertices.f32le`: source-local x,y,z,u,v interleaved, five IEEE754
  binary32 little-endian values per vertex, stride 20. Material UV transforms
  and source world transforms remain separate.
- `surface-N.indices.u32le`: little-endian triangle-list indices widened from
  source u16; no reordering or topology replacement.
- `frame.json`: asset decoder evidence, source/dependency hash chain, unused
  fields and warnings, render matrices/states, device and own-process audit,
  relative sidecar descriptors with sizes/counts/encodings/SHA-256.

The stdout envelope includes the published directory and the metadata-file
descriptor. Metadata cannot contain its own hash; the envelope carries that
final hash. Module hashes describe the process at post-operation audit time,
not execution history. Independent test Job accounting checks subprocess
behavior. A Python test parent is not a product dependency. Runtime file paths
are evidence supplied by the caller's environment, not source-code defaults.

This is a local development CLI. Successful exe-only relocation does not mean
MCP registration, MO2 installation, a portable installer or the scene protocol
has been delivered. FO4 and classic have qualified local static-asset acceptance;
NG now has separately qualified local acceptance using the same executable's
three input sets. Starfield selected-geometry binding/preview is accepted
separately below; whole-asset rendering is not. This is not full-lighting or
world/cell scene assembly support.

An earlier harness layout exceeded the Windows sidecar-path envelope and failed
with `io_error`; owned staging cleanup completed. A shorter layout with a
pre-launch UTF-16 path check allowed a fresh three-set rerun without a product
code change. This is not a native long-output-path repair or a claim that every
long output path works. Unicode exe-only relocation covers the exercised layout.

## Qualified Starfield CPU inspections

`inspect-material` reads one explicit raw CDB and a full logical material query;
`inspect-mesh` reads one explicit raw external-mesh file. Guarded provider reads
retain shared ownership of file bytes without copying the CDB buffer. Neither
command accepts `--out` or predecoded JSON, discovers a game, creates a device
or publishes a frame directory. Their machine envelopes carry `inspection`,
`native_process` and `graphics_device_created=false` under `data`.

CDB lookup uses the full normalized three-word identity and source schema to
resolve the selected target, not hard-coded database IDs. Source-order events
and inheritance retain raw tokens, effective leaf values, origins and typed-ID
links. Raw null children, zero links, local overrides, inherited values and
source-constructor-derived references are not interchangeable. Texture read-path
and packed-RGBA8 projections preserve their derived authority and do not evaluate
a complete shader. Selected USER/List/Map/controller or unconsumed semantics
fail explicitly. Prior databases, JSON overrides, VFS winners and all-database
schema coverage are outside this slice.

Static mesh v2 positions follow `f64(q / 32767 * scale) -> f32`; UVs come from
half data. Packed normal/tangent XYZ use the source 10:10:10:2 interpretation;
the two-bit W remains raw, with its sign mapping unverified. Section ranges,
LOD arrays, meshlets and cull values remain source evidence, not a selected
render LOD or evaluated culling policy. Source index order and degenerate faces
are retained. In the qualified mesh, five faces have zero area in the source
quantized coordinates, but only two remain exactly zero after f32 storage and
rounding; that difference is not triangle removal. No NIF/world binding,
animation or engine-unit conversion is applied.

Module error codes remain observable, including mesh `unsupported_version`,
`unsupported_weights` and `index_out_of_range`. They are not all collapsed into
`malformed_input` or evidence that arbitrary layouts are supported. The generic
draw DTOs, renderer/HLSL, CCW, UV/camera and legacy DDS behavior are unchanged.
The inspection boundary is detailed in
[starfield-inspection-contract.md](starfield-inspection-contract.md). This CPU
stage has no Starfield image or visual-fidelity acceptance.

## Qualified Starfield selected-geometry extension

This is a separate consumer of the unchanged CPU inspection APIs, not a
retroactive rendering claim for those commands. It binds an explicit BS173
geometry block and recorded external-mesh presence slot through a unique static
footer-root path. Other draws remain in an unselected/opaque inventory. An
unknown parent frontier prevents proving uniqueness; a supported path cannot
hide that ambiguity. Source slots and flags are not invented LOD selections.

Typed CDB evaluation establishes `checked-reference-base-map-v1` before output
serialization. Structural inherited component copies still occur at the source
event position even when an event does not contribute RGB. Later-layer RGB
gates, first-layer identity tint, UV/addressing and alpha/cull/depth must be
expressible by the local material. Observed, inherited and reference-constructor
values retain separate authority. Effective unrepresented dependencies are
unsupported; unused non-RGB channels are not artificial required inputs.

One externally supplied CDB is read without per-surface copying. The NIF and
selected mesh/material references determine the actual diffuse; no material or
texture override is accepted. The output is one selected Surface in NIF-root,
asset-local coordinates, not world placement or a complete asset.

DDS adds only the checked DX10 2D, single-resource, non-cube
`BC1_UNORM_SRGB` / DXGI 72 subset. The extended header is 148 bytes;
`DdsTexture.header_bytes` and `dxgi_format` preserve source identity, with mip
offsets derived from that header. The sRGB tag is observed here, distinct from
legacy untagged diffuse-role policy. Arrays, other DX10 formats and PBR channels
remain outside this extension.

The common WARP/HLSL/CCW pipeline is unchanged. Source indices and degenerate
faces remain in readback; source-degenerate faces are excluded only from the
normal/cross comparison, not silently deleted. Independent checker, source-UV,
root-TRS and camera controls validate coverage and sampled color changes. Original
dark or black texels are valid. PNG/raw equality is a serialization check, not a
complete filtered-DDS or engine-rendering reference.

Runtime review, existing 720p observation and pre-documentation mechanical
checks accept the qualified selected preview. The controller's post-documentation
verification also passed with unchanged non-documentation code and inputs. See
[starfield-selected-preview-contract.md](starfield-selected-preview-contract.md).
This is not whole-asset/PBR/game-fidelity/world-scene or installed-tool acceptance.

## Qualified controlled-instance extension

One loaded source asset can be placed repeatedly through explicit typed preview
placements. Source identity/local geometry and caller placement identity remain
separate. Composition is `placement * source_world` with finite affine and
strictly positive finite determinants checked on source, placement and composed
worlds. The CLI placement convention is column-vector `T * Rz * Ry * Rx * S`,
using degrees and positive uniform scale, not BGS world/REFR units or Euler rules.

Only repeated `--instance ID TX TY TZ RX RY RZ SCALE` groups opt into new output
fields on the four existing asset/selected inspect/render commands. Omitting
instance groups preserves the original source scope and responses. The loader is called once,
then CPU Surface arrays are copied into a flattened draw list. Shared texture
pointers do not imply deduplicated GPU uploads or a persistent cache.

`instance_preview` serializes typed placement and source attribution. A flat
Surface index maps to instance index/ID and source Surface index, retaining its
raw source world and composed world. Numeric flattened indices name sidecars;
duplicate source NIF block IDs are not identity collisions. The top scope is
`controlled-asset-instances`; source scope is retained separately, including
Starfield's `selected-geometry-only` and no-whole-weapon claim.

`preview_limits.hpp` shares the admission constants between composition and
backend: 64 instances, 4096 Surfaces and the existing 512 MiB upload budget.
Per-draw geometry/index/texture-mip costs are checked before expansion, device
creation or output effects, without treating shared pointers as GPU deduplication.
Backend algorithms, HLSL, front/culling, sampling and camera remain unchanged.

Four independent raw-input lines passed code/runtime review with isolated
placement motion, reorder/removal, source readback and controlled depth proof;
the same executable retained the old no-group suites. Existing representative
observations establish gross two-subject completeness, not full material or
game fidelity. See [controlled-instances-contract.md](controlled-instances-contract.md)
and its ignored local acceptance index for record identities. This remains
same-asset preview composition, not multi-asset/CELL/world/unsaved scene state.
