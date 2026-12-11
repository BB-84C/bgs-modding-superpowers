import { beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { getTool, _clearToolsForTests } from "../../src/tool-registry.js";
import { PlanCache } from "../../src/plan-apply.js";
import { SnapshotManager } from "../../src/snapshot.js";
import { AuditLogger } from "../../src/audit.js";
import type { ToolContext } from "../../src/types.js";

const mock = vi.hoisted(() => ({ run: vi.fn(), connect: vi.fn(), broker: vi.fn(), close: vi.fn() }));
vi.mock("node:child_process", async (load) => ({
  ...await load<typeof import("node:child_process")>(),
  execFile: (command: string, args: string[], options: unknown, cb: (e: Error | null, value?: unknown) => void) => {
    try { cb(null, { stdout: JSON.stringify(mock.run(command, args, options)) }); }
    catch (error) { cb(error as Error); }
  },
}));
vi.mock("../../src/pipe-client.js", () => ({
  PipeClient: vi.fn().mockImplementation(() => ({ discoverAndConnect: mock.connect, call: mock.broker, close: mock.close,
    connectedEndpoint: () => "mo2-control-plane-777" })),
}));

async function fixture(allowedProfiles = ["Default", "ProfileB"]): Promise<{ root: string; ctx: ToolContext }> {
  const root = await createTrackedTempDir("mo2-switch-");
  for (const profile of ["Default", "ProfileB"]) await mkdir(join(root, "profiles", profile), { recursive: true });
  await writeFile(join(root, "ModOrganizer.ini"), "[General]\nselected_profile=@ByteArray(Default)\n");
  const ctx: ToolContext = {
    config: { mo2Root: root, permissionCeiling: "full-control", allowedProfiles, deny: [],
      snapshotRoot: join(root, "snapshots"), auditRoot: join(root, "audit") },
    sessionId: "test", plans: new PlanCache(),
    snapshots: new SnapshotManager(join(root, "snapshots"), "test"),
    audit: new AuditLogger(join(root, "audit"), "test"),
  };
  return { root, ctx };
}

async function planApply(ctx: ToolContext, options: Record<string, unknown> = {}) {
  const tool = getTool("mo2_switch_profile")!;
  const plan = await tool.handler(tool.inputSchema.parse({ mode: "plan", new_profile: "ProfileB", ...options }), ctx) as {
    result: { planId: string; lease_token: string };
  };
  return tool.handler({ mode: "apply", plan_id: plan.result.planId, lease_token: plan.result.lease_token }, ctx);
}

const started = { ok: true, pid: 777, previousProfile: "Default", leaseToken: "0123456789abcdef0123456789abcdef", launch: { state: "desktop_launch_verified" } };

describe("mo2_switch_profile", () => {
  beforeAll(async () => { _clearToolsForTests(); await import("../../src/tools/mo2-switch-profile.js"); });
  beforeEach(() => {
    vi.clearAllMocks();
    mock.run.mockReset().mockReturnValue(started);
    mock.connect.mockResolvedValue(undefined);
    mock.broker.mockResolvedValue({ ok: true, result: { name: "ProfileB" } });
  });

  it("refuses profiles outside the binding's allowlist without invoking the launcher", async () => {
    const { ctx } = await fixture(["Default"]);
    await expect(planApply(ctx)).rejects.toThrow(/profile_not_allowed/);
    expect(mock.run).not.toHaveBeenCalled();
  });

  it("plan previews default exit restoration without invoking the launcher", async () => {
    const { ctx } = await fixture();
    const tool = getTool("mo2_switch_profile")!;
    const p = await tool.handler(tool.inputSchema.parse({ mode: "plan", new_profile: "ProfileB" }), ctx);
    expect(p).toMatchObject({ ok: true, result: { diff: expect.stringContaining("restore the previous value after exit") } });
    expect(mock.run).not.toHaveBeenCalled();
  });

  it("uses the shared launcher, connects to the issued PID and attests the live profile", async () => {
    const { ctx, root } = await fixture();
    await expect(planApply(ctx)).resolves.toMatchObject({ ok: true, result: { new_profile: "ProfileB", old_profile: "Default", mo2_pid: 777, restore_on_exit: true } });
    expect(mock.run.mock.calls[0][1]).toEqual(["-NoProfile", "-NonInteractive", "-File", expect.stringMatching(/mo2-profile-launch\.ps1$/),
      "-Action", "Switch", "-Mo2Root", root, "-Profile", "ProfileB", "-Restore", "yes"]);
    expect(mock.run).toHaveBeenCalledTimes(1);
    expect(mock.connect).toHaveBeenCalledWith(root, 1500, { expectedPid: 777 });
    expect(mock.broker).toHaveBeenCalledWith("profile.active", {}, 3000);
  });

  it("commits a permanent selection only after live profile attestation", async () => {
    const { ctx } = await fixture();
    await planApply(ctx, { restore_on_exit: false });
    expect(mock.run.mock.calls[0][1].slice(-2)).toEqual(["-Restore", "no"]);
    expect(mock.run.mock.calls[1][1].slice(-4)).toEqual(["-Action", "Commit", "-Token", started.leaseToken]);
    expect(mock.broker.mock.invocationCallOrder[0]).toBeLessThan(mock.run.mock.invocationCallOrder[1]);
  });

  it("aborts and reports recovery if the broker attests a different live profile", async () => {
    const { ctx } = await fixture();
    mock.broker.mockResolvedValue({ ok: true, result: { name: "Default" } });
    mock.run.mockReturnValueOnce(started).mockReturnValueOnce({ ok: true, restoration: "restored" });
    await expect(planApply(ctx, { restore_on_exit: false })).rejects.toThrow(/recovery: restored/);
    expect(mock.run.mock.calls[1][1].slice(-4)).toEqual(["-Action", "Abort", "-Token", started.leaseToken]);
    expect(ctx.pipeClient).toBeUndefined();
  });

  it("exposes modal blockage and the retained restoration without attaching a broker", async () => {
    const { ctx } = await fixture();
    mock.run.mockReturnValue({ ok: false, error: "blocked_by_dialog: human decision", restoration: "pending_until_exit", slotHolder: "owned" });
    await expect(planApply(ctx)).rejects.toThrow(/blocked_by_dialog.*restore=pending_until_exit; slot=owned/);
    expect(mock.connect).not.toHaveBeenCalled();
  });
});
