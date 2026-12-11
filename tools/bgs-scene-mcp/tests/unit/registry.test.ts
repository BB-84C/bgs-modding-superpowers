import { describe, expect, it } from "vitest";
import { existsSync, mkdirSync, mkdtempSync, readdirSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

import {
  deleteSceneSessionRecord,
  observeSceneSessionClose,
  planAdoption,
  readSceneSessionRecords,
  removeSessionWorkRoot,
  sweepStaleSceneSessions,
  sceneRegistryDir,
  writeSceneSessionRecord,
  type SceneSessionRecord,
} from "../../src/registry.js";

const record = (overrides: Partial<SceneSessionRecord> = {}): SceneSessionRecord => ({
  schema: "bgs-scene-session/v1",
  id: "sc_00a1b2c3",
  workRoot: "C:\\work\\sc_00a1b2c3",
  sessionDir: "C:\\work\\sc_00a1b2c3",
  scenePath: "C:\\work\\sc_00a1b2c3\\sc_00a1b2c3-pkg\\scene.json",
  workerPid: 4242,
  hostPid: 5150,
  startedAt: "2026-12-10T18:00:00.000Z",
  deviceName: "NVIDIA GeForce RTX 4090",
  captureSize: [1280, 720],
  xeditSession: "xs_0f0f0f0f",
  game: "skyrim-se-classic",
  xeditPid: 8080,
  ...overrides,
});

describe("scene session registry", () => {
  it("round-trips a record through its own file and drops it on delete", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-registry-"));
    expect(writeSceneSessionRecord(work, record())).toBe(true);
    expect(existsSync(join(sceneRegistryDir(work), "sc_00a1b2c3.json"))).toBe(true);
    const rows = readSceneSessionRecords(work);
    expect(rows).toHaveLength(1);
    expect(rows[0]).toEqual(record());
    expect(deleteSceneSessionRecord(work, "sc_00a1b2c3")).toBe(true);
    expect(readSceneSessionRecords(work)).toHaveLength(0);
  });

  it("ignores files that are foreign, half-written or not a scene session", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-registry-"));
    const dir = sceneRegistryDir(work);
    mkdirSync(dir, { recursive: true });
    writeFileSync(join(dir, "notes.txt"), "not a record", "utf8");
    writeFileSync(join(dir, "sc_deadbeef.json"), "{", "utf8");
    // A valid record stored under another name must not be believed either.
    writeFileSync(join(dir, "sc_ffffffff.json"), JSON.stringify(record()), "utf8");
    writeFileSync(join(dir, "sc_00000001.json"), JSON.stringify(record({ schema: "xedit-session-registry/v1" as never })), "utf8");
    expect(readSceneSessionRecords(work)).toHaveLength(0);
    expect(readdirSync(dir)).toHaveLength(4);
  });

  it("records autonomous closure only for the matching exited worker", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-registry-"));
    const r = record({ sessionDir: join(work, "sc_00a1b2c3") });
    const worker = join(r.sessionDir, "worker");
    mkdirSync(worker, { recursive: true });
    const receipt = join(worker, "closed.json");
    const terminal = { schema: "bgs-scene-godot-closed/v1", session_id: r.id, ok: true, reason: "idle_timeout" };
    writeFileSync(receipt, JSON.stringify({ ...terminal, session_id: "sc_ffffffff" }));
    expect(observeSceneSessionClose(r, () => false)).toBe(r);
    writeFileSync(receipt, JSON.stringify(terminal));
    expect(observeSceneSessionClose(r, () => true)).toBe(r);
    const closed = observeSceneSessionClose(r, () => false);
    expect(closed.closeReason).toBe("idle_timeout");
    expect(writeSceneSessionRecord(work, closed)).toBe(true);
    expect(readSceneSessionRecords(work)[0].closeReason).toBe("idle_timeout");
    expect(planAdoption([closed], 9999, () => false).adopt).toEqual([]);
    expect(removeSessionWorkRoot(work, r.id).removed).toBe(true);
    expect(deleteSceneSessionRecord(work, r.id)).toBe(true);
  });

  it("sweeps dead and recycled workers, not live, unverified or finite sessions", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-registry-"));
    const a = record({ workerPid: 10, workerStartedMs: 100, workRoot: join(work, "sc_00a1b2c3") });
    const b = record({ id: "sc_0000000b", workerPid: 11, workerStartedMs: 100 });
    const c = record({ id: "sc_0000000c", workerPid: 12, workerStartedMs: 100 });
    const d = record({ id: "sc_0000000d", workerPid: 13, workerStartedMs: 100 });
    const e = record({ id: "sc_0000000e", workerPid: null, resident: false });
    mkdirSync(a.workRoot);
    for (const row of [a, b, c, d, e]) writeSceneSessionRecord(work, row);
    const result = sweepStaleSceneSessions(work, pid => pid !== 10, new Map([[11, 200], [12, 100]]));
    expect(result.map(row => [row.id, row.status, row.reason]).sort()).toEqual([
      [b.id, "stale", "pid_reused"], [a.id, "stale", "process_exited"],
    ]);
    expect(existsSync(a.workRoot)).toBe(false);
    expect(readSceneSessionRecords(work).map(r => r.id).sort()).toEqual([c.id, d.id, e.id]);
  });

  it("only offers adoption to records whose host MCP is gone", () => {
    const alive = record({ id: "sc_00000002", hostPid: 1111 });
    const dead = record({ id: "sc_00000003", hostPid: 2222 });
    const mine = record({ id: "sc_00000004", hostPid: 3333 });
    const plan = planAdoption([alive, dead, mine], 3333, (pid) => pid === 1111);
    expect(plan.adopt.map((row) => row.id)).toEqual(["sc_00000003"]);
    expect(plan.ownedByLiveHost.map((row) => row.id)).toEqual(["sc_00000002"]);
  });

  it("preserves caller output even if its directory is inside a failed view's work root", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-registry-"));
    const out = join(work, "sv_01234567", "caller-out");
    mkdirSync(out, { recursive: true });
    writeFileSync(join(out, "frame.png"), "caller png");
    expect(removeSessionWorkRoot(work, "sv_01234567", out)).toMatchObject({ removed: false });
    expect(existsSync(join(out, "frame.png"))).toBe(true);
  });

  it("removes one session work directory and refuses anything that is not a scene id", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-registry-"));
    const sessionRoot = join(work, "sc_00a1b2c3");
    mkdirSync(join(sessionRoot, "frames"), { recursive: true });
    writeFileSync(join(sessionRoot, "frames", "frame.png"), "png", "utf8");
    expect(removeSessionWorkRoot(work, "sc_00a1b2c3")).toEqual({ removed: true });
    expect(existsSync(sessionRoot)).toBe(false);
    expect(removeSessionWorkRoot(work, "sc_00a1b2c3").removed).toBe(false);
    // A path that would escape the work root (or name something else) is refused.
    expect(removeSessionWorkRoot(work, "..").removed).toBe(false);
    expect(removeSessionWorkRoot(work, "inputs").removed).toBe(false);
  });
});
