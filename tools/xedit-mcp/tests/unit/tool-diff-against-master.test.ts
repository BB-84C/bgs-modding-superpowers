import { describe, it, expect } from "vitest";
import { makeDiffAgainstMasterHandler } from "../../src/tools/diff-against-master.js";
import { defaultRegistry } from "../../src/rules/registry.js";
import { createAuditLogger } from "../../src/audit.js";
import { makeMockAdapter } from "../fixtures/daemon-mock.js";
import type { ToolContext } from "../../src/types.js";
import { createTrackedTempDirSync } from "../unit/tracked-temp.js";

const ctx: ToolContext = {
  sessionId: "s",
  daemonPid: 1234,
  loadOrder: ["Skyrim.esm", "XeDiffTest.esp"],
  capabilities: { contractVersion: "0.36", gameMode: "SkyrimSE", commands: [], fetchedAt: "" },
};

describe("xedit_diff_against_master tool", () => {
  const audit = createAuditLogger({ baseDir: createTrackedTempDirSync("xedit-mcp-diff-") });

  it("returns the element-level diff with a directly reusable path", async () => {
    const adapter = makeMockAdapter({
      "records.diff_against_master": () => ({
        record: { file: "XeDiffTest.esp", formId: "00012FD6", signature: "LIGH", editorId: "MagicLightWhite01" },
        master: { file: "Skyrim.esm", formId: "00012FD6" },
        isOverride: true,
        diffCount: 1,
        truncated: false,
        diffs: [{ path: "[3]\\[1]", kind: "changed", old: "256", new: "100" }],
      }),
    });
    const handler = makeDiffAgainstMasterHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({ file: "XeDiffTest.esp", formId: "0x00012FD6" });
    expect(env.ok).toBe(true);
    if (!env.ok) throw new Error("expected ok");
    expect(env.data).toMatchObject({
      isOverride: true,
      diffCount: 1,
      truncated: false,
      diffs: [{ path: "[3]\\[1]", kind: "changed", old: "256", new: "100" }],
    });
  });

  it("strips a 0x prefix before calling the daemon", async () => {
    let seen = "";
    const adapter = makeMockAdapter({
      "records.diff_against_master": (args) => {
        seen = String((args as { formId?: unknown }).formId);
        return { diffCount: 0, diffs: [], isOverride: true };
      },
    });
    const handler = makeDiffAgainstMasterHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    await handler({ file: "XeDiffTest.esp", formId: "0x00012FD6" });
    expect(seen).toBe("00012FD6");
  });

  it("reports a non-override record as isOverride:false with zero diffs", async () => {
    const adapter = makeMockAdapter({
      "records.diff_against_master": () => ({
        record: { file: "Skyrim.esm", formId: "00012FD6", signature: "LIGH" },
        isOverride: false,
        diffCount: 0,
        truncated: false,
        diffs: [],
      }),
    });
    const handler = makeDiffAgainstMasterHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({ file: "Skyrim.esm", formId: "00012FD6" });
    if (!env.ok) throw new Error("expected ok");
    expect(env.data).toMatchObject({ isOverride: false, diffCount: 0, diffs: [] });
  });

  it("surfaces a daemon error as a refusal carrying the daemon code", async () => {
    const adapter = makeMockAdapter({
      "records.diff_against_master": () => {
        throw Object.assign(new Error("nope"), { code: "x" });
      },
    });
    // the mock throws, so build the failing envelope by hand instead
    const failing = {
      async call() {
        return {
          ok: false as const,
          command: "records.diff_against_master",
          error: { code: "record_not_found", message: "Automation record not found" },
        };
      },
    };
    const handler = makeDiffAgainstMasterHandler({
      adapter: failing,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({ file: "XeDiffTest.esp", formId: "00012FD6" });
    if (env.ok) throw new Error("expected refusal");
    expect(env.detail).toMatchObject({ daemonCode: "record_not_found" });
    void adapter;
  });

  it("refuses a malformed formId before touching the daemon", async () => {
    const adapter = makeMockAdapter({});
    const handler = makeDiffAgainstMasterHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({ file: "XeDiffTest.esp", formId: "zzz" });
    if (env.ok) throw new Error("expected refusal");
    expect(env.code).toMatch(/INVALID/i);
  });
});
