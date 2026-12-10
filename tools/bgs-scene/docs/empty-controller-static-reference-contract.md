# Bounded empty controller static reference

## Consumer and compatibility

Only the internal object-reference material batch consumer explicitly selects
`ReplayProfile::empty_controller_static_v1`. The profile name in evidence is
`empty-controller-static-v1`. No public header, CLI command or user flag is added.
The default replay, strict inspector, selected-geometry and base-map consumers
remain strict. General List, null, USER and unknown auxiliary payloads are not
enabled by this profile. Material-swap qualification is unchanged.

Controller-free successful objects and frames retain their existing JSON shape.
The existing strict success and rejection cases remain independent regression
obligations. An object previously rejected at a controller may now reach another
guard or succeed under the explicit object-reference profile. That is an expanded
domain, not proof that every historical object failure has the same cause. Keep
old failures and test a genuinely unsupported second object for atomic rejection;
a missing texture alone is not a controller-policy test.

## Exact wire qualification

Declarations must precede the selected root. Resolve dynamic references by their
declared types and names, not by fixed numeric references, owners or component
key high bits. The component identity remains its name and slot.

| Declaration or payload | Required shape |
|---|---|
| `BSBind::ControllerComponent` | version 0, flags 0; one `upControllers` Ref field, native layout offset 0 / size 8 |
| `BSBind::Controllers` | version 0, flags 0; ordered `MappingsA` List and `UseRandomOffset` Bool fields, native layouts 0 / 24 and 24 / 1 |
| Root | OBJT, slot 0, matching current component declaration, exactly 9 body bytes |
| Ref | dynamic target declaration is `BSBind::Controllers`, not a database-object link |
| Auxiliary | exactly one immediately contiguous LIST, exactly 8 body bytes, owned by this root |
| LIST | intrinsic null element type, count 0; no elements decoded |
| Bool | raw byte `00` |
| Closure | every root and LIST body byte re-encodes exactly; no gaps, overlap or trailing bytes |

Native layout offsets fingerprint the declaration; they are not wire skip sizes.
The five wire tokens are the root type word, Ref type word, Bool byte, LIST element
type word and LIST count word. The body total is 17 bytes. Headers are reported
separately. Each token retains its actual physical chunk ordinal and range.
Root and LIST close independently; logical field order does not make their
physical bodies a single contiguous root. A preceding Directory USER/MAPC or
following DIFF is not controller auxiliary data.

Other versions, flags, slots, nonempty mappings, nonzero random offset, different
element types, missing or extra auxiliary chunks, controller DIFF/USER/USRD and
malformed declarations remain unsupported. A rejected selected controller cannot
be hidden by a later overwrite or copy reset.

## Source value, copy reset and application

The qualified source value has kind `qualified-empty-controller` and state
`local_observed`. It retains the original event, fields, descriptor, wire tokens
and provenance; it does not fabricate generic List children or scalar zero.

The fixed reference implementation, NifSkope commit
`380631a408c54f82bfbd70786c75e8bfa4945ecb`, fresh-allocates controllers on base
copy instead of cloning the source payload. Reference replay therefore creates
a new `reference-unapplied-controller-default` marker on each qualified copy,
including multilevel copies. The marker records class identity, declared field
count and Copy provenance. It has no wire origin or tokens and does not assert
null, false, an empty List or allocator zero-initialization. A subsequent fully
qualified OBJT can replace it. Ordinary components retain their existing snapshot
copy semantics and same-slot update order.

Each reset retains its source value and new marker separately. Source events
remain typed events even after reset. Conditional application audit reports
source qualification, reset provenance and the unapplied reference handler.
Animation is not evaluated. The reference viewer's no-op handler does not prove
that the game engine ignores controllers.

Descriptors and reset records count toward existing retained-memory budgets;
tokens count toward the existing token budget. This fixed-body codec introduces
no general-purpose variable-length decoder or unowned limit.

## Verification boundaries

`bgs_scene_empty_controller_tests` is declared in the integrated build and the
standalone material test project. Both link their real material implementation,
use native test settings, publish under `native-tests/Release`, take no arguments
and register the same CTest name. Test their projects in separate owned builds.
The integrated CTest roster is not the full direct-driver suite: filesystem and
rendering drivers still need their explicit fresh owned output directories.

Qualification needs native byte/token readback, independent reference-copy and
same-slot ordering controls, strict-policy regressions, complete object batch
atomicity, and actual resources. Metadata-only probing lists dependencies; it
does not establish DDS decoding, complete object loading or a rendered frame.
New real assets require all mesh members and required textures before a frame
or mixed-reference scene is considered. Source registration and synthetic
cross-model fixtures alone are not that evidence. This extension does not
upgrade numerical precision, convergence, original-game fidelity, whole-CELL
membership or world support.

<!-- empty-controller-static-v2-source -->
## Version 2: bounded zero-field DIFF source increment

The preceding sections specify retained version 1 behavior. Current
object-reference batch consumption selects `empty-controller-static-v2`.
Version 1 remains available and still rejects Controller DIFF. Its OBJT codec and
strict consumers are not generalized; version 2 OBJT events use that same codec.
No public flag, command or additional product translation unit is added.

The dedicated DIFF codec requires the same preceding version-0, flags-0
ControllerComponent declaration and exact Ref field layout, component slot zero,
a DIFF body of exactly six bytes, the correct dynamic type word and only the
signed 16-bit `-1` terminator. It accepts no auxiliary payload, hidden physical
auxiliary, truncation or trailing bytes. Qualification is not keyed by owner,
event ordinal, dynamic reference number or component-key high bits.

The current component must already have a qualified version-1 source basis or a
valid `reference-unapplied-controller-default` basis. Missing, skipped, mismatched
or malformed bases are rejected. Existing copy/reset and component insertion
occur before DIFF qualification and before consumer skipping. A zero-field DIFF
does not construct a missing basis or invent empty fields.

The event's effective semantic snapshot retains the basis Node unchanged. Its
origin, history, children and unknown-default status are not rewritten. Later
OBJT/copy/update operations use new nodes and must not mutate earlier snapshots.
This is a product semantic snapshot, not a statement about native COW, allocator
initialization, reference counts or native pointer identity.

The source event is audited independently with two tokens of widths four and
two, actual chunk coordinates and exact six-byte reconstruction. Its operation
is `empty-diff-no-field-writes` with `field_write_count=0`; its `effective_basis`
and basis provenance are distinct from observed DIFF fields. Event/ordinal and
typed-disposition bookkeeping remain present. Serialization dispatches by event
tag so a DIFF is not mislabeled as a seventeen-byte OBJT. Existing retention and
token budgets cover both event forms.

Generic DIFF/List/null/USER support is unchanged. Strict inspector, selected
geometry and base-map policy remain strict. Controller-free results do not gain
empty audit fields. New typed source support does not establish complete
material/DDS/object loading, frame compatibility, animation, material swaps,
numerical precision or original-game fidelity. Those require current native and
independent readbacks; prior identity/module-order curation is not a blanket
exemption for new outputs.
