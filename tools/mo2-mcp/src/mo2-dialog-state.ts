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
import { createHash } from "node:crypto";
import { existsSync } from "node:fs";
import { readFile, stat } from "node:fs/promises";
import { join } from "node:path";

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
export function dialogsStateDir(): string {
  const explicit = process.env.BGS_MO2_DIALOGS_DIR?.trim();
  if (explicit) return explicit;
  const teamDir = "D:\\RE\\.dsh\\tools\\mo2-dialogs";
  if (existsSync(teamDir)) return teamDir;
  const local = process.env.LOCALAPPDATA?.trim();
  return join(local && local.length > 0 ? local : ".", "bgs-mo2-dialogs");
}

export function stateFiles(stateDir = dialogsStateDir()): {
  events: string;
  watcherLog: string;
  stateDir: string;
} {
  const state = join(stateDir, "state");
  return {
    events: join(state, "events.jsonl"),
    watcherLog: join(state, "watcher.log"),
    stateDir: state,
  };
}

/** Same slug as lib.ps1's Get-Mo2RootSlug: sha256 of the normalized lowercase root. */
export function rootSlug(root: string): string {
  const normalized = root.replace(/\//g, "\\").replace(/\\+$/, "").toLowerCase();
  return createHash("sha256").update(normalized, "utf8").digest("hex").slice(0, 12);
}

export function latestSnapshotPath(root: string, stateDir = dialogsStateDir()): string {
  return join(stateFiles(stateDir).stateDir, `latest-${rootSlug(root)}.json`);
}

export interface ReadLatestResult {
  available: boolean;
  path: string;
  snapshot: LatestSnapshot | null;
  ageSeconds: number | null;
  error?: string;
}

export async function readLatestSnapshot(
  root: string,
  options: { stateDir?: string; now?: Date } = {},
): Promise<ReadLatestResult> {
  const path = latestSnapshotPath(root, options.stateDir);
  try {
    const [text, stats] = await Promise.all([readFile(path, "utf8"), stat(path)]);
    const snapshot = JSON.parse(text) as LatestSnapshot;
    const now = options.now ?? new Date();
    const ageSeconds = Math.max(0, Math.round((now.getTime() - stats.mtimeMs) / 1000));
    return { available: true, path, snapshot, ageSeconds };
  } catch (e) {
    const message = e instanceof Error ? e.message : String(e);
    return { available: false, path, snapshot: null, ageSeconds: null, error: message };
  }
}

export interface WatcherLiveness {
  /** True when a snapshot/log was written recently enough to trust it. */
  running: boolean;
  lastSnapshotAgeSeconds: number | null;
  lastEventAgeSeconds: number | null;
  stateDir: string;
  hint?: string;
}

const WATCHER_FRESH_SECONDS = 30;

export async function watcherLiveness(options: {
  stateDir?: string;
  now?: Date;
} = {}): Promise<WatcherLiveness> {
  const files = stateFiles(options.stateDir);
  const now = options.now ?? new Date();
  let lastSnapshotAgeSeconds: number | null = null;
  let lastEventAgeSeconds: number | null = null;
  const dirEntries = await readLatestFiles(files.stateDir).catch(() => [] as string[]);
  for (const entry of dirEntries) {
    if (!entry.startsWith("latest-")) continue;
    try {
      const s = await stat(join(files.stateDir, entry));
      const age = Math.max(0, Math.round((now.getTime() - s.mtimeMs) / 1000));
      lastSnapshotAgeSeconds = lastSnapshotAgeSeconds === null ? age : Math.min(lastSnapshotAgeSeconds, age);
    } catch {
      // ignore
    }
  }
  try {
    const s = await stat(files.events);
    lastEventAgeSeconds = Math.max(0, Math.round((now.getTime() - s.mtimeMs) / 1000));
  } catch {
    lastEventAgeSeconds = null;
  }
  const running =
    (lastSnapshotAgeSeconds !== null && lastSnapshotAgeSeconds <= WATCHER_FRESH_SECONDS) ||
    (lastEventAgeSeconds !== null && lastEventAgeSeconds <= WATCHER_FRESH_SECONDS);
  return {
    running,
    lastSnapshotAgeSeconds,
    lastEventAgeSeconds,
    stateDir: files.stateDir,
    hint: running
      ? undefined
      : "no fresh MO2 watchdog snapshot; the machine-level watcher (scheduled task DSH-Mo2DialogWatcher) is probably not running - dialogs and startup errors may be missing",
  };
}

async function readLatestFiles(dir: string): Promise<string[]> {
  const { readdir } = await import("node:fs/promises");
  return readdir(dir);
}

/** Last `limit` events for one instance root (fallback: BGS_MO2_DIALOGS_DIR). */
export async function readDialogEvents(
  root: string,
  limit = 20,
  options: { stateDir?: string } = {},
): Promise<DialogEvent[]> {
  const files = stateFiles(options.stateDir);
  let text: string;
  try {
    text = await readFile(files.events, "utf8");
  } catch {
    return [];
  }
  const normalizedRoot = root.replace(/\//g, "\\").replace(/\\+$/, "").toLowerCase();
  const rows: DialogEvent[] = [];
  for (const line of text.split(/\r?\n/)) {
    if (!line.trim()) continue;
    try {
      const parsed = JSON.parse(line) as DialogEvent;
      if (!parsed.root) continue;
      const eventRoot = parsed.root.replace(/\//g, "\\").replace(/\\+$/, "").toLowerCase();
      if (eventRoot === normalizedRoot) rows.push(parsed);
    } catch {
      // A truncated last line (watcher mid-write) is not a failure.
    }
  }
  return rows.slice(-Math.max(1, limit));
}

export interface StartupErrorSummary {
  available: boolean;
  source: "watchdog" | "unavailable";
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

/** Shaped view of the watchdog's startup-error records for mo2_status. */
export async function readStartupErrors(
  root: string,
  options: { stateDir?: string; now?: Date; maxRecords?: number } = {},
): Promise<StartupErrorSummary> {
  const latest = await readLatestSnapshot(root, options);
  const maxRecords = options.maxRecords ?? 40;
  if (!latest.available || !latest.snapshot) {
    return {
      available: false,
      source: "unavailable",
      mo2_running: false,
      pid: null,
      instance: null,
      main_window_visible: false,
      state: null,
      window_start_utc: null,
      log_path: null,
      snapshot_age_seconds: null,
      error_count: 0,
      warning_count: 0,
      records: [],
      hint:
        "no watchdog snapshot for this instance; the machine-level MO2 watcher (scheduled task DSH-Mo2DialogWatcher) has not recorded a run - start it, or call mo2-dialogs\\probe.ps1 for a one-shot read",
    };
  }
  const records = (latest.snapshot.startupErrors ?? []).slice(-maxRecords);
  const errorCount = records.filter((r) => r.level === "E").length;
  const warningCount = records.filter((r) => r.level === "W").length;
  return {
    available: true,
    source: "watchdog",
    mo2_running: !!latest.snapshot.mo2Running,
    pid: latest.snapshot.pid ?? null,
    instance: latest.snapshot.instance ?? null,
    main_window_visible: !!latest.snapshot.mainWindowVisible,
    state: latest.snapshot.state ?? null,
    window_start_utc: latest.snapshot.windowStartUtc ?? null,
    log_path: latest.snapshot.logPath ?? null,
    snapshot_age_seconds: latest.ageSeconds,
    error_count: errorCount,
    warning_count: warningCount,
    records,
  };
}

export interface BlockingDialogsResult {
  available: boolean;
  dialogs: DialogSnapshot[];
  main_window_visible: boolean;
  main_window_title: string | null;
  state: string | null;
  snapshot_age_seconds: number | null;
  hint?: string;
}

/** Blocking (never auto-clicked) dialogs currently recorded for the instance. */
export async function readBlockingDialogs(
  root: string,
  options: { stateDir?: string; now?: Date } = {},
): Promise<BlockingDialogsResult> {
  const latest = await readLatestSnapshot(root, options);
  if (!latest.available || !latest.snapshot) {
    return {
      available: false,
      dialogs: [],
      main_window_visible: false,
      main_window_title: null,
      state: null,
      snapshot_age_seconds: null,
      hint: "no watchdog snapshot for this instance (see startupErrors.hint)",
    };
  }
  const dialogs = (latest.snapshot.dialogs ?? []).filter(
    (d) => d.disposition === "blocking" || d.disposition === "dismiss_failed",
  );
  return {
    available: true,
    dialogs,
    main_window_visible: !!latest.snapshot.mainWindowVisible,
    main_window_title: latest.snapshot.mainWindowTitle ?? null,
    state: latest.snapshot.state ?? null,
    snapshot_age_seconds: latest.ageSeconds,
  };
}
