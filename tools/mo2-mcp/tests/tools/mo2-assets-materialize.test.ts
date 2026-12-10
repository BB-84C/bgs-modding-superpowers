import { describe, it, expect, beforeAll } from "vitest";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { getTool, _clearToolsForTests } from "../../src/tool-registry.js";
import { PlanCache } from "../../src/plan-apply.js";
import { SnapshotManager } from "../../src/snapshot.js";
import { AuditLogger } from "../../src/audit.js";
import type { ToolContext } from "../../src/types.js";

async function _fixture(
  sidecar?: (method: string, params: Record<string, unknown>) => Promise<unknown>,
): Promise<{ root: string; ctx: ToolContext }> {
  const root = await createTrackedTempDir("mo2-amat-");
  await writeFile(
    join(root, "ModOrganizer.ini"),
    "[General]\ngame=skyrimSE\n[Settings]\nbase_directory=" + root + "\n",
    "utf8",
  );
  const ctx: ToolContext = {
    config: {
      mo2Root: root,
      permissionCeiling: "metadata-editable",
      allowedProfiles: ["Default"],
      deny: [],
      snapshotRoot: join(root, ".mo2-mcp", "snapshots"),
      auditRoot: join(root, ".mo2-mcp", "audit"),
    },
    sessionId: "test",
    plans: new PlanCache(),
    snapshots: new SnapshotManager(join(root, ".mo2-mcp", "snapshots"), "test"),
    audit: new AuditLogger(join(root, ".mo2-mcp", "audit"), "test"),
  };
  if (sidecar) {
    ctx.sidecar = {
      call: sidecar,
      isReady: () => true,
      start: async () => {},
      stop: async () => {},
    } as unknown as ToolContext["sidecar"];
  }
  return { root, ctx };
}

const RESOLVE_PAYLOAD = {
  schema: "mo2-assets-resolve/v1",
  coverage: "loose_and_archive_members",
  sources: [
    {
      logical: "meshes/clutter/common/commontableround01.nif",
      winner: { kind: "loose", mod: "Table Replacers" },
      bytes: 320797,
      conflict: true,
    },
    {
      logical: "textures/clutter/common/dresser01.dds",
      winner: { kind: "archive", mod: "<game data>", archive: "Skyrim - Textures3.bsa" },
      bytes: 2796344,
      conflict: false,
    },
  ],
  stats: { requested: 3, resolved: 2, missing: 1, from_loose: 1, from_archive: 1, overridden: 1 },
  missing: ["meshes/clutter/common/nothere.nif"],
};

describe("mo2_assets_materialize", () => {
  beforeAll(async () => {
    _clearToolsForTests();
    await import("../../src/tools/mo2-assets-materialize.js");
  });

  it("registers as T2", () => {
    expect(getTool("mo2_assets_materialize")?.tier).toBe("T2");
  });

  it("requires an absolute target dir", async () => {
    const { ctx } = await _fixture(async () => RESOLVE_PAYLOAD);
    const tool = getTool("mo2_assets_materialize")!;
    await expect(
      tool.handler({ mode: "plan", virtual_paths: ["a.nif"], target_dir: "relative/dir" }, ctx),
    ).rejects.toThrow(/absolute/);
  });

  it("plans counts, bytes and missing paths without writing", async () => {
    const calls: string[] = [];
    const { root, ctx } = await _fixture(async (method) => {
      calls.push(method);
      return RESOLVE_PAYLOAD;
    });
    const target = join(root, "materialized");
    const tool = getTool("mo2_assets_materialize")!;
    const result = (await tool.handler(
      { mode: "plan", virtual_paths: ["nav.nif"], target_dir: target },
      ctx,
    )) as {
      ok: boolean;
      result: { planId?: string; diff?: string; warnings?: string[] };
    };
    expect(result.ok).toBe(true);
    expect(calls).toContain("assets.resolve_paths");
    expect(calls).not.toContain("assets.materialize_paths");
    expect(result.result.diff).toContain("materialize 2 file(s)");
    expect(result.result.diff).toContain("3.0 MB");
    expect(result.result.diff).toContain("1 path(s) not provided");
    expect(result.result.warnings?.join("\n")).toContain("nothere.nif");
    expect(result.result.planId).toBeDefined();
  });

  it("applies through the sidecar and reports provenance", async () => {
    const { root, ctx } = await _fixture(async (method) => {
      if (method === "assets.resolve_paths") return RESOLVE_PAYLOAD;
      return {
        schema: "mo2-assets-materialize/v1",
        target_dir: "ignored",
        sources: RESOLVE_PAYLOAD.sources,
        stats: { ...RESOLVE_PAYLOAD.stats, materialized: 2 },
        missing: RESOLVE_PAYLOAD.missing,
        errors: [],
      };
    });
    const target = join(root, "materialized");
    const tool = getTool("mo2_assets_materialize")!;
    const plan = (await tool.handler(
      { mode: "plan", virtual_paths: ["nav.nif"], target_dir: target },
      ctx,
    )) as { result: { planId: string; lease_token: string } };
    const applied = (await tool.handler(
      { mode: "apply", plan_id: plan.result.planId, lease_token: plan.result.lease_token },
      ctx,
    )) as {
      ok: boolean;
      result: {
        materialized_root: string;
        stats: Record<string, number>;
        sources: Array<{ logical: string; winner: { mod: string } }>;
        missing: string[];
      };
    };
    expect(applied.ok).toBe(true);
    expect(applied.result.materialized_root).toBe(target);
    expect(applied.result.stats.materialized).toBe(2);
    expect(applied.result.sources[0].winner.mod).toBe("Table Replacers");
    expect(applied.result.missing).toEqual(["meshes/clutter/common/nothere.nif"]);
  });

  it("reads logical paths out of roster rows in a paths file", async () => {
    const { root, ctx } = await _fixture(async () => RESOLVE_PAYLOAD);
    const roster = join(root, "roster.txt");
    await mkdir(root, { recursive: true });
    await writeFile(
      roster,
      [
        "# instance_id logical_nif x y z",
        "refr-000DEC56 meshes/clutter/dining set/basictankard01.nif 223.0 872.0 1.0",
        "meshes/clutter/common/commontableround01.nif",
        "",
      ].join("\n"),
      "utf8",
    );
    const captured: string[] = [];
    const { ctx: ctx2 } = await _fixture(async (method, params) => {
      if (method === "assets.resolve_paths") {
        captured.push(...((params.paths as string[]) ?? []));
      }
      return RESOLVE_PAYLOAD;
    });
    const tool = getTool("mo2_assets_materialize")!;
    const result = (await tool.handler(
      { mode: "plan", paths_file: roster, target_dir: join(root, "materialized") },
      ctx2,
    )) as { ok: boolean };
    expect(result.ok).toBe(true);
    expect(captured).toContain("meshes/clutter/dining set/basictankard01.nif");
    expect(captured).toContain("meshes/clutter/common/commontableround01.nif");
  });
});
