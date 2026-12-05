import { describe, expect, it, vi } from "vitest";
import { readFileSync } from "node:fs";
import { BindingManager } from "../src/binding.js";
import { dispatchToolCall } from "../src/dispatch.js";
import { getTool } from "../src/tool-registry.js";

vi.mock("node:child_process", async (original) => ({ ...(await original<typeof import("node:child_process")>()),
  execFile: vi.fn(() => { throw Error("No OS child may be created in this package test"); }),
}));

// This same external test is run on the unmodified candidate point (red) and integration (green).
describe("mo2_observe_target public package integration", () => {
  it("imports the observer at the actual MCP entry and keeps the bridge/helper contract", async () => {
    const code = readFileSync(new URL("../src/index.ts", import.meta.url), "utf8");
    expect(code).toContain('import "./tools/target-observation.js"');
    await import("../src/tools/target-observation.js");
    expect(getTool("mo2_observe_target")?.tier).toBe("T1");
    expect(readFileSync(new URL("../peer/observe.py", import.meta.url), "utf8")).toContain("peer-close-v1");
  });
  it("denies unapproved and extra parameters without a query or binding change", async () => {
    await import("../src/tools/target-observation.js");
    const cp = await import("node:child_process");
    const binding = new BindingManager();
    const before = binding.getSnapshot();
    vi.stubEnv("BGS_MO2_TARGET_OBSERVATION", "[]");
    try {
      const ctx = { binding, sessionId: "fixture-session", audit: { log: async () => {} } } as unknown as Parameters<typeof dispatchToolCall>[0]["ctx"];
      const call = async (rawArgs: unknown) => JSON.parse((await dispatchToolCall({ toolName: "mo2_observe_target", rawArgs, ctx, rules: [] })).content[0].text);
      expect(await call({ target_id: "private-target" })).toMatchObject({ ok: false, error: { code: "target_observation_not_granted" } });
      expect(await call({ target_id: "private-target", pid: 10 })).toMatchObject({ ok: false, error: { code: "invalid_arguments" } });
      expect(binding.getSnapshot()).toEqual(before);
      expect(cp.execFile).not.toHaveBeenCalled();
    } finally { vi.unstubAllEnvs(); }
  });
});
