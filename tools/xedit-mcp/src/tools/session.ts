import type { DaemonAdapter } from "../daemon-adapter.js";
import type { AuditLogger } from "../audit.js";
import type { Envelope, ToolContext } from "../types.js";
import { ok as okEnv, refuse } from "../envelope.js";
import { MCP_ERROR_CODES } from "../types.js";
import { buildContext } from "../session.js";
import { emitAudit } from "../audit-line.js";
import { dirtyFileNames } from "../pending-save.js";

export interface XeditSessionToolOptions {
  adapter: DaemonAdapter;
  sessionId: string;
  daemonPid?: number;
  mcpModeActive?: boolean;
  /** Optional. When present, every xedit_session call emits an audit line. */
  audit?: AuditLogger;
  /** Receives only successful daemon dirty-state readbacks. */
  onDirtyStateReadback?: (result: unknown) => void;
}

export interface XeditSessionTool {
  /** The MCP tool handler. */
  tool: (args: Record<string, unknown>) => Promise<Envelope>;
  /** Access the most recently built ToolContext (for other tools to share). */
  getContext: () => ToolContext | undefined;
}

export function xeditSessionTool(opts: XeditSessionToolOptions): XeditSessionTool {
  let ctx: ToolContext | undefined;
  return {
    tool: async (args: Record<string, unknown>): Promise<Envelope> => {
      let env: Envelope;
      try {
        ctx = await buildContext(opts);
        const dirtyRes = await opts.adapter.call({ command: "session.get_dirty_state", args: {} });
        if (dirtyRes.ok) opts.onDirtyStateReadback?.(dirtyRes.result);
        const dirty = dirtyRes.ok
          ? (dirtyRes.result as {
              dirty?: boolean;
              dirtyFiles?: unknown;
              unsavedChangeCount?: number;
            })
          : {};
        env = okEnv({
          tool: "xedit_session",
          summary: `daemon ready (${ctx.capabilities?.gameMode ?? "?"}, ${ctx.loadOrder?.length ?? 0} files)`,
          status: "completed",
          data: {
            gameMode: ctx.capabilities?.gameMode,
            contractVersion: ctx.capabilities?.contractVersion,
            loadOrderSize: ctx.loadOrder?.length ?? 0,
            consentEnabled: !!ctx.consentEnabled,
            mcpModeActive: !!ctx.mcpModeActive,
            dirty: dirty.dirty === true,
            // Absent on daemons whose contract does not report it: null is "unknown",
            // not "not built". records.referenced_by tells you the difference at use time.
            referencesBuilt: ctx.capabilities?.referencesBuilt ?? null,
            referencesSource: ctx.capabilities?.referencesSource ?? "not_reported",
            buildRefsOption: ctx.capabilities?.buildRefsOption ?? null,
          },
          dirty: {
            files: dirtyFileNames(dirty.dirtyFiles),
            unsavedChangeCount: dirty.unsavedChangeCount ?? 0,
          },
        });
      } catch (err) {
        env = refuse({
          tool: "xedit_session",
          summary: "Failed to build session context",
          code: MCP_ERROR_CODES.STATE_VIOLATION,
          hint: (err as Error).message,
        });
      }
      if (opts.audit) {
        // Use the real ctx when buildContext succeeded; otherwise synthesize the
        // minimal { sessionId, daemonPid } from opts so the audit line still
        // carries the lifecycle identifiers for the failed call.
        const auditCtx =
          ctx ?? { sessionId: opts.sessionId, daemonPid: opts.daemonPid };
        await emitAudit({ audit: opts.audit, tool: "xedit_session", args, env, ctx: auditCtx });
      }
      return env;
    },
    getContext: () => ctx,
  };
}
