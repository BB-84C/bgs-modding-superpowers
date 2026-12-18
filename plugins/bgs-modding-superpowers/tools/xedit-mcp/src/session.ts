import type { DaemonAdapter } from "./daemon-adapter.js";
import type { ToolContext, CapabilitiesSnapshot } from "./types.js";

export interface BuildContextOptions {
  adapter: DaemonAdapter;
  sessionId: string;
  daemonPid?: number;
  mcpModeActive?: boolean;
}

function recordOf(value: unknown): Record<string, unknown> | undefined {
  return value !== null && typeof value === "object" && !Array.isArray(value)
    ? value as Record<string, unknown> : undefined;
}

function firstBoolean(...values: unknown[]): boolean | undefined {
  for (const value of values) if (typeof value === "boolean") return value;
  return undefined;
}

export async function buildContext(opts: BuildContextOptions): Promise<ToolContext> {
  const { adapter, sessionId } = opts;

  const [describeRes, capsRes, filesRes] = await Promise.all([
    adapter.call({ command: "system.describe", args: {} }),
    adapter.call({ command: "system.capabilities", args: {} }),
    adapter.call({ command: "files.list", args: {} }),
  ]);

  const describe = describeRes.ok ? (describeRes.result as Record<string, unknown>) : {};
  const caps = capsRes.ok ? (capsRes.result as Record<string, unknown>) : {};
  const filesResult = filesRes.ok ? (filesRes.result as { files?: unknown }) : {};
  // The daemon returns files as an array of objects (`{name, loadOrder, fileName, ...}`),
  // while unit-test mocks supply a plain `string[]`. Accept both shapes and extract the
  // canonical plugin name (preferring `name`, falling back to `fileName`).
  const loadOrder = Array.isArray(filesResult.files)
    ? (filesResult.files as unknown[])
        .map((f) => {
          if (typeof f === "string") return f;
          if (f && typeof f === "object") {
            const obj = f as Record<string, unknown>;
            if (typeof obj.name === "string") return obj.name;
            if (typeof obj.fileName === "string") return obj.fileName;
          }
          return "";
        })
        .filter((s) => s.length > 0)
    : [];

  const supports = (caps.supports ?? {}) as Record<string, unknown>;
  const startup = recordOf(caps.startup ?? supports.startup);
  // Contract 0.34 reports the startup reference build as capabilities.startup
  // .referencesBuilt; older daemons say nothing, and absence must stay distinct
  // from an explicit false or a -buildrefs launch looks like "not built".
  const referencesBuilt = firstBoolean(
    startup?.referencesBuilt,
    supports.referencesBuilt,
    startup?.buildRefs,
  );
  const referencesSource = startup?.referencesBuilt !== undefined ? "capabilities.startup.referencesBuilt"
    : supports.referencesBuilt !== undefined ? "capabilities.supports.referencesBuilt"
    : "not_reported";

  const capabilities: CapabilitiesSnapshot = {
    contractVersion: String(caps.contractVersion ?? "unknown"),
    // Prefer the friendly `gameName` ("Fallout4") over the internal `gameMode`
    // token ("gmFO4"). Fall back to gameMode for adapters/tests that only set
    // the latter (e.g. the existing unit test mock).
    gameMode: String(describe.gameName ?? describe.gameMode ?? "unknown"),
    commands: Array.isArray(caps.commands) ? (caps.commands as string[]) : [],
    supports,
    fetchedAt: new Date().toISOString(),
  };
  if (referencesBuilt !== undefined) {
    capabilities.referencesBuilt = referencesBuilt;
    capabilities.referencesSource = referencesSource;
  }
  if (supports.buildRefsOption !== undefined) capabilities.buildRefsOption = supports.buildRefsOption === true;

  // Consent is advertised by the daemon under the supports tree, but NOT at the
  // top level. xEdit r6 places the same boolean under TWO nested keys (both
  // reflect the single `-IKnowWhatImDoing` CLI flag):
  //   supports.elementsMutation.iKnowWhatImDoing
  //   supports.scripts.execution.iKnowWhatImDoing
  // Empirically verified 2026-06-18 against FO4Edit 4.1.6r6 daemon: launching
  // with the flag set both nested keys to `true` and left `supports.iKnowWhatImDoing`
  // (top-level) undefined. The pre-r6 code path read the non-existent top-level
  // field and projected `consentEnabled: false` regardless of the flag — that
  // bug was invisible until issue #8 wired the flag forwarding end-to-end. Read
  // either nested path (we OR them for robustness against future schema shifts).
  const elementsMutation = (supports.elementsMutation ?? {}) as Record<string, unknown>;
  const scriptsBlock = (supports.scripts ?? {}) as Record<string, unknown>;
  const scriptsExec = (scriptsBlock.execution ?? {}) as Record<string, unknown>;
  const consentEnabled =
    elementsMutation.iKnowWhatImDoing === true ||
    scriptsExec.iKnowWhatImDoing === true;

  return {
    sessionId,
    daemonPid: opts.daemonPid,
    mcpModeActive: opts.mcpModeActive ?? false,
    loadOrder,
    consentEnabled,
    capabilities,
  };
}
