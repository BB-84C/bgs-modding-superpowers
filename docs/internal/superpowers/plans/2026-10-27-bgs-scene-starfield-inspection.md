# Starfield native material and external-mesh inspection plan

**Goal:** Add CPU-only material-database and external-mesh inspection to the existing native CLI. Decode original bytes into independently verifiable values and source evidence, preserving all accepted asset-preview adapters.

**Stable references:** Repository rules, the native inspection contract, accepted FO4/Skyrim preview behavior, and the controller's bounded compiled-material/mesh research. Reference source supplies format facts, not a runtime decoder dependency. SDD and the existing Windows C++20/SDK baseline remain selected.

**Repository operations:** Preserve uncommitted work on the existing feature branch. No reset, stash, worktree, commit, push, PR, installation or release. Inputs, source snapshots, binaries and machine-specific evidence remain ignored.

**Recovery state (2026-10-27):** Completed and accepted within the qualified native CPU inspection scope. The new CLI consumes raw CDB and static external-mesh bytes, with actual envelopes/source/readbacks independently checked. It produces zero Starfield frames. Documentation and the separate post-documentation mechanical readback are complete. Work is uncommitted, unpushed, uninstalled and unpublished, with no PR or release claimed.

- Selected run `t-bb5cde877e644ea9` is passed/complete, executable `build/Release/bgs-scene.exe`, SHA-256 `afdb29c05a5cd30d188fea932a8856b47afebcafa1b0ceb7a13817bed244d7fa`. It records unchanged source code, protected inputs, fixtures and root inventories. The Starfield suite has 70 actual native calls covering caps/help, legacy compatibility, positive/negative controls, the actual CDB and mesh, Unicode paths and exe-only relocation. This is a suite total, not 70 checks of one material.
- The actual material result is bound to the new CLI envelope and original CDB/independent material readback: 36 objects, 86 events, 548 tokens, 253 leaf values/origins, 399 inheritance-history entries, 15 typed graph nodes, 14 links, 13 derived paths and two replacements. Full three-word lookup and target/schema resolution are dynamic. Source-ordered inheritance, raw null/zero, local/inherited and constructor-derived authority remain separate. This does not establish all CDB schemas or full shader/default composition.
- The 49,176-byte actual mesh retains 2,083 positions/UVs, 5,253 indices, 1,751 triangles, 24 source sections and 28 meshlet/cull entries with raw values checked. Source-coordinate zero-area faces number five; exact f32 zero-area faces number two after rounding. All source indices remain present. There is no NIF/world binding, animation, geometry-LOD selection or engine-unit claim.
- The same executable passed old-asset suites: FO4 39 + classic 37 + NG 38 = 114 native calls, 19 PNG/raw-equal frames and the 10,005-sample NG mip control. Together with the Starfield suite this is 184 actual suite calls, not 184 material inspections. Typed failures, input/output protection and Job `NEW` identity / terminal `ZERO` / final zero-active accounting remain checked. Historic FO4/classic/NG entries retain their old executable identities.
- Fresh independent review returned `ACCEPT_STARFIELD_NATIVE_INSPECTION_CLOSED_LOOP` after reviewing code, actual envelopes, sources and readbacks, not just run state. This CPU stage has no Starfield image and no observer/screenshot acceptance. The old-adapter 19-frame regression was numerically checked on the selected executable; it is not new Starfield visual proof.

### Selected local evidence

These repository-relative links resolve only to ignored local evidence, not distributed assets:

- [Passed run state, executable identity and envelope/readback bindings](../../../../.opencode/artifacts/bgs-scene-sf-i/integration/runs/t-bb5cde877e644ea9/state.json).
- [Starfield suite verification](../../../../.opencode/artifacts/bgs-scene-sf-i/integration/runs/t-bb5cde877e644ea9/test-work/sf-099514b65c9b46328803c5b381d2c83a/verification.json).
- [Actual material CLI envelope](../../../../.opencode/artifacts/bgs-scene-sf-i/integration/runs/t-bb5cde877e644ea9/test-work/sf-099514b65c9b46328803c5b381d2c83a/actual-material.stdout.json) and [actual mesh CLI envelope](../../../../.opencode/artifacts/bgs-scene-sf-i/integration/runs/t-bb5cde877e644ea9/test-work/sf-099514b65c9b46328803c5b381d2c83a/actual-mesh.stdout.json).
- [Same-executable FO4 verification](../../../../.opencode/artifacts/bgs-scene-sf-i/integration/runs/t-bb5cde877e644ea9/sets/f/acceptance-972aafec53104fa29ff44b1e0e8aaf9a/verification.json).
- [Same-executable classic verification](../../../../.opencode/artifacts/bgs-scene-sf-i/integration/runs/t-bb5cde877e644ea9/sets/c/classic-caafd4a2f0344629b1d81f847fe0ca06/verification.json).
- [Same-executable NG verification](../../../../.opencode/artifacts/bgs-scene-sf-i/integration/runs/t-bb5cde877e644ea9/sets/n/ng-c8c1d79c1ef44c2488caaaffdac5f3da/verification.json).
- [Post-documentation mechanical readback](../../../../.opencode/artifacts/bgs-scene-sf-i/closeout/records/post-docs-20261027-r1/report.md): 14 groups passed, no defects; current code/snapshot, raw material/mesh values, all 184 suite calls and the 19 old-adapter frames reconcile. Documentation-only changes are recorded separately. The earlier failed reader record is retained as a classification defect in the private wrapper, not a product failure.

### Implementation history and red/green boundary

The preserved NG executable `19204bae...` rejects the new inspection commands as
unknown; that is the behavioral red. The first prepared `t-f24...` build instead
hit a real C2440 `FileData`/`shared_ptr` ownership mismatch and is retained as a
failed build, not mislabeled as that red. Integration now retains shared file
ownership without copying the approximately 105 MB CDB; public inspectors still
take `const FileData&`. Legacy repeated `--json` compatibility was also restored,
while the two new commands reject repeated `--json`. The selected fresh run
supplies the raw-input green and all three old-asset regressions.

## Independently testable modules (implemented for this scope)

1. Native material inspection: scan raw CDB container/schema/index/event data, resolve a full logical material identity, replay source-order inheritance and typed overrides, and retain null/raw-zero/local/inherited origins. Follow typed material links rather than containment-tail guesses. Report derived path/color policies separately from raw values and do not apply unimplemented shader defaults silently.
2. Native static v2 mesh inspection: decode source positions/UV, widen original indices without reordering, retain packed attributes and LOD/meshlet/cull evidence, and use the declared asset-local coordinate policy. Preserve degenerate triangles. This is not a NIF/world binding or LOD-selection claim.
3. Integrate two non-mutating CLI commands after module headers stabilize:
   - `inspect-material --game starfield --cdb FILE --material LOGICAL_MAT`
   - `inspect-mesh --game starfield --mesh FILE`
   Both emit the existing JSON envelope and CPU/process evidence without a graphics device. Flags are command-specific; irrelevant options cannot be ignored.
4. Expose exact per-command support in capabilities. Existing asset `games` remain FO4/classic/NG; Starfield asset rendering remains planned. Re-run complete existing previews with the same executable, then perform independent source/data review and documentation closeout.

## Module interfaces

- `starfield_material.hpp`: `Json inspect_starfield_material(const FileData&, std::string_view logical_material)`; implementations use internal typed state, not reads from an output-only JSON builder.
- `starfield_mesh.hpp`: `StarfieldMesh` contains the original `SourceFile`, generic `Vertex` array, widened indices and metadata; `read_starfield_mesh(const FileData&)` and `starfield_mesh_to_json(const StarfieldMesh&)` supply the native inspection boundary. Generic draw DTOs are unchanged.
- Material and mesh modules own separate source/test directories and standalone test projects. The integration lane owns root CMake and CLI only after both are ready.

## Semantic proof

Use tiny discriminating format/inheritance/corruption fixtures and actual original inputs. Native material results must match the bounded target's identities, events, field re-encoding, effective values and origins; native mesh values and ranges must correspond to its raw bytes through EOF. No predecoded Python catalog or array may enter product execution. Unsupported selected types or layouts are explicit, never substituted with empty/default values.

Preserve exact query/type/path/error behavior, Unicode physical input handling, read-only sources, CPU device status and owned-Job complete exit. Re-run the complete FO4/classic/NG acceptance with the current executable. No new GPU feature, renderer branch, service, cache protocol or third-party runtime is introduced.

The accepted result is a native CPU inspection foundation for a separate Starfield NIF/material/render slice. It does not certify all CDB schemas, JSON/VFS composition, final engine shading, installed tools, world units, animation or whole-world assembly. Next, plan native NIF-to-selected-geometry binding, necessary base-map consumers, DX10 BC1-sRGB handling and the first honest scoped render from actual material/geometry evidence. Their detailed implementation is not part of this inspection plan. Source-only documentation closeout is not package acceptance.
