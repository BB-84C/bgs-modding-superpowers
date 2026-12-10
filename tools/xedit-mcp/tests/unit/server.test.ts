import { describe, it, expect } from "vitest";
import { mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { buildServerToolset } from "../../src/index.js";
import { XeditSessionRuntime } from "../../src/runtime.js";
import { createAuditLogger } from "../../src/audit.js";
import type { DaemonAdapter, DaemonCall } from "../../src/daemon-adapter.js";
import { makeMockAdapter } from "../fixtures/daemon-mock.js";
import { PendingSaveTracker } from "../../src/pending-save.js";

const auditLogger = () => createAuditLogger({ baseDir: mkdtempSync(join(tmpdir(), "xedit-audit-")) });

/** Adapter whose responses are answered per command; unlisted commands fall back to the mock. */
function adapterWithError(command: string, code: string, message: string): DaemonAdapter {
  const base = makeMockAdapter({
    "system.describe": () => ({ gameMode: "Fallout4" }),
    "system.capabilities": () => ({ contractVersion: "0.34", commands: [command], supports: {} }),
    "files.list": () => ({ files: ["Fallout4.esm"] }),
    "session.get_dirty_state": () => ({ dirty: false, dirtyFiles: [], unsavedChangeCount: 0 }),
    "records.get": () => ({ formId: "0x0000003C" }),
  });
  return {
    async call(call: DaemonCall) {
      if (call.command === command) return { ok: false, command, error: { code, message } };
      return base.call(call);
    },
  };
}

describe("MCP server toolset", () => {
  it("registers exactly the Batch 1 tools and dispatches them", async () => {
    const adapter = makeMockAdapter({
      "system.describe": () => ({ gameMode: "Fallout4", dataPath: "C:/x" }),
      "system.capabilities": () => ({
        contractVersion: "0.10", commands: ["records.get"], supports: { iKnowWhatImDoing: true },
      }),
      "files.list": () => ({ files: ["Fallout4.esm", "Patch.esp"] }),
      "session.get_dirty_state": () => ({ dirty: false, dirtyFiles: [], unsavedChangeCount: 0 }),
      "records.get": () => ({ formId: "0x012345", editorId: "Foo" }),
      "records.winning_override": () => ({ file: "Patch.esp", formId: "0x012345" }),
      "records.base_record": () => ({ file: "Fallout4.esm" }),
      "records.conflict_status": () => ({ status: "no_conflict" }),
      "records.referenced_by": () => ({ referencers: [] }),
    });
    const ts = buildServerToolset({ adapter, sessionId: "test", auditDir: undefined });
    expect(ts.list().sort()).toEqual([
      "xedit_build_references",
      "xedit_call",
      "xedit_create_child_record",
      "xedit_diff_against_master",
      "xedit_find_record",
      "xedit_find_records_by_pattern",
      "xedit_inspect_conflicts",
      "xedit_inspect_conflicts_deep",
      "xedit_list_capabilities",
      "xedit_navigate_ancestry",
      "xedit_read_record",
      "xedit_session",
    ]);

    const sessionEnv = await ts.invoke("xedit_session", {});
    expect(sessionEnv.ok).toBe(true);

    const readEnv = await ts.invoke("xedit_read_record", { file: "Patch.esp", formId: "0x012345" });
    expect(readEnv.ok).toBe(true);
  });

  it("returns a structured refusal for an unknown tool name", async () => {
    const adapter = makeMockAdapter({});
    const ts = buildServerToolset({ adapter, sessionId: "test", auditDir: undefined });
    const env = await ts.invoke("xedit_nope", {});
    expect(env.ok).toBe(false);
    if (env.ok) throw new Error("expected refusal");
    expect(env.code).toBe("invalid_request");
  });

  it("lets xedit_session authoritative dirty readback clear stale tracker state", async () => {
    const tracker = new PendingSaveTracker();
    tracker.observeSuccessfulSave({ savePendingShutdownCount: 1 });
    const adapter = makeMockAdapter({
      "system.describe": () => ({ gameMode: "Fallout4" }),
      "system.capabilities": () => ({ contractVersion: "0.23", commands: [], supports: {} }),
      "files.list": () => ({ files: ["Fallout4.esm"] }),
      "session.get_dirty_state": () => ({
        dirty: false,
        dirtyFiles: [],
        unsavedChangeCount: 0,
        pendingShutdownFiles: [],
        pendingShutdownCount: 0,
      }),
    });
    const ts = buildServerToolset({ adapter, sessionId: "test", pendingSaveTracker: tracker });

    await ts.invoke("xedit_session", {});

    expect(tracker.snapshot()).toEqual({ count: 0, files: [] });
  });
});

describe("session context and reference-table facts", () => {
  const baseHandlers = {
    "system.describe": () => ({ gameMode: "Fallout4" }),
    "files.list": () => ({ files: ["Fallout4.esm"] }),
    "session.get_dirty_state": () => ({ dirty: false, dirtyFiles: [], unsavedChangeCount: 0 }),
  };

  it("says referencesBuilt is unknown when the contract does not report it", async () => {
    const ts = buildServerToolset({
      adapter: makeMockAdapter({
        ...baseHandlers,
        "system.capabilities": () => ({ contractVersion: "0.33", commands: [], supports: {} }),
      }),
      sessionId: "refs-unknown",
      auditDir: undefined,
    });
    expect(ts.contextEstablished()).toBe(false);
    const env = await ts.invoke("xedit_session", {});
    expect(ts.contextEstablished()).toBe(true);
    expect(ts.referencesReport()).toBeUndefined();
    const data = (env as { data: Record<string, unknown> }).data;
    // null is "the daemon did not say", which is not the same as false.
    expect(data.referencesBuilt).toBeNull();
    expect(data.referencesSource).toBe("not_reported");
  });

  it("reads the startup reference build from a reporting contract", async () => {
    const ts = buildServerToolset({
      adapter: makeMockAdapter({
        ...baseHandlers,
        "system.capabilities": () => ({
          contractVersion: "0.34", commands: [], supports: { buildRefsOption: true }, startup: { referencesBuilt: true },
        }),
      }),
      sessionId: "refs-reported",
      auditDir: undefined,
    });
    const env = await ts.invoke("xedit_session", {});
    expect(ts.referencesReport()).toEqual({ built: true, source: "capabilities.startup.referencesBuilt" });
    expect((env as { data: Record<string, unknown> }).data.buildRefsOption).toBe(true);
  });

  it("names the buildRefs launch flag when referenced_by has no reference table", async () => {
    const ts = buildServerToolset({
      adapter: adapterWithError("records.referenced_by", "references_not_built", "reference table not built"),
      sessionId: "refs-refused",
      auditDir: undefined,
    });
    await ts.invoke("xedit_session", {});
    const env = await ts.invoke("xedit_call", {
      command: "records.referenced_by",
      args: { file: "Fallout4.esm", formId: "0x0000003C" },
    });
    expect(env.ok).toBe(false);
    expect((env as { hint?: string }).hint).toMatch(/buildRefs: true/);
  });
});

describe("domain tools re-observe a session whose toolset was rebuilt", () => {
  /** A ready runtime whose context was never built, as after an adoption or a relaunch. */
  const readyRuntime = (adapter: DaemonAdapter) => {
    const rt = new XeditSessionRuntime({ id: "xs_autobserve", audit: auditLogger() });
    rt.adopt(
      { pid: process.pid, adapter, waitForExit: async () => false, stop: async () => {} },
      { launchMode: "stock-read-only", clientScript: "C:\\x\\client.ps1", launcherPath: "C:\\x\\xEdit.exe", gameMode: "SkyrimSE", dataPath: "C:\\x\\Data" },
    );
    return rt;
  };

  const readMock = () => makeMockAdapter({
    "system.describe": () => ({ gameMode: "Fallout4" }),
    "system.capabilities": () => ({ contractVersion: "0.33", commands: ["records.get"], supports: {} }),
    "files.list": () => ({ files: ["Fallout4.esm"] }),
    "session.get_dirty_state": () => ({ dirty: false, dirtyFiles: [], unsavedChangeCount: 0 }),
    "records.get": () => ({ formId: "0x0000003C", editorId: "Autobserve" }),
  });

  it("builds the context on the first domain call instead of refusing it", async () => {
    const rt = readyRuntime(readMock());
    expect(rt.toolset?.contextEstablished()).toBe(false);
    const result = await rt.handleTool("xedit_call", { command: "records.get", args: { file: "Fallout4.esm", formId: "0x0000003C" } });
    const body = JSON.parse(result.content[0].text as string) as { ok: boolean; data?: Record<string, unknown>; code?: string };
    expect(body.code).toBeUndefined();
    expect(body.ok).toBe(true);
    expect(body.data?.contextAutoObserved).toBe(true);
    expect(rt.toolset?.contextEstablished()).toBe(true);
  });

  it("reports the reference build it asked for in status", async () => {
    const rt = new XeditSessionRuntime({ id: "xs_startrefs", audit: auditLogger() });
    rt.target = {
      launchMode: "stock-read-only", clientScript: "C:\\x\\client.ps1", launcherPath: "C:\\x\\xEdit.exe",
      gameMode: "SkyrimSE", dataPath: "C:\\x\\Data", buildRefs: true,
    };
    rt.adopt(
      { pid: process.pid, adapter: readMock(), waitForExit: async () => false, stop: async () => {} },
      rt.target,
    );
    const result = await rt.handleTool("xedit_status", {});
    const body = JSON.parse(result.content[0].text as string) as { data: Record<string, unknown> };
    expect(body.data.buildRefs).toBe(true);
    expect(body.data.referencesBuilt).toBeNull();
    expect(body.data.referencesSource).toBe("not_observed");
  });
});
