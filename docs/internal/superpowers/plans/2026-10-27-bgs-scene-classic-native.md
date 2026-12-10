# Skyrim classic native adapter implementation plan

**Goal:** Extend the existing native Windows asset-preview CLI with the explicit `skyrim-se-classic` adapter. Read a linked original static NIF, embedded lighting material and diffuse DDS, then reuse the windowless WARP pipeline. Preserve the accepted Fallout 4 behavior.

**Stable references:** Repository AGENTS/CONTRIBUTING/hygiene, the first-slice contract, the accepted native FO4 slice, and the controller's qualified raw BS100 fixture and pinned source-policy evidence. Research JSON is a test oracle, never a product input. SDD and the existing Windows C++20/SDK/WARP baseline remain selected.

**Repository operations:** Continue on the existing feature branch with the uncommitted FO4 work preserved. No reset, stash, new worktree, main push, commit, PR, installed-vendor change or release in this slice. Game assets, local paths, captures and binaries remain outside tracked source.

**Recovery state (2026-10-27):** Completed and accepted within the qualified local static-asset scope. The same native executable passed both the classic and FO4 linked raw fixtures. This remains uncommitted, uninstalled and unpublished; no push or release is claimed. Documentation now records the accepted state; the controller owns the separate post-documentation mechanical audit, whose result is not assumed here. Skyrim NG and Starfield remain planned.

- Selected run: `dual-1722ea2e24f84c48bd8b7d1af42dc43e`; executable SHA-256 `98ada876ba05e914a1171fab312a523574b10b3567661bbb04b8e11f1a7b0d2b`. Its state is passed with unchanged sources and drive-root inventories. The two fixture command records reconcile to 76 native calls: FO4 39 (eight positive, 31 negative), classic 37 (eight positive, 29 negative). This supplements the historical FO4 milestone rather than replacing its executable identity or evidence.
- Classic retains one shape, 24 vertices, all 12 triangles and two consumed raw resources (NIF and diffuse DDS). Positions, half UVs, indices, packed normals, embedded material/texture-set fields and native sidecars have independent raw readback. The BC1 texture declares ten mips ending at 2x2, which is valid without a 1x1 final mip. Material source is the NIF; no BGSM or shader Name dependency is opened.
- Each game produced six frames with exact PNG/raw equality, plus UV, TRS and camera interventions, typed negative cases, protected-path checks and exe-only Unicode relocation with a system-only PATH. Product execution is native WARP, without CK, a game process, Python runtime or product windows. Generic DTOs and shared CCW/camera/UV algorithms are unchanged.
- Classic's default view has six source-front and six source-back triangles, independently classified from raw normals and index cross products. The checker control supplies 10,079 interior coverage samples and 8,139 color samples; the UV intervention changes 6,384 samples. Valid original black texels are not treated as missing geometry. The original's 31,757 distinct RGB values show color diversity only; original BC1 trilinear colors have no independent all-pixel reference score. Exact PNG/raw equality is a separate serialization check.
- The controller received fresh independent verdict `ACCEPT_CLASSIC_DUAL_FIXTURE_CLOSED_LOOP`. An observer examined the original and relocated 720p previews: a complete top and two sides of a mottled moss-textured cube, without obvious scatter or clipping, not a checker placeholder. Their visual agreement checks same-camera relocation. The camera intervention uses the checker control, not a visually reviewed real-material camera pair. No CK/game-image fidelity comparison is claimed.

### Selected local evidence

These links resolve to ignored local artifacts, not distributed assets:

- [Passed dual-fixture run state](../../../../.opencode/artifacts/bgs-scene-phase2b-classic/integration/runs/dual-1722ea2e24f84c48bd8b7d1af42dc43e/state.json).
- [FO4 verification with the selected executable](../../../../.opencode/artifacts/bgs-scene-phase2b-classic/integration/work/acceptance-2d0b0bc63e8248b78379dbf2ef518ece/verification.json).
- [Classic verification with the selected executable](../../../../.opencode/artifacts/bgs-scene-phase2b-classic/integration/work/classic-2a26d45b6b444581858eb17b9ff2bf0f/verification.json).

The controller maintains the separate local acceptance index and final audit.
No pending audit count or verdict is imported into this recovery state.

### Harness lifecycle correction

A post-exit identity query could miss a console companion created after the
native root resumed and gone before the query. A controlled probe established
that startup contained only the root; the companion appeared during execution.
The harness now identifies each completion `NEW` event while the process is
live, retains its query handle and reconciles the identity ledger against final
cumulative Job accounting. Acceptance allows the root plus at most one proven
console host, no unknown image or missing `NEW`, a terminal `ZERO` event and
final active count zero. Remaining-process observations are separate from
historical identity evidence. It neither assumes an unknown process is a
console host nor removes Job containment. Eight lifecycle cases, the eight
existing identity-observation cases and a native capabilities probe passed;
the final two-fixture records account for all 76 native calls. These are
preserved harness results, not a mechanical closeout-audit claim.

## Native module contract

- Add `load_skyrim_se_classic_asset(ResourceProvider&, std::string_view)` without changing the generic draw DTOs.
- Use an explicit internal NIF dialect profile. Common tables, references, transforms, tree traversal and checked geometry remain shared. Preserve the FO4 profile and BGSM material source.
- The classic profile is NIF 20.2.0.7/User12/BS100: three export strings; Node child references followed by counted effects; u16 triangle count; stream-100 f32 positions even without the full-precision flag; descriptor-driven half UVs; explicit particle tail. Unsupported nonempty effects/particles remain typed failures.
- Parse classic default lighting state separately from FO4 BGSM fields. Resolve its texture-set reference and preserve all nine slots, source offsets and consumed/unconsumed distinctions. Inline material source is the actual NIF, not an invented external material file.
- A small CLI adapter table owns selection and capabilities. Implemented IDs become `fallout4` and `skyrim-se-classic`; NG and Starfield stay planned. No game-name dispatch in the renderer.
- Reuse WARP, real UVs, source indices, source-front culling, camera, mip upload and atomic output. Only neutral warning text may change there. This remains local base color, not full engine lighting or a VFS winner claim.

## Construction sequence (completed for this slice)

1. Native BS100 reader/material projection/loader, selector and native synthetic tests. Maintain the root and standalone build source lists and existing tests. Obtain a meaningful old-adapter rejection before green proof.
2. A separate classic linked-asset acceptance module reusing the existing Job runner and readback helpers. Keep the FO4-specific real oracle and failures intact apart from the expanded capability roster.
3. One current executable must pass both actual fixtures, all shared regression tests, typed failures, source protection and exe-only relocation. Code and evidence receive independent review before documentation and closeout.

## Semantic proof

- Compare native positions, half UVs, source indices, material fields, references, mip ranges and resource identities with independent original-byte readings. A successful envelope or PNG decoder alone is insufficient.
- Render the actual texture, then controlled checker/UV/root-transform/camera interventions using owned copies and locked framing where appropriate. Test projected coverage and sampled changes, not image hashes alone.
- Derive front sides from raw authored normals, index cross products and an independent camera basis. Do not infer missing geometry from a legitimate black texel in the original texture; a nonblack checker supplies the discriminating coverage control.
- Test missing dependencies, malformed references/counts/versions, unsupported draw features, unsafe paths and protected/existing outputs. Original inputs and prior results remain unchanged.
- Repeat the complete FO4 linked-asset acceptance with the same executable. Run the native single-sided/reversed/two-sided/opposite-eye regressions and CPU oracle/Job-observation tests unchanged.
- Inspect a relocated executable with explicit input paths, a system-only PATH, no Python or reference-decoder product dependency, no product windows, and owned-Job complete-exit evidence.

All builds and tests use owned ignored artifact roots, hidden child processes, file-backed output and finite command deadlines. Workers deliver startup handles instead of polling long jobs. Only the controller supervises runs. Images for observation are 720p and inspected separately from generation.

## Scope and next step

The accepted slice covers the qualified classic static input, not every BS100 variant, all Skyrim shader subtypes, particles, negative-determinant mirrors, a scene service or an installed plugin. Skyrim NG is next, followed by Starfield; each requires its own linked source qualification before compatibility is asserted. Full lighting and Scene/IPC/xEdit contracts are not introduced here.
