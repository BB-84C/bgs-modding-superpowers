# Native asset preview: first-slice contract

Development source, not an installed scene service. Windows x64, C++20, D3D11 WARP for asset previews. Legacy Fallout 4 supplied the shared first-slice baseline. Qualified Skyrim SE classic and NG inputs use that same draw boundary. Their three asset-adapter input lines remain unchanged. Starfield has separate qualified CPU inspections and a separately accepted selected-geometry extension; neither adds Starfield to the whole-asset adapter table.

## Ownership

- `src/core`, public-private headers, CMake and initial CLI: foundation lane.
- `src/assets`, `tests/assets`: native asset lane.
- `src/render`, `tests/render`: renderer lane.
- Root CMake/CLI integration and real acceptance: integration lane, after both lanes finish.
- Workers do not edit shared headers or another lane. Report necessary contract changes to the controller.

This is an in-process asset/draw boundary, not a scene IR, IPC, snapshot or xEdit contract.

## Shared headers

Namespace `bgs::scene` throughout. The foundation supplies these declarations before parallel work begins:

- `json.hpp`: output-only `Json` value with `Object`, `Array`, primitive/string constructors, `object`, `array`, `operator[]`, `push_back`, `dump`. Strict escaping, valid UTF-8, finite JSON numbers. No general JSON input parser or external dependency.
- `core.hpp`: `Error(code,message,Json context)`, `SourceFile { logical_path, physical_path, size, sha256 }`, `FileData { source, bytes }`, safe byte reader, half conversion, SHA-256, path rules and owned new-directory publication.
- `asset.hpp`: vectors/matrices, material/texture/surface/asset types and loader/inspection declarations. No D3D types.
- `render.hpp`: camera/options/frame types and WARP/PNG declarations. No file-format interpretation.

Required data shapes (normal C++ members; initialization below is normative):

```cpp
struct Vec2 { float x{}, y{}; };
struct Vec3 { float x{}, y{}, z{}; };
struct Mat4 { std::array<float,16> m{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; }; // row-major, column vectors
struct Vertex { Vec3 position; Vec2 uv; }; // 20 bytes, no fabricated UV
struct Aabb { Vec3 min{}, max{}; bool valid{}; };
enum class TextureFormat { Bc1, Bc3, Rgba8 };
struct MipLevel { uint32_t width{}, height{}, row_pitch{}; size_t offset{}, size_bytes{}; };
struct DdsTexture {
  std::shared_ptr<const FileData> file;
  TextureFormat format{}; uint32_t width{}, height{};
  std::vector<MipLevel> mips; bool srgb_tagged{};
};
struct LocalMaterial {
  SourceFile source; std::string diffuse_logical, root_template;
  Vec2 uv_scale{1,1}, uv_offset{};
  bool wrap_u{true}, wrap_v{true}; float alpha{1};
  bool alpha_blend{}, alpha_test{}, two_sided{}, z_write{true}, z_test{true};
  Json metadata;
};
struct Surface {
  uint32_t block_index{}; std::string name; Mat4 world;
  std::vector<Vertex> vertices; std::vector<uint32_t> indices;
  LocalMaterial material; std::shared_ptr<const DdsTexture> diffuse; Json metadata;
};
struct LoadedAsset {
  std::string game; SourceFile nif; std::vector<Surface> surfaces;
  std::vector<SourceFile> required_files; Aabb world_bounds; Json metadata;
  std::vector<std::string> unsupported_features, unconsumed_features;
};
class ResourceProvider {
public:
  virtual ~ResourceProvider() = default;
  virtual std::shared_ptr<const FileData> read(std::string_view logical) = 0;
  virtual std::string scope() const = 0;
};
LoadedAsset load_fo4_asset(ResourceProvider&, std::string_view logical_nif);
LoadedAsset load_skyrim_se_classic_asset(ResourceProvider&, std::string_view logical_nif);
LoadedAsset load_skyrim_ng_asset(ResourceProvider&, std::string_view logical_nif);
Json asset_to_json(const LoadedAsset&);
struct Camera {
  float yaw_degrees{35}, pitch_degrees{25};
  std::optional<Vec3> target; std::optional<float> vertical_span;
};
struct RenderOptions { uint32_t width{1280}, height{720}; Camera camera; std::string device{"warp"}; };
struct RenderResult { uint32_t width{}, height{}; std::vector<uint8_t> rgba; Json metadata; };
RenderResult render_warp(const LoadedAsset&, const RenderOptions&);
void write_png_rgba(const std::filesystem::path&, const RenderResult&);
```

The foundation documents concrete helper spellings in its headers; module workers read those actual headers. `identity_matrix`, `multiply`, `transform_point`, `make_nif_transform` use row-major storage and column-vector algebra: local = T*R*S, world = parent*local. HLSL explicitly declares row-major buffers and uses `mul(matrix, vector)`.

## Resource and error rules

`FrozenRootProvider` reads only validated relative logical paths within the explicit physical root. FO4 authored NIF material names may contain a build-machine prefix: extract the `materials/` segment according to the documented source rule **before** any filesystem operation. Never open the authored absolute path. Classic material lookup follows embedded shader/texture-set references, not an external shader Name path. No absolute virtual paths, traversal, device paths or alternate streams. Physical input roots may be Unicode; report valid UTF-8 JSON.

No game discovery, archive reimplementation, Python preprocessing, MO2 winner claim, missing-texture substitute or ANGLE dependency. The provider is explicitly a frozen-root provider, not a final VFS abstraction.

Asset-preview errors include `invalid_arguments`, `unsupported_game`, `unsupported_format`, `unsupported_feature`, `malformed_input`, `unsafe_path`, `missing_asset`, `output_exists`, `io_error`, `resource_limit`, `renderer_error`, `unexpected_error`. Preserve field/offset/dependency context. Usage errors also return the machine envelope and a nonzero exit. Separate Starfield inspection modules preserve their more specific typed codes, as defined in their inspection contract.

## CLI after integration

All stdout is one UTF-8 JSON envelope: `{ok,tool,command,data,error}`; `tool` is `bgs-scene`. `--json` may be accepted for consistency but is not required. Commands:

```text
capabilities
inspect --game GAME --root ROOT --input LOGICAL_NIF
render-asset --game GAME --root ROOT --input LOGICAL_NIF --out NEW_DIR
             [--device warp] [--width 1280] [--height 720]
             [--yaw-deg 35] [--pitch-deg 25]
             [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN]
```

For these asset commands, `GAME` is `fallout4`, `skyrim-se-classic` or `skyrim-ng`; `planned_games` contains only `starfield` for asset-preview support. `capabilities.formats_by_adapter` describes their respective profiles; the legacy `formats` field remains FO4-scoped with an explicit compatibility-scope label. `command_game_support` separately lists Starfield for the two CPU inspection commands, not `inspect` or `render-asset`. Only WARP is supported for drawing; never silently select hardware. `inspect` and `capabilities` do not create a graphics device. Early foundation snapshots advertise only implemented commands; they are not final acceptance.

First mode: `base-color-local-v1`. It uses actual vertices/UV, adapter-local material UV/tile/opaque state, diffuse-role sRGB sampling and sRGB output. FO4 gets that state from BGSMv2; classic gets it from default embedded NIF lighting and its nine-slot texture set. Legacy DDS has no sRGB tag: this is a declared preview policy. No diffuse RGB tint exists in BGSMv2; do not multiply specular or hair colors into albedo. Adapter-specific dependencies and lighting fields remain explicitly unconsumed. FO4 wet-template references and full root inheritance are not evaluated; classic's empty `root_template` marks an absent BS100 field, not an inherited material. Normal/specular inputs, lighting and weather are not evaluated.

Skinning, controllers, AlphaProperty, active blend/test, palette or unsupported draw dependencies cannot silently become an opaque default. Source collision/physics blocks may remain explicitly opaque because this is a visual asset preview.

Use genuine wrap/clamp and no hidden V flip. Default camera fits transformed bounds with padding; explicit target/span locks framing for intervention tests. Record camera matrices, source units and draw states. Do not call asset-local units validated game-world units.

The source front is the positive side of `cross(p1 - p0, p2 - p0)` in source index order. With the current column-vector, reflected-view and viewport-Y baseline, the camera-facing source front maps to target-space counterclockwise winding. Preserve raw indices and UV. Keep back-face culling for single-sided materials and disable it only for authored two-sided materials. Retain every decoded source surface and triangle regardless of visibility.

Front/back acceptance must be independent of the renderer's declared winding: exercise single-sided, reversed-index, two-sided and opposite-camera-side cases, then check real-asset coverage against raw source positions, indices and packed normals. The current real-asset proof covers positive-determinant transforms, not negative-determinant mirrors or full-game fidelity. This drawing convention does not change the DTOs, output schema or runtime scope above.

## Publication and proof

`--out` is required and must be a new safe directory beneath an existing parent, not a source/input ancestor or drive root. Stage in an owned sibling, publish only after completion, never delete an existing result to make a retry pass. Failure leaves no success result; report any owned cleanup residue.

Publish `frame.png`, tightly packed `frame.rgba8`, `frame.json` and native per-surface vertex/index readback buffers with counts/encodings/hash descriptors. These are development evidence, not a frozen scene protocol. Include actual inputs, references, ignored features, camera, mode, device, own-window/module audit, executable identity and output hashes.

Purely synthetic renderer tests are scaffold. Final acceptance must run the native CLI on raw linked game assets, exercise missing/corrupt/unsafe inputs and controlled UV/texture/transform/camera changes, reopen the outputs, and run a relocated Release executable without Python or developer-tree runtime dependencies. Game assets and local machine paths never enter tracked test data.

## Qualified classic extension

`load_skyrim_se_classic_asset(ResourceProvider&, std::string_view)` and the
explicit `skyrim-se-classic` selector have passed qualified local linked-asset
acceptance alongside FO4 in the same executable. The original FO4 protocol is
the shared baseline, not a second incompatible DTO or output schema. WARP,
target-space CCW, camera/UV algorithms and the no-implicit-V-flip policy are unchanged.

Internal BS100/BS130 profiles own wire differences. BS100 uses three export
strings, a u16 triangle count, f32 positions even with the precision flag clear,
descriptor-driven half UVs, counted Node effects and an explicit particle tail.
Nonempty effects or particle geometry are unsupported; missing declared payload
is malformed input. This is static-asset support, not particle rendering.

Classic material identity is the embedded default lighting shader and its
nine-slot texture set. `material.source` is the source NIF; source offsets and
consumed/unconsumed slots are retained. The BS100 material has no root-template
field, so `root_template` is empty with that absence recorded in metadata. It
does not imply BGSM lookup, inherited state or permission to read shader Name
as an external path. Only the NIF and required diffuse DDS are consumed for the
qualified input. A declared BC1 chain ending at 2x2 is valid; a 1x1 final mip is
not required.

The FO4 single-sided/reversed/two-sided/opposite-camera cases and independent
source-front oracle remain regressions. Classic source-front and causal
coverage/color checks use an owned checker control, allowing black original
diffuse texels. Every PNG is compared byte-for-byte with its raw frame, but the
original BC1 trilinear render is not independently color-scored at every pixel.
Classic acceptance does not establish all BS100 variants or Starfield,
negative-determinant mirrors, engine-final lighting or an installed scene service.

## Qualified NG input line

`load_skyrim_ng_asset(ResourceProvider&, std::string_view)` and explicit
`skyrim-ng` selection have passed limited local acceptance with FO4 and classic
using one executable. Internal BS100 loading is shared with classic, while
`LoadedAsset.game` and published `asset.game` preserve the selected input-line
ID. The selector records a caller declaration backed by independent source
qualification; identical BS100 headers do not identify an installation version.

For the measured object, NG and classic NIF bytes match but their original DDS
bytes differ only in mips 1 through 5. NG must read its actual qualified DDS,
not a classic substitute. The observation does not certify every NG asset or
all BS100 variants. The classic material-source/absent-root-template rules
continue to apply. Generic DTOs, parser/DDS behavior, WARP, CCW, UV and camera
algorithms remain unchanged; reference decoders and Python are test-only.

The NG-specific control replaces only mips 1 through 5 of an owned raw DDS copy
with constant magenta, preserving header, outer mips, source geometry, UV,
world/material state, camera and draw state. Source-projected UV gradients and
interior/LOD guards select samples whose measured RGBA must match the known
control color and change from the original. PNG hashes alone, or differences
between classic and NG originals, are not causal evidence. Original black
texels are valid and checker coverage remains independent. This test is not
exact GPU LOD validation or a complete BC1 trilinear reference renderer.

Acceptance covers the exercised Unicode exe-only relocation and bounded output
layout, not arbitrary long output paths. A short-layout harness rerun after a
sidecar-path I/O failure is not a native long-output fix. No installation,
portable distribution, MCP/scene protocol, full shaders, mirrored transforms or
full-game fidelity is accepted here. Starfield needs a separate plan based on
its actual material and geometry data; Starfield rendering is not implemented
by this extension.

## Qualified Starfield CPU inspection boundary

The separate [Starfield inspection contract](starfield-inspection-contract.md)
now covers qualified `inspect-material` and `inspect-mesh` commands. They read
explicit raw files and return CPU inspection/process evidence, not `LoadedAsset`
render results. New headers and core-only static libraries leave generic
`Vertex` (20 bytes), `Surface`, renderer/HLSL, CCW and DDS behavior unchanged.

Both commands require `--game starfield` and their command-specific value flags.
They accept no `--out`, game discovery or predecoded JSON input. Repeated value
options and irrelevant flags are rejected. The legacy four commands keep
idempotent repeated `--json`; the two new commands reject repeated `--json`.
All responses keep the existing JSON envelope and preserve module-specific
typed failures. Capabilities distinguish CPU command support from the three
asset-preview games. No Starfield frame is produced or accepted by this stage.

The inspection APIs and the original asset-command scope above remain their
own baseline. The separately qualified
[selected-preview contract](starfield-selected-preview-contract.md) owns
Starfield `inspect-geometry` / `render-geometry`, typed base-map reduction and
the bounded DX10 format 72 extension. Its selected frames do not retroactively
change the earlier CPU-only or legacy-adapter acceptance claims. Runtime,
observation and pre-documentation checks are complete for that limited
extension; its post-documentation audit also passed with unchanged code and inputs.

## Qualified controlled-instance extension

The [controlled-instances contract](controlled-instances-contract.md) separately
qualifies repeated placement of one loaded source on the existing asset and
selected inspect/render commands. Explicit eight-value instance groups add typed
placement/source attribution; omitting groups preserves the original behavior and
response scope. The common shader/front/sampler/camera algorithms and existing
asset/selected capability mappings remain their baseline. Source and placement
identity are distinct, not a new CELL/REFR or SceneIR/IPC contract. Record and
seal details are owned by the contract's ignored local evidence index.
