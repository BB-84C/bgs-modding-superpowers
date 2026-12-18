import { describe, it, expect, beforeAll } from "vitest";
import { mkdtemp } from "node:fs/promises";
import { join } from "node:path";
import { tmpdir } from "node:os";
import { getTool, _clearToolsForTests } from "../../src/tool-registry.js";
import { PlanCache } from "../../src/plan-apply.js";
import { SnapshotManager } from "../../src/snapshot.js";
import { AuditLogger } from "../../src/audit.js";
import type { ToolContext } from "../../src/types.js";

async function _buildCtx(
  sidecarMock?: (m: string, p: unknown, timeoutMs?: number) => Promise<unknown>,
): Promise<ToolContext> {
  const root = await createTrackedTempDir("mo2-ar-");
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
  if (sidecarMock) {
    ctx.sidecar = {
      call: sidecarMock,
      isReady: () => true,
      start: async () => {},
      stop: async () => {},
    } as unknown as ToolContext["sidecar"];
  }
  return ctx;
}

describe("mo2_assets_resolve", () => {
  beforeAll(async () => {
    _clearToolsForTests();
    await import("../../src/tools/mo2-assets-resolve.js");
  });

  it("registers as T1", () => {
    expect(getTool("mo2_assets_resolve")?.tier).toBe("T1");
  });

  it.each([false, true])("allows a cold profile scan within the host deadline (archives=%s)", async include_archives => {
    const ctx = await _buildCtx(async (method, _params, timeoutMs = 60_000) => {
      expect(method).toBe(include_archives ? "assets.resolve_paths" : "assets.resolve_file");
      expect(timeoutMs).toBeGreaterThan(60_000);
      expect(timeoutMs).toBeLessThan(240_000);
      return {};
    });
    const result = await getTool("mo2_assets_resolve")!.handler({ virtual_path: "Data/foo.dds", include_archives }, ctx);
    expect(result).toMatchObject({ ok: true });
  });

  it("returns sidecar_not_ready without sidecar", async () => {
    const ctx = await _buildCtx();
    const tool = getTool("mo2_assets_resolve")!;
    const result = (await tool.handler({ virtual_path: "Data/foo.dds" }, ctx)) as {
      ok: boolean;
      error?: { code: string };
    };
    expect(result.ok).toBe(false);
    expect(result.error?.code).toBe("sidecar_not_ready");
  });

  it("resolves a batch with archive members when include_archives is set", async () => {
    const captured: Record<string, unknown> = {};
    const ctx = await _buildCtx(async (m, p) => {
      captured.method = m;
      captured.params = p;
      return {
        schema: "mo2-assets-resolve/v1",
        coverage: "loose_and_archive_members",
        sources: [
          {
            logical: "meshes/clutter/common/commontableround01.nif",
            winner: { kind: "archive", mod: "<game data>", archive: "Skyrim - Meshes0.bsa", entry: "meshes/clutter/common/commontableround01.nif" },
            conflict: false,
          },
        ],
        stats: { requested: 1, resolved: 1 },
        missing: [],
      };
    });
    const tool = getTool("mo2_assets_resolve")!;
    const result = (await tool.handler(
      {
        virtual_paths: ["meshes/clutter/common/commontableround01.nif"],
        include_archives: true,
        collect_losers: true,
      },
      ctx,
    )) as { ok: boolean; result: { coverage: string; sources: Array<{ winner: { kind: string; archive: string } }> } };

    expect(captured.method).toBe("assets.resolve_paths");
    expect((captured.params as { collect_losers: boolean }).collect_losers).toBe(true);
    expect(result.ok).toBe(true);
    expect(result.result.coverage).toBe("loose_and_archive_members");
    expect(result.result.sources[0].winner.archive).toBe("Skyrim - Meshes0.bsa");
  });

  it("rejects a batch without include_archives instead of silently ignoring it", async () => {
    const ctx = await _buildCtx(async () => ({}));
    const tool = getTool("mo2_assets_resolve")!;
    const result = (await tool.handler({ virtual_paths: ["a.nif"] }, ctx)) as {
      ok: boolean;
      error?: { message: string };
    };
    expect(result.ok).toBe(false);
    expect(result.error?.message).toMatch(/include_archives/);
  });

  it("delegates to sidecar with virtual_path", async () => {
    const captured: Record<string, unknown> = {};
    const ctx = await _buildCtx(async (m, p) => {
      captured.method = m;
      captured.params = p;
      return { virtual_path: "Data/foo.dds", winner: "ModA", providers: ["ModA", "ModB"] };
    });
    const tool = getTool("mo2_assets_resolve")!;
    const result = (await tool.handler({ virtual_path: "Data/foo.dds" }, ctx)) as {
      ok: boolean;
      result: { winner: string };
    };
    expect(captured.method).toBe("assets.resolve_file");
    expect(result.ok).toBe(true);
    expect(result.result.winner).toBe("ModA");
  });
});
