/**
 * Session adoption across an MCP restart.
 *
 * Owned daemons outlive the MCP process that launched them (they are pinned, not
 * children), and the registry record plus the client receipt still prove who they
 * are. On startup the new process re-attaches those daemons to sessions with the
 * same ids instead of closing them, so a toolchain overlay swap no longer costs the
 * caller a session. MO2-launched editors are deliberately not adopted: their
 * lifetime belongs to MO2.
 */
import { existsSync } from "node:fs";
import { join } from "node:path";

import type { LaunchedDaemon } from "./launch.js";
import { ownerEvidence } from "./owned.js";
import { attachStockOwned } from "./owned.js";
import { hostStillAlive, readOwnedReceipts, type OwnedReceipt } from "./reclaim.js";
import { recordXeditSession, listXeditSessions, type XeditSessionRecord } from "./session-registry.js";
import { resolveStockApproval } from "./targets.js";
import { isPidAlive, type XeditSessionRuntime } from "./runtime.js";
import type { LaunchOptions } from "./launch.js";

export interface AdoptionOutcome {
  adopted: Array<{ sessionId: string; pid: number }>;
  skipped: Array<{ sessionId: string; reason: string }>;
  failed: Array<{ sessionId: string; pid?: number; reason: string }>;
}

function sameWindowsPath(left: string | undefined, right: string | undefined): boolean {
  if (!left || !right) return false;
  return left.replace(/[\\/]+$/, "").toLowerCase() === right.replace(/[\\/]+$/, "").toLowerCase();
}

function targetFor(record: XeditSessionRecord, env: NodeJS.ProcessEnv): LaunchOptions | undefined {
  if (!record.dataPath || !record.pluginsFile) return undefined;
  const clientScript = env.BGS_XEDIT_CLIENT_SCRIPT?.trim();
  const launcherPath = env.BGS_XEDIT_STOCK_EXECUTABLE?.trim();
  if (!clientScript || !launcherPath) return undefined;
  return {
    launchMode: record.launchMode === "stock-owned-edit" ? "stock-owned-edit" : "stock-read-only",
    clientScript,
    launcherPath,
    gameMode: record.gameMode,
    dataPath: record.dataPath,
    pluginsFile: record.pluginsFile,
    moProfile: record.moProfile,
  };
}

function occupancyPath(stateDir: string, sessionId: string): string {
  return join(stateDir, "sessions", sessionId, "xedit-stock-owner-occupancy.json");
}

/**
 * Re-attach every owned daemon whose registry record belongs to another MCP process
 * and whose receipt proves the pin. `add` installs the adopted runtime into the
 * server's session table.
 */
export async function adoptOrphanedOwnedSessions(
  add: (sessionId: string, daemon: LaunchedDaemon, target: LaunchOptions) => void,
  env: NodeJS.ProcessEnv = process.env,
): Promise<AdoptionOutcome> {
  const outcome: AdoptionOutcome = { adopted: [], skipped: [], failed: [] };
  const receipts = new Map<number, OwnedReceipt>();
  for (const receipt of readOwnedReceipts(env)) receipts.set(receipt.pid, receipt);

  for (const record of listXeditSessions(env)) {
    if (record.hostPid === process.pid) continue;
    const owned = record.launchMode === "stock-read-only" || record.launchMode === "stock-owned-edit";
    if (!owned) {
      outcome.skipped.push({ sessionId: record.sessionId, reason: "not an owned-stock session" });
      continue;
    }
    // A shared receipt is not a transfer of ownership. Reclaim already makes
    // this check, but adoption runs first and its probes reach a live daemon.
    // In particular the current owner's private patch may be dirty.
    if (hostStillAlive(record)) {
      outcome.skipped.push({ sessionId: record.sessionId, reason: `owned by live MCP host ${record.hostPid}` });
      continue;
    }
    if (!isPidAlive(record.daemonPid)) {
      outcome.skipped.push({ sessionId: record.sessionId, reason: "daemon pid is gone" });
      continue;
    }
    const receipt = receipts.get(record.daemonPid);
    if (!receipt || receipt.ready !== true) {
      outcome.skipped.push({ sessionId: record.sessionId, reason: "no ready owned receipt for this pid" });
      continue;
    }
    if (env.BGS_XEDIT_STOCK_EXECUTABLE && !sameWindowsPath(receipt.executablePath, env.BGS_XEDIT_STOCK_EXECUTABLE)) {
      outcome.skipped.push({ sessionId: record.sessionId, reason: "receipt executable is not the configured Stock executable" });
      continue;
    }
    const target = targetFor(record, env);
    if (!target) {
      outcome.skipped.push({ sessionId: record.sessionId, reason: "record lacks the target facts adoption needs" });
      continue;
    }
    try {
      const binding = resolveStockApproval(target, env);
      const stateDir = join(binding.stateDir, "sessions", record.sessionId);
      binding.stateDir = stateDir;
      const attached = await attachStockOwned(binding, {
        ownerToken: receipt.ownerToken,
        clientSessionId: receipt.sessionId,
        pid: receipt.pid,
        receiptPath: receipt.path,
        createdUtcTicks: receipt.createdUtcTicks,
        launchId: receipt.launchId,
      });
      const occupancy = occupancyPath(binding.stateDir, record.sessionId);
      const daemon: LaunchedDaemon = {
        pid: attached.owner.pid,
        createdUtcTicks: attached.owner.ticks,
        adapter: attached.adapter,
        readOnly: true,
        discardEdits: record.launchMode === "stock-owned-edit",
        owner: ownerEvidence(attached.owner),
        waitForExit: async () => false,
        stop: async () => {
          await attached.close();
          // The previous process held the occupancy latch; a confirmed close frees it.
          if (existsSync(occupancy)) {
            try { await (await import("node:fs/promises")).rm(occupancy, { force: true }); } catch { /* best effort */ }
          }
        },
      };
      add(record.sessionId, daemon, target);
      recordXeditSession({
        sessionId: record.sessionId,
        daemonPid: record.daemonPid,
        createdUtcTicks: daemon.createdUtcTicks,
        gameMode: record.gameMode,
        dataPath: record.dataPath,
        pluginsFile: record.pluginsFile,
        launchMode: record.launchMode,
        moRoot: record.moRoot,
        moProfile: record.moProfile,
        readySince: record.readySince ?? Date.now(),
      });
      outcome.adopted.push({ sessionId: record.sessionId, pid: record.daemonPid });
    } catch (error) {
      outcome.failed.push({ sessionId: record.sessionId, pid: record.daemonPid, reason: String((error as Error)?.message ?? error).slice(0, 300) });
    }
  }
  return outcome;
}
