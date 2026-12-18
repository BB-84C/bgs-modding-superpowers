# Internal CPU scene package and finite Godot consumer

> 当前硬件配置与调用以[中文操作章节](#当前硬件捕获操作2026-11-14)为准。
> 硬件原生捕获质量已于2026-11-15获有界接受；独立整审、正式画廊核验与任务范围现场收尾已完成。下段保留旧 G2A 软件接受。
> 当前同进程开发态文件控制已获主控 `ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL`；操作见[Godot 会话指南](godot-session.md)，本地正式接受记录由[所属路线图](../../../docs/internal/roadmap.md)关联。不由此声称全 G2 或安装发布完成。

## Status and boundary

**2026-11-14: bounded Starfield development entry accepted.**
Decision: `ACCEPT_BOUNDED_G2A_CPU_PACKAGE_GODOT_ENTRY`, following fresh independent
whole-change review and actual alternate-size/mip software GPU capture.
`bgs-scene-export export-scene-package` is a separate CPU-only executable target.
It uses the existing typed Starfield retained-object loaders and exports shared
geometry, material values, instances and decoded textures. The Godot consumer
under `godot/` reads only the completed package. Neither step needs Creation Kit,
a game process, an old WARP frame or an OpenCode session database.

This is an internal v1 interchange, not a published registry, shipping API,
general SceneIR, live xEdit collector or installer. 新增的[开发态文件协议](godot-session.md)
以这个不可变包为输入，不将包 schema 本身改成控制协议。Resource authority
is an explicit physical frozen root plus an explicit CDB, not current MO2 VFS
or winner resolution. The Starfield exporter reuses one parsed CDB and a bounded
per-database-object event index across model loads in a single export request.
Events replay in original chunk order; the selection, replay policy and output
payload format are unchanged. Starfield export preserves valid authored frames;
for a zero or collinear tangent it reconstructs an orthogonal tangent from the
vertex normal and an incident triangle's UV gradient, or skips that surface if
no gradient qualifies. The export receipt names either decision in
`unsupported_features` as `degenerate_tangent_frame`. A model with no drawable
surfaces remains in the scene's `skipped` ledger. The consumer never reopens source NIF/mesh/CDB/DDS
paths from provenance. FO4/TES5 Godot, full CELL/world assembly, hardware performance
and complete game PBR remain unqualified. See the [development route](development-route.md)
for recorded CPU and actual Godot evidence and the remaining G2 stages.

## Build only the CPU exporter

Use CMake 3.27+, MSVC C++20, Visual Studio 2022 and the installed Windows SDK.
Choose a new caller-owned build directory outside source and input trees.
Set `TEMP` and `TMP` to a separate owned scratch directory before configuring.
The export work root must not be inside either process-temp directory.
Run commands through a supervised, hidden, finite parent with file-backed logs;
the following are argument templates, not a lifecycle launcher:

```text
cmake -S <REPOSITORY>/tools/bgs-scene -B <OWNED_BUILD> -G "Visual Studio 17 2022" -A x64 -DBGS_SCENE_BUILD_TESTS=OFF
cmake --build <OWNED_BUILD> --config Release --target bgs-scene-export --parallel 2 -- /nodeReuse:false
<OWNED_BUILD>/Release/bgs-scene-export.exe help
```

Do not build the aggregate native CLI to obtain this exporter. Its target links
`bgs_scene_export` and the CPU loader libraries, not `bgs_scene_render` or the
D3D11/WARP renderer. Shared type headers do not imply a graphics-device call.
The recorded CPU qualification built 13 targets including its selected tests;
that count is not the dependency count of this single-target build.

## Starfield material degradation during export

The package exporter and its dependency scanner use the same retained-surface material policy. Qualified single-layer materials are unchanged. A qualified static `2LayerStandard` material with two contiguous layers and one ordered `PositionContrast` blender is exported as `fixed-opaque-two-layer-v1`, with both layers, source vertex-mask controls, and separate purpose-qualified texture masks and UV transforms. The scanner reports both layers' and both masks' texture dependencies before assembly. If that two-layer projection cannot qualify, it keeps Layer0's colour, normal and roughness without guessing the upper layer or blend (`two_layer->layer0`). If a newly requested layer or mask texture is absent at bind time, export retries the same Layer0 projection for that surface and records `layered_dependency_missing` with the original dependency failure. The scanner still names the missing resource, and missing Layer0 dependencies, malformed data and resource-limit failures are not waived. For other unsupported material semantics the exporter replays only the selected material's supported links and colour-bearing components. It uses the first reachable `_color.dds`, an authored texture replacement or tint, or a documented name/neutral colour fallback. `material_semantics_degraded:<reason>` in the retained asset's `unsupported_features` identifies affected surfaces; these are preview approximations, not authored shader equivalents. Strict material inspection and the reference renderer retain their existing projection policies.

## Single-layer source-over previews

The resident Godot preview uses a separate alpha-blend shader variant, keeping depth testing
but not writing depth for these draws. It honors authored one/two-sided culling; this is
alpha compositing, not optical refraction or order-independent transparency. Unmarked
surfaces keep the existing shader and depth behavior.

A `material.raster` can carry the optional pair `blend_mode: "alpha_blend"`
with `opacity` (finite `[0,1]`). The pair is valid only for `single-layer-v1`:
`alpha == opacity`, `alpha_blend: true`, `alpha_test: false`, `z_test: true`,
and `z_write: false`. Consumers source-over composite color with
`opacity * base_color_alpha`; absent fields retain legacy semantics. Opaque,
cutout and fixed opaque two-layer packages keep their previous representation.

The Starfield glass projection consumes the typed glass/translucent shader
class and effect opacity. An enabled angular falloff is approximated by the
face-on/start endpoint multiplied by `MaterialOverallAlpha`, not the specular
opacity override. `glass_projected_approx` records the simplification; the
color is a qualified glass color page, authored Layer0 tint, or neutral gray,
never the structural layer's albedo. It does not evaluate refraction or OIT.
TES5 and FO4 preserve fractional authored surface alpha when the local
material or NiAlphaProperty asks for blending without alpha test; tested
foliage and opaque-alpha decals keep their old treatment.

Authored alpha test is a property of the material, not of one codec. The preview
trims such a draw when its color page carries authored coverage: BC1
punch-through is decoded to RGBA8 before upload (D3D12 samples a compressed BC1
index-3 texel as opaque black), while BC3 (`DXT5`) keeps its authored payload and
samples alpha from the BC3 block directly. For single layers the consumer takes
`raster.alpha_test` rather than inferring coverage from the file name, location or
format. The optional integer `raster.alpha_test_ref` (0..255, only valid with
`alpha_test`) comes from BGSM `iAlphaTestRef` or `NiAlphaProperty`; the shader
uses it divided by 255. A tested legacy package without the byte keeps its 0.5
fallback. Blend-only materials do not enter the discard path.

FO4 single-layer materials may additionally carry `facegen` with `texture` and
`logical_path`, pointing to a packaged `lit-role/color` page. With a normalized
`hair_index` this page is the hair LUT (base grayscale on X, CLFM coordinate on
Y). Without it, this is a race complexion detail page for the already colored
FaceCustomization diffuse. Only the color output is modulated; alpha continues
to come from the original color binding. Literal CLFM colors use the existing
multiply operation. See [FO4 character input](godot-view.md#fo4-室内人物2026-12-12-首版).

## Single-layer emissive previews

`material.emissive` is optional on `single-layer-v1` and may coexist with
explicit alpha blend. It holds a nonnegative finite linear RGB `color` array
and nonnegative finite authored `multiplier`. An optional `texture` is an
existing `lit-role` color texture ID in the `linear-rgba` domain. The resident
preview uses the single layer's UV transform, address modes, and uploaded mip
range. It decodes the UNORM page's RGB from sRGB once and multiplies it with
linear `color` and the preview energy. Emissive texture alpha is ignored;
transparent opacity is still determined by the raster contract and base-color
texture alpha. Without an emissive texture the preview uses the linear color
and preview energy alone. Without the emissive field it adds no self-light.

The Starfield preview uses the same numeric display reference as the
[authored light preview](starfield-interior-lights.md): `energy = min(8,
multiplier / 2000)`. For example, the control panel CDB value `200` becomes
`0.10` before multiplying the material color and screen texture. This is an
exposure policy, not a conversion between surface emittance and LIGH lumens;
the CPU package keeps `200` unchanged. TES5 and FO4 multipliers are native
unitless scalars, so their preview uses `min(8, multiplier)` without the CE2
divisor. `EMISSION` changes the appearance of the emitting surface only; no
scene lights, indirect light, or bloom are generated by this path.

The preview carries TES5 BSLighting emissive color/strength and the declared
`Glow_Map` slot. FO4 BGSM v2 uses local emittance and its flagged glow slot;
BGEM v2 unlit effects use base RGB/scale as an approximation. Starfield's
projection supports enabled first-layer `EmissiveSettingsComponent` or
`LayeredEmissivityComponent` with authored `LuminousEmittance`, using a
single color page or tint without adaptive exposure or additional masks.
CE2's value is preserved; it is not physically calibrated to another game.

## Discover missing assets without publishing a package

Add `--collect-missing <new-json-file>` to an export request. The `--help`
envelope's `data.collect_missing_games` array lists supported adapters. The
report must be a new file beneath the owned `--work-root` and must not overlap
inputs or `--out`. Package-only options can be omitted. No package is written,
even if all discoverable files are present. Exit `0` means no missing files,
`3` means missing files were found, and `2` means the command failed. Both `0`
and `3` write the report and return it in the stdout JSON envelope's `data`.

The `bgs-scene-missing-assets/v1` report contains `complete`, sorted unique
`missing_assets`, and `missing_details`. Each detail gives `logical_path`,
`type` (`nif`, `mesh`, `material`, `texture`), and `references` with logical model
path, model ID and (for textures) material path. `skipped` records inspection
failures separately; `complete` describes discovery, not renderability.

For Starfield a present NIF provides its retained slot-zero mesh paths. Its
material bindings are discovered from the shared CDB independently of mesh
presence, using the same material projection policy as export. A material
identity absent from a present CDB is not a loose `.mat` dependency.

For Fallout 4 the scanner walks the NIF block directory, reads material names
from lighting/effect properties, and reads all authored texture slots in present
BGSM/BGEM files. TES5 Classic and NG use the NIF's embedded `BSShaderTextureSet`
paths; these are also discovered in FO4. The scan does not decode geometry or
DDS data, so a rejected geometry or missing sibling material cannot conceal a
present texture set. This inventories declared paths, including unprojected
channels; it does not claim they are all sampled. Plugin-side `TXST`/`LAND`
records are a separate xEdit readback, not files or implicit exporter inputs.

Missing parent files cannot expose their undiscovered children. Run normal
export without the flag after freeze convergence to verify renderable payloads.

## Export a new package

All path placeholders must be replaced with explicit qualified paths. Prepare
an existing owned work root and output parent, with a **nonexistent** output
leaf. The root contains qualified extracted resources, not a writable game
installation. Supply an actual source-byte manifest for the build, not just a
revision-control identifier. The CLI hashes that file and its actual executable;
it does not establish that a caller-supplied manifest correctly describes the
binary's build. Independent build/source pinning remains the caller's duty.

```text
<EXPORTER> export-scene-package --game starfield
  --root <FROZEN_RESOURCE_ROOT> --cdb <EXPLICIT_CDB_FILE>
  --model <MODEL_ID> <LOGICAL_NIF> <DECIMAL_FOOTER_ROOT_BLOCK>
  --place-matrix <INSTANCE_ID> <MODEL_ID> <M00> <M01> <M02> <M03> <M10> <M11> <M12> <M13> <M20> <M21> <M22> <M23> <M30> <M31> <M32> <M33>
  --dataset-id <DATASET_ID> --revision <POSITIVE_INTEGER>
  --source-manifest <BUILD_SOURCE_MANIFEST>
  --work-root <EXISTING_OWNED_WORK_ROOT> --out <NEW_PACKAGE_DIRECTORY>
  --protected-root <GAME_INSTALL_ROOT> --protected-root <PLAYER_SAVE_ROOT>
  --max-output-bytes <CALLER_OUTPUT_CAP> --json
```

A NIF-embedded adapter takes the same command without `--cdb` and with a literal
`0` footer root (see [Non-starfield adapter domains](#non-starfield-adapter-domains-temporary-a-format)):

```text
<EXPORTER> export-scene-package --game skyrim-se-classic
  --root <FROZEN_RESOURCE_ROOT> --model <MODEL_ID> <LOGICAL_NIF> 0
  --place-matrix <INSTANCE_ID> <MODEL_ID> <M00> ... <M33>
  --dataset-id <DATASET_ID> --revision <POSITIVE_INTEGER>
  --source-manifest <BUILD_SOURCE_MANIFEST>
  --work-root <EXISTING_OWNED_WORK_ROOT> --out <NEW_PACKAGE_DIRECTORY> --json
```

Join continuation lines into one argv; angle-bracket tokens are placeholders,
not shell syntax. Repeat `--model`, `--place-matrix` and `--protected-root` as
needed. Other flags, including `--json`, are unique. Every model must be used,
IDs must be unique in their respective tables, and every instance names a
declared model. Only matrix placement is accepted: no `--place` Euler group,
implicit identity instance, selected-geometry shortcut or renderer flag.
Unknown flags, nonfinite values, invalid relationships and unsupported material
states fail explicitly. `--revision` is 1..9007199254740991. Dataset/revision are
caller-declared snapshot identifiers, not an authenticated xEdit transaction.

The command emits one UTF-8 JSON envelope: success exit 0 includes
`data.scene.{path,bytes,sha256}`, dataset/revision, counts and effective producer
budgets. Errors exit 2 with code/message/context. Retain the exact entry pin for
the consumer; a package path alone is insufficient. Export success proves
publication only, not Godot adoption or capture.

### Complete owned output and limits

The explicit root, CDB, source manifest, executable, all consumed physical inputs
and caller protection roots are protected. Output must be strictly beneath the
existing owned work root, outside protected inputs in both overlap directions,
and not preexisting. Pass game installation/Data and save roots explicitly;
path names cannot identify all protected installations automatically. Reparse,
traversal, namespace aliases and invalid paths are rejected. Caller ownership is
a managed-local operating contract, not OS authentication or a hostile-writer
sandbox. Do not mutate the input/package tree concurrently.

All geometry, declared textures, retention, byte totals and bounded manifest size
are admitted before `OwnedOutput` staging. Exclusive sidecars are written and
read back for byte length/hash in a new sibling stage; the manifest is written
last, and the complete package is published by non-replacing rename. An invalid
second model does not produce a successful partial package. Never consume a
`.bgs-scene-stage-*` directory. Failure cleans only the owned unpublished stage
and reports cleanup completion or residue; it never removes an existing result.
The complete output cap includes **all sidecars plus scene.json**, not just
texture bytes. Manifest-size accounting converges within eight bounded passes.

Producer precedence is **caller > default**. Each budget row is
`{name,limit,origin,observed}`, with origin `caller` or `default`. All limits are
positive integral exact JSON numbers. Budget overrides cannot raise structural
limits. The following values are source defaults, not measured process memory:

| Budget name | CLI override | Default |
|---|---|---:|
| models | `--max-scene-models` | 64 |
| instances | `--max-scene-instances` | 64 |
| draws | `--max-scene-draws` | 4096 |
| object_surfaces | `--max-object-surfaces` | 4096 |
| source_file_bytes | `--max-source-file-bytes` | 536870912 |
| unique_input_bytes | `--max-scene-input-bytes` | 536870912 |
| object_input_bytes | `--max-object-input-bytes` | 536870912 |
| geometry_bytes | `--max-scene-geometry-bytes` | 536870912 |
| object_geometry_bytes | `--max-object-geometry-bytes` | 536870912 |
| textures | `--max-textures` | 4096 |
| decoded_texture_bytes | `--max-decoded-texture-bytes` | 536870912 |
| decode_scratch_bytes | `--max-decode-scratch-bytes` | 1048576 |
| manifest_bytes | `--max-manifest-bytes` | 16777216 |
| output_bytes | `--max-output-bytes` | 2147483648 |
| working_set_estimate_bytes | `--max-working-set-estimate-bytes` | 2147483648 |
| working_set_headroom_bytes | `--working-set-headroom-bytes` | 268435456 |

Input bytes count unique canonical physical path/hash/length receipts, including
the CDB once. Geometry counts shared source streams, not repeated draw copies;
object byte budgets measure the maximum per asset. Texture bytes count every
purpose-qualified texture and every original mip the source file actually ships: a diffuse whose
DDS header stops before the 1x1 level is accepted as a contiguous prefix of its chain, and the
consumer then uploads level 0 alone (byte-exact, no invented tail) and records
mip_source: level0-only-truncated-source in its upload receipt. Decode scratch measures the
largest float output row: decoding is streamed, not a full decoded-texture cache.
The producer working-set estimate reserves unique input + 4*geometry +
2*largest source file + decode scratch + 2*manifest limit + headroom, and retains
the maximum loader/preallocation estimate. It is not RSS or a strict heap limit.

The consumer has independent local caps, overridden with repeatable unique
`--local-limit <NAME=INTEGER>` pairs. It uses the minimum of package and local
limits and reports package/local origins, limits and consumer observations.
Its current working-set formula is 2*geometry + 3*texture + 8*actual manifest
bytes + effective headroom. Godot static allocator values, OS working set and
parent-observed private bytes are separate measurements; unavailable values
remain null. No cache service or memory-monitoring daemon is supplied.

## Internal v1 format

`scene.json` is the sole entry. Closed record keys, exact enums, graph coverage,
all payloads, all declared owners and all texels are validated before manual
drawing. JSON must be strict UTF-8 with no duplicate keys, trailing content,
nonfinite numbers or unknown fields. Counts/offsets are integral JSON numbers,
not bools/strings; float fields must fit finite binary32. IDs are nonempty UTF-8
of at most 256 bytes without controls. IDs are table keys, never filenames or
Godot NodePaths. Canonical payload paths are lowercase ASCII relative paths
without dot/traversal/ADS/reparse components. Source physical paths are metadata
in their own namespace, not payload read paths.

| Root field/group | Meaning |
|---|---|
| schema / artifact_kind | `bgs-scene-cpu-package/v1` / `native_export`; illustrative `source_grounded_example` entries are rejected by the consumer. |
| dataset_id / revision / game | Caller snapshot association. `game` is one verbatim adapter id: `starfield`, `fallout4`, `skyrim-se-classic`, `skyrim-ng`. |
| coordinate_contract | `row-major-column-vector-root-once-source-v1`. |
| producer | Actual executable hash and caller-supplied source-manifest hash; not authentication. |
| provider / sources | `frozen-root` scope/root; source ID, origin (`frozen-root` or `explicit-cdb`), logical/physical path, original bytes/hash. |
| assets / models | Asset NIF source ID, material-source (CDB) ID, footer root and complete ordered surface IDs; model aliases refer to shared asset IDs. `cdb_source_id` is null in the NIF-embedded domains. |
| surfaces | Asset/source-surface identity, geometry block/slot0/name, mesh/material source IDs, logical material, source world matrix, counts, geometry descriptors and typed material. `material_source_id` is null in the NIF-embedded domains, where `mesh_source_id` and the material source are both the asset's own `nif_source_id`. |
| instances / draws | Instance model and absolute placement; each draw names model, instance and surface with effective source world matrix. |
| textures / files | Purpose-qualified texture rows/mip descriptors; file IDs resolve to one relative path, byte count and SHA-256. |
| counts / budgets | Recomputed table lengths, shared vertices/indices, geometry/texture/payload bytes; effective producer limits and observed quantities. |

Every instance draws every surface of its asset exactly once. Every model/asset
must be reachable. `source_surface_index` is ordered per asset; repeated block
numbers or model aliases must not collapse draws. `files` describes only payloads,
with no orphan/extra files; scene.json is the sole inventory exception. It has no
self-hash: the producer receipt pins its actual final bytes.

```text
<NEW_PACKAGE>/
  scene.json
  geometry/s0.vertices.bin
  geometry/s0.frames.bin
  geometry/s0.indices.bin
  geometry/s0.rgba8.bin       # only if present in source
  geometry/s0.uv2.bin         # only if present in source
  textures/t0.f32le          # all original mips, tightly concatenated
  ...                       # ordinal-generated names, not caller IDs
```

Each geometry stream descriptor is `{file_id,count,stride_bytes}`. Missing
RGBA/UV2 is explicitly `file_id:null,count:0` with its layout stride; no empty
file, fabricated white stream or UV1 substitution is written.

| Stream | Little-endian layout | Stride |
|---|---|---:|
| vertices | f32 position.xyz, UV1.xy | 20 |
| frames | f32 normal.xyz, tangent.xyz, handedness | 28 |
| indices | u32 original triangle-list index order | 4 |
| rgba8 | u8 RGBA, after the loader's wire BGRA swizzle | 4 |
| uv2 | independent decoded f32 xy | 8 |

A declared frame stream covers every vertex, indices are bounded int32-compatible
vertex indices, and partial attribute streams fail. TBN must be finite/nondegenerate
with sign exactly +1 or -1. Export retention is opt-in on the existing typed loader:
`LitExportScene` owns immutable assets, while `LitExportView` borrows them and
must not outlive or survive a move/replacement of its owner. Rebuild views after
moving the owner. Legacy single-layer `surface_streams` stays null, legacy
single-layer color does not gain vertex-color multiplication, and the original
exclusive-arm validator is unchanged. The exporter retains streams separately
without reparsing source files or recovering values from inspection JSON.

### Coordinates, materials and texture roles

Matrices contain 16 row-major f32 values acting on column vectors, translation
at indices 3/7/11, affine last row [0,0,0,1] and finite positive determinant.
`source_world` already includes the serialized NIF root once.
`effective_world_source = placement_source * source_world` uses the existing
f32 multiply/accumulate order. Godot checks that equality, rotates points,
normals and tangents by `P(x,y,z)=(x,z,-y)`, and applies `P*M*P^-1` once.
Instance parents remain identity. Indices, tangent sign, colors and UVs are not
flipped. This is preview-space data, not a claim of meters or game-world/REFR
coordinates. Absolute replacements recompute from immutable source matrices.

Material kind is `single-layer-v1`, `fixed-opaque-two-layer-v1`, or
`fixed-opaque-n-layer-v1`. The exterior viewer consumes the three-layer arm;
room preview admission remains unchanged. The N-layer arm currently accepts
**exactly three** contiguous `3LayerStandard` layers and **two** qualified
ordered `PositionContrast` stages; four or more retain the prior fallback,
not a conjectured three-layer prefix. It has `raster`, `layers[]`, `blends[]`
(each `{blender, blender_mask}`), `detail_mask`, and `detail_enabled`.
Stage `j` mixes the accumulated result with layer `j+1` in order. IDs and UV
owners use the same format as the two-layer arm. A channel disabled in a stage
keeps the accumulated result. For normals pass the accumulated tangent normal
into the next stage's existing additive-XY or normalized-lerp rule. If a declared
layer or mask page is missing, preserve the surface as single Layer0 with
`three_layer->layer0` and `layered_dependency_missing`; Layer0 still must bind.

Both stages call the same [PositionContrast helper](../godot/position_contrast.gdshaderinc).
Its input is the blender's linear red (or constant), multiplied by the active
source RGBA channel (or 1), detail red only when both `use_detail_mask` and
`detail_enabled` are true (otherwise 1), then `mask_intensity`. The
[pinned reference shader](https://github.com/fo76utils/nifskope/blob/380631a408c54f82bfbd70786c75e8bfa4945ecb/res/shaders/stf_default.frag)
defines `k=max(contrast*min(position,1-position),0.001)`,
`q=(position-0.5)*3.17`, `c=(q*q+1)*q+0.5`, and
`w=clamp((mask-(c-k))/(2*k),0,1)`; no second contrast inversion. The
[shared conformance vectors](position-contrast-v1-vectors.json) cover gates,
channel selection, intensity, the nonlinear ramp, saturation, and ordered
accumulation. Active height/parallax and unknown mixing are not admitted.
Three layers can declare up to 18 material page bindings (15 PBR, two blender,
one detail); this is not an approved device sampler limit. Consumer sampler
budget and end-to-end GPU acceptance are separate release prerequisites.
Raster admission is opaque alpha=1, no blending/test, single-sided, z-test/write
enabled. Single-layer keeps independent wrap-U/wrap-V, UV1, normal strength and
typed identity/multiply/lerp color transform. Two-layer keeps both layers, four
independent UV owners (layer0, layer1, blender mask, detail mask), PositionContrast
values, channel switches, vertex-mask selection, normal mode and detail enable.
Any owner selecting UV2 requires the real complete UV2 stream, even when that
owner/channel is inactive. A vertex mask requires actual RGBA. Missing authored
color is not replaced with a default texture. Constants remain uniforms.

TES5 Classic/NG single-layer materials may carry `tes5_specular`: authored f32
`glossiness`, `specularStrength`, and `specularColor` (RGB). `source.kind` is
`BSLightingShaderProperty`, `source.block` is the zero-based shader block, and
`source.offset` is the NIF byte offset of the consecutive 20-byte glossiness,
RGB, strength span. The NIF identity is the surface's existing `mesh_source_id`.
The reader validates the optional record without applying it to shading. Values
are not rescaled, clamped to PBR ranges, or supplied for synthesized materials;
Starfield and FO4 do not emit this field. Ship the updated admission with the
producer: older strict v1 admission rejects unknown material fields.

| Qualified role | Supported source decoder formats | Export / Godot Image |
|---|---|---|
| lit-role/color | BC1, BC3, RGBA8, including qualified DX10 BC1-sRGB | linear RGBA / RGBAF |
| lit-role/normal | BC5_SNORM | signed tangent XY / RGF |
| lit-role/roughness, metalness, occlusion | BC4_UNORM | linear R / RF |
| scalar-mask/blender, global_detail | nonsRGB BC4_UNORM | linear R / RF |

Bindings carry role/kind/logical path/constant/texture ID. Mask purpose is not
AO. Texture identity includes source physical identity and the discriminated
role/purpose, not basename or decoded color equality; distinct mask purposes
remain distinct qualified rows. Repeated draws reuse texture rows. Linear color
must not receive another sRGB conversion or `source_color` sampler annotation.
Signed normal XY must not receive another `2*x-1` remapping. Normal strength is
not baked into payloads; vertex colors use RGBA/255 without gamma conversion.

Texture rows retain source format, sRGB/header/DXGI declarations, dimensions,
domain, image format, channel count, file ID and mip descriptors. Each mip keeps
level/dimensions, original source offset/row-pitch/size, payload offset/texel
count/size/hash. **The payload is the authored source slice, not a decoded copy**:
`textures/<id>.bc` is the DDS mip bytes verbatim, each level hash-pinned to the
exact source span, and `bytes == source_bytes` per level. `image_format` therefore
names the consumer GPU format that `source_format` maps to one-to-one — `BC1→DXT1`,
`BC3→DXT5`, `RGBA8→RGBA8`, `BC4_UNORM→RGTC_R`, `BC5_SNORM→RGTC_RG` — and a package
of one 1024² BC1 texture with ten levels is 699 KB instead of the 22.4 MB an RGBAF
expansion costs. The consumer uploads the compressed bytes unchanged; a truncated
authored chain is uploaded as level 0 alone (Godot only accepts a complete chain
for `mipmaps=true`) and the receipt records `mip_source` as
`level0-only-truncated-source` versus `bc-source-chain`. Two consequences are
explicit: the CPU no longer reconstructs texels, so texel domain is implied by the
declared format and each level's source hash rather than re-derived; and a
`BC5_SNORM` normal payload reaches Godot as `RGTC_RG` (unsigned), so the normal role
needs its shader-side `2*x-1` remap when such a binding first appears.

Only a single original mip or a contiguous prefix of the original chain (levels
from 0 upward, ending at or before 1x1) is supported in this v1 Image upload path,
with dimensions 1..16384. A truncated tail is a real game-asset shape: the shipped
`dresser01.dds` declares 10 of its 11 levels. The per-level source offsets plus the
source-EOF check still prove the whole source file is accounted for, and neither
end discards a declared mip nor generates a missing tail level. A chain that is
not a contiguous prefix, or that exceeds the original chain length, fails
`unsupported_mip_chain`.
Each sampler's mip-count assignment is bound to its source texture row. The
actual consumer upload guards check Image/RD formats, dimensions and mip counts;
full RD payload readback matches the package bytes. This is not a direct GPU
uniform query or a GPU filtering/interpolation proof. The supplementary
synthetic typed capture executed color 4x2/3 mips, normal 1x1/1 mip and two
4x4/3-mip purpose masks concurrently: 4 textures, 10 mips (3/1/3/3). It supplements
the real 17-texture/187-mip result without claiming another real parsed asset.

## Non-starfield adapter domains (temporary A format)

The NIF-embedded adapters (`skyrim-se-classic`, `skyrim-ng`) export the same v1
package with three domain differences, all visible in `scene.json`:

| field | starfield | NIF-embedded adapters |
|---|---|---|
| `assets[].cdb_source_id` | the explicit CDB source ID | `null` (no separate material source exists) |
| `surfaces[].material_source_id` | the explicit CDB source ID | `null` |
| `surfaces[].mesh_source_id` | an external `geometries/*.mesh` source | the asset's own `nif_source_id` |
| `surfaces[].geometry.frames` | one frame per vertex | one frame per vertex, decoded from the NIF's own `BSVertexData` |

`--cdb` is rejected (`unsupported_arguments`) for these adapters, `--member-block`
is a starfield geometry selection and is rejected too, and `--model ... ROOT_BLOCK`
must be `0`: the BS100 reader selects the whole NIF, so a nonzero footer root would
claim a selection that never happened. `--root` must be a frozen root holding the
`meshes/...nif` and its slot-0 diffuse `textures/...dds`.

The material origin is the surface NIF's embedded BS100 lighting: the slot-0
diffuse becomes the `color` binding's texture and the four unauthored roles stay
authored constants (normal `[0,0,1,0]`, roughness `[1,0,0,0]`, metalness
`[0,0,0,0]`, occlusion `[1,0,0,0]`). This describes "geometry plus the NIF texture
set under default single-layer shading", not a full PBR authoring replacement, and
the export response says so in `material_origin`.

Two BS100 reader notes describe shader inputs that the opaque diffuse arm
deliberately does not consume: `NIF vertex colors on block N` and
`classic skin/vertex alpha/colors/palette shader on block N`. They are accepted
explicitly and recorded verbatim in the asset's
`metadata.export_accepted_approximations`; the package states them rather than
decoding them (empty `rgba8` stream, `vertex_color_affects_material:false`). Every
other reader note stays fatal, so a newly encountered shape property cannot be
exported by omission.

The NIF reader decodes each surface's shading frames from its own `BSVertexData`
lanes, so every adapter now exports a complete frame stream: `Normal` is a
`ByteVector3` followed by the bitangent's Y component, `Tangent` is a
`ByteVector3` followed by the bitangent's Z component, and the bitangent's X is
the fourth slot of the position triplet (f32 after a BS100 f32 position, hfloat
after a half position). Byte lanes map `[0,255]` to `[-1,1]`; the three lanes
reconstruct one unit axis (`|bitangent|` is checked, not assumed), and
`handedness` is the sign of that bitangent against `cross(normal, tangent)`.
Decoded values are passed through unnormalized — they are the source's quantized
values. A shape whose descriptor carries no normal/tangent pair, or whose decoded
lanes are not finite unit axes, is refused rather than exported with an invented
frame.

**Debt to close before this stops being an A fallback:** add the FO4
external-material domain (BGSM/BGEM), which `--game fallout4` still refuses at load
time with `unsupported_game`; decode the vertex-color lane instead of declaring
`vertex_color_affects_material:false`; and decide whether BS100 should select an
external mesh per surface instead of citing its own NIF.

### Frozen root contents for a BS100 surface

A frozen root only needs the NIF plus every slot-0 diffuse it references; the
reader fails with `missing_asset` naming the exact logical path otherwise, so one
absent texture hides the whole NIF's surfaces. Loose files can be taken out of the
shipped BSAs with the shared `bgs-archive` tool rather than re-implementing an
archive reader:

```text
bgs-archive list <DATA>/Skyrim - Textures1.bsa            # find the member
bgs-archive extract <DATA>/Skyrim - Textures1.bsa --filter "*woodwalkway01.dds" --out <TMP>
```

A worked set: `commontableround01.nif` + `dresser01.dds` (1 surface, 650 v / 728
triangles) and `farmbcorner01.nif` + `stonewall01/woodpost02/stonefloor01/
woodwalkway01.dds` (4 surfaces, 52/280/112/4 vertices), both matching the recorded
CPU oracle. `farmbcorner01.nif` additionally carries `NIF AlphaProperty dependency`
and `NiAlphaProperty` notes, so it is inspectable but still refused for export until
that dependency's semantics are decided.

The same recipe drives the NG line against the 1.7.104 install
(`<SKYRIM_ROOT>\Data`): the BSAs split by
kind, so `norextrubblepile03.nif` comes out of `Skyrim - Meshes0.bsa` while its
three slot-0 diffuses (`ridgedstone05/06`, `rubblepile02`) come out of
`Skyrim - Textures4.bsa`. That four-surface rock (416 v / 1500 i, 3 textures) is
the `--game skyrim-ng` smoke: every surface exports a complete frame stream and the
package validates with `cdb_source_id`/`material_source_id` null. A REFR whose
`XSCL` subrecord is absent uses the engine default 1.0 for the placement scale — the
default is not a readback and must be stated as such.

## 当前硬件捕获操作（2026-11-14）

本节是当前产品源码的操作入口。后面的 G2A 软件段保留接受时点原文，不再定义
当前默认设备、分辨率、尺寸上限或 staging roster。**2026-11-15已接受本节限定的硬件
原生捕获质量，SOURCE/运行证据整审、正式本地画廊/UI及现场收尾完成。** 内部 v1 场景包并未因此
注册成公开工具或正式 API，仍无安装后的正常启动器或 MCP。当前持久文件会话已获有界接受，
其九字段启动、同进程控制及调用方职责见[会话指南](godot-session.md)；本节有限入口
的四阶段/九图调度不等于一次 worker capture 的行为。

### 配置、优先级和准入

`scene_capture_config.gd` 提供纯 `CaptureConfig`。当前默认 hardware、2560x1440、
MSAA4、`aa_compare=false`；1920x1080 是有效的原生捕获尺寸。明确选择
`--device-kind software-regression` 时，未覆盖字段默认640x360、MSAA0、无AA比较。
设备类别、精确名称、D3D12/Mobile 和禁用 fallback 的实际读回必须满足所选配置；
不自动从硬件退到软件、降尺寸、换格式或换后端。

生效顺序是 **CLI > pinned JSON 文件 > profile > 默认值**。回执
`capture_settings.effective`、`origins` 和 `config_pin` 保留采用值与来源，固定质量
字段来源为 `fixed`。所有已提供层都先验证，再覆盖；重复/未知字段、bool充数字、
非法枚举、非有限值或低层退化相机不能被高层“修好”后放行。纯接口支持 profile
输入；当前 CLI 使用空 profile，没有另一个 `--profile` 参数。

配置文件 schema 是 `bgs-scene-capture-settings/v1`。`--capture-config`、
`--capture-config-bytes`、`--capture-config-sha256` 必须全有或全无；所读文件必须为
对象且 pin 与实际字节一致，显式 null 不等于未提供。文件上限65536字节，采用严格
UTF-8/JSON 和重复键检查。可选组包括 `device.kind`、`resolution.width/height`、
`antialiasing.msaa_samples`、`camera` 和 `limits`。最小参数示例：

```json
{
  "schema": "bgs-scene-capture-settings/v1",
  "device": {"kind": "hardware"},
  "resolution": {"width": 2560, "height": 1440},
  "antialiasing": {"msaa_samples": 4}
}
```

捕获 caps 与不可变场景包预算独立，不再借用包的 `output_bytes` 充当截图预算。
CLI 覆盖与源默认值如下；这些是配置值，不是实际内存或性能测量：

| 捕获字段 | CLI | 默认值 |
|---|---|---:|
| max_pixels | `--max-capture-pixels` | 16777216 |
| max_output_bytes | `--max-capture-output-bytes` | 536870912 |
| max_estimated_bytes | `--max-capture-estimated-bytes` | 1073741824 |
| headroom_bytes | `--capture-headroom-bytes` | 268435456 |
| receipt_reserve_bytes | `--capture-receipt-reserve-bytes` | 1048576 |

配置解析后、包读取前先检查安全整数算术、像素数、预计四张/九张图的 raw 与保守
PNG 空间、回执保留量和额外捕获内存估算。设备创建后、资源上传和输出认领前再核
实际2D纹理尺寸限制、viewport整数域及当前 MSAA 格式资格。没有旧1280x720业务
上限；可配置尺寸仍受这些实际 caps 与设备能力约束，不是无限制输出。包与捕获
估算的合计仅作报告，不是 RSS、VRAM 或新增的合并预算门。

原生 viewport 固定 render scale=1、FXAA关闭、TAA=false、HDR2D=false，绘制前后
核对实际尺寸和这些字段，不能静默降低。`msaa_samples` 可解析0/2/4/8；被解析接受
不等于所选硬件已资格化。`--aa-compare true` 只允许MSAA4，不能放进配置文件冒充
普通持久设置。硬件能力或采用证明不满足时拒绝，不通过修改全局驱动设置绕过。

### 源码 staging 与父控启动前提

在新 owned 项目中 stage 当前有限入口的**七份产品文件**：`project.godot`、`scene_import.gd`、
`scene_capture_config.gd`、`scene_package_validation.gd`、`scene_json_admission.gd`、
`scene_runtime.gd`、`bgs_preview.gdshader`，分别保存源/副本 pin。不从源码目录运行
引擎，也不拷旧引擎缓存。worker 的实际闭包为九份，完整测试选择观察到十份产品加
七份 GDScript 测试，共十七份；默认 stager 根据所选 suite 取闭包，不能固定按六/四/十
计数。名单及 manifest 字段见[测试说明](../tests/godot/README.md)，worker 见
[会话指南](godot-session.md)。stager 只准备源码副本与回执，不自行启动引擎。

官方 Godot 4.7.2 stable 标准 Windows 可执行文件由调用方提供并核实；这里没有
下载安装授权。父控负责新鲜适配器资格、原始 argv、私有非输入桌面/Job、受管
日志及退出证据。产品源码的有限捕获接缝不等于已安装的产品启动器。

若父控隔离 `USERPROFILE`，必须**在创建引擎进程前**准备
`<OWNED_USERPROFILE>/AppData/Local` 和 `AppData/LocalLow`，并在同一待用环境中
验证 flags=0 的 LocalAppData KnownFolder 返回成功、非空且指向预期目录。
APPDATA/LOCALAPPDATA/TEMP/TMP 重定向不能代替该检查。空 profile 可能使 NVIDIA
缓存初始化在 KnownFolder 失败后落到空缓存根并可能遍历当前盘；仅补其它环境
变量不是已验证修复。旧不安全入口保持阻挡，新资格只适用于明确受管实例。
不得据此改全局驱动、缓存策略或其它用户目录。LocalLow 的实际返回位置也须如实
记录，不能声称全文件系统都隔离到了 owned 根。历史目录事项已由 owner 关闭，不再
调查、恢复、清理或列为待裁；旧封存记录不改写，不影响当前仍需满足的环境入场前提。

以下是参数化 argv 模板，续行须由调用方组装成一次有限调用；不是自动启动脚本：

```text
<GODOT_GUI> --path <STAGED_OWNED_PROJECT>
  --rendering-driver d3d12 --rendering-method mobile --gpu-index <FRESH_QUALIFIED_HARDWARE_ORDINAL>
  --xr-mode off --disable-render-loop --script res://scene_import.gd
  --log-file <OWNED_LOG_FILE>
  -- --scene <FINAL_PACKAGE/scene.json> --scene-bytes <ACTUAL_ENTRY_BYTES>
  --scene-sha256 <ACTUAL_ENTRY_SHA256> --work-root <EXISTING_OWNED_CAPTURE_ROOT>
  --out <NEW_CAPTURE_DIRECTORY> --expected-device-name <EXACT_QUALIFIED_DEVICE_NAME>
  --target-instance <PACKAGE_INSTANCE_ID>
  --placement <16_COMMA_SEPARATED_ABSOLUTE_SOURCE_F32_VALUES>
  --eye <X,Y,Z> --look-at <X,Y,Z> --up <X,Y,Z> --span <POSITIVE_VERTICAL_SPAN>
  --changed-eye <X,Y,Z> --device-kind hardware --width 2560 --height 1440
  --msaa-samples 4 --aa-compare true
  [--capture-config <PINNED_JSON> --capture-config-bytes <ACTUAL_CONFIG_BYTES> --capture-config-sha256 <ACTUAL_CONFIG_SHA256>]
  [--local-limit <PACKAGE_BUDGET_NAME=POSITIVE_INTEGER> ...]
```

日常四阶段捕获不必开启AA对照；保持默认 `aa_compare=false` 即可。1080p 可显式
传 `--width 1920 --height 1080`；本轮1080p案例还明确使用MSAA0，不把它当作当前
硬件MSAA默认值。软件回归必须显式传
`--device-kind software-regression --width 640 --height 360 --msaa-samples 0 --aa-compare false`，
同时由父控选取并验证对应软件适配器，不复用硬件ordinal。

### 比较顺序、质量证据与交付状态

四个常规阶段的比较是：**帧1→2只改相机；帧2→3保持相机不变，只改目标绝对
placement；帧4→1比较全部恢复**。不能拿帧1→3代替目标局部变化检查。基线与
恢复 raw 必须逐字节相同；独立几何投影和 Anchor 检查仍需另做。

不开AA对照时四对 PNG/raw、8次手动draw。开启后在基线相机/节点/资源不变时
插入4/off/4：复用常规基线颜色，保存诊断及off/restore颜色/诊断，共九对独立
PNG/raw、12次draw，而不是九个常规场景阶段。各图需实际解码PNG并匹配raw；
输出仍是RGBA8 viewport，不是线性HDR。

本轮真实Mixed包的17纹理/187mip已进入硬件1080p四图和1440p九图，均有相机、
同相机目标变化、Anchor及恢复读回。1440p八个预锁ROI的中间覆盖像素为221/0/221，
颜色/诊断AA恢复各0变化。MSAA有效4×是**固定官方源码规则＋所选适配器三种格式
实际能力＋viewport字段观察**的推导，不是直接查询attachment采样数；未观察的
child LUID/attachment samples保持null，不能用单采样resolved纹理推定附件样本数。

原生1080p/1440p图及1:1裁切用于细节判读，fit只作导航；不把小图放大成质量证据。
本轮有界接受为 `ACCEPT_BOUNDED_HARDWARE_NATIVE_CAPTURE_QUALITY`。独立整审、原尺寸/fit/裁切及
全图片加载的正式画廊核验与任务范围现场收尾已完成。旧G2A软件接受继续有效，
`S4Complete=false`；同进程文件控制及集成核验已获主控
`ACCEPT_BOUNDED_GODOT_PERSISTENT_CONTROL`。最终 CPU 八路通过，控制模型1492项、
session admission223项；其余为两次parse、68/703/15/API。此前硬件十八请求/四帧和
正常原Job/root/retained child/SAME-held退出证据保留。最终纯拒绝诊断修补没有另跑GPU，
细节见[会话指南](godot-session.md#7-有界接受依据与保留边界)。产品侧新鲜xEdit接入、三游戏、完整CELL/world、
安装发布仍未交付，不声称完整游戏/PBR、性能或文件系统隔离。

## Bounded interior part sets

For Starfield and large FO4/TES5 rooms the worker discovers the dependencies
of each distinct model, including the Starfield race skeleton. It counts shared
files only once per part, including the explicit CDB, and groups placements into
up to 16 ordinary packages (at most 4,096 placements and 512 MiB of actual
input per package, or a lower caller placement limit). A model needing more
than half the net source allowance is isolated. A refused manifest is retried
using its complete serialized byte count; a successful part's input-byte spill
is requeued without duplicating any accepted placement. Only an isolated
model which cannot fit on its own can retry with `--oversize-model-lod`:
keep the original highest-detail slot-zero meshes (embedded geometry on
FO4/TES5) without external texture pages, and report `oversize_model_lod_fallback`.
A malformed source or unrelated failure is not a reason to retry in that mode.

The worker resolves and pins each ordinary native package, then submits a
`scene-set.json` descriptor with schema
`bgs-scene-cell-parts/v1` to the same resident worker used by a small room.

The descriptor pins `part-0/scene.json`, `part-1/scene.json`, etc. in order:
only length and SHA-256 appear in each part row; a description cannot select an
external package path. Before it exposes a camera, the consumer independently
admits each part with the ordinary validator; game, dataset, revision, producer,
provider and coordinates must agree, and each REFR placement may occur in only
one part. The consumer namespaces internal model/draw/geometry/resource IDs
without renaming the REFRs. The aggregate admits up to 5 GiB payload (including
manifests) and 16 GiB estimated working set, summing the larger of the consumer
and producer estimates for each part. Explicit lower local limits still win.
These set limits do not relax any individual package checks. The worker reports
`cell.aggregate_budget` and `cell.package_parts` for diagnosis. It keeps lights
and cell lighting in the first part, and assembles all admitted
geometry in one runtime, render viewport and camera. Small rooms still take
the existing single-package path. This does not imply exterior residency or
new semantics for `scene_apply_records`.

## Stage and run the finite Godot consumer (G2A historical software procedure)

以下英文操作原文保留 G2A 软件接受时点的配置与五文件 roster。当前运行必须使用
上节七文件有限入口或[九文件 worker 入口](godot-session.md)、硬件默认配置、独立捕获预算和标准 profile 前提；旧640p默认和
1280x720上限不再适用于当前源码。保留此段不是允许执行旧不安全启动入口。

The caller supplies the official **Godot 4.7.2 stable standard Windows** executable
and verifies its identity. This is the current software-test baseline, not a
permanent version policy or permission to download/install another runtime.
Stage exactly these product files into a new owned project directory:
`project.godot`, `scene_import.gd`, `scene_package_validation.gd`,
`scene_json_admission.gd`, `bgs_preview.gdshader`. Record source/staged hashes.
Never run with the source checkout as `--path` or import its cache. Redirect
APPDATA/LOCALAPPDATA/TEMP/TMP to separate owned case directories before startup;
this redirects the custom `bgs-scene-godot` user directory, not OS/driver caches.

The managed native caller selects a fresh software DXGI ordinal, owns the Job
and process, uses a private non-input desktop without switching desktops, and
retains raw argv, logs, exit identity and completion evidence. A window can be
visible on that private desktop; no-focus flags are not proof of GUI absence.
No persistent parent or launch manager is provided by this document.

```text
<GODOT_GUI> --path <STAGED_OWNED_PROJECT>
  --rendering-driver d3d12 --rendering-method mobile --gpu-index <SOFTWARE_ORDINAL>
  --xr-mode off --disable-render-loop --script res://scene_import.gd
  --log-file <OWNED_LOG_FILE>
  -- --scene <FINAL_PACKAGE/scene.json> --scene-bytes <ACTUAL_ENTRY_BYTES>
  --scene-sha256 <ACTUAL_ENTRY_SHA256> --work-root <EXISTING_OWNED_CAPTURE_ROOT>
  --out <NEW_CAPTURE_DIRECTORY> --expected-device-name <EXACT_SOFTWARE_DEVICE_NAME>
  --target-instance <PACKAGE_INSTANCE_ID>
  --placement <16_COMMA_SEPARATED_ABSOLUTE_SOURCE_F32_VALUES>
  --eye <X,Y,Z> --look-at <X,Y,Z> --up <X,Y,Z> --span <POSITIVE_VERTICAL_SPAN>
  --changed-eye <X,Y,Z> --width 640 --height 360
  [--local-limit <BUDGET_NAME=POSITIVE_INTEGER> ...]
```

Custom flags are unique flag/value pairs, except distinct `--local-limit` names.
Vector/matrix values are comma-separated without brackets; quote each value as
one argument when required by the caller's shell. Eye/look-at/up and placement
are in source preview coordinates before P. The replacement must differ in f32,
be affine/positive-determinant and name an existing instance. Camera vectors must
be nondegenerate and changed-eye must differ. Width/height default to 640/360
and must be integral within 16..1280 / 16..720. Span is vertical orthographic
extent; horizontal extent follows aspect ratio, not the same numerical span.

The consumer checks actual version, CPU device type/name, D3D12/Mobile, disabled
render loop and disabled fallbacks. Device initialization can precede script
admission. It validates pinned entry/payload bytes once, uploads shared meshes
and RGBAF/RGF/RF textures, and checks Image/RD formats, dimensions, mips and actual
layer-zero/all-mip readback bytes. Unsupported format/readback fails, without
hardware/format fallback. `--headless`/Dummy is only for the separate memory/path
tests, never evidence of 3D rendering. Ordinary managed Windows paths are the
qualified IO profile; UNC source identities may be metadata, but UNC package
and work-root IO is rejected. Checks do not provide atomic no-follow race immunity.

This is one finite process with four color frames: baseline, changed camera,
one absolute target placement under the changed camera, then original camera
and placements restored. Each phase first draws a normal diagnostic, for eight
manual draws total. There is no inbox, stdin command stream, reconnect or IPC.
The consumer recomputes target world matrices rather than accumulating deltas.

Only a new output child is claimed. PNG/raw files use owned pending-file writes
and final renames. Unlike the CPU whole-package transaction, partial capture
files can remain on failure; they are not a success package. Final `capture.json`
is published only after all four phases, with entry pin/dataset/revision,
consumer/shader hashes, actual device, uploads, node/matrix/camera identities,
budgets, timings and PNG/raw hashes. `frame-01` through `frame-04` are RGBA8
viewport captures, **not linear HDR**. On failure, retain `failed.json` when
available and the native logs; never reuse a previous frame or output directory.

Successful capture requires changed camera/placement raw bytes and byte-exact
baseline restoration. Independent acceptance must additionally verify source
matrices/root-once, geometry-derived target bounds and an isolated fixed Anchor;
different hashes alone do not prove target-only behavior. The recorded real
mixed capture supplies that bounded evidence. The executed generated typed
alternate-mip supplement also produced four 640x360 frames with byte-exact raw
restoration, target-bound changes and an unchanged isolated Anchor. It uses
synthetic geometry with no NIF/game parsing. Product/consumer source was unchanged
from the real capture, so this is additional mechanism evidence, not a new
source implementation or real nonzero-UV2 qualification.

The controller accepted this CPU-package-to-finite-Godot entry after fresh
whole-change review. Acceptance covers the bounded Starfield development path
on Godot 4.7.2 standard Windows software D3D12/Mobile. It does not cover full G2,
persistent IPC/worker, fresh product xEdit integration, installation, all-game
Godot, hardware performance or game-image fidelity. `S4Complete=false` remains.
The next stage qualifies session/control semantics before fresh xEdit integration;
the internal v1 package is not a published tool registry or shipping contract.

## Source and test references

- [CPU package API](../include/bgs_scene/scene_package.hpp) and [CLI](../src/cli/export_scene_main.cpp).
- [Borrowed export views and retention](../include/bgs_scene/lit_export_view.hpp).
- [Serializer/admission/publication](../src/export/scene_package.cpp).
- [Godot validator](../godot/scene_package_validation.gd) and [finite consumer](../godot/scene_import.gd).
- [开发态文件会话指南](godot-session.md)与[共享 runtime](../godot/scene_runtime.gd)：绝对状态、修订、请求/帧/source 关联及父控生命周期边界。
- [Godot test/staging instructions](../tests/godot/README.md); headless tests are not a graphics acceptance receipt.
- [Frozen native reference](../README.md#frozen-native-cli-reference); existing native CLI fenced examples remain historical reference procedures, not exporter commands.

## Native dialects (fallout4 / skyrim-se-classic / skyrim-ng)

The same v1 layout carries the non-Starfield games with three domain fields:

- ssets[].cdb_source_id is 
ull (no explicit CDB; materials are inline);
- surfaces[].material_source_id is 
ull and surfaces[].mesh_source_id equals that asset's
  
if_source_id (one NIF supplies both geometry and texture set);
- surfaces[].geometry.frames is { "file_id": null, "count": 0, "stride_bytes": 28 }: those
  loaders do not decode packed normal/tangent lanes, so the consumer de-indexes the mesh and
  shades with flat geometric normals, declaring 
ormal_source.kind = "flat" in 
eady.json.

source_world / placement matrices are the **directive** rotation (Rz(theta) with column vectors,
no transpose) for these dialects, matching the exporter; Starfield placements keep the validated
engine (inverse) reading. Record batches select their REFR math by package game, and the two
readings differ by exactly that transpose.
