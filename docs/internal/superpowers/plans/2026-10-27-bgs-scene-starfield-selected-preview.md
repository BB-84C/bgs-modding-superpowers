# Starfield selected-geometry checked base-map preview plan

**Goal:** Bind an explicitly selected BS173 geometry to its actual external mesh, native CDB result and DX10 BC1-sRGB color resource, then draw a checked reference base-map preview with the existing windowless WARP backend.

**Stable references:** Repository rules, accepted native CPU inspections and existing asset previews, the selected-preview contract and pinned consumer source. SDD, C++20/SDK and existing runtime/output guards remain selected.

**Repository operations:** Preserve uncommitted feature work. No reset, stash, worktree, commit, push, PR, installation, release or shared-tool lifecycle change. Raw assets and machine details stay ignored.

**Recovery state (2026-10-27):** Qualified selected-preview runtime acceptance is complete for `checked-reference-base-map-v1` / `selected-geometry-only`. Independent runtime review, existing original/checker-camera 720p observation and pre- and post-documentation mechanical checks are complete. The controller's post-documentation record passed 243 checks with zero defects; non-Markdown code and protected inputs remain unchanged. This is not whole-asset/PBR/game-fidelity/world-scene, installed/portable/MCP or release acceptance. Feature work remains uncommitted and unpublished.

- Accepted run: `integration/runs/f-b0aaefcee13348ea`; executable SHA-256 `16d2515d60ca02074cecbbb6cb8ecbf85725b674f0d8a572c3e791f95f05ba60`; source-checkpoint SHA-256 `4688a30105e4d1648bda2ece7449b1a69115f60270750badad91929bde3fbd72`. The same executable supplied 225 actual suite calls: selected 41, CPU inspection 70, FO4 39, classic 37 and NG 38. Six selected plus 19 old-adapter frames total 25. The 28 outer build/control/suite stages are a separate count.
- Native binding, guarded typed base-map reduction and observed DXGI 72 texture authority are consumed from raw inputs. A single external CDB is retained without fixture/per-surface duplication. Source/constructor, tint, UV and later-layer RGB-gate evidence remain distinct. Raw source indices and source-degenerate triangles are retained; checker/UV/TRS/camera samples, independent PNG/raw comparison and exe-only relocation supply numerical proof within this selection.
- Independent review returned `ACCEPT_STARFIELD_SELECTED_BASEMAP_CLOSED_LOOP` for the accepted run. The original preview is dark but coherent and complete; the checker/camera control is also complete without obvious scatter or clipping. These existing observations do not establish fine dark-texture correctness, full filtered-texture reference agreement or engine fidelity. No images or native tests are rerun by the documentation pass.
- Three substantive review findings were repaired before the fresh full run: preserve structural component-copy timing for non-RGB events, reject a claimed unique path when an unknown parent frontier remains, and replace camera angles instead of appending duplicate flags. The earlier `f-8375...` failed run remains diagnostic evidence, not part of the accepted frame/call totals.
- The pre-documentation mechanical record is complete at `closeout/pre-docs-4fa916f6ee1f4f8f`. Its fixed 79-source-file checkpoint and six private helpers remain the audit baseline. This documentation round changes Markdown only; the controller must enumerate any docs-only drift while rejecting non-Markdown code/helper, old-evidence or protected-input changes. It must create a new post-docs record, not overwrite the pre-docs record or accepted run.

### Current local acceptance entry

The [selected-preview acceptance index](../../../../.opencode/artifacts/bgs-scene-sf-p/acceptance.md)
is the sole current status entry. It links the accepted execution, independent
review, existing observation and sealed pre-documentation record. These are
ignored local artifacts, not distributed assets. Earlier inspection/FO4/classic/NG
milestones retain their original executable identities and scope.

## Construction and module boundaries (implemented for this accepted subset)

1. Evaluate typed material state before JSON serialization. Prove a contiguous active-layer prefix, later-layer RGB gates, identity Layer0 tint, supported UV/addressing and opaque/static draw state. Respect component order, constructor provenance and root ShaderModel/ParamBool culling overrides. Return a typed LocalMaterial projection or explicit unsupported reasons, not output-JSON reads or silent defaults.
2. Parse a required geometry block and selected mesh presence slot from BS173. Retain the unique footer-root parent path and composed NIF-root matrix, exact material/mesh references and unselected-draw inventory. Do not interpret four presence slots as LODs or inline flags as slot flags. No whole-weapon or REFR/world-placement claim.
3. Add only DX10 2D, one-layer, non-cube BC1-sRGB format 72. Record the actual 148-byte header and observed format authority. Preserve all legacy format, mip and color-policy behavior; no BC4/BC5/PBR expansion.
4. Assemble one Surface from guarded root resources and one explicitly supplied raw CDB. Add `inspect-geometry` and `render-geometry` with required `--geometry-block`, optional recorded `--mesh-slot`, existing camera/WARP/output flags, exact capabilities and source/projection evidence.
5. Run real source/checker/UV/root-TRS/camera/relocation scenarios, typed negatives and protected outputs, then the complete existing inspections and three preview regressions on the same executable. Review current data and two small 720p frames before documentation and immutable closeout.

## Semantics and limits

The backend remains `base-color-local-v1`; the selected output explicitly names
`checked-reference-base-map-v1`, `selected-geometry-only` and no whole-weapon claim.
Source reference, observed values and constructor-derived defaults remain distinct.
No engine-final shader/PBR, animation, material-LOD selection, world units, full
scene, JSON/VFS winner or installed-tool promise is added.

The first reduction does not add tint/vertex-color shader features: non-identity
or unrepresented dependencies fail explicitly. Unused normal/roughness/metal/AO
channels remain visible as unconsumed rather than being required to disappear.
Raw source arrays and degenerate triangles are retained. The original compiled
database is not copied for fixture or per-surface loading.

All implementation lanes own separate files and independent tests. Headers and
cross-lane contracts stabilize first; root CMake/CLI assembly follows. Long jobs
are hidden, bounded and controller-supervised, with no desktop input or process
takeover. Public source carries no real asset bytes or machine layouts.
