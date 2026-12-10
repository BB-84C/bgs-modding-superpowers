import { describe, it, expect, beforeAll } from "vitest";
import { mkdtemp, writeFile, mkdir } from "node:fs/promises";
import { join } from "node:path";
import { tmpdir } from "node:os";
import { getTool, _clearToolsForTests } from "../../src/tool-registry.js";
import { PlanCache } from "../../src/plan-apply.js";
import { SnapshotManager } from "../../src/snapshot.js";
import { AuditLogger } from "../../src/audit.js";
import type { ToolContext } from "../../src/types.js";
import { permissionCeilingRule } from "../../src/pipeline/rules/CEILING001-permission-ceiling.js";
import type { Config } from "../../src/config.js";

async function _fixture(ceiling: Config["permissionCeiling"], sidecar?: (method: string, params: Record<string, unknown>) => Promise<unknown>) {
  const root = await mkdtemp(join(tmpdir(), "mo2-amat-ceiling-"));
  await writeFile(
    join(root, "ModOrganizer.ini"),
    "[General]\ngame=skyrimSE\n[Settings]\nbase_directory=" + root + "\n",
    "utf8",
  );
  const bound = {
    state: "bound" as const,
    mo2Root: root,
    profile: "Default",
    config: { mo2Root: root, permissionCeiling: ceiling, allowedProfiles: ["Default"], deny: [] },
    pipeClient: undefined,
    sidecar: undefined,
  };
  const bindingStub = {
    requireBound: () => bound,
    getSnapshot: () => ({ state: "bound", mo2Root: root, profile: "Default", profileDir: join(root, "profiles", "Default") }),
  };
  const ctx = {
    config: {
      mo2Root: root,
      permissionCeiling: ceiling,
      allowedProfiles: ["Default"],
      deny: [],
      snapshotRoot: join(root, ".mo2-mcp", "snapshots"),
      auditRoot: join(root, ".mo2-mcp", "audit"),
    },
    sessionId: "test",
    plans: new PlanCache(),
    snapshots: new SnapshotManager(join(root, ".mo2-mcp", "snapshots"), "test"),
    audit: new AuditLogger(join(root, ".mo2-mcp", "audit"), "test"),
    binding: bindingStub as unknown as never,
  } as unknown as ToolContext;
  if (sidecar) {
    const client = {
      call: sidecar,
      isReady: () => true,
      start: async () => {},
      stop: async () => {},
    };
    (ctx as unknown as { sidecar: unknown }).sidecar = client;
    (bound as unknown as { sidecar: unknown }).sidecar = client;
  }
  return { root, ctx, bound };
}

const RESOLVE_PAYLOAD = {
  schema: "mo2-assets-resolve/v1",
  sources: [
    {
      logical: "textures/clutter/common/dresser01.dds",
      winner: { kind: "archive", mod: "<game data>", archive: "Skyrim - Textures3.bsa" },
      bytes: 2796344,
    },
  ],
  stats: { requested: 1, resolved: 1, missing: 0, from_loose: 0, from_archive: 1, overridden: 0 },
  missing: [],
};

describe("mo2_assets_materialize permission ceiling", () => {
  beforeAll(async () => {
    _clearToolsForTests();
    await import("../../src/tools/mo2-assets-materialize.js");
    await import("../../src/tools/mo2-backup-mod.js");
  });

  it("declares a read-only requirement instead of inheriting T2's metadata-editable", () => {
    const tool = getTool("mo2_assets_materialize")!;
    expect(tool.tier).toBe("T2");
    expect(tool.requiredCeiling).toBe("read-only");
  });

  it("is allowed at a read-only ceiling", async () => {
    const { ctx } = await _fixture("read-only");
    const decision = await permissionCeilingRule.evaluate(ctx, { mode: "plan" }, "mo2_assets_materialize");
    expect(decision).toBeNull();
  });

  it("still rejects other T2 tools at a read-only ceiling", async () => {
    const { ctx } = await _fixture("read-only");
    const decision = (await permissionCeilingRule.evaluate(ctx, { mode: "plan" }, "mo2_backup_mod")) as {
      code: string;
      required_ceiling: string;
      configured_ceiling: string;
    };
    expect(decision?.code).toBe("CEILING001");
    expect(decision.required_ceiling).toBe("metadata-editable");
    expect(decision.configured_ceiling).toBe("read-only");
  });

  it("plans successfully through the rule chain at read-only", async () => {
    const { root, ctx } = await _fixture("read-only", async (method) => {
      if (method === "assets.resolve_paths") return RESOLVE_PAYLOAD;
      return { schema: "mo2-assets-materialize/v1", sources: RESOLVE_PAYLOAD.sources, stats: { materialized: 1 }, missing: [] };
    });
    const tool = getTool("mo2_assets_materialize")!;
    const target = join(root, "out");
    const result = (await tool.handler({ mode: "plan", virtual_paths: ["a.nif"], target_dir: target }, ctx)) as {
      ok: boolean;
      result: { planId?: string; diff?: string };
    };
    expect(result.ok).toBe(true);
    expect(result.result.planId).toBeDefined();
    expect(result.result.diff).toContain("materialize 1 file(s)");
  });
});
