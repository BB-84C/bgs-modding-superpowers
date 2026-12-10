# Native FO4 asset-preview implementation plan

**Goal:** Add a Windows C++20 CLI that reads a linked original NIF/BGSM/DDS asset and renders its real geometry and UV with D3D11 WARP. This is a local serialized base-color preview, not an installed scene service or game-renderer fidelity claim.

**Stable references:** Root AGENTS/CONTRIBUTING, repository hygiene, and `tools/bgs-scene/docs/first-slice-contract.md`. That contract owns the lane boundaries and shared native types. Private research evidence and real assets remain outside tracked source.

**Repository operations:** Feature branch, no worktree, no direct main push. No commit, push, PR, release or installed-vendor change without explicit authority. Binaries, real fixtures, logs and build directories remain ignored. Existing MO2/xEdit/KB code is not modified for this slice.

**Recovery state (2026-10-27):** The local native legacy-FO4 static-asset vertical slice has passed linked-asset acceptance and independent source-front review. Documentation and post-documentation evidence reconciliation are complete. It remains uncommitted, uninstalled and unpublished, without a wider runtime or installation claim. Research JSON is a test oracle, never a native runtime dependency.

- The qualified raw NIF/BGSM/diffuse chain retains both shapes, 68 vertices and all 32 triangles. Native WARP rendering and exe-only relocation were exercised without CK, a game process or Python at product runtime. The command record contains 39 native invocations: eight positive and 31 negative cases.
- The source-front correction keeps source indices, UV and the comparison camera unchanged. All 32 raw index cross products align with decoded packed normals; the selected camera has 16 front-facing and 16 back-facing triangles. The two main walls contribute 4,440 and 3,101 coverage samples. Independent checks cover 7,758 interior samples, 5,595 checker samples and 5,223 changed UV samples out of 6,008. All six PNGs equal their raw RGBA outputs. These are sampled preview checks, not full-game fidelity or mirrored-transform proof.
- History: early review repairs addressed traversal depth, raw nonzero BGSM flag interpretation and long paths. The old `ef40...` executable / `acceptance-148b98b9cda74a2e93f84345fc3c6f31` used the wrong clockwise front and an oracle with the same error. The new run supersedes its render-correctness conclusion, not its valid CPU/raw-count observations. The old evidence remains unchanged as a negative control. With unchanged source indices, UV and camera, nonblack coverage changes from 23,672 pixels to 208,933 pixels with both full walls visible; the independent source-normal proof, not pixel count alone, establishes the correction.
- The controller received the fresh independent review verdict `ACCEPT_NATIVE_FO4_SOURCE_FRONT_CLOSED_LOOP`. Two 720p observer views show the walls and texture without obvious scatter or clipping; neither is a CK/game-image comparison. The preserved read-only closeout records 82 checks, no defects, all 48 recorded process IDs absent and the drive-root inventory unchanged at 56 entries. These are recorded observations, not a fresh audit by this documentation pass.
- Two earlier harness failures are not native product failures: `43bb...` hit WinError 5 during state publication; `d7ed...` hit WinError 5 while querying an owned console-host image. The private harness now has bounded sharing-lock handling and an exact-owned-Job-PID fallback. No game or external state was changed.
- Continue with Skyrim classic, then Skyrim NG, then Starfield, qualifying each adapter from its own evidence. Scene assembly, xEdit/IPC integration, installation and release remain outside this accepted slice.

### Selected local evidence

Paths below are repository-relative ignored artifacts, not distributed assets:

- [Passed run state and unchanged sources](../../../../.opencode/artifacts/bgs-scene-phase2b-fo4/integration/runs/5d37435ebda34c038451bc27e69f32bc/state.json). Selected executable SHA-256: `8e918d881bf4b581a5f6d874528a176ea1667f228ac8b1a45c653ab39c37243e`.
- [Linked-asset verification](../../../../.opencode/artifacts/bgs-scene-phase2b-fo4/integration/work/acceptance-09724e4b84b44a3bba4e784977aed92d/verification.json).
- [Independent read-only closeout](../../../../.opencode/artifacts/bgs-scene-phase2b-fo4/main-closeout/records/source-front-5d37435e-initial-20261027/report.json).

## Construction order

1. Foundation: shared headers, small output-only JSON support, checked byte/file/path/math/SHA helpers, owned publication, CMake and truthful CLI capabilities. No graphics device for CPU commands.
2. In parallel after headers are fixed: native FO4 asset loader and D3D11 WARP renderer. Each owns its own source/test folders and standalone tests, not shared headers or CLI integration.
3. Integrate the completed modules into `inspect` and `render-asset`, then perform real linked-asset acceptance and relocation.
4. Independent semantic/code review, focused repairs, documentation and clean closeout. Later adapters use evidence from this slice; do not implement speculative scene/IPC/xEdit interfaces.

## Foundation

**Files:** `include/bgs_scene/`, `src/core/`, `src/cli/`, `cmake/`, root CMake, `tests/core/`.

**Contract:** Windows x64, C++20, installed SDK only, static MSVC CRT, UTF-8, no third-party runtime or dependency fetching. Header declarations must match `first-slice-contract.md`. Centralize core source configuration so asset/renderer standalone tests can compile against the same core. Early caps may expose only foundation functionality and must not advertise a working renderer.

**Acceptance:** Compile and execute caps/usage on the actual host, parse stdout independently, test hashes/half values/non-unit matrices/UTF-8/path guards/non-overwrite. Build out of source in an owned artifact directory; hidden file-backed bounded jobs, no build-server residue.

## Native asset loader

**Files:** `src/assets/`, `tests/assets/`; foundation headers read-only.

**Contract:** Independently locate NIF header/block/string/footer data; follow the actual root hierarchy and shader references. Handle the BS130 shader-type-before-Name prefix. Derive packed position/UV layout from the descriptor, validate ranges before allocation and retain source offsets. Parse local BGSMv2 fields/slots without inventing diffuse tint. Load required diffuse DDS with exact mip/format bounds, not random images or predecoded research buffers.

**Acceptance:** Compare native output on an environment-supplied raw fixture to independent byte-derived counts, UV and fields. Test all draw shapes, transforms, authored-path virtualization, missing dependencies, malformed counts/indices/versions and unsupported features. Synthetic fixtures write only into owned temporary directories; no hard-coded machine fixture roots.

## Renderer

**Files:** `src/render/`, `tests/render/`; no asset-format interpretation.

**Contract:** WARP only, no HWND/swapchain, real position/UV/index uploads and DDS mips. Declared diffuse-role sRGB policy, local material UV/tile state, opaque RGB. Explicit camera matrices/target/span permit controlled tests. No derived UV, height ramp, random material, app-vendor DLL or silent device fallback.

**Acceptance:** Synthetic checker cases prove mechanics only. Inspect raw mapped RGBA, independently reopen PNG, verify projected coverage and sampling changes, test errors and own-window/module/device state. Do not compare hardware/WARP pixel hashes as equality proof.

## CLI integration and real acceptance

**Files:** Root CMake and CLI, `tests/integration/`, README and format notes.

**Contract:** `capabilities`, CPU-only `inspect`, and `render-asset`; JSON envelope/typed nonzero failures. New owned output directory and atomic publication, complete source/input/frame evidence. Native sidecars expose what was decoded for independent readback; they are not a scene protocol. Product execution does not call Python.

**Acceptance:**

- Run the native executable on one linked original static asset, preserving all draw shapes and actual diffuse bindings.
- Recompute vertex/UV/index/material/header values and compare with native evidence.
- Modify one field or resource in an owned copy, lock the camera where appropriate, and verify the expected projected or sampled pixel change. Image hashes alone are insufficient.
- Exercise camera changes, malformed inputs, missing required resources, unsafe paths and existing outputs; preserve source and previous results.
- Move the Release executable to another owned directory, run with explicit inputs, audit modules/windows/exit and absence of Python/developer-tree runtime requirements.

## Scope and publishing

The first preview does not evaluate root wet templates, weather, full lighting, physics, terrain, skinning or world/cell assembly. Unconsumed features must be reported, not labeled as source defaults or full shader support. Other game input lines remain planned until explicitly tested.

Local movable CLI acceptance is distinct from plugin/portable installation. When that shippable boundary is reached, explicitly register source materialization and required discovery/skill surfaces and test a fresh layout. Do not introduce a generic native installer, CI framework or MCP as a prerequisite to this first vertical slice.
