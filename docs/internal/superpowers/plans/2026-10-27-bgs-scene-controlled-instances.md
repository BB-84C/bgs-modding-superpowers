# Controlled asset-instance preview implementation plan

**Goal:** Place one already-loaded supported source asset repeatedly, preserving
independent instance IDs, placement transforms and source Surface attribution in
one windowless WARP frame. Qualify all four existing input lines separately.

**Stable references:** Current asset, selected-preview and
[controlled-instances contracts](../../../../tools/bgs-scene/docs/controlled-instances-contract.md),
repository contribution/hygiene rules and the accepted selected-preview local
evidence. This is an asset-to-placement seam, not a SceneIR/IPC or CELL contract.

**Repository operations:** Continue the existing feature work without reset,
stash, worktree creation, commit, push, PR, installation or publication. Preserve
all existing changes. Shared tools and original game state are untouched.

**Recovery state (2026-10-27):** Bounded controlled-instance code/runtime
acceptance and the two existing representative 720p observations are complete.
One loaded source is composed into typed placements on each of the four input
lines; this does not create a game scene or multiple-asset provider. Existing
no-instance behavior and source scopes remain accepted on the same executable.
Seal details and their current status are maintained only in the ignored local
acceptance index below. Feature work remains uncommitted, uninstalled and unpublished.

- Accepted run: `integration/runs/i-eed2996e6c41`; executable SHA-256 `72a2dd017cd4c9a22dc44a0eb008ae09863bb560ca559eb7d07cb78e9cdd15a2`; source-checkpoint SHA-256 `957b2b48f9d203e476a171571ef9cb3315db49a6e7b64bb46a66ca0acce0565d`. The new four-line suites have 225 calls/36 frames; the old 225 calls/25 frames were rerun with that executable, totaling 450 suite calls/61 frames. The 35 outer stages, eight qualification calls and 19 canonical core stages are separate counts, not extra suite coverage.
- Four independent right-placement T/R/S interventions preserve locked-camera left regions. Reordering retains tested RGBA and source identity; omission removes the placement and sidecars from the new frame. Near-first/far-second controls with distinct colors establish depth behavior, not draw-order overwrite or PNG-hash-only proof. Existing FO4 and Starfield original-material observations each show two complete separated subjects without obvious scatter or clipping; Starfield dark fine detail remains unresolved.
- Source/placement/composed finite-affine-positive-determinant guards and shared 512-MiB/4096-Surface admission are exercised. Source loading occurs once before CPU flattening, local arrays are copied and texture pointers remain shared; no GPU upload cache or instancing is claimed. The backend shader/front/sampler/camera algorithms and no-group command behavior remain unchanged.
- Independent code/module/runtime review returned **APPROVE** for this run. Canonical core evidence excludes the surplus duplicate run; allocator-probe calibration and the earlier CMake-feedback timing are classified in the local evidence index, not new product defects to repair. All previous failures and sealed records remain unchanged.

Next is bounded real CELL/REFR typed in-memory readout and unsaved consistency
evidence based on the consumer fields exposed here. Full Starfield material or
whole-weapon coverage is not a prerequisite. No SceneIR/IPC format or world
coordinate contract is frozen by this instance milestone.

## Construction and ownership (implemented for this bounded capability)

1. Verify existing source bytes, source worlds/bounds and the accepted executable
   through the four real CPU inputs. The previous executable must reject the new
   option without input/output effects. No archive extraction or CDB copies.
2. Add a CPU-only typed instance composer and tests. Source, placement and
   composed worlds must be finite positive-determinant affine transforms before
   copying arrays. Identity placement cannot fix a singular or mirrored source.
3. Add repeated eight-value `--instance` groups only to the existing four asset
   and selected-geometry inspect/render commands. Preserve default behavior and
   old command/game rosters. Add explicit capability, frame and sidecar mapping.
4. Exercise two real placements, independent motion, list reorder, removal and
   controlled depth with a locked camera. Check raw source arrays, composed
   matrices, unchanged-instance pixels and depth/UV samples. Run all four input
   lines and the complete older same-executable acceptance.
5. Independent review, two representative 720p observations, documentation and
   a fresh byte/process/root audit close the bounded milestone, not the project.

## Negative and compatibility boundary

IDs are unique case-sensitive UTF-8 data, never filenames. Invalid groups, IDs,
values and explicit-list budgets fail before input reads. Source/composed matrix
and payload-budget failures precede expansion/output/device effects. Limits are
64 controlled instances and the backend's shared 4096-Surface/512-MiB budgets;
texture mips are charged per draw, not by unique pointer.

Old requests have no implicit identity placement or new output fields. The
original shader, sampler, source front, alpha, camera and output ownership stay.
Starfield retains its source selected-only/non-whole-weapon scope inside the
new controlled-instance frame scope. Coordinates are caller preview space,
not game-world units or BGS Euler semantics. This is not GPU instancing or a
multi-asset scene. Real CELL and unsaved typed-state investigation follows the
consumer needs exposed here; exhaustive asset coverage is not its prerequisite.

## Local evidence

The [controlled-instances acceptance index](../../../../.opencode/artifacts/bgs-scene-inst/acceptance.md)
is the sole current status entry. It links source/executable/run, qualification,
canonical core, runtime review, existing observation and mechanical records.
These are ignored local development artifacts, not distributed content. This
plan records the accepted runtime scope without predicting a later seal result.
