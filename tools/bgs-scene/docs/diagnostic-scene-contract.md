# Diagnostic scene contract

The Starfield diagnostic commands assemble multiple explicit NIF models and
caller placements into one conditional geometry view. Rendering uses generated
colors. It does not evaluate original materials or establish engine appearance,
visibility, game-world placement or full-scene rendering support.

## Command forms

```text
inspect-diagnostic-scene --game starfield --root ROOT
  --model MODEL_ID LOGICAL_NIF ROOT_BLOCK
  --place INSTANCE_ID MODEL_ID TX TY TZ RX RY RZ SCALE
  [--model ...] [--place ...] [--json]

render-diagnostic-scene --game starfield --root ROOT
  --model MODEL_ID LOGICAL_NIF ROOT_BLOCK
  --place INSTANCE_ID MODEL_ID TX TY TZ RX RY RZ SCALE
  --out NEW_DIR [--model ...] [--place ...]
  [--device warp] [--width 1280] [--height 720]
  [--yaw-deg 35] [--pitch-deg 25]
  [--target-x X --target-y Y --target-z Z] [--span VERTICAL_SPAN] [--json]
```

`--model` consumes exactly three values. `--place` consumes exactly nine.
Both groups may repeat, with at least one of each and at most 64 of each.
Model and placement IDs are nonempty unique printable ASCII identifiers bounded
by the typed request contract. Placement IDs and model IDs have separate identity
domains. Each placement references a declared model; each model must be used.
`ROOT_BLOCK` is an explicit decimal uint32 footer root, not a default-first root.
`LOGICAL_NIF` is a guarded `meshes/...nif` identity within the explicit root.

The complete request is validated before provider IO: group arities, required
values, IDs, references, counts, root-index syntax, finite numbers and finite
positive-determinant affine matrices. Unknown options, duplicate value options
and duplicate `--json` are rejected. Only render accepts output/camera/device
options. The old `--instance`, single `--input`, `--root-block`, CDB/material,
external mesh, mesh-slot and geometry-block options do not belong to these
commands. There is no implicit placement, unused model or silent subset.

## Input and coordinate authority

One frozen-root provider serves the entire request. The typed diagnostic loader
reads NIFs and required external meshes, with path-based raw/mesh caches and
logical-NIF/root binding reuse. Every declared geometry still checks its counts
against the actual decoded mesh. Actual required files remain separate from
generated resources. These commands do not open CDBs, original material files
or authored DDS textures and do not discover a game installation or VFS winner.

The qualified BS173/175 static-external path consumes every retained geometry
using slot 0. Other slot declarations remain facts, not opened resources. Slot 0
is a diagnostic choice, not evidence of engine LOD selection. Conditional normal
membership remains subject to its canonical ASCII assumptions; an unsupported
necessary retained member fails explicitly rather than disappearing from the
draw list. Empty retained models remain represented with zero draws.

The draw transform is:

```text
caller placement * serialized NIF root * retained ancestor locals * geometry local
```

The serialized root is included exactly once. No root normalization, automatic
recentering or REFR/game-world conversion is applied. Placement rotations are
degrees using the preview convention `T * Rz * Ry * Rx * S`, not BGS Euler angles.
Source matrices, placement matrices and composed draw matrices retain separate
authority. They do not establish game-world units or runtime transforms.

## Generated colors and renderer boundary

`geometry-diagnostic-v1` is an explicit mode, not a fallback from failed material
loading. Each generated color is backed by a valid in-memory 1x1 RGBA8 DDS,
decoded through the ordinary DDS reader. Generated metadata records its
generator/version, DDS bytes/hash, opaque RGBA value and stable palette key.
The key includes NIF SHA, root, block and slot. Declaration/placement reorder
does not change source color identity; color collisions remain possible, so
color alone must never identify a draw.

Generated resources claim no physical source file and are not added to the
required-file protection list. The backend still receives material-backed
Surfaces and uses `base-color-local-v1`; it is not an untextured shader or a new
GPU algorithm. Original material, alpha, hidden-state, visibility, lighting and
engine LOD behavior remain unqualified. The existing material-driven selected
preview and legacy whole-asset adapters are separate and unchanged in scope.

The request budget applies to the whole scene: at most 4096 flat draws and
512 MiB of geometry/generated-texture upload, with a separate aggregate raw
cache limit. It is not reset per model. An overall zero-draw scene is inspectable
but render fails before either output staging or graphics-device creation.

## Output and protection

All commands use the existing UTF-8 machine envelope. Inspection returns
`data.scene`, frozen-root provenance, `mode="geometry-diagnostic-v1"`, explicit
synthetic-color scope and `native_process=audit(false)`. It creates no output
directory or graphics device. Own-process auditing reads image/module files for
hashes separately from asset acquisition.

Rendering calls the Surface-span backend without inventing an aggregate NIF.
The new owned output directory contains `frame.png`, `frame.rgba8`, `frame.json`
and `surface-N.vertices.f32le` / `surface-N.indices.u32le` pairs. `N` is the flat
draw ordinal, never a source block ID. Distinct NIFs may legitimately reuse block
IDs, and one geometry may appear in several placements.

Each sidecar record carries model index/ID, logical NIF/hash, footer root,
source geometry index/block/slot, logical mesh/hash, placement index/instance ID,
generated texture index, source matrix, placement matrix and draw matrix. Vertex
bytes retain source-local position/UV values; indices retain source order.
`frame.json` also records the complete typed scene, generated-resource metadata,
backend result, output hashes and own-process audit. The outer mode remains
diagnostic while the backend expression remains base-color preview.

Output protection includes the explicit root and every actually consumed
required physical input. Existing `OwnedOutput` rules reject equal, ancestor or
descendant overlaps and existing destinations. Failure cleans only the owned
unpublished stage; any cleanup residue is reported. Generated resources are not
passed as fictitious physical inputs. Legacy selected CDB-parent protection is
unchanged. Real filesystem/device/frame acceptance requires separate runs, not
only synthetic CLI tests or a successful build.

## Native test entries

The integrated build places these targets in `native-tests/Release`:

```text
bgs_scene_starfield_diagnostic_geometry_tests.exe
bgs_scene_diagnostic_scene_tests.exe
bgs_scene_diagnostic_scene_cli_tests.exe
bgs_scene_surface_span_tests.exe <new-owned-directory>
```

The first three are work-root-free CTest entries. The span test requires an
explicit positional new owned directory and is run directly. The standalone
mesh project also supplies the diagnostic geometry test without scene/material
or renderer dependencies. CLI tests include the real parser and `wmain`, with
typed loader/output/renderer doubles and the real request validator. They test
admission, dispatch, empty-scene rejection and attribution wiring, not NIF or
rendered-pixel correctness.
