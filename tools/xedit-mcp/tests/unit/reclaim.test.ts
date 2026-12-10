import { describe, expect, it } from "vitest";
import { mkdtempSync, mkdirSync, readFileSync, writeFileSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

import { readOwnedReceipts, reclaimOrphanedOwnedDaemons } from "../../src/reclaim.js";

function sandbox() {
  const root = mkdtempSync(join(tmpdir(), "xedit-reclaim-"));
  const sessions = join(root, "client-sessions");
  const registry = join(root, "registry");
  mkdirSync(sessions, { recursive: true });
  mkdirSync(registry, { recursive: true });
  return {
    root,
    registry,
    env: {
      ...process.env,
      BGS_XEDIT_CLIENT_SESSION_ROOT: sessions,
      BGS_XEDIT_SESSION_REGISTRY: registry,
      BGS_XEDIT_CLIENT_SCRIPT: join(root, "missing-client.ps1"),
    } as NodeJS.ProcessEnv,
    receipt(sessionId: string, pid: number, valid = true) {
      const dir = join(sessions, sessionId);
      mkdirSync(dir, { recursive: true });
      const path = join(dir, "owner-lifecycle.json");
      writeFileSync(path, valid
        ? JSON.stringify({ schema: "xedit-stock-owned-v1", sessionId, ownerToken: "11111111-2222-4333-8444-555555555555", pid, ready: true })
        : "{not json", "utf8");
      return path;
    },
    record(sessionId: string, daemonPid: number, launchMode: string, hostPid: number, hostStartedAt?: number) {
      writeFileSync(join(registry, `${sessionId}.json`), JSON.stringify({
        schema: "xedit-session-registry/v1", sessionId, daemonPid, gameMode: "SkyrimSE",
        launchMode, readySince: Date.now(), recordedAt: Date.now(), hostPid, hostStartedAt,
      }), "utf8");
    },
  };
}

// A pid that is alive and is not this process: the test runner's parent. It stands in for
// "another DSH session's xedit-mcp host" in the shared registry.
const OTHER_HOST = process.ppid;
const OTHER_HOST_STARTED = 1_700_000_000_000;

describe("owned daemon reclamation", () => {
  it("reads only well-formed receipts", () => {
    const box = sandbox();
    box.receipt("xedit-client-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 1234);
    box.receipt("xedit-client-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", 4321, false);
    const receipts = readOwnedReceipts(box.env);
    expect(receipts).toHaveLength(1);
    expect(receipts[0].pid).toBe(1234);
    expect(receipts[0].ownerToken).toContain("-");
  });

  it("drops stale records for daemons whose host is gone, without touching live foreign sessions", async () => {
    const box = sandbox();
    // 0x7FFFFFFF is above the Windows pid range, so this host and daemon are certainly gone.
    box.record("xs_dead0001", 0x7fffffff, "stock-read-only", 0x7ffffffe);
    box.record("xs_live0002", process.pid, "mo2", 0x7ffffffe);
    const outcome = await reclaimOrphanedOwnedDaemons(box.env);
    expect(outcome.staleRecords).toContain("xs_dead0001");
    expect(outcome.leftAlone.some((row) => row.sessionId === "xs_live0002")).toBe(true);
    expect(existsSync(join(box.registry, "xs_dead0001.json"))).toBe(false);
    expect(existsSync(join(box.registry, "xs_live0002.json"))).toBe(true);
    expect(outcome.closed).toHaveLength(0);
    const log = readFileSync(join(box.registry, "reclaim.log"), "utf8");
    expect(log).toContain("stale-record xs_dead0001");
    expect(log).toContain("left-alone xs_live0002");
  });

  it("never closes or forgets a session that belongs to another live MCP host", async () => {
    const box = sandbox();
    // Two hosts share one registry: host A owns a live owned-stock session with a receipt
    // this process could technically close. Reclaiming it would kill a working agent.
    box.receipt("xedit-client-hostAaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", process.pid);
    box.record("xs_hostA001", process.pid, "stock-read-only", OTHER_HOST, OTHER_HOST_STARTED);
    const outcome = await reclaimOrphanedOwnedDaemons(box.env, {
      observedStartMs: (pid) => (pid === OTHER_HOST ? OTHER_HOST_STARTED : undefined),
    });
    expect(outcome.closed).toHaveLength(0);
    expect(outcome.staleRecords).not.toContain("xs_hostA001");
    expect(existsSync(join(box.registry, "xs_hostA001.json"))).toBe(true);
    expect(outcome.leftAlone.some((row) => row.reason.includes("live MCP host"))).toBe(true);
  });

  it("reclaims once the owning host's pid is reused by an unrelated process", async () => {
    const box = sandbox();
    // The recorded pid is alive, but it started an hour later: the owner is gone and the
    // number was reused, which must not be mistaken for a live owner.
    box.record("xs_reuse002", process.pid, "stock-owned-edit", OTHER_HOST, OTHER_HOST_STARTED);
    const outcome = await reclaimOrphanedOwnedDaemons(box.env, {
      observedStartMs: () => OTHER_HOST_STARTED + 3_600_000,
    });
    expect(outcome.leftAlone.some((row) => row.reason.includes("live MCP host"))).toBe(false);
    expect(outcome.leftAlone.some((row) => row.reason.includes("no owned receipt"))).toBe(true);
  });

  it("leaves a session alone when the owner's start time cannot be read", async () => {
    const box = sandbox();
    box.record("xs_unknown003", process.pid, "stock-read-only", OTHER_HOST, OTHER_HOST_STARTED);
    const outcome = await reclaimOrphanedOwnedDaemons(box.env, { observedStartMs: () => undefined });
    expect(outcome.closed).toHaveLength(0);
    expect(outcome.leftAlone.some((row) => row.reason.includes("live MCP host"))).toBe(true);
    expect(existsSync(join(box.registry, "xs_unknown003.json"))).toBe(true);
  });

  it("leaves a legacy record without a host start time alone while its host is alive", async () => {
    const box = sandbox();
    box.record("xs_legacy004", process.pid, "stock-read-only", OTHER_HOST);
    const outcome = await reclaimOrphanedOwnedDaemons(box.env);
    expect(outcome.closed).toHaveLength(0);
    expect(outcome.leftAlone.some((row) => row.reason.includes("live MCP host"))).toBe(true);
    expect(existsSync(join(box.registry, "xs_legacy004.json"))).toBe(true);
  });

  it("never closes a live owned daemon of a dead host without a receipt that pins it", async () => {
    const box = sandbox();
    box.record("xs_owned005", process.pid, "stock-owned-edit", 0x7ffffffe);
    const outcome = await reclaimOrphanedOwnedDaemons(box.env);
    expect(outcome.closed).toHaveLength(0);
    expect(outcome.leftAlone.some((row) => row.reason.includes("no owned receipt"))).toBe(true);
    expect(existsSync(join(box.registry, "xs_owned005.json"))).toBe(false);
  });
});
