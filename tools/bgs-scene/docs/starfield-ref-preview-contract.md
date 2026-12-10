# Starfield reference preview: source contract

This is the SOURCE-stage contract for preparing selected fresh CELL/REFR
captures for the shared lit-scene renderer. It does not certify a live capture,
unsaved edit, native matrix invocation or produced frame. Those cross-module
steps require actual request/response and native readback evidence.

## Modules and authority

| Module | Owns | Does not own |
| --- | --- | --- |
| Caller using bundled xEdit MCP | Live status/session, exporter registration/run, exact element calls, complete captures and fixture lifecycle | A raw client/pipe shortcut or direct plugin-file parsing |
| Metadata Pascal template | One CELL's physical child-member identities, presence, flags, NAME/base/MODL chains | Floating-point getters, renderer startup or an atomic/read-only guarantee |
| Python standard-library adapter | Offline capture validation, one REFR-to-node-affine conversion, pins and exact native argv preparation | MCP, subprocesses, output-directory creation or supervision |
| Existing native scene CLI | Generic matrix admission, actual NIF/root/resource eligibility, rendering and owned output | Reading a file-backed JSON snapshot or implementing Starfield reference semantics |
| Independent verifier/caller | Raw-payload-to-placement/source correspondence, unsaved changes, native frame and sidecar comparisons | Treating producer matrices, old acceptance or a success envelope as its oracle |

The source adapter declares `REFR-native-node-affine-preview`. The native
backend remains `caller-preview-authored-lit-scene`; it is not relabeled as a
game-world engine. There is no hidden xEdit, CK, game or binary worker behind
preparation. The adapter does not add C++ JSON input parsing, authentication,
transaction semantics or a second renderer.

## Public preparation interface

```text
python -B scripts/starfield_ref_preview.py exporter-source --max-members N
python -B scripts/starfield_ref_preview.py prepare --snapshot FILE --bindings FILE --renderer EXE --out NEW_DIR [existing-render-options]
```

Paths are supplied by the caller. Both operations write only their result to
stdout: exporter-source prints Pascal source, while prepare returns JSON with
scope/boundaries, input and capture pins, complete membership accounting,
selected reference bits/matrices, stable model/instance mapping, native argv
and the expected frame-source mapping. The caller may save stdout in its own
work directory. It must not silently rebuild arguments from a display summary.
The prepared result schema is `bgs-scene-starfield-ref-prepared-v1`. Its source
fields are `provenance`, `input_pins`, `membership`, `models`, `instances`,
`budgets` and `exporter_member_budget`. Execution/audit fields are `native_argv`,
`windows_command_line`, `windows_command_line_utf16_units_including_nul`,
`expected_frame_mapping`, `native_invoked=false` and `output_created=false`.
The argv is for `render-lit-scene`; separate inspection controls are explicit
native requests, not an undocumented prepare inspection mode. The renderer pin
identifies file bytes, not qualification or proof that an older binary supports
the new matrix flag. Errors report `invalid_source_or_request` JSON on stderr
and exit 2; no native process or output directory is created.

The exporter template is
`scripts/xedit/starfield_ref_metadata_v1.pas.in`. Its only substitution token is
`@@MAX_MEMBERS@@`, replaced with a positive integer. The effective member budget
is included in the packet. The SOURCE default is 4096 and a caller override is
explicit. The caller preserves rendered source, its hash and MCP registration
evidence alongside the run captures; these are not extra snapshot top-level
fields. Rendering source does not register or execute it.

Preparation budgets are instance-request limits, not engine capacities:

| Item | Default |
| --- | ---: |
| Snapshot bytes | 16 MiB |
| Each capture bytes | 16 MiB |
| Capture count | 512 |
| Enumerated members | 4096 |
| Selected references | 64 |

Caller overrides use `--max-snapshot-bytes`, `--max-capture-bytes`,
`--max-captures`, `--max-members` and `--max-selected`. The result records each
effective value and its caller/default source.

Effective budgets must be disclosed. Snapshot/response validation precedes
asset reads. Invalid packets do not cause CDB/NIF reads or output effects.
The Windows quoted argv must fit the 32767 UTF-16-character command-line limit;
the adapter rejects rather than truncates it.

## Snapshot and complete captures

The snapshot file uses exactly these top-level fields:

| Field | Meaning |
| --- | --- |
| `schema` | `bgs-scene-starfield-ref-snapshot-v1` |
| `session` | `{before:{status:descriptor,session:descriptor},after:{status:descriptor,session:descriptor}}` |
| `metadata_before`, `metadata_after` | Descriptors of complete metadata-run captures |
| `fields` | Descriptors of the selected references' complete element captures |
| `selected` | Explicit nonempty array of `{file,formId}`, at most 64 |

A descriptor is `{path,bytes,sha256}`. Paths are manifest-relative or absolute;
size and digest are mandatory. A capture is exactly `{request,response}`:
request is `{tool,command,args}`, and response preserves the complete tool JSON,
including its outer tool envelope. Do not mistake that envelope for a native
command response, strip failures or attach invented process fields.

| Request tool | `command` | `args` |
| --- | --- | --- |
| `xedit_status` | null | `{}` |
| `xedit_session` | null | `{}` |
| `xedit_call` | `scripts.run` | Actual registered script ID, targets and run arguments |
| `xedit_call` | `elements.get` | Actual file/formId/path and `includeValueDetails=true` |

Each endpoint contains both status and session captures. Status must be ready;
the actual `pid` or `daemonPid` and `readySince` must agree before/after.
Session supplies game mode through its actual shape. Session is not assumed to
contain a PID, and no field is added to it to simulate that property.
When individual raw calls have no process identity, the provenance is a
**status/session-bracketed stitch**, not independently authenticated per-call
identity or an atomic snapshot.

`selected` locates a physical member of the captured CELL; its row resolves the
winning locator. The element requests target that winner, not an invented
same-ID record in another file. The current adapter qualifies the inspected
daemon contract version `0.26`; a future response shape needs qualification.

Every selected winning REFR requires exactly these seven field captures:

```text
DATA\Position\X
DATA\Position\Y
DATA\Position\Z
DATA\Rotation\X
DATA\Rotation\Y
DATA\Rotation\Z
XSCL
```

No locator may repeat, refer to another record or substitute a native/display
angle getter. The response locator and request must agree. Current-element
value details require schemaVersion 1, authority `current-element-payload`,
`originalFileBytesClaim=false`, valueType f32, four payload bytes, little-endian
payloadHex/bitsHex consistency and matching classification/signBit/roundTripText.
Negative zero in position/rotation is preserved. These are current element
bytes, potentially reflecting unsaved state, not a claim about original disk
bytes. Ordinary angle getters can normalize radians to degrees and round;
converting their displayed result back to radians does not undo lost bits.

## Metadata packet and membership

The unique packet prefix is `BGS_SCENE_REF_METADATA_V1:`. Its fixed fields are:

```text
schema='starfield-ref-metadata-v1'
exporter='bgs-scene/starfield-ref-metadata-v1'
scope='single-interior-cell-physical-members'
valueSemantics='identities-and-presence-only-no-floating-point-getters'
atomic=false, readOnlyGuaranteed=false
complete, status, errors, memberBudget, childGroupPresent
cell, cellWinner, cellFlags, rows
```

Both metadata packets must be semantically identical, including all physical
members, winner/base/MODL relationships, presence and flags. They must be complete
enumerations within the disclosed budget. A complete enumeration can retain
unselected rows with their own unsupported/error state; those rows do not
disappear just because they cannot be selected. Packet/traversal failures cannot
be turned into an empty successful CELL. Exactly one prefixed packet is allowed.

Resolved identities contain `status,file,id,fileFormId,fileLoadOrder,signature,
editorId,deleted`. An unresolved identity is only `{status:unresolved}`; it does
not fabricate a file or ID. Each row contains exactly:

```text
status, errors, member, winner, memberCell, winnerCell, name, base,
globalBase, model, recordFlags, hasXSCL, hasXLMS, xlms
```

name/model/recordFlags use the existing `path,present,status,value` form, or the
corresponding missing form without a value. recordFlags is actual UInt32, not
display text; cellFlags is DATA UInt32, with interior bit 0. A present XLMS has
its actual LinksTo identity, otherwise its identity stays unresolved. Ordinary
getters are used only for identity/flags/NAME/MODL, never for the seven floats.
`readOnlyGuaranteed=false` is deliberate: a read-oriented script is not a
guarantee that native accessors have no cache/initialization side effects.

Selected rows must be non-deleted, not initially disabled, winning REFRs in the
same interior CELL, with a resolved STAT base and native NAME/MODL chain, no
XLMS and explicit positive finite XSCL. Missing scale stays missing and rejects
selection; it is not assigned 1. The full member list, selected and unselected
counts remain in preparation output. A supported subset is not a complete CELL.

## Explicit resource bindings

Bindings contain exactly `schema,resource_root,cdb,models`, with schema
`bgs-scene-starfield-ref-bindings-v1`. cdb is a physical file descriptor with
bytes/SHA. Each model contains exactly:

```text
base, logical_nif, root_block, nif, provider_claim
```

base is `{file,formId}` and must bind the actual selected base identity, not its
EDID or a same-named record. Each selected base has exactly one model binding.
nif is an actual descriptor whose physical path lies under resource_root and
matches normalized logical_nif, size and digest. Preserve the raw MODL string;
normalization rejects absolute/drive/traversal/ADS/DOS aliases/reserved names.
cdb may be a separate explicitly pinned shared file; no per-request CDB/archive
copy is required. root_block is a caller's explicit qualification choice, checked
by the native loader, not a CELL-provided root or an implicit zero.

provider_claim is exactly `explicit-frozen-provider-not-runtime-winner`. This
does not claim the chosen base extraction is the runtime override winner.
Controller, material, texture and shader eligibility remain the current native
loader's responsibility; a bad later model rejects the complete request rather
than rendering the earlier good subset.

## Frozen node-affine policy and native matrix boundary

Decode raw f32 values to binary64, with position T copied numerically 1:1 and no
meter/centimeter conversion. Raw angles are radians. Form
`M=Rz(rz)*Ry(ry)*Rx(rx)` in the declared binary64 order; placement has linear
part `S*transpose(M)`, T in the last column, and last row `[0,0,0,1]`.
Round resulting matrix elements once to f32; T retains its original f32 bits.
Emit nine significant-digit round-trip text and independently check native f32
consumption bits, including signed zero. Do not use a JSON/tool parser that
erases `-0` and then claim a bit comparison. Trigonometric evaluation is a
declared preview policy, not engine-instruction bit equivalence.

Only the two existing scene commands accept the generic group:

```text
--place-matrix INSTANCE MODEL M00 M01 M02 M03 M10 M11 M12 M13 M20 M21 M22 M23 M30 M31 M32 M33
```

These are 18 values after the flag. Multiple unique instance groups are allowed,
but a request cannot mix them with `--place`. Existing typed finite-affine,
positive-determinant, duplicate/missing ID and count admission is unchanged.
NaN/Inf, f32 overflow, malformed bottom rows, reflected/singular transforms,
incomplete groups and irrelevant flags fail before provider/load/render/staging.
The other 15 commands reject this group; there is no eighteenth command.

The native C++ JSON builder remains output-only. It consumes the argv matrix,
not the source snapshot or resource-binding JSON. Existing `--place` remains
caller degrees with `T*Rz*Ry*Rx*S`; neither that API nor generic NIF mathematics
is reinterpreted as raw REFR rotation. Source surfaces already contain their
serialized NIF root once, so `effective_world=placement*source.world` still
contains it once. This node-affine transpose policy is not a world/visibility,
arbitrary root-reset or global NIF-transpose claim.

## Output, capture-to-frame verification and source closure

The adapter preflights existing/reparse/traversing outputs and overlap in both
directions with source package/captures/bindings/renderer/CDB/resource roots.
It does not create or publish output. The caller submits the exact prepared argv
to its existing bounded managed runner; native OwnedOutput remains responsible
for native staging and non-replacing publication. No new worker/supervisor is
implied by prepare stdout.

Retain source-package/capture pins, the prepared stdout, actual executed argv,
typed command/root/helper/journal/held-exit evidence, native stdout/frame pins
and sidecars. Match prepared model/instance IDs and row-major matrices to
`scene` mappings and flat draw attribution, source-local Vertex20/Frame28/index32,
placement/effective matrices and actual resource closure. Source provenance
travels alongside the frame; it is not falsely described as C++ snapshot parsing.

Fresh official-subset evidence and an owned two-reference unsaved-edit fixture
are separate from synthetic tests. The caller collects complete membership and
fresh status/session brackets for each stage, changes one reference's position,
noncommuting mixed rotation and explicit scale in memory, leaves the other
reference fixed, and checks the saved baseline file hash remains unchanged.
Fixed target/span does not freeze depth extent, near/far or eye distance; those
remain independently source-derived. Lifecycle, consent, save/flush/fresh-daemon
durability and restoration stay with the MCP caller, not this adapter.

Reject failed/truncated/budget-exceeded/timed-out responses, duplicate JSON keys,
nonfinite values, bool-as-number, unknown schemas, multiple packets, changed
session or metadata, wrong locators, missing raw fields and unsupported selected
chains. Errors identify the capture/record/field; there is no display/default
fallback and no direct ESP/ESM/ESL parser or raw client/pipe bypass.

Source freezes include `include/`, `src/`, `tests/`, `docs/`, `cmake/`, **`scripts/`**
and top-level `CMakeLists.txt`, `README.md`, `.gitignore`. That includes all three production Python
modules and the Pascal template, not only tests. Measure the complete integrated
file count and hashes after source review; do not reuse a previous source-count
constant or invent future executable hashes. Native validation still covers all
36 targets and the complete prior 162-command/480-raw compatibility scope;
new matrix controls, Python/Pascal SOURCE tests, live MCP captures and independent
numeric verification are separate evidence sets. Parent qualification/precision/
metadata decisions are not made by preparation or a green source test.
