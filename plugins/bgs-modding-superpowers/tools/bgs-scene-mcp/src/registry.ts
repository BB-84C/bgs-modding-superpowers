import { spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readdirSync, readFileSync, realpathSync, rmSync, statSync, unlinkSync, writeFileSync } from "node:fs";
import { isAbsolute, join, relative, sep } from "node:path";

import { isPidAlive } from "./zero-config.js";

/**
 * On-disk registry of scene worker sessions.
 *
 * Why it exists: a worker is a resident process that survives the MCP that started
 * it (an MCP restart, a crashed host, a reloaded plugin). Without a record it is an
 * anonymous process holding a GPU and a work directory — the second user trial left
 * one alive and 200+ MB of frames behind. The record lets the next MCP process
 * re-attach the same `sc_...` session, or reclaim a session whose worker and host
 * are both gone.
 */
export interface SceneSessionRecord {
  schema: "bgs-scene-session/v1";
  id: string;
  workRoot: string;
  sessionDir: string;
  scenePath: string;
  /** Resident worker pid as the CLI reported it (null when the CLI did not say). */
  workerPid: number | null;
  workerStartedMs?: number;
  /** MCP process that created the record; adoption only happens once this is dead. */
  hostPid: number;
  startedAt: string;
  deviceName: string;
  captureSize: [number, number] | null;
  xeditSession?: string;
  game?: string;
  xeditPid?: number;
  xeditSource?: string;
  trackedRecords?: string[];
  /** Directory the caller asked captured PNGs to be copied to, when it named one. */
  outDir?: string;
  /** False for a finite exterior job (no resident worker to adopt). */
  resident?: boolean;
  closeReason?: "idle_timeout" | "parent_exited";
}

/** Reconcile only a matching terminal receipt, and only after the worker is gone. */
export function observeSceneSessionClose(record: SceneSessionRecord, alive = isPidAlive): SceneSessionRecord {
  if (record.closeReason || record.resident === false || record.workerPid === null || alive(record.workerPid)) return record;
  try {
    const path = join(record.sessionDir, "worker", "closed.json");
    const info = statSync(path);
    if (!info.isFile() || info.size > 65536) return record;
    const receipt = JSON.parse(readFileSync(path, "utf8"));
    if (receipt.schema === "bgs-scene-godot-closed/v1" && receipt.session_id === record.id && receipt.ok === true
        && (receipt.reason === "idle_timeout" || receipt.reason === "parent_exited")) {
      return { ...record, closeReason: receipt.reason };
    }
  } catch { /* Worker may still be publishing or an old record may have no receipt. */ }
  return record;
}

export const sceneRegistryDir = (workRoot: string): string => join(workRoot, "sessions");

export function writeSceneSessionRecord(workRoot: string, record: SceneSessionRecord): boolean {
  try {
    const dir = sceneRegistryDir(workRoot);
    mkdirSync(dir, { recursive: true });
    writeFileSync(join(dir, `${record.id}.json`), JSON.stringify(record, null, 2), "utf8");
    return true;
  } catch {
    // The registry is advisory: a failed write must not fail the session itself.
    return false;
  }
}

export function deleteSceneSessionRecord(workRoot: string, id: string): boolean {
  try {
    unlinkSync(join(sceneRegistryDir(workRoot), `${id}.json`));
    return true;
  } catch {
    return false;
  }
}

function parseRecord(value: unknown): SceneSessionRecord | undefined {
  if (!value || typeof value !== "object" || Array.isArray(value)) return undefined;
  const row = value as Record<string, unknown>;
  if (row.schema !== "bgs-scene-session/v1") return undefined;
  if (typeof row.id !== "string" || !/^sc_[0-9a-f]+$/.test(row.id)) return undefined;
  if (typeof row.workRoot !== "string" || typeof row.sessionDir !== "string") return undefined;
  if (typeof row.scenePath !== "string" || typeof row.startedAt !== "string") return undefined;
  if (typeof row.hostPid !== "number" || !Number.isInteger(row.hostPid) || row.hostPid <= 0) return undefined;
  return {
    schema: "bgs-scene-session/v1",
    id: row.id,
    workRoot: row.workRoot,
    sessionDir: row.sessionDir,
    scenePath: row.scenePath,
    workerPid: typeof row.workerPid === "number" && Number.isInteger(row.workerPid) && row.workerPid > 0 ? row.workerPid : null,
    ...(typeof row.workerStartedMs === "number" && Number.isFinite(row.workerStartedMs) ? { workerStartedMs: row.workerStartedMs } : {}),
    hostPid: row.hostPid,
    startedAt: row.startedAt,
    deviceName: typeof row.deviceName === "string" ? row.deviceName : "",
    captureSize: Array.isArray(row.captureSize) && row.captureSize.length === 2
      ? [Number(row.captureSize[0]), Number(row.captureSize[1])] : null,
    xeditSession: typeof row.xeditSession === "string" ? row.xeditSession : undefined,
    game: typeof row.game === "string" ? row.game : undefined,
    xeditPid: typeof row.xeditPid === "number" ? row.xeditPid : undefined,
    xeditSource: typeof row.xeditSource === "string" ? row.xeditSource : undefined,
    trackedRecords: Array.isArray(row.trackedRecords)
      ? row.trackedRecords.filter((item): item is string => typeof item === "string") : undefined,
    outDir: typeof row.outDir === "string" ? row.outDir : undefined,
    resident: typeof row.resident === "boolean" ? row.resident : undefined,
    ...(row.closeReason === "idle_timeout" || row.closeReason === "parent_exited" ? { closeReason: row.closeReason } : {}),
  };
}

function readSceneSessionRecord(workRoot: string, id: string): SceneSessionRecord | undefined {
  if (!/^sc_[0-9a-f]+$/.test(id)) return undefined;
  try {
    const row = parseRecord(JSON.parse(readFileSync(join(sceneRegistryDir(workRoot), `${id}.json`), "utf8")));
    return row?.id === id ? row : undefined;
  } catch {
    return undefined;
  }
}

export function readSceneSessionRecords(workRoot: string): SceneSessionRecord[] {
  const dir = sceneRegistryDir(workRoot);
  let names: string[];
  try {
    names = readdirSync(dir);
  } catch {
    return [];
  }
  const records: SceneSessionRecord[] = [];
  for (const name of names) {
    if (!name.endsWith(".json")) continue;
    try {
      const parsed = parseRecord(JSON.parse(readFileSync(join(dir, name), "utf8")));
      if (parsed && `${parsed.id}.json` === name) records.push(parsed);
    } catch {
      // A half-written or foreign file is ignored; it is not evidence of a session.
    }
  }
  return records;
}

export interface AdoptionPlan {
  /** Records whose host MCP is gone and whose worker still answers: re-attach them. */
  adopt: SceneSessionRecord[];
  /** Records left alone because another live MCP process owns them. */
  ownedByLiveHost: SceneSessionRecord[];
}

/**
 * Split records into "safe to adopt" and "someone else still owns this". A record
 * whose host is alive is never adopted: two MCP servers driving one worker would
 * take each other's camera and capture state.
 */
export function planAdoption(records: SceneSessionRecord[], selfPid = process.pid, alive = isPidAlive): AdoptionPlan {
  const adopt: SceneSessionRecord[] = [];
  const ownedByLiveHost: SceneSessionRecord[] = [];
  for (const record of records) {
    if (record.hostPid === selfPid || record.closeReason) continue;
    if (alive(record.hostPid)) ownedByLiveHost.push(record);
    else adopt.push(record);
  }
  return { adopt, ownedByLiveHost };
}

/** One bounded process-table query per sweep; unavailable identity is not evidence of death. */
export function observeWorkerStarts(pids: number[]): Map<number, number> {
  const ids = [...new Set(pids)].filter(pid => Number.isSafeInteger(pid) && pid > 0 && isPidAlive(pid));
  const result = new Map<number, number>();
  if (process.platform !== "win32" || !ids.length) return result;
  const probe = spawnSync("pwsh", ["-NoProfile", "-NonInteractive", "-Command",
    `Get-Process -Id ${ids.join(",")} -ErrorAction SilentlyContinue | ForEach-Object { try { '{0} {1}' -f $_.Id, ([DateTimeOffset]$_.StartTime).ToUnixTimeMilliseconds() } catch {} }`],
  { encoding: "utf8", timeout: 4_000, windowsHide: true });
  if (!probe.stdout) return result;
  for (const line of probe.stdout.split(/\r?\n/)) {
    const match = /^(\d+) (\d+)$/.exec(line.trim());
    if (match) result.set(Number(match[1]), Number(match[2]));
  }
  return result;
}

export function sweepStaleSceneSessions(workRoot: string, alive = isPidAlive,
  starts?: ReadonlyMap<number, number>, records = readSceneSessionRecords(workRoot)) {
  const observed = starts ?? observeWorkerStarts(records.flatMap(r => r.resident !== false && r.workerPid ? [r.workerPid] : []));
  return records.flatMap(record => {
    if (record.resident === false || record.workerPid === null) return [];
    const started = observed.get(record.workerPid);
    const cutoff = Date.parse(record.startedAt);
    const mismatch = started !== undefined && (record.workerStartedMs !== undefined
      ? started !== record.workerStartedMs : started > cutoff + 5_000);
    const reason = !alive(record.workerPid) ? "process_exited" : mismatch ? "pid_reused" : undefined;
    if (!reason) return [];
    // The process probe may have taken a few seconds. Do not erase work for
    // a record another host has replaced since the snapshot.
    const current = readSceneSessionRecord(workRoot, record.id);
    if (!current || JSON.stringify(current) !== JSON.stringify(record)) return [];
    const closed = reason === "process_exited" ? observeSceneSessionClose(record, () => false) : record;
    const registryRemoved = deleteSceneSessionRecord(workRoot, record.id);
    return [{ id: record.id, pid: record.workerPid, status: "stale" as const, reason,
      ...(closed.closeReason ? { closeReason: closed.closeReason } : {}),
      registryRemoved, cleanup: registryRemoved ? removeSessionWorkRoot(workRoot, record.id, record.outDir)
        : { removed: false, reason: "registry entry could not be removed" } }];
  });
}

/** Remove one session's work directory. Only ever called for this registry's own ids. */
export function removeSessionWorkRoot(workRoot: string, id: string, outDir?: string): { removed: boolean; reason?: string } {
  if (!/^s[cv]_[0-9a-f]+$/.test(id)) return { removed: false, reason: "refused: id is not a scene work directory id" };
  const target = join(workRoot, id);
  if (!existsSync(target)) return { removed: false, reason: "already absent" };
  try {
    const physical = realpathSync(target);
    if (physical !== join(realpathSync(workRoot), id)) return { removed: false, reason: "refused: work directory resolves outside work root" };
    if (outDir && existsSync(outDir)) {
      const output = relative(physical, realpathSync(outDir));
      if (!output || (output !== ".." && !output.startsWith(".." + sep) && !isAbsolute(output))) {
        return { removed: false, reason: "retained: caller output is inside work directory" };
      }
    }
    rmSync(target, { recursive: true, force: true, maxRetries: 3 });
    return { removed: true };
  } catch (error) {
    return { removed: false, reason: (error as Error).message };
  }
}
