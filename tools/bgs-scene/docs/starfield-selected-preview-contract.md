# Starfield selected-geometry preview contract

Status: qualified selected-preview runtime acceptance. Independent runtime
review, existing 720p observation and pre-documentation mechanical checks are
complete. The controller also completed post-documentation verification with
unchanged code and protected inputs. This remains a local development boundary, not package or
whole-asset rendering acceptance.

## Scope and authority

The explicit `starfield` input line selects one BS173 geometry block and one
declared external-mesh slot. It does not render a whole asset or weapon. The
expression is `checked-reference-base-map-v1`, handed to the existing
`base-color-local-v1` WARP backend without changing its shader or source-front
policy. Reference-viewer source semantics are not engine or game-image proof.

The raw NIF, external mesh, single caller-supplied CDB and evaluated diffuse DDS
are runtime inputs. Research JSON, directory indexes and reference decoders are
not runtime inputs. Typed state drives decisions; JSON only records evidence.

## Typed seams

- `read_starfield_geometry_binding(FileData, geometry_block, mesh_slot)` returns
  the complete block inventory, unique selected parent path, NIF-root transform,
  four raw slot declarations, selected lighting property and logical material.
- `StarfieldMesh` exposes typed UV1, UV2 and color counts in addition to generic
  vertices and indices. Metadata is not parsed for these counts.
- `project_starfield_base_map(FileData, logical_material, context)` consumes the
  existing typed CDB analysis before serialization. Context carries actual mesh
  attribute counts and the verified static BSLighting property path.
- `load_starfield_geometry(provider, logical_nif, cdb, geometry_block, mesh_slot)`
  joins those typed results and the actual diffuse resource into one Surface.
  The CDB is passed by const reference, not copied per surface or fixture.
- `DdsTexture.header_bytes` and `dxgi_format` retain header identity. Legacy
  defaults are 128 and zero. Only the bounded DX10 BC1-sRGB 2D single-resource
  format 72 is added; all offsets use the actual header size.

## Necessary checks

NIF parsing validates the BS173 header branch, complete table/ranges and the
selected block/slot. The selected parent chain must be unique, static and
visible, with a positive determinant. The declared counts must match the actual
external mesh. Inline geometry, skinning, alpha/controller paths and unsupported
parent frontiers fail explicitly. A mixed supported/unknown parent frontier
cannot establish a unique path. Slot flags remain raw, not invented LODs.

The material evaluator consumes the inherited effective component order, not
sorted class names or last-DIFF timestamps. Root, Blender and Material ParamBool
slots have distinct meanings. Missing and raw-null values only retain defaults
where the cited constructor and handler semantics establish that result.
Structural component inheritance is replayed at the source event position even
for non-RGB events; filtering their payload cannot move the copy operation.

The reduction must prove that later layers do not change RGB, first-layer tint
is identity, selected UV/addressing is expressible, and alpha/depth/culling fit
LocalMaterial. Active opacity/effect/decal, unhandled animation/parallax, missing
required attributes, nonidentity tint or other effective unrepresented
dependencies fail explicitly. Unused non-RGB channels do not become artificial
required resource loads. Other layers remain visible in the evidence.

DDS DX10 validation covers its full extension, format, dimension, array/cube
and alpha-mode subset. Format 72 records observed sRGB authority. Legacy DDS
continues to record diffuse-role sampling policy rather than a nonexistent tag.

## CLI and output ownership

`inspect-geometry` and `render-geometry` require `--game starfield --root ROOT
--input LOGICAL_NIF --cdb FILE --geometry-block N`; `--mesh-slot` defaults to zero
and is recorded. Rendering additionally uses the existing camera/WARP/output
arguments. There is no default-first, material override or texture override.

The existing asset `games` remain `fallout4`, `skyrim-se-classic` and `skyrim-ng`.
Capabilities list `selected_geometry_games=[starfield]` and exact selected-command
support separately, not a Starfield whole-asset `render-asset` entry. Output
records `preview_expression=checked-reference-base-map-v1`, `scene_scope=selected-geometry-only`,
`whole_weapon_claim=false`, selected path/slot, unselected draws and guard
evidence. Inspection is CPU-only. Rendering remains windowless WARP-only.

New-directory output ownership protects the resource root, every actual input,
and the explicit CDB parent. Failure cannot replace old frames or modify inputs.

## Acceptance boundary

Real raw input binding and independent numerical readback precede a rendering
claim. Checker, source-UV, NIF-root TRS and camera interventions demonstrate
coverage and pixel causality; a changed PNG hash alone does not. CPU nearest
probes are not silently used as filtered GPU pixel truth. The same executable
must retain all three older asset lines and the Starfield CPU inspection loop.
The qualified selection has completed independent runtime/readback review,
existing original/checker-camera 720p observation and pre-documentation mechanical
checks. Source indices and source-degenerate faces remain intact; only the
degenerate faces are excluded from normal/cross scoring. Numerical color and
coverage samples are separate from visual observation. The original view is
dark but coherent, and the checker/camera view is complete without obvious
scatter or frame-edge clipping; fine dark detail and engine fidelity are not
established by either view.

The accepted expression remains `checked-reference-base-map-v1` on
`base-color-local-v1`: selected base-map consumption, not a whole weapon, PBR,
complete filtered-texture reference, game-image fidelity or world scene.
Unicode exe-only relocation demonstrates the exercised layout, not arbitrary
long-output-path support or portable installation. No runtime depends on CK,
the game process, Python or reference decoders.

The [local acceptance index](../../../.opencode/artifacts/bgs-scene-sf-p/acceptance.md)
pins the accepted run, source checkpoint and independent records. That link is
ignored local development evidence, not distributed content. The controller's
post-documentation audit passed. Installation, MCP/scene integration,
publication and full shader acceptance are not implied.

## Qualified placement extension

The separately accepted [controlled-instances contract](controlled-instances-contract.md)
allows explicit repeatable placements of this one selected source on
`inspect-geometry` / `render-geometry`. The source is still the same checked
selection; its selected-only expression and no-whole-weapon authority are
retained beneath the controlled-instance frame scope. Without instance groups,
the original request/output behavior remains unchanged. This extension does not
add another asset, NIF selection, game-world placement or persistent scene and
does not revise this milestone's historical executable or acceptance record.
