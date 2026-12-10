# Fixed opaque two-layer reference contract

Status: source integration contract. Native compilation, link, DDS-role, GPU and
image acceptance are separate gates. Header/source checks do not establish them.

The authored-lit object and scene loaders use a typed surface projection for a
bounded static `2LayerStandard` material: two continuous layers (mask 3), one
PositionContrast blender and one global detail mask. This is a fixed common
geometry expression, not a shader graph or a per-game renderer. Selected-geometry
and the existing flat material APIs retain their previous strict domains.

## Typed inputs and ownership

`StarfieldLitMaterial` retains its flat five-role shape. The surface projection
is a variant of that type and `OpaqueTwoLayerProjection`. A bound
`LitSurfaceInputs` either uses its original material/textures prefix, or its
immutable `two_layer` arm. In the latter case the old prefix must equal the
canonical default and contain no texture pointers. It is unused storage, not
another copy of Layer 0. The actual per-layer values live only in that layer's
`PbrLayerInputs`. The base Surface retains opaque raster/depth/source state, no
composite diffuse texture. Old JSON does not gain empty fields for the new arm.

Assets own their arrays, projection values and immutable texture references.
Scenes share immutable assets; draw views borrow them until rendering returns.
No database Node, inspection JSON or borrowed wire span drives rendering.
RGBA8 and optional UV2 are decoded from the same mesh wire parse. BGRA bytes are
mapped to RGBA, not inferred from inspection arrays. The old position/UV Vertex
remains 20 bytes and the normal/tangent ShadingFrame remains 28 bytes.

## Resource obligations

Each layer has color, normal, roughness, metalness and occlusion bindings.
Blender and global-detail masks have separate scalar purposes, API validation,
cache identities and receipts. They are not extra PBR roles or aliases for AO.
Masks require linear BC4_UNORM; normal files require signed BC5_SNORM. Actual
color DDS sampling uses the color/sRGB policy. Header, mip and EOF validation
must cover the actual retained bytes before use.

Every declared nonempty path must load successfully, including Layer 1 and both
masks when a control produces zero weight. Missing files never fall back to
replacement colors. A fileless authored color is admitted only through the
effective enabled replacement; it has no invented DDS SourceFile. Stored color,
Enabled, raw-null/no-write and reference constructor defaults remain distinct.
Replacement colors follow the qualified RGBA8 packing and viewer conversion;
material float tint is not first quantized to RGBA8.

Layer 0, Layer 1, blender and detail each retain their own UV transform and
Wrap/Clamp addressing. Source Zero/One selects the first UV; Two/Three selects
the second. Required missing or incomplete UV2 is rejected, not copied from UV1.
Mirror/Border and active material vertex tint remain unsupported. The typed
ShapeColourOverlay setting controls the blender's source-color factor; off
explicitly substitutes white. There is no new public CLI flag or G-buffer view.

## Fixed expression

Let B and D be the masks' linear red values and C the interpolated source RGBA
(or the explicit white display override). The mask is:

```text
r = B * (use_vertex_mask ? C[channel] : 1)
      * (use_detail_mask && detail_enabled ? D : 1) * mask_intensity
c = max(effective_contrast_uniform * min(position, 1-position), 0.001)
q = (position - 0.5) * 3.17
p = (q*q + 1) * q + 0.5
w = clamp((r - (p-c)) / (2*c), 0, 1)
```

The contrast value is the effective viewer uniform, not a second `1-x`
conversion. The reference `BlendParamFloat` handler is a no-op; applicable
`MaterialParamFloat` writes and constructor values must retain their separate
provenance. Nonfinite values are rejected before finite-source clamping.

Each layer is sampled and color-transformed independently. Enabled RGB/PBR
channels use `min(mix(L0,L1,w),1)`; disabled channels retain Layer 0. Normal XY is
already signed for BC5_SNORM. Apply each layer's strength, reconstruct Z, then
combine additive XY or normalized lerp as specified. Do not normalize each layer
early by reusing the old single-layer shader's order. Degenerate/nonfinite
results fail before publication; they are not replaced by a successful flat
normal. This rejection requires actual GPU negative-case evidence.

## Rendering and accounting

The new geometry variant performs one opaque indexed draw per surface into the
existing three G-buffers. It uses the common lighting pass and the existing four
RGBA32F outputs. It does not perform two alpha draws or double environment work.
The old shader literals, 352-byte geometry constants and lighting source remain
unchanged. A private new constant layout is not a verified ABI until compiled
and checked. Switching draw variants must reset additional bindings explicitly.
New two-layer draws reject undefined legacy diagnostic overrides; old draws
retain their original behavior.

Saved geometry payload adds actual RGBA8 elements times 4 and UV2 elements times
8 to Vertex20 + Frame28 + index32. Count unique assets once in a scene, but count
the renderer's actual per-draw uploads separately. Distinct file IO is separate
from purpose-qualified texture caching. Existing resource, draw, target/readback
and environment budgets remain in force. These are payload bounds, not total
heap/driver memory guarantees.

## Verification and limits

Register the material projector in the material library, scalar DDS functions
in the existing asset library and the stream reader in the existing mesh
library. Isolated assembly/contract tests compile the real assembly helper
against typed module doubles, core and object limits. Never link the real
CDB/mesh libraries to hide missing double definitions. The contract target
reuses the object-test support with `BGS_SCENE_OBJECT_TEST_NO_MAIN` and the
existing base-JSON serializer rename; the contract driver supplies the sole
main. The scene driver includes its assembly/object controls and links the
complete real assembly and scene TUs, without compiling the included drivers
again. There is no additional contract-only doubles macro.

The private GPU driver takes exactly one positional argument: a new owned
absolute output directory with an existing parent. Its private geometry
readback uses the actual common pass; no public output or mode flag is added.
Source-level dependency review is still required for the renderer's reference
to the shared canonical-arm validator. A proposed transitive material-library
dependency is not installed merely because its symbol is needed. Resolve that
placement and the effects on isolated consumers before the whole-source build.

Run source/CPU/native tests before small, independently calculable GPU controls.
Then qualify real complete objects, object/identity wrappers and a mixed scene,
including order, occlusion, binding reset and bad-second atomic failure. Preserve
the strict inspection roster and rerender legacy frames with the current binary.
Compare raw files and complete JSON, explaining only exact current metadata
identity differences. Inspection JSON is not a renderer input or numeric oracle.

Source-only CPU probes do not prove GPU linear/mip filtering. Private G-buffer
controls do not add a public output array. Zero source red is a negative control,
not permission to flatten the DTO or skip dependencies. Effect, skin, opacity,
emission, translucency, animation, height/parallax, XLMS, full CELL/world and
original-game image fidelity remain outside this contract.
