import { beforeAll, describe, expect, it, vi } from "vitest";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import { BindingManager } from "../../src/binding.js";
import type { PipeClient } from "../../src/pipe-client.js";
import { getTool } from "../../src/tool-registry.js";
import type { ToolContext } from "../../src/types.js";

async function fixture(mode: "live" | "offline" | "unsupported" | "switches" | "mismatched-path") {
  const mo2Root = await createTrackedTempDir("list-profile-scope-");
  const profilePath = (name: string) => join(mo2Root, "profiles", name);
  await writeFile(join(mo2Root, "ModOrganizer.ini"), "[General]\nselected_profile=A\ngameName=SkyrimSE\n");
  for (const profile of ["A", "B"]) {
    const path = profilePath(profile);
    await mkdir(path, { recursive: true });
    await writeFile(join(path, "plugins.txt"), profile === "A" ? "*Shared.esp\nOther.esp\n" : "Shared.esp\n*Other.esp\n");
    await writeFile(join(path, "modlist.txt"), profile === "A" ? "+Shared\n-Other\n" : "+Other\n-Shared\n");
  }
  let checks = 0;
  const call = vi.fn(async (method: string) => {
    switch (method) {
      case "profile.active": {
        checks++;
        if (mode === "unsupported") return { ok: false, error: { code: "method_not_found" } };
        const name = mode === "switches" && checks % 2 === 0 ? "B" : "A";
        return { ok: true, result: { name, path: profilePath(mode === "mismatched-path" ? "B" : name) } };
      }
      case "plugins.list": return { ok: true, result: { plugins: [{ name: "Shared.esp", enabled: true, priority: 7, origin: "only-A" }] } };
      case "mods.list": return { ok: true, result: { mods: [{ name: "Shared", priority: 11 }] } };
      default: throw new Error(`unexpected test broker method: ${method}`);
    }
  });
  const binding = new BindingManager({ initialContext: {
    mo2Root,
    config: { mo2Root, permissionCeiling: "read-only", allowedProfiles: ["A"], deny: [], snapshotRoot: mo2Root, auditRoot: mo2Root },
    pipeClient: mode === "offline" ? undefined : { call, isConnected: () => true } as unknown as PipeClient,
  } });
  const ctx = { binding } as ToolContext;
  return { call, ctx };
}

async function lists(ctx: ToolContext, profile: string) {
  const args = { profile, enrich: true };
  const p = await getTool("mo2_pluginlist")!.handler(args, ctx) as { ok: true; result: { profile: string; plugins: Array<Record<string, unknown>> } };
  const m = await getTool("mo2_modlist")!.handler(args, ctx) as { ok: true; result: { profile: string; mods: Array<Record<string, unknown>> } };
  expect(p.ok && m.ok && p.result.profile === profile && m.result.profile === profile).toBe(true);
  return { plugins: p.result.plugins, mods: m.result.mods };
}

describe("same instance, different profiles in plugin/mod lists", () => {
  beforeAll(async () => {
    await import("../../src/tools/mo2-pluginlist.js");
    await import("../../src/tools/mo2-modlist.js");
  });

  it("retains B disk-enabled flags, ranks and order while the broker is active on A", async () => {
    const { ctx, call } = await fixture("live");
    const { plugins, mods } = await lists(ctx, "B");
    expect(plugins[0]).toMatchObject({ name: "Shared.esp", enabled: false, gui_rank: 1 });
    expect(plugins[0]).not.toHaveProperty("priority");
    expect(plugins[0]).not.toHaveProperty("origin");
    expect(mods.map(m => [m.name, m.enabled, m.priority, m.gui_rank])).toEqual([["Shared", false, 0, 1], ["Other", true, 1, 2]]);
    expect(mods[0]).not.toHaveProperty("live_priority");
    expect(call.mock.calls.map(([name]) => name)).toEqual(["profile.active", "profile.active"]);
  });

  it("still enriches A when the broker confirms the exact profile", async () => {
    const { ctx } = await fixture("live");
    const { plugins, mods } = await lists(ctx, "A");
    expect(plugins[0]).toMatchObject({ enabled: true, priority: 7, gui_rank: 8, origin: "only-A" });
    expect(mods.find(m => m.name === "Shared")).toMatchObject({ enabled: true, priority: 1, live_priority: 11, gui_rank: 12 });
  });

  it.each(["offline", "unsupported", "switches", "mismatched-path"] as const)("keeps plain A disk reads when profile identity is %s", async mode => {
    const { ctx, call } = await fixture(mode);
    const { plugins, mods } = await lists(ctx, "A");
    expect(plugins[0]).toMatchObject({ enabled: true, gui_rank: 1 });
    expect(plugins[0]).not.toHaveProperty("priority");
    expect(mods.find(m => m.name === "Shared")).not.toHaveProperty("live_priority");
    if (mode === "offline") expect(call).not.toHaveBeenCalled();
  });
});
