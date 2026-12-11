import { existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, unlinkSync, writeFileSync } from "node:fs";
import { join } from "node:path";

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
  /** MCP process that created the record; adoption only happens once this is dead. */
  hostPid: number;
  startedAt: string;
  deviceName: string;
  captureSize: [number, number] | null;
  xeditSession?: string;
  game?: string;
  xeditPid?: number;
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
    hostPid: row.hostPid,
    startedAt: row.startedAt,
    deviceName: typeof row.deviceName === "string" ? row.deviceName : "",
    captureSize: Array.isArray(row.captureSize) && row.captureSize.length === 2
      ? [Number(row.captureSize[0]), Number(row.captureSize[1])] : null,
    xeditSession: typeof row.xeditSession === "string" ? row.xeditSession : undefined,
    game: typeof row.game === "string" ? row.game : undefined,
    xeditPid: typeof row.xeditPid === "number" ? row.xeditPid : undefined,
    outDir: typeof row.outDir === "string" ? row.outDir : undefined,
    resident: typeof row.resident === "boolean" ? row.resident : undefined,
    ...(row.closeReason === "idle_timeout" || row.closeReason === "parent_exited" ? { closeReason: row.closeReason } : {}),
  };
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

/** Remove one session's work directory. Only ever called for this registry's own ids. */
export function removeSessionWorkRoot(workRoot: string, id: string): { removed: boolean; reason?: string } {
  if (!/^sc_[0-9a-f]+$/.test(id)) return { removed: false, reason: "refused: session id is not a scene session id" };
  const target = join(workRoot, id);
  if (!existsSync(target)) return { removed: false, reason: "already absent" };
  try {
    rmSync(target, { recursive: true, force: true, maxRetries: 3 });
    return { removed: true };
  } catch (error) {
    return { removed: false, reason: (error as Error).message };
  }
}
