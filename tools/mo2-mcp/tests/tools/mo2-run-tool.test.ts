import { describe, it, expect, beforeAll, vi } from "vitest";
import { mkdtemp, mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { tmpdir } from "node:os";
import { EventEmitter } from "node:events";
import { spawn } from "node:child_process";
import { getTool, _clearToolsForTests } from "../../src/tool-registry.js";
import { PlanCache } from "../../src/plan-apply.js";
import { SnapshotManager } from "../../src/snapshot.js";
import { AuditLogger } from "../../src/audit.js";
import type { ToolContext } from "../../src/types.js";

vi.mock("node:child_process", () => ({
  spawn: vi.fn(),
  // execFile is reached transitively through binding.ts -> detection.ts top-level
  // `const execFileP = promisify(execFile)`. Stub it to silence the "No 'execFile'
  // export is defined" hoist-time error; tests in this file never trigger detection.
  execFile: vi.fn(),
}));

async function _fixture(): Promise<{ root: string; ctx: ToolContext }> {
  const root = await createTrackedTempDir("mo2-run-");
  await mkdir(join(root, "profiles", "Default"), { recursive: true });
  await writeFile(join(root, "profiles", "Default", "modlist.txt"), "", "utf8");
  await writeFile(join(root, "profiles", "Default", "plugins.txt"), "", "utf8");
  await mkdir(join(root, "mods"), { recursive: true });
  await writeFile(
    join(root, "ModOrganizer.ini"),
    [
      "[General]",
      "game=fallout4",
      "[Settings]",
      `base_directory=${root}`,
      "[customExecutables]",
      "size=1",
      "1\\title=xEdit",
      "1\\binary=C:/Tools/xEdit/xEdit.exe",
      "1\\arguments=-FO4",
      "",
    ].join("\n"),
    "utf8",
  );

  const ctx: ToolContext = {
    config: {
      mo2Root: root,
      permissionCeiling: "full-control",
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
  return { root, ctx };
}

/**
 * Fixture whose tool item points at a .bat wrapper (the Classic SSEEdit shape:
 * runTES5EditCN.bat containing `hdtTES5EditUTF8_loader.exe SSEEdit.exe`).
 */
async function _wrapperFixture(): Promise<{ root: string; ctx: ToolContext; bat: string; loader: string }> {
  const root = await createTrackedTempDir("mo2-run-bat-");
  const toolsDir = join(root, "Tools", "TES5Edit");
  await mkdir(toolsDir, { recursive: true });
  const bat = join(toolsDir, "runTES5EditCN.bat");
  const loader = join(toolsDir, "hdtTES5EditUTF8_loader.exe");
  await writeFile(bat, "hdtTES5EditUTF8_loader.exe SSEEdit.exe\n", "utf8");
  await writeFile(loader, "", "utf8");
  await mkdir(join(root, "profiles", "Default"), { recursive: true });
  await writeFile(join(root, "profiles", "Default", "modlist.txt"), "", "utf8");
  await writeFile(join(root, "profiles", "Default", "plugins.txt"), "", "utf8");
  await writeFile(
    join(root, "ModOrganizer.ini"),
    [
      "[General]",
      "game=skyrimSE",
      "[Settings]",
      `base_directory=${root}`,
      "[customExecutables]",
      "size=2",
      "1\\title=SSEEdit",
      `1\\binary=${bat.replace(/\\/g, "/")}`,
      "2\\title=Loader",
      `2\\binary=${loader.replace(/\\/g, "/")}`,
      "",
    ].join("\n"),
    "utf8",
  );
  const ctx: ToolContext = {
    config: {
      mo2Root: root,
      permissionCeiling: "full-control",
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
  return { root, ctx, bat, loader };
}
describe("mo2_run_tool", () => {
  beforeAll(async () => {
    _clearToolsForTests();
    await import("../../src/tools/mo2-run-tool.js");
  });

  it("plan returns diff mentioning the configured executable binary", async () => {
    const { ctx } = await _fixture();
    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler(
      { mode: "plan", title: "xEdit" },
      ctx,
    )) as { ok: boolean; result: { diff: string } };

    expect(plan.ok).toBe(true);
    expect(plan.result.diff).toContain("C:/Tools/xEdit/xEdit.exe");
  });

  it("plan throws executable_not_found and lists configured titles", async () => {
    const { ctx } = await _fixture();
    const tool = getTool("mo2_run_tool")!;

    await expect(
      tool.handler({ mode: "plan", title: "LOOT" }, ctx),
    ).rejects.toThrow(/executable_not_found: LOOT \(configured: xEdit\)/);
  });

  it("warns at plan time when the tool item is a .bat wrapper and names the real exe", async () => {
    const { ctx, bat, loader } = await _wrapperFixture();
    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler({ mode: "plan", title: "SSEEdit" }, ctx)) as {
      ok: boolean;
      result: { diff: string; warnings: string[] };
    };

    expect(plan.ok).toBe(true);
    expect(plan.result.diff).toContain("runTES5EditCN.bat");
    expect(plan.result.warnings.length).toBeGreaterThanOrEqual(2);
    expect(plan.result.warnings[0]).toMatch(/batch wrapper/);
    expect(plan.result.warnings[0]).toContain(bat.replace(/\//g, "\\"));
    // The suggestion is read out of the wrapper itself, not guessed.
    expect(plan.result.warnings[1]).toContain("hdtTES5EditUTF8_loader.exe");
    expect(plan.result.warnings[1]).toContain("SSEEdit.exe");
    expect(plan.result.warnings.join("\n")).toContain(loader.replace(/\//g, "\\"));
  });

  it("carries the plan warnings into the apply result", async () => {
    const { ctx, loader } = await _wrapperFixture();
    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler({ mode: "plan", title: "SSEEdit" }, ctx)) as {
      result: { planId: string; lease_token: string };
    };
    const child = new EventEmitter() as EventEmitter & { pid: number; unref: () => void };
    child.pid = 4242;
    child.unref = vi.fn();
    vi.mocked(spawn).mockReset();
    vi.mocked(spawn).mockReturnValue(child as never);

    const applied = (await tool.handler(
      { mode: "apply", plan_id: plan.result.planId, lease_token: plan.result.lease_token },
      ctx,
    )) as { ok: boolean; result: { warnings: string[] } };

    expect(applied.ok).toBe(true);
    expect(applied.result.warnings.join("\n")).toContain(loader.replace(/\//g, "\\"));
  });

  it("does not warn for a plain .exe tool item that exists", async () => {
    const { ctx } = await _wrapperFixture();
    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler({ mode: "plan", title: "Loader" }, ctx)) as {
      result: { warnings: string[] };
    };
    expect(plan.result.warnings).toEqual([]);
  });

  it("warns when the configured binary is missing from disk", async () => {
    const { ctx } = await _fixture();
    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler({ mode: "plan", title: "xEdit" }, ctx)) as {
      result: { warnings: string[] };
    };
    expect(plan.result.warnings).toHaveLength(1);
    expect(plan.result.warnings[0]).toMatch(/does not exist on disk: C:\\Tools\\xEdit\\xEdit\.exe/);
  });
  it("apply live starts and waits using snake_case broker methods", async () => {
    const { ctx } = await _fixture();
    const calls: Array<{ method: string; params: Record<string, unknown> }> = [];
    ctx.pipeClient = {
      call: async (method: string, params: Record<string, unknown>) => {
        calls.push({ method, params });
        if (method === "organizer.start_application") {
          return { ok: true, result: { handle: 42, executable: "xEdit" } };
        }
        if (method === "organizer.wait_for_application") {
          return { ok: true, result: { handle: 42, success: true, exit_code: 0 } };
        }
        throw new Error(`unmocked: ${method}`);
      },
      close: () => {},
      discoverAndConnect: async () => {},
      isConnected: () => true,
    } as unknown as ToolContext["pipeClient"];
    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler(
      { mode: "plan", title: "xEdit", wait: true },
      ctx,
    )) as { ok: boolean; result: { planId: string; lease_token: string } };

    const apply = (await tool.handler(
      { mode: "apply", plan_id: plan.result.planId, lease_token: plan.result.lease_token },
      ctx,
    )) as { ok: boolean; result: { handle: number; exit_code: number; success: boolean } };

    expect(apply.ok).toBe(true);
    expect(apply.result).toMatchObject({ handle: 42, exit_code: 0, success: true });
    expect(calls[0]).toEqual({
      method: "organizer.start_application",
      params: {
        executable: "xEdit",
        args: [],
        cwd: "",
        profile: "Default",
        forcedCustomOverwrite: "",
        ignoreCustomOverwrite: false,
      },
    });
    expect(calls[1]).toEqual({
      method: "organizer.wait_for_application",
      params: { handle: 42, refresh: true },
    });
  });

  it("apply offline spawns ModOrganizer.exe with run -e title", async () => {
    const { root, ctx } = await _fixture();
    const child = new EventEmitter() as EventEmitter & { pid: number; unref: () => void };
    child.pid = 1234;
    child.unref = vi.fn();
    vi.mocked(spawn).mockReset();
    vi.mocked(spawn).mockReturnValue(child as never);

    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler(
      { mode: "plan", title: "xEdit" },
      ctx,
    )) as { ok: boolean; result: { planId: string; lease_token: string } };

    const apply = (await tool.handler(
      { mode: "apply", plan_id: plan.result.planId, lease_token: plan.result.lease_token },
      ctx,
    )) as { ok: boolean; result: { pid: number; waiting: boolean; source: string } };

    expect(apply.ok).toBe(true);
    expect(apply.result).toMatchObject({ pid: 1234, waiting: false, source: "offline_cli" });
    expect(spawn).toHaveBeenCalledWith(
      join(root, "ModOrganizer.exe"),
      ["-p", "Default", "run", "-e", "xEdit"],
      { detached: true, stdio: "ignore" },
    );
    expect(child.unref).toHaveBeenCalledOnce();
  });

  // Live-broker defect (2026-12-09): mobase returns INVALID_HANDLE_VALUE on a
  // refused launch. Over JSON that is 2**64-1, which the old code accepted as a
  // handle, so a failed start reported "applied" while no process existed.
  it.each([
    ["INVALID_HANDLE_VALUE", 2 ** 64 - 1],
    ["zero", 0],
    ["negative", -1],
  ])("apply live rejects a %s start handle instead of reporting success", async (_label, handle) => {
    const { ctx } = await _fixture();
    ctx.pipeClient = {
      call: async (method: string) => {
        if (method === "organizer.start_application") {
          return { ok: true, result: { handle, executable: "xEdit" } };
        }
        throw new Error(`unmocked: ${method}`);
      },
      close: () => {},
      discoverAndConnect: async () => {},
      isConnected: () => true,
    } as unknown as ToolContext["pipeClient"];
    const tool = getTool("mo2_run_tool")!;
    const plan = (await tool.handler(
      { mode: "plan", title: "xEdit" },
      ctx,
    )) as { ok: boolean; result: { planId: string; lease_token: string } };

    await expect(
      tool.handler(
        { mode: "apply", plan_id: plan.result.planId, lease_token: plan.result.lease_token },
        ctx,
      ),
    ).rejects.toThrow(/start_application_invalid_handle/);
  });
});
