# mo2-vfs-launcher

`mo2-vfs-launcher` is a small wrapper around `mo2-vfs-launcher.ps1` for launching a caller-provided target inside an already-established MO2/usvfs context.

The launcher is a control-plane launch consumer: it shapes launcher-specific target state, but broker-backed transport owns process start and wait behavior when the control-plane launch family is available.

`mo2-vfs-probe.ps1` is a read-only helper that emits one-line JSON showing whether a caller-provided path and `%LOCALAPPDATA%\Fallout4\plugins.txt` are visible from the current process context. It can also persist that same compact JSON payload to `--result-path` when a live harness needs evidence without depending on transport stdout capture.

## Contract

- `--target-path` is the required target path to the script or executable that should run inside the MO2 VFS context.
- `--target-arg` can be repeated to forward arguments to the target path in order.
- `--env` supports environment injection with `NAME=value` entries that are applied to the launched target process.
- The launcher preserves its caller environment when handing off to the broker transport, and repeated `--env` entries override inherited values by name.
- Runtime mode defaults to broker-backed launch. Passing `--transport-mode direct-child` makes the launcher skip the broker and start the target directly inside the already-established MO2/usvfs context.
- `--session-id` and `--state-file` are required so the launcher can write its consumer-facing JSON state file for orchestration and evidence capture.
- `--wait-mode` controls wait mode and supports `spawned` and `exit`.
- `--transport-mode` controls whether the launcher re-enters the broker (`broker`, default) or launches the child directly from the current MO2/usvfs context (`direct-child`).
- Failure behavior is fail-closed: invalid input, timeouts, and non-zero target exits writes a failed state to the state file and return a non-zero exit code.

## Generic programmable launcher usage (not the xEdit MCP default)

PowerShell:

```powershell
pwsh -NoProfile -File .\tools\mo2-vfs-launcher\mo2-vfs-launcher.ps1 \
  --target-path .\tools\mo2-vfs-launcher\some-target.ps1 \
  --session-id session-001 \
  --state-file .\.artifacts\mo2-vfs-launcher\session-001.json \
  --wait-mode exit \
  --env FOO=bar \
  --target-arg first
```

CMD wrapper:

```bat
tools\mo2-vfs-launcher\mo2-vfs-launcher.cmd --target-path tools\mo2-vfs-launcher\some-target.ps1 --session-id session-001 --state-file .artifacts\mo2-vfs-launcher\session-001.json --wait-mode spawned
```

MO2 handoff pattern:

```powershell
& "<MO2_Root>\ModOrganizer.exe" -p "<ProfileName>" run -e OpenCodeVfsLauncher -a "--target-path <plugin-root>\tools\mo2-vfs-launcher\some-target.ps1 --session-id session-001 --state-file <state-dir>\session-001.json --wait-mode exit"
```

The MO2 `run -e OpenCodeVfsLauncher` pattern is a launcher bootstrap entrypoint, not the long-term transport architecture center. Once the launcher is running inside the MO2/usvfs context, it hands target execution off to the control-plane launch abstraction, preserving caller-provided environment variables generically, and then publishes launcher-shaped state back through `--state-file`.

The generic `OpenCodeVfsLauncher` path can still use `--transport-mode direct-child` for non-MCP tools and legacy probes inside an already-established MO2/usvfs context. It is not the xEdit MCP startup path or an automatic fallback for that path.

Probe usage:

```powershell
pwsh -NoProfile -File .\tools\mo2-vfs-launcher\mo2-vfs-probe.ps1 --path .\tools\mo2-vfs-launcher\some-target.ps1 --result-path .\probe-result.json
```

## Canonical desktop profile startup (Windows hosts)

To enable managed cold start, configure **both** the MO2 MCP and xEdit MCP processes with:

- `BGS_MO2_DESKTOP_LAUNCHER`: absolute path to the host's canonical `mo2-launch.ps1`. This host adapter owns the approved root-to-shortcut mapping and Explorer dispatch; its `live-slot.py` must be beside it. The product never invents a shortcut or starts `ModOrganizer.exe` directly.
- `BGS_MO2_PROFILE_STATE_DIR`: existing private writable directory for per-launch receipts and the selected-profile recovery journal. Retain the journal while its lease is active.

`mo2_switch_profile` uses plan/apply and requires an allowed profile and the machine-wide MO2 slot. `restore_on_exit` defaults to `true`; set it to `false` in the plan to retain the new selection after a successful, broker-verified start. Stop dependent tools before closing MO2 normally. Do not release the supervisor's slot explicitly: it releases after the old `selected_profile` bytes have been restored. If a modal blocks normal close, a failed start reports restoration pending until the owned MO2 exits. No dialog choice is accepted and the INI is not patched while MO2 is running.

For `xedit_start({ launchMode: "mo2", moRoot, moProfile, gameMode, launcherPath, dataPath })`, the same managed path starts a stopped MO2 instance and uses `moProfile` as its `selected_profile`. After `xedit_stop`, close the MO2 window normally to restore the previous selection. An existing organizer on the requested profile is borrowed, not restarted or closed. If another target is running, first close it or use the separate profile switch tool. Without host configuration, xEdit can still borrow a matching organizer through its broker; it never spawns MO2 directly.

## xEdit outer client

`xedit-client.ps1` lives beside the generic launcher and provides the MO2-facing client for native xEdit automation. The generic launcher remains tool-agnostic; xEdit-specific process and request logic belongs in the neighboring outer-client layer.

The bundled xEdit MCP uses the outer client to submit the native xEdit executable
to `launch.start` with the original argument array and working directory,
`required_backend=organizer`, `expected_profile=<requested profile>` and empty
environment overrides. Nonempty session overrides are rejected; the client does
not fall back to PowerShell in the VFS or a host-shell launch.

The native organizer receipt supplies the integer PID, `result.artifacts.backend`
and the observed `result.artifacts.profile`. The client validates these before
the existing automation-readiness check. Its existing output includes
`mo2-launch-runner: NativeOrganizer`, `mo2-launch-backend: organizer`,
`mo2-launch-id`, request/response artifact paths, and `xedit-pid`. Actual profile
is read from the response artifact, not a separate CLI profile tag.

Wrapper/state artifacts are **not applicable** to this MCP path: no
`mo2-launch-wrapper.ps1`, `mo2-launch-state.json` or `mo2-launch-state-file` output
is produced or awaited. The generic launcher's `--state-file` contract above
remains available for its separate non-MCP uses. Request/response artifact writes
are best effort; diagnostic write failures do not replace the launch outcome.
