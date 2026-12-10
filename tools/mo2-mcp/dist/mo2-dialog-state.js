/**
 * MO2 startup-diagnostics state reader.
 *
 * The machine-level watchdog (`D:\RE\.dsh\tools\mo2-dialogs\watcher.ps1`, scheduled
 * task `DSH-Mo2DialogWatcher`) owns the act of looking at MO2: it enumerates every
 * `ModOrganizer.exe`'s visible top-level dialogs, records them, clicks
 * acknowledgement-only ones, and groups the E/W lines of the current run out of
 * `<root>\logs\mo_interface.log`.
 *
 * This module only READS what the watchdog recorded, so mo2_status reports the
 * same facts the machine acted on instead of a second, divergent implementation:
 *
 *   <stateDir>/events.jsonl          append-only event log (dialog + startup_error)
 *   <stateDir>/latest-<slug>.json    newest snapshot per instance root
 *   <stateDir>/watcher.log           watchdog's own activity log
 *
 * `slug` = first 12 hex chars of sha256(normalized lowercase instance root),
 * computed identically by `lib.ps1`'s Get-Mo2RootSlug.
 */
import { execFile } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync } from "node:fs";
import { readFile, stat } from "node:fs/promises";
import { promisify } from "node:util";
import { join } from "node:path";
/**
 * Where the watchdog keeps its state. Resolution order:
 *   1. BGS_MO2_DIALOGS_DIR (explicit; the watchdog honours the same variable)
 *   2. D:\RE\.dsh\tools\mo2-dialogs (team deployment on this machine)
 *   3. %LOCALAPPDATA%\bgs-mo2-dialogs
 */
export function dialogsStateDir() {
    const explicit = process.env.BGS_MO2_DIALOGS_DIR?.trim();
    if (explicit)
        return explicit;
    const teamDir = "D:\\RE\\.dsh\\tools\\mo2-dialogs";
    if (existsSync(teamDir))
        return teamDir;
    const local = process.env.LOCALAPPDATA?.trim();
    return join(local && local.length > 0 ? local : ".", "bgs-mo2-dialogs");
}
export function stateFiles(stateDir = dialogsStateDir()) {
    const state = join(stateDir, "state");
    return {
        events: join(state, "events.jsonl"),
        watcherLog: join(state, "watcher.log"),
        heartbeat: join(state, "heartbeat.json"),
        stateDir: state,
    };
}
/** Same slug as lib.ps1's Get-Mo2RootSlug: sha256 of the normalized lowercase root. */
export function rootSlug(root) {
    const normalized = root.replace(/\//g, "\\").replace(/\\+$/, "").toLowerCase();
    return createHash("sha256").update(normalized, "utf8").digest("hex").slice(0, 12);
}
export function latestSnapshotPath(root, stateDir = dialogsStateDir()) {
    return join(stateFiles(stateDir).stateDir, `latest-${rootSlug(root)}.json`);
}
export async function readLatestSnapshot(root, options = {}) {
    const path = latestSnapshotPath(root, options.stateDir);
    try {
        const [text, stats] = await Promise.all([readFile(path, "utf8"), stat(path)]);
        const snapshot = JSON.parse(text);
        const now = options.now ?? new Date();
        const ageSeconds = Math.max(0, Math.round((now.getTime() - stats.mtimeMs) / 1000));
        return { available: true, path, snapshot, ageSeconds };
    }
    catch (e) {
        const message = e instanceof Error ? e.message : String(e);
        return { available: false, path, snapshot: null, ageSeconds: null, error: message };
    }
}
const WATCHER_FRESH_SECONDS = 30;
const PROBE_FRESH_SECONDS = 20;
const execFileP = promisify(execFile);
export function probeScriptPath() {
    const explicit = process.env.BGS_MO2_DIALOG_PROBE?.trim();
    if (explicit)
        return explicit;
    return join(dialogsStateDir(), "probe.ps1");
}
const defaultProbeRunner = async (args) => {
    const { stdout } = await execFileP("pwsh", args, { timeout: 30_000, windowsHide: true });
    return stdout.toString();
};
let probeRunner = defaultProbeRunner;
/** Test seam: replace the pwsh invocation with a fake. */
export function _setProbeRunnerForTests(runner) {
    probeRunner = runner ?? defaultProbeRunner;
}
export async function runMo2Probe(root, opts = {}) {
    const script = probeScriptPath();
    if (!existsSync(script)) {
        throw new Error(`mo2_dialog_probe_missing: ${script} (set BGS_MO2_DIALOG_PROBE or install the team mo2-dialogs watchdog)`);
    }
    const args = ["-NoProfile", "-File", script, "-Root", root, "-Json"];
    if (opts.dismiss)
        args.push("-Dismiss");
    if (opts.hwnd)
        args.push("-OnlyHwnd", opts.hwnd);
    const raw = await probeRunner(args);
    const trimmed = raw.trim();
    if (!trimmed)
        throw new Error("mo2_dialog_probe_empty: probe returned no JSON");
    return JSON.parse(trimmed);
}
export async function watcherLiveness(options = {}) {
    const files = stateFiles(options.stateDir);
    const now = options.now ?? new Date();
    let lastSnapshotAgeSeconds = null;
    let lastEventAgeSeconds = null;
    const dirEntries = await readLatestFiles(files.stateDir).catch(() => []);
    for (const entry of dirEntries) {
        if (!entry.startsWith("latest-"))
            continue;
        try {
            const s = await stat(join(files.stateDir, entry));
            const age = Math.max(0, Math.round((now.getTime() - s.mtimeMs) / 1000));
            lastSnapshotAgeSeconds = lastSnapshotAgeSeconds === null ? age : Math.min(lastSnapshotAgeSeconds, age);
        }
        catch {
            // ignore
        }
    }
    try {
        const s = await stat(files.events);
        lastEventAgeSeconds = Math.max(0, Math.round((now.getTime() - s.mtimeMs) / 1000));
    }
    catch {
        lastEventAgeSeconds = null;
    }
    // The heartbeat is the authoritative "watchdog is alive" signal: with no MO2
    // running it still ticks every couple of seconds, while events/latest only move
    // when something happens.
    let heartbeatAgeSeconds = null;
    try {
        const hb = JSON.parse(await readFile(files.heartbeat, "utf8"));
        const at = hb.at ? Date.parse(hb.at) : NaN;
        if (!Number.isNaN(at))
            heartbeatAgeSeconds = Math.max(0, Math.round((now.getTime() - at) / 1000));
    }
    catch {
        heartbeatAgeSeconds = null;
    }
    const running = (heartbeatAgeSeconds !== null && heartbeatAgeSeconds <= WATCHER_FRESH_SECONDS) ||
        (lastSnapshotAgeSeconds !== null && lastSnapshotAgeSeconds <= WATCHER_FRESH_SECONDS) ||
        (lastEventAgeSeconds !== null && lastEventAgeSeconds <= WATCHER_FRESH_SECONDS);
    return {
        running,
        lastSnapshotAgeSeconds,
        lastEventAgeSeconds,
        heartbeatAgeSeconds,
        stateDir: files.stateDir,
        hint: running
            ? undefined
            : "no fresh MO2 watchdog snapshot; the machine-level watcher (scheduled task DSH-Mo2DialogWatcher) is probably not running - dialogs and startup errors may be missing",
    };
}
async function readLatestFiles(dir) {
    const { readdir } = await import("node:fs/promises");
    return readdir(dir);
}
/** Last `limit` events for one instance root (fallback: BGS_MO2_DIALOGS_DIR). */
export async function readDialogEvents(root, limit = 20, options = {}) {
    const files = stateFiles(options.stateDir);
    let text;
    try {
        text = await readFile(files.events, "utf8");
    }
    catch {
        return [];
    }
    const normalizedRoot = root.replace(/\//g, "\\").replace(/\\+$/, "").toLowerCase();
    const rows = [];
    for (const line of text.split(/\r?\n/)) {
        if (!line.trim())
            continue;
        try {
            const parsed = JSON.parse(line);
            if (!parsed.root)
                continue;
            const eventRoot = parsed.root.replace(/\//g, "\\").replace(/\\+$/, "").toLowerCase();
            if (eventRoot === normalizedRoot)
                rows.push(parsed);
        }
        catch {
            // A truncated last line (watcher mid-write) is not a failure.
        }
    }
    return rows.slice(-Math.max(1, limit));
}
function summarize(records, meta, maxRecords) {
    const bounded = records.slice(-maxRecords);
    return {
        available: meta.available,
        source: meta.source,
        probe_used: meta.probeUsed,
        mo2_running: meta.mo2Running,
        pid: meta.pid,
        instance: meta.instance,
        main_window_visible: meta.mainWindowVisible,
        state: meta.state,
        window_start_utc: meta.windowStartUtc,
        log_path: meta.logPath,
        snapshot_age_seconds: meta.snapshotAgeSeconds,
        error_count: bounded.filter((r) => r.level === "E").length,
        warning_count: bounded.filter((r) => r.level === "W").length,
        records: bounded,
        ...(meta.hint ? { hint: meta.hint } : {}),
    };
}
/**
 * Startup diagnostics for one instance root.
 *
 * Preferred source is the machine-level watchdog snapshot (it also dismisses
 * dialogs, so it is the single actor). When that snapshot is missing or stale —
 * watchdog not running, or it was restarted and has not ticked yet — this falls
 * back to a one-shot `probe.ps1` read so `mo2_status` cannot report yesterday's
 * dialogs as today's state.
 */
export async function readStartupDiagnostics(root, options = {}) {
    const maxRecords = options.maxRecords ?? 40;
    const latest = await readLatestSnapshot(root, options);
    const snapshot = latest.snapshot;
    const fresh = latest.available && latest.ageSeconds !== null && latest.ageSeconds <= PROBE_FRESH_SECONDS;
    const fromSnapshot = (source, probeUsed, hint) => {
        const snap = snapshot;
        return {
            startupErrors: summarize(snap.startupErrors ?? [], {
                available: true,
                source,
                probeUsed,
                mo2Running: !!snap.mo2Running,
                pid: snap.pid ?? null,
                instance: snap.instance ?? null,
                mainWindowVisible: !!snap.mainWindowVisible,
                state: snap.state ?? null,
                windowStartUtc: snap.windowStartUtc ?? null,
                logPath: snap.logPath ?? null,
                snapshotAgeSeconds: latest.ageSeconds,
                hint,
            }, maxRecords),
            blockingDialogs: {
                available: true,
                probe_used: probeUsed,
                dialogs: (snap.dialogs ?? []).filter((d) => d.disposition === "blocking" || d.disposition === "dismiss_failed"),
                main_window_visible: !!snap.mainWindowVisible,
                main_window_title: snap.mainWindowTitle ?? null,
                state: snap.state ?? null,
                snapshot_age_seconds: latest.ageSeconds,
                ...(hint ? { hint } : {}),
            },
        };
    };
    if (fresh)
        return fromSnapshot("watchdog", false);
    // Stale or absent: ask the machine directly.
    let probe = null;
    let probeError = null;
    try {
        probe = await runMo2Probe(root);
    }
    catch (e) {
        probeError = e instanceof Error ? e.message : String(e);
    }
    if (probe) {
        const hint = latest.available
            ? `watchdog snapshot was ${latest.ageSeconds}s old; read live from probe.ps1`
            : "no watchdog snapshot; read live from probe.ps1 (is the DSH-Mo2DialogWatcher task running?)";
        return {
            startupErrors: summarize(probe.startupErrors ?? [], {
                available: true,
                source: "probe_fallback",
                probeUsed: true,
                mo2Running: !!probe.mo2Running,
                pid: probe.pid ?? null,
                instance: probe.instance ?? null,
                mainWindowVisible: !!probe.mainWindowVisible,
                state: probe.mo2Running ? (probe.mainWindowVisible ? "running" : "starting") : "exited",
                windowStartUtc: probe.windowStartUtc ?? null,
                logPath: probe.logPath ?? null,
                snapshotAgeSeconds: latest.available ? latest.ageSeconds : null,
                hint,
            }, maxRecords),
            blockingDialogs: {
                available: true,
                probe_used: true,
                dialogs: (probe.dialogs ?? []).filter((d) => d.disposition === "blocking" || d.disposition === "dismiss_failed"),
                main_window_visible: !!probe.mainWindowVisible,
                main_window_title: probe.mainWindowTitle ?? null,
                state: probe.mo2Running ? (probe.mainWindowVisible ? "running" : "starting") : "exited",
                snapshot_age_seconds: latest.available ? latest.ageSeconds : null,
                hint,
            },
        };
    }
    // Probe unavailable too: report the snapshot we have, labelled as stale, so a
    // caller never mistakes it for current state.
    if (latest.available && snapshot) {
        return fromSnapshot("watchdog_stale", false, `watchdog snapshot is ${latest.ageSeconds}s old and probe.ps1 could not be run (${probeError ?? "unknown error"}); dialogs/errors may be stale`);
    }
    const empty = summarize([], {
        available: false,
        source: "unavailable",
        probeUsed: false,
        mo2Running: false,
        pid: null,
        instance: null,
        mainWindowVisible: false,
        state: null,
        windowStartUtc: null,
        logPath: null,
        snapshotAgeSeconds: null,
        hint: `no watchdog snapshot and probe.ps1 could not be run (${probeError ?? "unknown error"}); ` +
            "start the DSH-Mo2DialogWatcher task or call mo2-dialogs\\probe.ps1 directly",
    }, maxRecords);
    return {
        startupErrors: empty,
        blockingDialogs: {
            available: false,
            probe_used: false,
            dialogs: [],
            main_window_visible: false,
            main_window_title: null,
            state: null,
            snapshot_age_seconds: null,
            hint: empty.hint,
        },
    };
}
/** Startup-error view only (kept for callers that do not need the dialogs). */
export async function readStartupErrors(root, options = {}) {
    return (await readStartupDiagnostics(root, options)).startupErrors;
}
/** Blocking-dialog view only. */
export async function readBlockingDialogs(root, options = {}) {
    return (await readStartupDiagnostics(root, options)).blockingDialogs;
}
