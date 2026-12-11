import { describe, it, expect } from "vitest";
import {
  makeBuildReferencesHandler,
  BUILD_REFERENCES_TIMEOUT_SECONDS,
} from "../../src/tools/build-references.js";
import { defaultRegistry } from "../../src/rules/registry.js";
import { createAuditLogger } from "../../src/audit.js";
import { makeMockAdapter } from "../fixtures/daemon-mock.js";
import type { DaemonAdapter } from "../../src/daemon-adapter.js";
import type { ToolContext } from "../../src/types.js";
import { createTrackedTempDirSync } from "./tracked-temp.js";

const ctx: ToolContext = {
  sessionId: "s",
  daemonPid: 1234,
  loadOrder: ["Skyrim.esm"],
  capabilities: {
    contractVersion: "0.36",
    gameMode: "SkyrimSE",
    commands: [],
    fetchedAt: "",
    referencesBuilt: false,
  },
};

describe("xedit_build_references tool", () => {
  const audit = createAuditLogger({ baseDir: createTrackedTempDirSync("xedit-mcp-buildrefs-") });

  it("owns a 900 s transport budget so the blocking build can finish", () => {
    expect(BUILD_REFERENCES_TIMEOUT_SECONDS).toBeGreaterThanOrEqual(900);
  });

  it("asks the adapter for that budget and reports the build facts", async () => {
    let seenTimeout: number | undefined;
    const adapter: DaemonAdapter = {
      async call(call) {
        seenTimeout = call.timeoutSeconds;
        expect(call.command).toBe("system.build_references");
        return {
          ok: true,
          command: "system.build_references",
          result: { alreadyBuilt: false, filesBuilt: 5, elapsedMs: 86843, referencesBuilt: true },
        };
      },
    };
    const handler = makeBuildReferencesHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({});
    expect(seenTimeout).toBe(BUILD_REFERENCES_TIMEOUT_SECONDS);
    if (!env.ok) throw new Error("expected ok");
    expect(env.data).toMatchObject({
      alreadyBuilt: false,
      filesBuilt: 5,
      elapsedMs: 86843,
      referencesBuilt: true,
    });
  });

  it("reports alreadyBuilt without pretending work happened", async () => {
    const adapter = makeMockAdapter({
      "system.build_references": () => ({
        alreadyBuilt: true,
        filesBuilt: 0,
        elapsedMs: 0,
        referencesBuilt: true,
      }),
    });
    const handler = makeBuildReferencesHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({});
    if (!env.ok) throw new Error("expected ok");
    expect(env.data).toMatchObject({ alreadyBuilt: true, filesBuilt: 0 });
    expect(env.summary).toMatch(/already built/i);
  });

  it("turns a transport timeout into a refusal that tells the caller not to restart", async () => {
    const adapter: DaemonAdapter = {
      async call() {
        throw new Error("pwsh timed out");
      },
    };
    const handler = makeBuildReferencesHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({});
    if (env.ok) throw new Error("expected refusal");
    expect(env.summary).toMatch(/did not answer/i);
    expect(env.hint).toMatch(/still be working/i);
    expect(env.detail).toMatchObject({ timeoutSeconds: BUILD_REFERENCES_TIMEOUT_SECONDS });
  });

  it("surfaces a daemon-side refusal with the daemon code", async () => {
    const adapter: DaemonAdapter = {
      async call() {
        return {
          ok: false,
          command: "system.build_references",
          error: { code: "not_ready", message: "daemon is not ready" },
        };
      },
    };
    const handler = makeBuildReferencesHandler({
      adapter,
      registry: defaultRegistry(),
      audit,
      getContext: () => ctx,
    });
    const env = await handler({});
    if (env.ok) throw new Error("expected refusal");
    expect(env.detail).toMatchObject({ daemonCode: "not_ready" });
  });
});
