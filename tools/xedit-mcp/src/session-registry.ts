/**
 * Cross-MCP session registry.
 *
 * A scene render needs the daemon pid, the game and the Data directory of a live
 * xEdit session. Those facts live inside this MCP process, but the call arrives at
 * the *scene* MCP server, which is a separate process. Publish the minimal facts to
 * a shared directory so a sibling MCP can resolve `xs_...` without the caller
 * passing pid/paths/game by hand; remove the record as soon as the session is gone.
 *
 * The registry is a cache of live state, never an authority: consumers must still
 * verify the pid is alive (and the daemon answers) before using it.
 */
import { existsSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { tmpdir } from "node:os";

export interface XeditSessionRecord {
  schema: "xedit-session-registry/v1";
  sessionId: string;
  daemonPid: number;
  createdUtcTicks?: string;
  gameMode: string;
  dataPath?: string;
  pluginsFile?: string;
  launchMode: string;
  moRoot?: string;
  moProfile?: string;
  readySince: number;
  recordedAt: number;
  /** MCP process that published the record (diagnostics + ownership). */
  hostPid: number;
  /**
   * Start time of that MCP process in epoch ms, so a later reader can tell a live
   * owner from a reused pid before it reclaims anything (see reclaim.ts).
   */
  hostStartedAt?: number;
}

export function registryRoot(env: NodeJS.ProcessEnv = process.env): string {
  const configured = env.BGS_XEDIT_SESSION_REGISTRY?.trim();
  return configured && configured.length > 0 ? configured : join(tmpdir(), "xedit-mcp-sessions");
}

/** This process's own start time, in epoch ms (`process.uptime()` is whole seconds). */
export function processStartedAtMs(): number {
  return Date.now() - Math.round(process.uptime() * 1000);
}

function recordPath(sessionId: string, env?: NodeJS.ProcessEnv): string {
  return join(registryRoot(env), `${sessionId}.json`);
}

export function recordXeditSession(record: Omit<XeditSessionRecord, "schema" | "recordedAt" | "hostPid">): void {
  const root = registryRoot();
  mkdirSync(root, { recursive: true });
  const value: XeditSessionRecord = {
    schema: "xedit-session-registry/v1",
    ...record,
    recordedAt: Date.now(),
    hostPid: process.pid,
    hostStartedAt: processStartedAtMs(),
  };
  const target = recordPath(record.sessionId);
  const pending = `${target}.pending`;
  writeFileSync(pending, `${JSON.stringify(value, null, 1)}\n`, "utf8");
  renameSync(pending, target);
}

export function forgetXeditSession(sessionId: string, env: NodeJS.ProcessEnv = process.env): void {
  const target = recordPath(sessionId, env);
  try {
    rmSync(target, { force: true });
  } catch {
    // A registry write failure must never break session teardown.
  }
}

export function readXeditSession(sessionId: string, env?: NodeJS.ProcessEnv): XeditSessionRecord | undefined {
  const target = recordPath(sessionId, env);
  if (!existsSync(target)) return undefined;
  try {
    const value = JSON.parse(readFileSync(target, "utf8")) as XeditSessionRecord;
    return value?.schema === "xedit-session-registry/v1" ? value : undefined;
  } catch {
    return undefined;
  }
}

export function listXeditSessions(env?: NodeJS.ProcessEnv): XeditSessionRecord[] {
  const root = registryRoot(env);
  if (!existsSync(root)) return [];
  const records: XeditSessionRecord[] = [];
  for (const entry of readdirSync(root)) {
    if (!entry.endsWith(".json")) continue;
    const value = readXeditSession(entry.slice(0, -5), env);
    if (value) records.push(value);
  }
  return records;
}
