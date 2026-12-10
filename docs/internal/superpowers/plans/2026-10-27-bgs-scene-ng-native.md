# Skyrim NG input qualification and native preview implementation plan

**Goal:** Add explicit `skyrim-ng` selection to the existing native asset CLI, consume independently acquired NG resources, and prove lower-mip consumption while preserving FO4 and classic acceptance with the same executable.

**Stable references:** Repository AGENTS/CONTRIBUTING/hygiene, the accepted native classic slice, the first-slice contract and the controller's independent NG payload/source-policy evidence. C++20/SDK/windowless WARP and SDD remain selected. Research decoders remain test-only.

**Repository operations:** Preserve the current uncommitted feature work. No reset, stash, worktree, commit, push, PR, main change, installation or release. Raw assets, captures, machine layouts and binaries stay ignored.

**Recovery state (2026-10-27):** Completed and accepted within the measured static-object and lower-mip-control scope. `fallout4`, `skyrim-se-classic` and `skyrim-ng` passed with the same native executable. These are two games and three input lines; only Starfield remains planned. Documentation and the controller's post-documentation readback are complete. Work remains uncommitted, uninstalled and unpublished, with no push or release claimed.

- Selected full run: `t-8f3a678963994fdb`, executable `build/Release/bgs-scene.exe`, SHA-256 `19204bae7f14bb198cd710f09eff84877e5b50d3a323c88995e99fe8a15719eb`. State is passed with source, fixtures and drive-root inventories unchanged. Same-executable sets contain FO4 39 calls (eight positive, 31 negative), classic 37 (eight positive, 29 negative), NG 38 (nine positive, 29 negative): 114 in total. FO4/classic each have six frames and NG seven, totaling 19 exact PNG/raw matches, source-field/sidecar readback, typed failures, protected paths, exe-only Unicode relocation, WARP, zero product windows and final zero-active Job accounting. Earlier FO4/classic milestones keep their original executable identities.
- `load_skyrim_ng_asset` shares internal BS100 loading with classic and retains `asset.game = skyrim-ng`. The caller declares the qualified input line; no installed version is detected from a shared NIF header. For this object, the NIF is byte-identical to classic at 1,408 bytes. The actual NG DDS differs by 15,489 bytes, all within mips 1..5; header, mip 0 and mips 6..9 match. NG used its own DDS, not a classic substitution. This is not a claim that all NG resources match classic. Generic DTOs, parser, DDS decoder, renderer, CCW, UV and camera behavior were not changed.
- The owned lower-mip control replaces mips 1..5 with constant magenta and changes 173,687 bytes, distinct from the original classic/NG byte difference. Header, mip 0, mips 6..9, NIF/geometry, UV, world/material state, camera and draw state stay fixed. Independent orthographic source-projected UV gradients with isotropic filtering, a +/-0.25 mip guard and three-pixel edge margin select 10,005 points; all 10,005 were checked and changed to RGBA `[255, 0, 255, 255]`. This proves the scoped lower-mip consumption, not exact GPU LOD or full BC1 trilinear fidelity. Valid original black texels remain allowed; checker coverage is independent. The 65,564 differing classic/NG original-frame pixels are observation only, not causality.
- Fresh independent review returned `ACCEPT_NG_TRIPLE_CLOSED_LOOP`. The observer read NG original and control 720p views: the original is a complete moss-textured box with top and two sides; the control is uniformly magenta with approximately unchanged silhouette, size and position. Magenta is the deliberate control, not source-material damage or a real asset. Neither image establishes CK/game fidelity.

### Selected local evidence

All links below are repository-relative ignored local artifacts, not distributed assets:

- [Passed full-run state and selected executable](../../../../.opencode/artifacts/bgs-scene-phase2b-ng/integration/runs/t-8f3a678963994fdb/state.json).
- [FO4 verification in the full run](../../../../.opencode/artifacts/bgs-scene-phase2b-ng/integration/runs/t-8f3a678963994fdb/sets/f/acceptance-8c727c5b7a7846b6a455ddee5b074839/verification.json).
- [Classic verification in the full run](../../../../.opencode/artifacts/bgs-scene-phase2b-ng/integration/runs/t-8f3a678963994fdb/sets/c/classic-07e29f59e4ea40969ce037d4efa1b168/verification.json).
- [NG verification and lower-mip control](../../../../.opencode/artifacts/bgs-scene-phase2b-ng/integration/runs/t-8f3a678963994fdb/sets/n/ng-f326774bca2e49979a09d88c44a5c13e/verification.json).
- [Initial mechanical closeout, before this documentation pass](../../../../.opencode/artifacts/bgs-scene-phase2b-ng/closeout/records/initial-20261027-g/report.md).
- [Controller-executed post-documentation readback](../../../../.opencode/artifacts/bgs-scene-phase2b-ng/closeout/records/post-docs-20261027/report.md): 1,021 checks, zero defects, 38 matching non-document code files and three separately recorded documentation-only differences; no owned process remains active.

The initial record reports 1,021 checks with zero defects, 43 explicit files,
42 checkpoint entries and 38 matching non-document code files. Of 228 recorded
process IDs, 226 were absent and two had been recycled; no owned process remained
alive. Root inventories were unchanged at 30 and 56 entries. These are initial
record observations, not a forecast of the controller's post-documentation audit.

### Output-path failure and fresh rerun

The first `triple-a4...` attempt failed on a 262-UTF-16-unit sidecar path with
Win32 I/O error 3; owned staging cleanup completed. The private harness shortened
the run token and set labels and added pre-launch UTF-16 path preflight, with a
conservative maximum of 237 against a limit of 239. Source comparison found zero
product-code differences before the fresh, complete three-set rerun. This
corrected the harness layout, not native long-output behavior. Arbitrary long
output paths remain unclaimed. No shared tool, permission, ETW, native subsystem,
game or CK state was changed.

## Construction sequence (completed within this scope)

1. Add `load_skyrim_ng_asset(ResourceProvider&, std::string_view)` and an adapter-table entry. Classic and NG use one small internal BS100 loading implementation but retain different requested input identities. No copied parser, shader, camera or renderer branch is needed for the observed bytes.
2. Reuse the BS100 raw oracle and acceptance behavior with explicit classic/NG selection. Decode each qualification schema into an in-memory test view, preserving the NG payload hashes and source manifest reference. Do not copy classic evidence into an NG passing result.
3. Add an NG-specific lower-mip intervention. On an owned DDS copy only, replace mips 1–5 with a common known BC1 color while preserving the header, top mip and remaining mips. Keep source geometry, UV and locked framing constant. Score interior samples whose independent projected UV gradients place filtering inside the changed mip range; image hashes alone do not prove consumption.
4. Build one current executable and run complete FO4, classic and NG actual-asset acceptance, all shared native/CPU regressions, typed failures, input/output protection and exe-only relocation. Each input line has its own evidence directory and source identity.
5. Perform independent source/evidence review and small 720p observation, then update documentation, spines and immutable closeout records.

## Acceptance boundaries

The selector denotes the explicitly requested and qualified input line, not a runtime version detected from the NIF header. Only the measured static object/layout is certified. The NG texture must come from NG even when a resource name or geometry hash matches classic. Declared partial mip chains are valid; diffuse-role sRGB is a preview policy, not a legacy header fact.

Renderer behavior, CCW source-front rules, generic draw DTOs, Job lifecycle identity/count guards and transactional publication stay unchanged. Legitimate black source texels are not treated as geometry holes. The solid lower-mip experiment is a discriminating control, not a full BC1 trilinear reference implementation.

Do not expand this slice to all NG assets, engine-final shading, negative-determinant transforms, arbitrary long output paths, world/cell assembly, VFS winners, xEdit memory snapshots, MCP, portable distribution or installation. Python and reference decoders are not product runtime dependencies. Starfield remains the next input line; plan it separately from its actual material and geometry evidence, not by extrapolating BS100 compatibility.
