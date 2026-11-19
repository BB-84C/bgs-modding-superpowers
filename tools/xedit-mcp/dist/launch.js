import { spawn } from "node:child_process";
import { setTimeout as sleep } from "node:timers/promises";
import { join } from "node:path";
import { tmpdir } from "node:os";
import { createPowershellAdapter } from "./daemon-adapter.js";
export async function waitForManagedProcessExit(opts) {
    const run = opts.run ?? runPwshCapture;
    const timeoutSeconds = Math.max(1, Math.ceil(opts.timeoutMs / 1_000));
    try {
        const waitOut = await run(opts.pwsh, [
            "-NoProfile",
            "-File",
            opts.clientScript,
            "process",
            "wait",
            "--xedit-pid",
            String(opts.pid),
            "--timeout-seconds",
            String(timeoutSeconds),
        ], opts.timeoutMs + 5_000);
        return /^status:\s*exited\s*$/im.test(waitOut);
    }
    catch {
        // A fast self-exit makes xedit-client's validated-live-process precheck
        // return nonzero. Distinguish that expected race from a real tool failure
        // by probing the managed PID identity read-only.
    }
    try {
        const probeOut = await run(opts.pwsh, managedProcessIdentityProbeArgs(opts.pid, opts.launcherPath), Math.min(5_000, Math.max(1_000, opts.timeoutMs)));
        const probe = JSON.parse(probeOut.trim());
        return probe.status === "absent" || probe.status === "reused";
    }
    catch {
        // Probe/tool failure is not evidence of process exit.
        return false;
    }
}
async function stopLaunchedPidBestEffort(pwsh, clientScript, pid) {
    try {
        await runPwshCapture(pwsh, [
            "-NoProfile",
            "-File",
            clientScript,
            "process",
            "stop",
            "--xedit-pid",
            String(pid),
        ]);
    }
    catch {
        /* best effort */
    }
}
/**
 * Launches the MO2-backed xEdit automation daemon via `xedit-client.ps1 process launch`
 * and waits for both daemon readiness AND plugins-loaded confirmation.
 *
 * Flag names verified against `tools/mo2-vfs-launcher/lib/xedit-client.launch.ps1`:
 *  - process launch: --launcher-path, --game-mode, --mo-profile
 *  - process wait:   --xedit-pid, --timeout-seconds
 *  - process stop:   --xedit-pid
 *
 * Plugin-load wait: `process launch` returns as soon as the daemon accepts a pipe
 * connection (system.describe ok), but xEdit may still be loading plugins. We poll
 * `files.list` here until either it reports a non-empty load order or the deadline
 * passes. A daemon that reports 0 plugins after the full budget is still returned —
 * the integration test can then surface that as a semantic failure.
 */
export async function launchDaemon(opts) {
    const pwsh = opts.pwshExe ?? "pwsh";
    const profile = opts.moProfile ?? "Default";
    const readyTimeoutMs = opts.readyTimeoutMs ?? 180_000;
    let pid;
    try {
        const launchArgs = [
            "-NoProfile",
            "-File",
            opts.clientScript,
            "process",
            "launch",
            "--launcher-path",
            opts.launcherPath,
            "--game-mode",
            opts.gameMode,
            "--mo-profile",
            profile,
        ];
        if (opts.moRoot) {
            launchArgs.push("--mo2-root", opts.moRoot);
        }
        if (opts.dataPath) {
            launchArgs.push("--data-path", opts.dataPath);
        }
        if (opts.pluginsFile) {
            launchArgs.push("--plugins-file", opts.pluginsFile);
        }
        if (opts.iKnowWhatImDoing) {
            // PS-side sentinel: "1" means "append -IKnowWhatImDoing to spawned xEdit
            // argv". Any other value (including absent) leaves consent OFF. See
            // xedit-client.launch.ps1 AllowedNames + the Invoke-XeditClientProcessLaunch
            // ArgumentList branch that mirrors the `-automation-serve` append pattern.
            launchArgs.push("--i-know-what-im-doing", "1");
        }
        if (opts.starfieldRedPill === false) {
            launchArgs.push("--no-starfield-redpill", "1");
        }
        const launchOut = await runPwshCapture(pwsh, launchArgs);
        pid = parseLaunchPid(launchOut);
        if (!pid) {
            throw new Error(`xedit-client process launch returned no pid: ${launchOut.slice(0, 600)}`);
        }
        const launchedPid = pid;
        // process launch has already consumed its own PowerShell readiness budget.
        // Start the independent verification budget only after launch returns a PID.
        const deadline = Date.now() + readyTimeoutMs;
        // Phase A: process wait until the daemon answers (or refuses with exited).
        let dwReady = false;
        let lastWaitErr;
        while (Date.now() < deadline) {
            try {
                const waitOut = await runPwshCapture(pwsh, [
                    "-NoProfile",
                    "-File",
                    opts.clientScript,
                    "process",
                    "wait",
                    "--xedit-pid",
                    String(launchedPid),
                    "--timeout-seconds",
                    "1",
                ]);
                if (!/^status:\s*exited\s*$/im.test(waitOut)) {
                    dwReady = true;
                    break;
                }
                lastWaitErr = new Error(`Daemon exited before readiness confirmation: ${waitOut.slice(0, 400)}`);
            }
            catch (err) {
                lastWaitErr = err;
            }
            await sleep(750);
        }
        if (!dwReady) {
            const detail = lastWaitErr instanceof Error ? ` Last error: ${lastWaitErr.message}` : "";
            throw new Error(`Daemon not ready within ${readyTimeoutMs} ms (pid=${launchedPid}).${detail}`);
        }
        const adapter = createPowershellAdapter({
            clientScript: opts.clientScript,
            pid: launchedPid,
            scratchDir: join(tmpdir(), "xedit-mcp-calls", String(launchedPid)),
            pwshExe: pwsh,
        });
        // Phase B: poll files.list until it reports a non-empty load order.
        // xEdit may serve the pipe before plugin load completes; this guards against the race.
        let lastFilesCount = 0;
        while (Date.now() < deadline) {
            try {
                const res = await adapter.call({ command: "files.list", args: {} });
                if (res.ok) {
                    const files = res.result.files;
                    if (Array.isArray(files)) {
                        lastFilesCount = files.length;
                        if (files.length > 0)
                            break;
                    }
                }
            }
            catch {
                /* swallow; we'll keep polling */
            }
            await sleep(1_500);
        }
        // Note: returns even if lastFilesCount is still 0 after the budget — the caller
        // sees an empty load order via xedit_session and the integration test fails the
        // appropriate assertion with the empty envelope captured as semantic-RED evidence.
        return {
            pid: launchedPid,
            adapter,
            waitForExit: (timeoutMs) => waitForManagedProcessExit({
                pwsh,
                clientScript: opts.clientScript,
                pid: launchedPid,
                launcherPath: opts.launcherPath,
                timeoutMs,
            }),
            stop: async () => {
                await stopLaunchedPidBestEffort(pwsh, opts.clientScript, launchedPid);
            },
        };
    }
    catch (err) {
        if (pid) {
            await stopLaunchedPidBestEffort(pwsh, opts.clientScript, pid);
        }
        throw err;
    }
}
function parseLaunchPid(output) {
    const trimmed = output.trim();
    if (trimmed.startsWith("{")) {
        const launchRes = JSON.parse(trimmed);
        if (!launchRes.ok && launchRes.ok !== undefined) {
            throw new Error(`xedit-client process launch refused: ${output.slice(0, 600)}`);
        }
        return normalizePid(launchRes.pid ?? launchRes.data?.pid ?? launchRes.result?.pid);
    }
    const textPid = /^xedit-pid:\s*(\d+)\s*$/im.exec(output)?.[1];
    return normalizePid(textPid);
}
function normalizePid(value) {
    if (typeof value === "number" && Number.isInteger(value) && value > 0)
        return value;
    if (typeof value === "string" && /^\d+$/.test(value)) {
        const parsed = Number.parseInt(value, 10);
        if (Number.isInteger(parsed) && parsed > 0)
            return parsed;
    }
    return undefined;
}
function managedProcessIdentityProbeArgs(pid, launcherPath) {
    const quotedPath = launcherPath.replace(/'/g, "''");
    const script = [
        "$ErrorActionPreference = 'Stop'",
        `$p = Get-Process -Id ${pid} -ErrorAction SilentlyContinue`,
        "if ($null -eq $p) { [pscustomobject]@{ status = 'absent' } | ConvertTo-Json -Compress; exit 0 }",
        "$actual = $p.Path",
        "if ([string]::IsNullOrWhiteSpace($actual)) { throw 'Managed process path unavailable' }",
        `$expected = [System.IO.Path]::GetFullPath('${quotedPath}')`,
        "$actual = [System.IO.Path]::GetFullPath($actual)",
        "$status = if ($actual.Equals($expected, [System.StringComparison]::OrdinalIgnoreCase)) { 'same' } else { 'reused' }",
        "[pscustomobject]@{ status = $status; executablePath = $actual } | ConvertTo-Json -Compress",
    ].join("; ");
    const encoded = Buffer.from(script, "utf16le").toString("base64");
    return ["-NoProfile", "-NonInteractive", "-EncodedCommand", encoded];
}
function runPwshCapture(pwsh, args, timeoutMs) {
    return new Promise((resolve, reject) => {
        const child = spawn(pwsh, args, { stdio: ["ignore", "pipe", "pipe"] });
        let stdout = "";
        let stderr = "";
        let settled = false;
        const timer = timeoutMs === undefined
            ? undefined
            : setTimeout(() => {
                if (settled)
                    return;
                settled = true;
                child.kill();
                reject(new Error(`PowerShell command timed out after ${timeoutMs} ms`));
            }, timeoutMs);
        const finish = (callback, value) => {
            if (settled)
                return;
            settled = true;
            if (timer)
                clearTimeout(timer);
            callback(value);
        };
        child.stdout.on("data", (d) => (stdout += d.toString()));
        child.stderr.on("data", (d) => (stderr += d.toString()));
        child.on("error", (error) => finish(reject, error));
        child.on("close", (code) => {
            if (code === 0) {
                finish(resolve, stdout);
                return;
            }
            const tail = (s) => s.trim().slice(-500);
            finish(reject, new Error(`xedit-client exited ${code}.\n` +
                (stderr ? `[stderr] ${tail(stderr)}\n` : "") +
                (stdout ? `[stdout] ${tail(stdout)}\n` : "")));
        });
    });
}
//# sourceMappingURL=launch.js.map