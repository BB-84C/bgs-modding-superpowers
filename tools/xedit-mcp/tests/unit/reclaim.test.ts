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
    record(sessionId: string, daemonPid: number, launchMode: string, hostPid: number) {
      writeFileSync(join(registry, `${sessionId}.json`), JSON.stringify({
        schema: "xedit-session-registry/v1", sessionId, daemonPid, gameMode: "SkyrimSE",
        launchMode, readySince: Date.now(), recordedAt: Date.now(), hostPid,
      }), "utf8");
    },
  };
}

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

  it("drops stale records for daemons that are gone, without touching live foreign sessions", async () => {
    const box = sandbox();
    // 0x7FFFFFFF is above the Windows pid range, so this daemon is certainly gone.
    box.record("xs_dead0001", 0x7fffffff, "stock-read-only", process.pid + 1);
    box.record("xs_live0002", process.pid, "mo2", process.pid + 1);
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

  it("never closes a live owned daemon without a receipt that pins it", async () => {
    const box = sandbox();
    box.record("xs_owned003", process.pid, "stock-owned-edit", process.pid + 1);
    const outcome = await reclaimOrphanedOwnedDaemons(box.env);
    expect(outcome.closed).toHaveLength(0);
    expect(outcome.leftAlone.some((row) => row.reason.includes("no owned receipt"))).toBe(true);
    expect(existsSync(join(box.registry, "xs_owned003.json"))).toBe(false);
  });
});
