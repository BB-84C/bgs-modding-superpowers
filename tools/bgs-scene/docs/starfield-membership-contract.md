# Starfield conditional membership inspection

`inspect-membership` is a read-only, CPU-only projection of a qualified Starfield
NIF graph and its derived normal/stable-mode member relationships. It is not a
whole-asset loader, visibility solution, scene renderer or render-admission check.

```text
bgs-scene inspect-membership --game starfield --root ROOT --input LOGICAL_NIF --root-block N [--json]
```

## Admission and input

All four value options are required. `N` is a decimal unsigned 32-bit block
index, including zero; it is never inferred from block order. After the typed
reader returns, the membership adapter checks that this block is a declared
footer root. A syntactically valid index is not evidence of footer membership.

The complete token stream, required values, game and numeric syntax are checked
before constructing the input provider. Unknown options, duplicate value options
and duplicate `--json` are errors. Instance placement, CDB/material/mesh paths,
geometry-block/mesh-slot selection, camera/render/device options and `--out` are
not accepted. Existing commands retain their own option admission rules.

One `FrozenRootProvider` with a 32 MiB file limit reads exactly one logical NIF
from the caller's explicit existing `ROOT`. The existing guarded path rules
apply. There is no CDB, external mesh or DDS read, resource discovery, graphics
device creation, output directory or scene-edit operation. Process auditing
separately reads the executable and its loaded modules for hashes.

## Raw graph and derived view

`read_starfield_raw_graph` returns an owned typed projection of qualified
NIF 20.2.0.7/User12/BS173 and BS175 structural prefixes. It retains the header,
string bytes and offsets, block directory, footer roots, known object prefixes
and integer extras. ExportDataSF and strings retain raw bytes, including bytes
after an embedded NUL and invalid UTF-8. Unconsumed bodies/tails retain their
opaque file ranges. This is not complete decoding of geometry/shader bodies.
Raw type names remain file types; they do not assert a native Fade layout.

`build_starfield_normal_membership` takes that graph by const reference and an
explicit footer root. Its result owns derived child slots, parent/index values,
visited and retained block sets, detach events and modeled BSX before/after
values. Visited and retained are distinct sets. Detached slots keep their holes;
the view is not a compacted rewrite of the file graph. Raw flags, transform bits,
names and child slots remain unchanged. Derived values are not observations of
native pointers, callbacks or reference counts.

The model is conditional on normal/stable mode, canonical ASCII key interning
and the qualified NiNode detach path. Key lookup uses the first matching extra;
name matching is ASCII case-insensitive substring matching within the C-string
domain, ending at the first NUL. A missing name reference is not an empty name.
Names that are missing or outside the supported ASCII matching domain fail with
`unsupported_membership` when matching is required, instead of becoming a false
no-match. Necessary opaque scene objects or ambiguous opaque extras are explicit
unsupported cases. Cycles, shared-parent ambiguity, inconsistent references and
unsupported slot counts are not silently removed. The adapter does not simulate
controllers, Havok, root-RST normalization, world composition or material policy.

## Machine response

The existing UTF-8 JSON envelope is unchanged: `ok`, `tool`, `command`, `data`
and `error`. Success data includes:

- `raw_graph`: the raw typed graph's JSON projection.
- `membership`: the adapter's separate derived projection.
- `input_root` and `provider`: explicit frozen-root provenance, not a VFS winner.
- `scope="conditional-membership"`, `world_transform_computed=false` and
  `render_qualified=false`.
- `graphics_device_created=false` and `native_process=audit(false)`.

Typed reader/adapter errors are preserved in the error envelope. This command
does not establish runtime observation, world transforms, full-scene membership,
engine visibility or rendering eligibility. In particular, accepting a BS175
prefix here does not admit BS175 to the separate BS173 selected-geometry preview.
The three legacy whole-asset adapters and selected-preview support stay separate.

## Tests

The integrated build supplies these work-root-free targets in
`native-tests/Release` and registers each with CTest:

```text
bgs_scene_starfield_graph_tests.exe
bgs_scene_starfield_membership_tests.exe
bgs_scene_membership_cli_tests.exe
```

The standalone mesh test project also supplies the first two targets. The CLI
test includes the actual parser and `wmain` dispatch, with memory provider,
reader and adapter doubles plus a renderer-call sentinel. It checks pre-IO
rejection, single-input wiring, the response projections and unchanged legacy
adapter admission. Its successful synthetic graph is not a real NIF acceptance
case. Real-file CLI acceptance and native process/device observations require
separate runs with independently qualified, caller-supplied inputs.
