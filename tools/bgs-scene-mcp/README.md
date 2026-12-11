# bgs-scene-mcp

MCP server for the BGS Godot scene worker (`tools/bgs-scene/scripts/bgs_scene_worker.py`).
One resident Godot worker per session; each tool addresses a session id.

## Tools

| Tool | Purpose |
|---|---|
| `scene_start({ package, camera?, width?, height?, msaa?, deviceName?, adapterIndex? })` | Stage and launch a worker for a finished CPU scene package (`scene.json`); returns `sessionId`. Blocks until the worker publishes ready (default 300 s). |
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
node tools/bgs-scene-mcp/scripts/release-smoke.mjs `
  --release C:\bgs\releases\candidate --out C:\bgs\smoke-evidence `
  --tes5-data 'C:\Games\Skyrim Special Edition\Data' --fo4-data 'C:\Games\Fallout 4\Data' `
  --xedit C:\bgs\tools\xEdit.exe --godot C:\bgs\tools\Godot.exe `
  --device-name 'NVIDIA GeForce RTX 4090' --adapter-index 0
```

The release tree supplies the launcher, both MCP servers, renderer scripts, exporter and terrain CLI; it must have its runtime dependencies installed and the worker's `bgs-archive` prerequisite available. `--python` overrides the Python executable. The smoke runs TES5 `000133C6`, FO4 `00001E44`, TES5 Riverwood and FO4 Commonwealth through `scene_view`. It checks native Stock read-only cell access, PNG scanlines, lights on the interior receipts, and populated near LAND, objects and textured LOD on the exterior receipts.

Pass `--tes5-ng-data <absolute Data path>` to include NG Riverwood. For the seventh release check, pass `--mo2-data <Classic Data> --mo2-root <MO2 install> --mo2-profile <active profile>`. Hold the Data and render slots. With an existing MO2, start the selected profile under the MO2 slot first; the test leaves it alone. Alternatively, supply `--mo2-owned-state <empty private directory>` with the host's canonical desktop launcher configured; xEdit launches the requested profile, and the smoke closes only that owned MO2 and checks profile restoration. The check uses the real `scene_start` cell route without resource arguments and verifies the first inline PNG. The TES5 owned-edit case starts a separate `stock-owned-edit` session with explicit consent, moves an inn chest by +100 X on a new in-memory patch, and compares two inline renders from the same camera. It requires xEdit contract 0.39 and never saves. `--starfield-data <absolute Data path>` adds the separate Starfield Stock `00000025` check without supplying a CDB or assets to `scene_view`. Use repeated `--case` flags for a targeted rerun (`--help` lists names). Each invocation creates its own xEdit registry, client scratch and scene work root; it does not reuse production state. The report records PNG hashes even without `--keep-images`. On confirmed shutdown it removes only its own scratch; if close cannot be proved, the command fails and reports the retained path instead of killing unidentified processes. Use `--profile-guard <absolute .py path>` on a host that protects profile-referenced artifacts. Registration in DSH still needs the independent configured-host smoke: this runner tests stdio release payloads, not overlay loading or namespace prefixes.

## Error surface

The server maps the worker CLI onto stable codes instead of guessing:

- `worker_usage` (exit 2), `worker_rejected` / the worker's own `error.code` (exit 3),
  `worker_timeout` (exit 4), `worker_process` (exit 5), `worker_contract` (no JSON result);
- `invalid_request` for arguments rejected before spawning.

A failed command returns `{ ok: false, code, summary, exitCode, detail }`; the session stays usable
unless the worker process itself died (`process_exited`), which the worker reports for its own session.

A failed `scene_start` or `scene_view` reports `cleanup.removed` if it allocated a private work
root. Export, asset-scan and preflight failures remove that root if doing so is safe, leaving the
caller-provided `out` and the shared frozen cache alone. If worker exit is uncertain, the error
reports why the root was retained.

To exercise the failed-export regression, set `BGS_SCENE_TEST_ROOT` to an existing private scratch
directory and run `npm test` (the fixture uses `python`, or `BGS_SCENE_TEST_PYTHON` if set). It uses
a temporary MCP fixture and does not launch xEdit or Godot.
