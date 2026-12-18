# bgs-scene-mcp

MCP server for the BGS Godot scene worker (`tools/bgs-scene/scripts/bgs_scene_worker.py`).
One resident Godot worker per session; each tool addresses a session id.

## Tools

| Tool | Purpose |
|---|---|
| `scene_start({ package, camera?, width?, height?, msaa?, deviceName?, adapterIndex? })` | Stage and launch a worker for a finished CPU scene package (`scene.json`); returns `sessionId`. A long start can return `starting` before the worker is ready. |
| `scene_start({ session, cell })` | Start a resident scene from a live xEdit session. Stock Starfield interiors use the same automatic material database and bounded archive scan as `scene_view`. Check `data.cdb.source` for `auto`, then use the returned `sc_…` for camera, capture, and close. |
| `scene_camera({ camera \| eye/look_at/up/span })` | Apply one absolute camera to the running worker. |
| `scene_capture()` | Capture the current frame and return the PNG **inline** (`image/png` content) plus its pins. Defaults to 1280×720/MSAA 0, so the image an agent receives is already 720p. |
| `scene_apply_records({ batch \| batchPath })` | Apply one `bgs-scene-record-updates/v1` batch. |
| `scene_status()` | Read session state; without a selector it lists every live session. |
| `scene_close()` | Orderly close and prove the process exit code. |
| `scene_world_capture({ config \| configPath, dryRun? })` | Run one `bgs-scene-world-capture/v1` job; the first frame is returned inline when present. |

## Session rule

Exactly like `xedit-mcp`: an explicit `session` must name a live session; without it a tool only
defaults when exactly one session exists, and otherwise refuses with `session_required` /
`ambiguous_session` / `unknown_session` instead of silently using another agent's renderer.

`scene_status({})` lists starts as soon as they have an `sc_…` id, including the xEdit selector,
phase and elapsed seconds. Slow `scene_start` calls return `ok: true`, `sessionId` and
`data.status: "starting"` after 90% of the request budget (at most 540 s). Keep the host's
transport timeout above that wait. This does **not** cancel work or shorten the separate
asset, worker or job budgets. Poll `scene_status({session: id})` before using controls.
When `data.session.status` is `ready`, `scene_start({session: id})` returns the original
metadata (including `data.cell.asset_source` and the first PNG path when present) and a fresh
snapshot. The launching MCP keeps the receipt in memory, not the image bytes. If startup
fails in the background, status reports `failed`; the same lookup gives the error and
cleanup details for the last 16 such failures. One-shot `scene_view` is unchanged.

For a profile-backed room, the scene lease covers both the first freeze and any extra
exporter dependencies. The profile index and extracted archive members are shared
under `frozen-cache`; the per-call Data mirror is private and disposable. The resolver
checks the current load order and loose overrides before reusing a member. A concurrent
reader that cannot acquire the lease uses a private cache. `data.zeroConfig.assets`
reports `phaseMs` (roster, assets) and resolution statistics. The worker reports
`mo2_dependencies_s` and `native_export_s` inside `timings.export`, not on top of it.

## Configuration (host data, not bundle defaults)

| Variable | Meaning |
|---|---|
| `BGS_SCENE_PRODUCT_ROOT` | The product `tools/bgs-scene` directory (defaults to the sibling checkout). |
| `BGS_SCENE_SCRIPT` | Explicit worker script path (defaults to `<product>\scripts\bgs_scene_worker.py`). |
| `BGS_SCENE_PYTHON` | Python executable used for the worker CLI. |
| `BGS_SCENE_GODOT` | Qualified Godot GUI executable. |
| `BGS_ARCHIVE_EXE` | Path to `bgs-archive` for archive-backed scenes; otherwise `bgs-archive` must be on `PATH`. `BGS_SCENE_BGS_ARCHIVE` can override this for the scene server only. |
| `BGS_SCENE_WORK_ROOT` | Stable writable directory for per-session work roots. |
| `BGS_SCENE_ADAPTER_INDEX` / `BGS_SCENE_DEVICE_NAME` | Qualified GPU adapter ordinal and exact adapter name. |
| `BGS_SCENE_DEVICE` | `hardware` (default) or `software-regression`. |
| `BGS_SCENE_WIDTH` / `BGS_SCENE_HEIGHT` / `BGS_SCENE_MSAA` | Capture settings; default 1280×720 with MSAA 0. |
| `BGS_SCENE_READY_TIMEOUT_SECONDS` | Worker readiness budget (default 300). |
| `BGS_SCENE_REQUEST_TIMEOUT_SECONDS` | Per-request budget for camera/capture/status (default 120). |
| `BGS_SCENE_EXIT_TIMEOUT_SECONDS` | Close budget (default 60). |
| `BGS_SCENE_JOB_TIMEOUT_SECONDS` | Whole world-capture job budget (default 3600). |

## Release smoke (Windows)

Run the same MCP entrypoints the release ships, without installing it or changing the active DSH profile. Use read-only Stock Data directories with no competing editor/game process. For a shared build host, reserve the render slot and the selected Data directories before running.

```powershell
& $env:DSH_NODE_EXECUTABLE tools/bgs-scene-mcp/scripts/release-smoke.mjs `
  --release $candidateTree --overlay-patch $candidatePatch --out $evidenceDirectory `
  --tes5-data 'C:\Games\Skyrim Special Edition\Data' --fo4-data 'C:\Games\Fallout 4\Data' `
  --xedit C:\bgs\tools\xEdit.exe --godot C:\bgs\tools\Godot.exe `
  --device-name 'NVIDIA GeForce RTX 4090' --adapter-index 0
```

Run the driver with the Host's Node and `DSH_INSTALL_DIR` (outside a Host shell, supply the target `BGS_DSH_PACKAGE_JSON` and Node explicitly). The release must include `scripts/dsh/runtime.mjs`. Each child still uses its own deployed Node command, arguments, working directory and timeouts. The MCP client inherits the Host's scrubbed parent environment with all declared overrides, including empty strings. CLI paths and GPU options are checks, not overrides. The real scene work root, cache, xEdit registry and MO2 state are shared: only this run's new IDs may be closed. The release tree must have its runtime dependencies installed and `bgs-archive` available. Use `--profile-guard <absolute .py path>` for protected hosts. This stdio check does not prove DSH registered the tools; check the installed profile separately.

Select cases with `--case` (`--help` lists names). Default checks cover stock cell access, PNG scanlines, lighting and textured exterior layers. The TES5 `stock-owned-edit` check moves an inn chest by +100 X on an in-memory patch and compares two views; it never saves. For MO2, pass `--mo2-data`, `--mo2-root` and `--mo2-profile`. Use an already running instance on that profile, or point `--mo2-owned-state` to the overlay's existing supervisor state directory for a cold canonical launch and restoration check.

Run these three user regressions separately. Inspect the saved images as well as the report: a valid PNG and a positive placement count do not rule out an obstructed camera.

- `fo4-mo2-esl-edit`: cold MO2 launch, Fallon's Basement `00001E53`, observable startup, first receipt recovery by scene ID, and one ESL placement moved 32 units before scoped discard.
- `tes5-ng-default-stream` with `--tes5-ng-data`: Riverwood's default view, X +4096, verify the new 5×5 window and a recognizable near scene.
- `starfield-eleos-stream` with `--starfield-data`: Eleos `0017910E`, 320×180, single-cell window, X +100. No supplied camera on start or finite-render fallback.

## Starfield material database

An automatic `scene_view` holds a separate eviction lease on the archive-keyed CDB through the last worker read. A parallel request can use a private extraction if another view owns the shared entry. Publication retries transient sharing errors with bounded backoff. A pre-existing incomplete target is reported as such, never overwritten. An explicit CDB path remains caller-owned.

## Error surface

The server maps the worker CLI onto stable codes instead of guessing:

- `worker_usage` (exit 2), `worker_rejected` / the worker's own `error.code` (exit 3),
  `worker_timeout` (exit 4), `worker_process` (exit 5), `worker_contract` (no JSON result);
- `invalid_request` for arguments rejected before spawning;
- `gpu_memory_unavailable` if the selected hardware adapter has less free video memory
  than the startup estimate (`detail.phase: "preflight"`), or Godot reports an empty
  viewport/failed texture readback (`"readback"`). Readback failure is not proof of
  exhaustion: memory can change between the failed draw and the observation, and
  exit code 74 alone is not classified as a memory fault.

GPU errors name the selected `adapterIndex` and `deviceName`, `pciBusId` when known,
`freeMiB`, `requiredMiB` and a bounded `processes` sample (executable name and PID
only; null means unavailable). The estimate adds known geometry and texture bytes
(or the pinned GLB size) to the capture allowance for resolution and MSAA. A stream
whose packages are not yet built reserves 1 GiB for its initial working set. This is
an estimate, not a reservation. Missing inventory, missing `nvidia-smi`, timeouts or
ambiguous adapters skip the startup check. The worker never switches devices or
stops other applications. Retry on the same adapter when memory is available.

A failed command returns `{ ok: false, code, summary, exitCode, detail }`; the session stays usable
unless the worker process itself died (`process_exited`), which the worker reports for its own session.

A failed `scene_start` or `scene_view` reports `cleanup.removed` if it allocated a private work
root. Export, asset-scan and preflight failures remove that root if doing so is safe, leaving the
caller-provided `out` and the shared frozen cache alone. If worker exit is uncertain, the error
reports why the root was retained.

To exercise the failed-export regression, set `BGS_SCENE_TEST_ROOT` to an existing private scratch
directory and run `npm test` (the fixture uses `python`, or `BGS_SCENE_TEST_PYTHON` if set). It uses
a temporary MCP fixture and does not launch xEdit or Godot.
