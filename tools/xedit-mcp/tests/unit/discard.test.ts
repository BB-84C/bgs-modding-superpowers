import { describe, expect, it, vi } from "vitest";
import { buildServerToolset, XeditSessionRuntime } from "../../src/runtime.js";
import { makeMockAdapter } from "../fixtures/daemon-mock.js";

function fixture() {
  const patch = "Scratch.esp";
  const summary = { fileName: patch, loadOrderFileId: "01" };
  let delayRead: Promise<void> | undefined;
  let dirty: Record<string, unknown> = {
    dirty: true, dirtyFiles: [summary], unsavedChangeCount: 1,
    pendingShutdownCount: 0, pendingShutdownFiles: [],
  };
  const canned = makeMockAdapter({
    "system.describe": () => ({ gameMode: "SkyrimSE" }),
    "system.capabilities": () => ({ contractVersion: "0.40", commands: ["files.create", "scripts.run"] }),
    "files.list": () => ({ files: [{ fileName: "Skyrim.esm" }] }),
    "session.get_dirty_state": () => dirty,
    "files.create": () => ({ changed: true, file: summary }),
    "session.save": () => { throw new Error("uncertain save response"); },
    "scripts.run": () => ({}),
  });
  const adapter: typeof canned = { async call(input) {
    if (input.command === "session.get_dirty_state") await delayRead;
    return canned.call(input);
  } };
  const stop = vi.fn(async (_abandon?: boolean) => {});
  const audit = { append: vi.fn(async () => {}) };
  const id = "xs_a11ce777";
  const runtime = new XeditSessionRuntime({ id, audit });
  runtime.target = { launchMode: "mo2" } as NonNullable<typeof runtime.target>;
  runtime.state = { status: "ready", pid: process.pid, since: 1 };
  runtime.daemonRef = { pid: process.pid, adapter, stop } as NonNullable<typeof runtime.daemonRef>;
  runtime.toolset = buildServerToolset({ sessionId: id, adapter, audit });
  const rpc = async (name: string, args: Record<string, unknown> = {}) => JSON.parse((await runtime.handleTool(name, { session: id, ...args })).content[0].text);
  const create = async () => expect((await rpc("xedit_call", { command: "files.create", args: { fileName: patch } })).ok).toBe(true);
  return { create, rpc, stop, audit, patch,
    holdDirtyRead: (promise: Promise<void>) => { delayRead = promise; },
    setDirty: (overrides: Record<string, unknown>) => { dirty = { ...dirty, ...overrides }; },
  };
}

describe("xedit_stop discard", () => {
  it("closes for only a native-confirmed new unsaved file, never implicitly", async () => {
    const f = fixture();
    await f.create();
    expect(await f.rpc("xedit_stop")).toMatchObject({ ok: false, code: "dirty_state" });
    expect(f.stop).not.toHaveBeenCalled();
    expect(await f.rpc("xedit_stop", { discard: true })).toMatchObject({ ok: true, data: { status: "not_started", discardedFiles: [f.patch] } });
    expect(f.stop).toHaveBeenCalledTimes(1);
  });

  it.each([
    ["unknown", { dirtyFiles: [{ fileName: "Existing.esp", loadOrderFileId: "02" }] }, "discard_not_safe"],
    ["different instance", { dirtyFiles: [{ fileName: "Scratch.esp", loadOrderFileId: "02" }] }, "discard_not_safe"],
    ["pending save", { pendingShutdownCount: 1, pendingShutdownFiles: [{ file: "Scratch.esp" }] }, "pending_save"],
    ["missing pending authority", { pendingShutdownCount: undefined }, "discard_not_safe"],
    ["malformed dirty", { dirty: undefined }, "discard_not_safe"],
  ])("keeps the process running for %s", async (_label, state, code) => {
    const f = fixture(); await f.create(); f.setDirty(state);
    expect(await f.rpc("xedit_stop", { discard: true })).toMatchObject({ ok: false, code });
    expect(f.stop).not.toHaveBeenCalled();
  });

  it("will not race a pending tool call", async () => {
    const f = fixture(); await f.create();
    let release!: () => void;
    f.holdDirtyRead(new Promise<void>(resolve => { release = resolve; }));
    const read = f.rpc("xedit_dirty");
    try {
      expect(await f.rpc("xedit_stop", { discard: true })).toMatchObject({ ok: false, code: "lifecycle_busy" });
      expect(f.stop).not.toHaveBeenCalled();
    } finally { release(); await read; }
  });

  it("will not discard an unobserved patch or combine discard and force", async () => {
    const f = fixture();
    expect(await f.rpc("xedit_stop", { discard: true })).toMatchObject({ ok: false, code: "discard_not_safe" });
    expect(await f.rpc("xedit_stop", { discard: true, force: true })).toMatchObject({ ok: false, code: "invalid_request" });
    expect(f.stop).not.toHaveBeenCalled();
  });

  it.each(["session.save", "scripts.run"])("revokes uncertain unsaved provenance after %s", async command => {
    const f = fixture(); await f.create(); await f.rpc("xedit_call", { command });
    expect(await f.rpc("xedit_stop", { discard: true })).toMatchObject({ ok: false, code: "discard_not_safe" });
    expect(f.stop).not.toHaveBeenCalled();
  });
});
