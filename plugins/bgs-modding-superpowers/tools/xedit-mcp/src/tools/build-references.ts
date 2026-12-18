import type { DaemonAdapter } from "../daemon-adapter.js";
import type { AuditLogger } from "../audit.js";
import type { Registry } from "../rules/registry.js";
import type { Envelope, ToolContext } from "../types.js";
import { ok as okEnv, refuse } from "../envelope.js";
import { MCP_ERROR_CODES } from "../types.js";
import { precheck } from "../pipeline/state-precheck.js";
import { runRules } from "../pipeline/rules.js";
import { emitAudit } from "../audit-line.js";

/**
 * Budget for the on-demand reference build. The daemon command is synchronous and cannot be
 * interrupted, so the transport timeout has to outlast the build itself: measured 87 s for TES5 with
 * five masters and 621 s for Starfield with ten stock plugins. 900 s leaves headroom for a colder
 * machine without letting a hang run forever.
 */
export const BUILD_REFERENCES_TIMEOUT_SECONDS = 900;

export interface BuildReferencesOptions {
  adapter: DaemonAdapter;
  registry: Registry;
  audit: AuditLogger;
  getContext: () => ToolContext | undefined;
}

/**
 * Build the daemon's reverse-reference table on demand, so a session that started lazy (the default
 * since contract 0.34) can use `records.referenced_by` without restarting and without dropping
 * in-memory edits.
 *
 * The daemon answers this command synchronously: the whole session is unavailable for the duration
 * (TES5 ~90 s, Starfield ~10 min). That is why this handler owns a longer timeout than every other
 * tool and why the tool description says so.
 */
export function makeBuildReferencesHandler(opts: BuildReferencesOptions) {
  return async (args: Record<string, unknown>): Promise<Envelope> => {
    const ctx = opts.getContext();
    if (!ctx) {
      return refuse({
        tool: "xedit_build_references",
        summary: "Session not established",
        code: MCP_ERROR_CODES.STATE_VIOLATION,
        hint: "Call xedit_session first.",
      });
    }

    const p = precheck({ tool: "xedit_build_references", args }, { ctx, needs: { daemon: true } });
    if (p) {
      await emitAudit({ audit: opts.audit, tool: "xedit_build_references", args, env: p, ctx });
      return p;
    }

    const r = await runRules({ tool: "xedit_build_references", args, ctx, registry: opts.registry });
    if (r.refusal) {
      await emitAudit({
        audit: opts.audit,
        tool: "xedit_build_references",
        args,
        env: r.refusal,
        ctx,
        ruleHits: r.ruleHits,
      });
      return r.refusal;
    }

    const started = Date.now();
    let reply;
    try {
      reply = await opts.adapter.call({
        command: "system.build_references",
        args: {},
        timeoutSeconds: BUILD_REFERENCES_TIMEOUT_SECONDS,
      });
    } catch (err) {
      // A transport timeout is the one failure mode worth naming: the build may still be running
      // inside the daemon, so the caller must not simply retry in a tight loop.
      const env = refuse({
        tool: "xedit_build_references",
        summary: `reference build did not answer within ${BUILD_REFERENCES_TIMEOUT_SECONDS}s`,
        code: MCP_ERROR_CODES.DAEMON_ERROR,
        hint:
          "The daemon runs this build synchronously and may still be working. Wait, then check " +
          "xedit_session for referencesBuilt before retrying; do not restart the daemon (in-memory " +
          "edits would be lost).",
        detail: { elapsedMs: Date.now() - started, timeoutSeconds: BUILD_REFERENCES_TIMEOUT_SECONDS },
      });
      await emitAudit({ audit: opts.audit, tool: "xedit_build_references", args, env, ctx });
      return env;
    }

    if (!reply.ok) {
      const env = refuse({
        tool: "xedit_build_references",
        summary: `system.build_references failed: ${reply.error.code}`,
        code: MCP_ERROR_CODES.DAEMON_ERROR,
        hint: reply.error.message,
        detail: { daemonCode: reply.error.code, daemonDetails: reply.error.details },
      });
      await emitAudit({ audit: opts.audit, tool: "xedit_build_references", args, env, ctx });
      return env;
    }

    const result = reply.result as
      | { alreadyBuilt?: boolean; filesBuilt?: number; elapsedMs?: number; referencesBuilt?: boolean }
      | undefined;
    const env = okEnv({
      tool: "xedit_build_references",
      summary:
        result?.alreadyBuilt === true
          ? "reference table was already built; nothing to do"
          : `built the reference table for ${result?.filesBuilt ?? 0} plugin(s)`,
      status: "completed",
      data: {
        alreadyBuilt: result?.alreadyBuilt === true,
        filesBuilt: typeof result?.filesBuilt === "number" ? result.filesBuilt : 0,
        elapsedMs: typeof result?.elapsedMs === "number" ? result.elapsedMs : Date.now() - started,
        referencesBuilt: result?.referencesBuilt !== false,
      },
      warnings: r.warnings,
    });
    await emitAudit({
      audit: opts.audit,
      tool: "xedit_build_references",
      args,
      env,
      ctx,
      ruleHits: r.ruleHits.length ? r.ruleHits : undefined,
    });
    return env;
  };
}
