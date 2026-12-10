export interface StartupErrorRecord {
    level: string;
    at: string;
    summary: string;
    plugin: string | null;
    exception: string | null;
    plugins?: string[];
    lines?: string[];
}
export interface DialogSnapshot {
    at?: string;
    title: string;
    body: string;
    buttons: string[];
    disposition: "dismissed" | "dismiss_failed" | "blocking" | string;
    reason?: string;
    clickedButton?: string | null;
    hwnd?: string;
    class?: string;
}
export interface LatestSnapshot {
    at: string;
    watcherPid?: number;
    instance: string | null;
    root: string;
    pid: number;
    mo2StartedAtUtc?: string;
    mo2Running: boolean;
    mainWindowVisible: boolean;
    mainWindowTitle?: string;
    mainWindowEnabled?: boolean;
    dialogs: DialogSnapshot[];
    startupErrors: StartupErrorRecord[];
    logPath?: string;
    windowStartUtc?: string | null;
    state?: "starting" | "running" | "blocked_by_dialog" | "exited" | string;
}
export interface DialogEvent {
    event: string;
    at: string;
    pid?: number;
    instance?: string | null;
    root?: string;
    title?: string;
    body?: string;
    buttons?: string[];
    disposition?: string;
    clickedButton?: string | null;
    reason?: string;
    level?: string;
    recordAt?: string;
    summary?: string;
    plugin?: string | null;
    exception?: string | null;
    plugins?: string[];
    logPath?: string;
    windowStartUtc?: string | null;
}
/**
 * Where the watchdog keeps its state. Resolution order:
 *   1. BGS_MO2_DIALOGS_DIR (explicit; the watchdog honours the same variable)
 *   2. D:\RE\.dsh\tools\mo2-dialogs (team deployment on this machine)
 *   3. %LOCALAPPDATA%\bgs-mo2-dialogs
 */
export declare function dialogsStateDir(): string;
export declare function stateFiles(stateDir?: string): {
    events: string;
    watcherLog: string;
    heartbeat: string;
    stateDir: string;
};
/** Same slug as lib.ps1's Get-Mo2RootSlug: sha256 of the normalized lowercase root. */
export declare function rootSlug(root: string): string;
export declare function latestSnapshotPath(root: string, stateDir?: string): string;
export interface ReadLatestResult {
    available: boolean;
    path: string;
    snapshot: LatestSnapshot | null;
    ageSeconds: number | null;
    error?: string;
}
export declare function readLatestSnapshot(root: string, options?: {
    stateDir?: string;
    now?: Date;
}): Promise<ReadLatestResult>;
export interface WatcherLiveness {
    /** True when the watchdog heartbeat (or a fresh snapshot/event) says it is alive. */
    running: boolean;
    lastSnapshotAgeSeconds: number | null;
    lastEventAgeSeconds: number | null;
    heartbeatAgeSeconds: number | null;
    stateDir: string;
    hint?: string;
}
export interface ProbeDialog {
    title: string;
    body: string;
    buttons: string[];
    disposition: "dismiss" | "dismissed" | "dismiss_failed" | "blocking" | string;
    reason?: string;
    clickedButton?: string | null;
    recommendedButton?: string;
    hwnd?: string;
    class?: string;
    source?: string;
}
export interface ProbeResult {
    at?: string;
    mo2Running: boolean;
    root?: string;
    instance?: string | null;
    pid?: number;
    mainWindowVisible?: boolean;
    mainWindowTitle?: string;
    dialogs: ProbeDialog[];
    startupErrors?: StartupErrorRecord[];
    logPath?: string;
    windowStartUtc?: string | null;
}
export declare function probeScriptPath(): string;
type ProbeRunner = (args: string[]) => Promise<string>;
/** Test seam: replace the pwsh invocation with a fake. */
export declare function _setProbeRunnerForTests(runner: ProbeRunner | null): void;
export declare function runMo2Probe(root: string, opts?: {
    dismiss?: boolean;
    hwnd?: string;
}): Promise<ProbeResult>;
export declare function watcherLiveness(options?: {
    stateDir?: string;
    now?: Date;
}): Promise<WatcherLiveness>;
/** Last `limit` events for one instance root (fallback: BGS_MO2_DIALOGS_DIR). */
export declare function readDialogEvents(root: string, limit?: number, options?: {
    stateDir?: string;
}): Promise<DialogEvent[]>;
export type DiagnosticsSource = "watchdog" | "probe_fallback" | "watchdog_stale" | "unavailable";
export interface StartupErrorSummary {
    available: boolean;
    source: DiagnosticsSource;
    probe_used: boolean;
    mo2_running: boolean;
    pid: number | null;
    instance: string | null;
    main_window_visible: boolean;
    state: string | null;
    window_start_utc: string | null;
    log_path: string | null;
    snapshot_age_seconds: number | null;
    error_count: number;
    warning_count: number;
    records: StartupErrorRecord[];
    hint?: string;
}
export interface BlockingDialogsResult {
    available: boolean;
    probe_used: boolean;
    dialogs: DialogSnapshot[];
    main_window_visible: boolean;
    main_window_title: string | null;
    state: string | null;
    snapshot_age_seconds: number | null;
    hint?: string;
}
export interface StartupDiagnostics {
    startupErrors: StartupErrorSummary;
    blockingDialogs: BlockingDialogsResult;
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
export declare function readStartupDiagnostics(root: string, options?: {
    stateDir?: string;
    now?: Date;
    maxRecords?: number;
}): Promise<StartupDiagnostics>;
/** Startup-error view only (kept for callers that do not need the dialogs). */
export declare function readStartupErrors(root: string, options?: {
    stateDir?: string;
    now?: Date;
    maxRecords?: number;
}): Promise<StartupErrorSummary>;
/** Blocking-dialog view only. */
export declare function readBlockingDialogs(root: string, options?: {
    stateDir?: string;
    now?: Date;
}): Promise<BlockingDialogsResult>;
export {};
