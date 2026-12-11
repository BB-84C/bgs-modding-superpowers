/**
 * Close owned daemons left behind by an earlier MCP process and drop their stale
 * session records. Safe to call on every start.
 *
 * A session record names the MCP host that published it. Several MCP hosts share one
 * registry (a DSH session plus a probe, two DSH sessions, a scene MCP sibling), so a
 * host must only ever reclaim what an *earlier, now dead* host left behind: reclaiming
 * a live host's session would kill the daemon out from under a working agent. Liveness
 * is the pid plus the published start time — a reused pid must not read as the same
 * host — and anything that cannot be proven gone is left alone.
 */
import { spawn, spawnSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

import { forgetXeditSession, listXeditSessions, readXeditSession, registryRoot, type XeditSessionRecord } from "./session-registry.js";
import { isPidAlive } from "./runtime.js";

/** Tolerated difference between a recorded host start time and the observed one. */
const HOST_START_TOLERANCE_MS = 5_000;

export interface OwnedReceipt {
  path: string;
  sessionId: string;
  ownerToken: string;
  pid: number;
  dataPath?: string;
  executablePath?: string;
  nativeMode?: string;
  createdUtcTicks?: string;
  launchId?: string;
  mutationConsent?: boolean;
  ready?: boolean;
}

export interface ReclaimOutcome {
  closed: Array<{ sessionId: string; pid: number }>;
  staleRecords: string[];
  leftAlone: Array<{ sessionId: string; pid: number; reason: string }>;
  failed: Array<{ sessionId: string; pid?: number; reason: string }>;
}

export interface ReclaimDependencies {
  /** Observed start time of another pid, or undefined when it cannot be read. */
  observedStartMs?: (pid: number) => number | undefined;
}

/** `Get-Process` answers the start time of a pid this process does not own. */
function observedProcessStartMs(pid: number): number | undefined {
  try {
    const done = spawnSync("pwsh", ["-NoProfile", "-NonInteractive", "-Command",
      `$p = Get-Process -Id ${pid} -ErrorAction Stop; `
      + `$p.StartTime.ToUniversalTime().ToString('o')`],
      { encoding: "utf8", windowsHide: true, timeout: 8_000 });
    if (done.status !== 0 || !done.stdout) return undefined;
    const started = Date.parse(String(done.stdout).trim());
    return Number.isFinite(started) ? started : undefined;
  } catch {
    return undefined;
  }
}

/**
 * Whether the MCP host that published `record` is still running.
 *
 * Alive pid + matching recorded start time => alive. Alive pid with a *different*
 * start time => the number was reused, so the owner is gone. Nothing recorded, or a
 * start time that cannot be read, => treat as alive: refusing to reclaim is cheap,
 * killing a working session is not.
 */
export function hostStillAlive(record: { hostPid?: number; hostStartedAt?: number },
  deps: ReclaimDependencies = {}): boolean {
  if (typeof record.hostPid !== "number" || record.hostPid <= 0) return false;
  if (!isPidAlive(record.hostPid)) return false;
  if (typeof record.hostStartedAt !== "number" || !Number.isFinite(record.hostStartedAt)) return true;
  const observed = (deps.observedStartMs ?? observedProcessStartMs)(record.hostPid);
  if (observed === undefined) return true;
  return Math.abs(observed - record.hostStartedAt) <= HOST_START_TOLERANCE_MS;
}

export function staleDaemonReason(record: Pick<XeditSessionRecord, "daemonPid" | "createdUtcTicks" | "readySince">,
  alive = isPidAlive, started = observedProcessStartMs): "process_exited" | "pid_reused" | undefined {
  if (!Number.isSafeInteger(record.daemonPid) || record.daemonPid <= 0) return undefined;
  if (!alive(record.daemonPid)) return "process_exited";
  const actual = started(record.daemonPid);
  if (actual === undefined) return undefined;
  const ticks = record.createdUtcTicks;
  // PowerShell returns ISO millisecond precision. Do not round FILETIME/.NET
  // ticks via a JS number before subtracting the epoch.
  const mismatch = ticks && /^\d{18}$/.test(ticks)
    ? Math.abs(actual - Number((BigInt(ticks) - 621355968000000000n) / 10000n)) > 1
    : actual > record.readySince + 5_000;
  return mismatch ? "pid_reused" : undefined;
}

/** Registry-only sweep. In particular, do not touch the process that reused a
 * PID, the owned client receipt, or any plugin output/pending-save directory. */
export function sweepStaleXeditSessions(env = process.env, alive = isPidAlive, started = observedProcessStartMs) {
  return listXeditSessions(env).flatMap(record => {
    const reason = staleDaemonReason(record, alive, started);
    if (!reason) return [];
    const current = readXeditSession(record.sessionId, env);
    if (!current || JSON.stringify(current) !== JSON.stringify(record)) return [];
    forgetXeditSession(record.sessionId, env);
    return [{ id: record.sessionId, status: "stale" as const, pid: record.daemonPid, reason,
      registryRemoved: !readXeditSession(record.sessionId, env) }];
  });
}

export function clientSessionRoot(env: NodeJS.ProcessEnv = process.env): string {
  const configured = env.BGS_XEDIT_CLIENT_SESSION_ROOT?.trim();
  return configured && configured.length > 0 ? configured : join(tmpdir(), "xedit-client-sessions");
}

/** Every readable owned receipt under the client session root. */
export function readOwnedReceipts(env: NodeJS.ProcessEnv = process.env): OwnedReceipt[] {
  const root = clientSessionRoot(env);
  if (!existsSync(root)) return [];
  const receipts: OwnedReceipt[] = [];
  for (const entry of readdirSync(root, { withFileTypes: true })) {
    if (!entry.isDirectory()) continue;
    const path = join(root, entry.name, "owner-lifecycle.json");
    if (!existsSync(path)) continue;
    try {
      const value = JSON.parse(readFileSync(path, "utf8")) as Partial<OwnedReceipt>;
      if (typeof value.sessionId !== "string" || typeof value.ownerToken !== "string" || typeof value.pid !== "number") continue;
      receipts.push({ ...value as OwnedReceipt, path });
    } catch {
      // An unreadable receipt proves nothing; skip it rather than guess.
    }
  }
  return receipts;
}

function closeOwned(receipt: OwnedReceipt, env: NodeJS.ProcessEnv): Promise<{ code: number; stdout: string; stderr: string }> {
  const script = env.BGS_XEDIT_CLIENT_SCRIPT?.trim();
  if (!script || !existsSync(script)) return Promise.resolve({ code: -1, stdout: "", stderr: "no BGS_XEDIT_CLIENT_SCRIPT configured" });
  return new Promise((resolve) => {
    const child = spawn("pwsh", ["-NoProfile", "-NonInteractive", "-File", script, "process", "close-owned",
      "--owner-token", receipt.ownerToken, "--session-id", receipt.sessionId, "--timeout-seconds", "20"], { windowsHide: true });
    let stdout = "";
    let stderr = "";
    const timer = setTimeout(() => { child.kill(); resolve({ code: -2, stdout, stderr: `${stderr}close-owned timed out` }); }, 60_000);
    child.stdout.setEncoding("utf8");
    child.stderr.setEncoding("utf8");
    child.stdout.on("data", (chunk) => { stdout += chunk; });
    child.stderr.on("data", (chunk) => { stderr += chunk; });
    child.on("error", (error) => { clearTimeout(timer); resolve({ code: -3, stdout, stderr: String(error) }); });
    child.on("close", (code) => { clearTimeout(timer); resolve({ code: code ?? -1, stdout, stderr }); });
  });
}

function logReclaim(outcome: ReclaimOutcome, env: NodeJS.ProcessEnv): void {
  const lines = [
    `${new Date().toISOString()} hostPid=${process.pid}`,
    ...outcome.closed.map((row) => `closed ${row.sessionId} pid=${row.pid}`),
    ...outcome.staleRecords.map((id) => `stale-record ${id}`),
    ...outcome.leftAlone.map((row) => `left-alone ${row.sessionId} pid=${row.pid} ${row.reason}`),
    ...outcome.failed.map((row) => `failed ${row.sessionId} ${row.reason}`),
    "",
  ];
  try {
    writeFileSync(join(registryRoot(env), "reclaim.log"), lines.join("\n"), { encoding: "utf8" });
  } catch {
    // Diagnostics only.
  }
}

/**
 * Close owned daemons left behind by an earlier MCP process and drop their stale
 * session records. Safe to call on every start: nothing is touched unless a receipt
 * pins the pid and the pid is still alive.
 */
export async function reclaimOrphanedOwnedDaemons(env: NodeJS.ProcessEnv = process.env,
  deps: ReclaimDependencies = {}): Promise<ReclaimOutcome> {
  const outcome: ReclaimOutcome = { closed: [], staleRecords: [], leftAlone: [], failed: [] };
  const receipts = readOwnedReceipts(env);
  const byPid = new Map<number, OwnedReceipt>();
  for (const receipt of receipts) byPid.set(receipt.pid, receipt);

  for (const record of listXeditSessions(env)) {
    if (record.hostPid === process.pid) continue;
    // Another MCP host published this session. Its owner keeps it alive (and an agent may
    // be using it right now), so it is not ours to close, forget or judge -- only a host
    // that is provably gone leaves an orphan behind.
    if (hostStillAlive(record, deps)) {
      outcome.leftAlone.push({ sessionId: record.sessionId, pid: record.daemonPid,
        reason: `owned by live MCP host ${record.hostPid}` });
      continue;
    }
    if (staleDaemonReason(record, isPidAlive, deps.observedStartMs ?? observedProcessStartMs)) {
      forgetXeditSession(record.sessionId, env);
      outcome.staleRecords.push(record.sessionId);
      continue;
    }
    const owned = record.launchMode === "stock-read-only" || record.launchMode === "stock-owned-edit";
    if (!owned) {
      // An MO2-launched editor's lifetime belongs to MO2; reclaiming it is not ours.
      outcome.leftAlone.push({ sessionId: record.sessionId, pid: record.daemonPid, reason: "not an owned-stock session" });
      continue;
    }
    const receipt = byPid.get(record.daemonPid);
    if (!receipt) {
      // The record is alive but the token is gone: we cannot prove ownership of the
      // pipe, so do not touch the process; just stop advertising a dead session id.
      forgetXeditSession(record.sessionId, env);
      outcome.leftAlone.push({ sessionId: record.sessionId, pid: record.daemonPid, reason: "no owned receipt for this pid" });
      continue;
    }
    const result = await closeOwned(receipt, env);
    if (result.code === 0 && !isPidAlive(record.daemonPid)) {
      forgetXeditSession(record.sessionId, env);
      outcome.closed.push({ sessionId: record.sessionId, pid: record.daemonPid });
    } else {
      outcome.failed.push({
        sessionId: record.sessionId,
        pid: record.daemonPid,
        reason: `close-owned exit ${result.code}: ${(result.stderr || result.stdout).trim().slice(-200)}`,
      });
    }
  }
  logReclaim(outcome, env);
  return outcome;
}
