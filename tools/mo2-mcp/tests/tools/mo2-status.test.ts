import { describe, it, expect, beforeAll } from "vitest";
import { mkdtemp, mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { tmpdir } from "node:os";
import { getTool, _clearToolsForTests } from "../../src/tool-registry.js";
import { PlanCache } from "../../src/plan-apply.js";
import { SnapshotManager } from "../../src/snapshot.js";
import { AuditLogger } from "../../src/audit.js";
import type { ToolContext } from "../../src/types.js";

async function _setupMo2Root(): Promise<string> {
  const root = await createTrackedTempDir("mo2-status-");
  await mkdir(join(root, "profiles", "Default"), { recursive: true });
  await writeFile(join(root, "profiles", "Default", "modlist.txt"), "+ModA\n-ModB\n", "utf8");
  await writeFile(join(root, "profiles", "Default", "plugins.txt"), "*Fallout4.esm\n", "utf8");
  await writeFile(
    join(root, "ModOrganizer.ini"),
    "[General]\ngame=fallout4\ngameName=Fallout 4\ngamePath=C:/Games/FO4\n[Settings]\nbase_directory=" +
      root +
      "\n",
    "utf8",
  );
  return root;
}

function _buildCtx(mo2Root: string): ToolContext {
  return {
    config: {
      mo2Root,
      permissionCeiling: "metadata-editable",
      allowedProfiles: ["Default"],
      deny: ["DoNotTouch", "Stock Game/Fallout 4/Data"],
      snapshotRoot: join(mo2Root, ".mo2-mcp", "snapshots"),
      auditRoot: join(mo2Root, ".mo2-mcp", "audit"),
    },
    sessionId: "test",
    plans: new PlanCache(),
    snapshots: new SnapshotManager(join(mo2Root, ".mo2-mcp", "snapshots"), "test"),
    audit: new AuditLogger(join(mo2Root, ".mo2-mcp", "audit"), "test"),
  };
}

describe("mo2_status", () => {
  beforeAll(async () => {
    _clearToolsForTests();
    await import("../../src/tools/mo2-status.js");
  });

  it("registers as T1 tool", () => {
    const tool = getTool("mo2_status");
    expect(tool).toBeDefined();
    expect(tool!.tier).toBe("T1");
  });

  it("returns instance state with counts", async () => {
    const mo2Root = await _setupMo2Root();
    const ctx = _buildCtx(mo2Root);
    const tool = getTool("mo2_status")!;
    const result = (await tool.handler({}, ctx)) as {
      ok: boolean;
      result: {
        mo2_root: string;
        game?: string;
        permission_ceiling: string;
        deny_patterns: number;
        counts: { mods_total: number; mods_enabled: number; plugins_total: number; plugins_enabled: number } | null;
        detection: { online: boolean };
      };
    };
    expect(result.ok).toBe(true);
    expect(result.result.mo2_root).toBe(mo2Root);
    expect(result.result.game).toBe("fallout4");
    expect(result.result.permission_ceiling).toBe("metadata-editable");
    expect(result.result.deny_patterns).toBe(2);
    expect(result.result.counts?.mods_total).toBe(2);
    expect(result.result.counts?.mods_enabled).toBe(1);
    expect(result.result.counts?.plugins_enabled).toBe(1);
  });

  it("reads counts for the broker's live profile unless a profile was requested explicitly", async () => {
    const root = await _setupMo2Root();
    await mkdir(join(root, "Other"), { recursive: true });
    await mkdir(join(root, "profiles", "ProfileB"), { recursive: true });
    await writeFile(join(root, "profiles", "ProfileB", "modlist.txt"), "+ModA\n");
    await writeFile(join(root, "profiles", "ProfileB", "plugins.txt"), "*Fallout4.esm\n*Patch.esp\n");
    const ctx = _buildCtx(root);
    ctx.pipeClient = {
      isConnected: () => true,
      call: async (method: string) => {
        expect(method).toBe("profile.active");
        return { ok: true, result: { name: "ProfileB" } };
      },
    } as ToolContext["pipeClient"];
    const tool = getTool("mo2_status")!;
    await expect(tool.handler({}, ctx)).resolves.toMatchObject({ result: { profile: "ProfileB", counts: { plugins_enabled: 2 } } });
    await expect(tool.handler({ profile: "Default" }, ctx)).resolves.toMatchObject({ result: { profile: "Default", counts: { plugins_enabled: 1 } } });
  });

  it("reports the startup-diagnostics surface without failing when the watchdog has no snapshot", async () => {
    // Point the reader at an empty state dir: no snapshot and no probe.ps1, so the
    // test never depends on this machine's live watchdog state.
    const stateDir = await createTrackedTempDir("mo2-status-dialogs-");
    const previousStateDir = process.env.BGS_MO2_DIALOGS_DIR;
    process.env.BGS_MO2_DIALOGS_DIR = stateDir;
    const mo2Root = await _setupMo2Root();
    const ctx = _buildCtx(mo2Root);
    const tool = getTool("mo2_status")!;
    const result = (await tool.handler({}, ctx)) as {
      ok: boolean;
      result: {
        blocked_by_dialog: boolean;
        blockingDialogs: unknown[];
        startupErrors: { available: boolean; source: string; records: unknown[]; hint?: string };
        startupWatcher: { running: boolean; stateDir: string };
      };
    };
    expect(result.ok).toBe(true);
    // No watchdog snapshot exists for this throwaway instance root: the fields must
    // exist, say so explicitly, and never invent a dialog or an error.
    expect(result.result.blocked_by_dialog).toBe(false);
    expect(result.result.blockingDialogs).toEqual([]);
    expect(result.result.startupErrors.available).toBe(false);
    expect(result.result.startupErrors.source).toBe("unavailable");
    expect(result.result.startupErrors.records).toEqual([]);
    expect(typeof result.result.startupErrors.hint).toBe("string");
    expect(typeof result.result.startupWatcher.running).toBe("boolean");
    expect(result.result.startupErrors.probe_used).toBe(false);
    if (previousStateDir === undefined) delete process.env.BGS_MO2_DIALOGS_DIR;
    else process.env.BGS_MO2_DIALOGS_DIR = previousStateDir;
  });
});

