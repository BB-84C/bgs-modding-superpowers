# Starfield native inspection: qualified CPU contract

This is an in-process development module contract, not SceneIR, an IPC protocol
or a new installed service. The first slice has passed bounded raw-input and
same-executable regression acceptance for two CPU-only inspections, not Starfield
asset rendering. Existing asset adapters remain unchanged. No Starfield frame
or visual-fidelity result is claimed.

## Independent module ownership

- Material lane: `include/bgs_scene/starfield_material.hpp`,
  `src/starfield_material/`, `tests/starfield_material/` only.
- Mesh lane: `include/bgs_scene/starfield_mesh.hpp`,
  `src/starfield_mesh/`, `tests/starfield_mesh/` only.
- Integration lane, after both headers stabilize: root CMake, CLI, inspection
  acceptance tests, existing capability assertions where required.
- Workers report shared-header/API gaps instead of editing another lane.

All declarations below are in namespace `bgs::scene` and use the existing core
types and output-only JSON builder. Parsing/evaluation uses typed C++ state,
never reads back an output JSON value or a predecoded research document.

```cpp
// starfield_material.hpp
Json inspect_starfield_material(const FileData& cdb,
                               std::string_view logical_material);

// starfield_mesh.hpp
struct StarfieldMesh {
    SourceFile source;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    Json metadata;
};
StarfieldMesh read_starfield_mesh(const FileData&);
Json starfield_mesh_to_json(const StarfieldMesh&);
```

## Material result and authority

The material result contains `source`, `query`, `container`, `selection`,
`objects`, `events`, `graph`, `derived`, `unconsumed_features` and `scope`.
Keep format data and runtime source paths in returned evidence, not hard-coded
fixture constants. Resource queries use the full normalized material identity,
not a basename or fixed database ID. Lookup compares all three identity words
and resolves the target dynamically from the raw index and source schema.

- `container` records raw byte closure, chunk/type/index counts and schema
  declarations. Declared native field offsets are not wire offsets.
- `selection` records actual target/type, allocation base chain and selected
  closure. `objects` retain ordered components and typed value trees, raw null
  children, source origins, inheritance and local overrides.
- `events` retain source ordinal/range, typed wire operations and field-level
  re-encoding evidence. Missing selected data or unsupported required decoding
  is an error, never a successful empty/default object.
- `graph` follows typed IDs and terminal identities. Keep raw zero links and
  source-ignored links distinct; containment-tail fields do not define slots.
- `derived` may add source-policy texture paths, packed RGBA8 and constructor
  reference defaults. Preserve raw values and label derived/default authority.
  Derived texture `readPath` and packed-RGBA8 policies are labeled separately
  from raw state. Constructor-derived references do not turn absent, null or
  zero raw values into authored data. This is not a complete
  shader/default/JSON-override/VFS evaluation.

Only the selected class/ID/ref/String/scalar paths exercised by the bounded
qualified target are accepted. Source-order inheritance and local overrides
remain distinct from the source-constructor projections. Selected unsupported
USER/List/Map/controller semantics or unconsumed required payload fail explicitly.
Prior-database composition, JSON overrides and VFS winner resolution are not
implemented. Schema declarations alone do not establish all classes or
whole-database material evaluation.

## Mesh result and coordinate scope

The mesh JSON contains `source`, counts, `positions`, `uvs`, `indices`,
`metadata` and `scope`. Metadata retains raw segment ranges/counts/encodings,
packed attributes and LOD/meshlet/cull bytes or structured values.

Static v2 positions use the declared `q / 32767 * scale` source policy,
calculated in double and stored as float in the generic Vertex. No old-game size
conversion is applied. UVs come from the original half data. Indices retain
source order and degenerate triangles. Packed normals/tangents retain their raw
10:10:10:2 words; derived XYZ interpretation does not settle the two-bit W sign
mapping. Unknown layouts are unsupported; invalid known counts/ranges/indices
retain their specific typed failures. Examples are `unsupported_version`,
`unsupported_weights` and `index_out_of_range`, not a single generic error or a
claim of full mesh-family support. Inspection does not select a geometry LOD,
bind a parent NIF, animate or assert engine-world units/handedness.

In the qualified raw mesh, all indices and five source-coordinate degenerate
faces are retained. Only two faces remain exactly zero-area in stored f32
positions because rounding changes exact collinearity. Source geometry and its
f32 projection are separate observations, not competing triangle counts.

## CLI integration

```text
inspect-material --game starfield --cdb FILE --material LOGICAL_MAT [--json]
inspect-mesh --game starfield --mesh FILE [--json]
```

The integration wrapper uses the existing machine envelope with
`data.inspection`, `data.native_process` and `data.graphics_device_created=false`.
Read explicit files through the existing guarded file/provider path; no game
discovery, database copying, Python runtime or graphics device. No `--out` on
these non-mutating commands. `FILE` is an explicit physical input, not a logical
game lookup. The wrapper retains shared ownership of the returned `FileData`
bytes and does not duplicate the CDB buffer. It passes raw bytes to the APIs
above, never a reference decoder's JSON.

Allowed value flags are exactly `--game`, `--cdb`, `--material` for
`inspect-material`, and `--game`, `--mesh` for `inspect-mesh`; every one is
required. Only `starfield` is accepted for these commands. Unknown, irrelevant,
missing or repeated value flags are rejected. Optional `--json` does not change
the machine envelope. Its repetition is rejected on these two new commands;
the four legacy commands preserve idempotent repeated `--json` behavior.

Capabilities expose exact per-command game support. The existing asset `games`
list remains its three accepted adapters; Starfield is not a whole-asset entry.
Within this CPU boundary, `command_game_support` maps `inspect-material` and
`inspect-mesh` to Starfield; `inspect` and `render-asset` keep their three legacy asset adapters.
Do not advertise a renderer merely because these inspections work. Module
errors retain code strings and source context through the CLI envelope.

## Qualified acceptance and remaining work

Actual material and mesh envelopes were bound to their original source hashes
and independently read-back field/array evidence. Raw JSON readbacks were test
comparisons, not product inputs. The same executable also passed the complete
FO4/classic/NG preview regressions. Their frames remain old-adapter evidence,
not Starfield images. CPU/process evidence, Unicode file handling, exe-only
relocation and typed negative cases are part of the accepted inspection scope.

The two native static libraries link only core under the existing C++20/SDK and
static-CRT baseline. They do not change generic draw DTOs or renderer/HLSL/CCW/DDS
behavior. Product runtime requires neither Python nor reference decoders. Local
source and binary acceptance is not installation, portable-package, MCP, scene
assembly or complete CE2 shader acceptance.

The CPU inspection APIs and their zero-frame contract remain unchanged. Native
NIF-to-selected-geometry binding, checked base-map consumption and DX10 BC1-sRGB
preview now have a separate qualified
[selected-preview contract](starfield-selected-preview-contract.md). Those
selected commands and their runtime evidence do not turn these two inspection
commands into rendering APIs or expand their historical acceptance scope.

Filesystem-writing tests use explicit owned work roots; process-based suites
use hidden file-backed bounded processes and source/readback proof. Raw assets,
binaries and machine paths remain in
ignored artifacts. The controller supervises long builds; workers deliver
startup handles and do not poll or wait for a milestone.
