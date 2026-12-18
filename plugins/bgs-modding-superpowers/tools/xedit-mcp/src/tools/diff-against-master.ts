import { z } from "zod";
import type { DaemonAdapter } from "../daemon-adapter.js";
import type { AuditLogger } from "../audit.js";
import type { Registry } from "../rules/registry.js";
import type { Envelope, ToolContext } from "../types.js";
import { ok as okEnv, refuse } from "../envelope.js";
import { MCP_ERROR_CODES } from "../types.js";
import { validateArgs } from "../pipeline/validate.js";
import { precheck } from "../pipeline/state-precheck.js";
import { runRules } from "../pipeline/rules.js";
import { emitAudit } from "../audit-line.js";

const Args = z.object({
  file: z.string().min(1),
  formId: z.string().regex(/^(0x)?[0-9a-fA-F]{1,8}$/),
  limit: z.number().int().min(1).max(4000).optional(),
});

function stripFormIdPrefix(args: Record<string, unknown>): Record<string, unknown> {
  if (typeof args.formId !== "string") return args;
  const f = args.formId;
  return f.startsWith("0x") || f.startsWith("0X") ? { ...args, formId: f.slice(2) } : args;
}

export interface DiffAgainstMasterOptions {
  adapter: DaemonAdapter;
  registry: Registry;
  audit: AuditLogger;
  getContext: () => ToolContext | undefined;
}

/**
 * What did I actually change? Compares an in-memory override with the record it overrides and returns
 * one entry per differing element, with values in the same string form `elements.set_value` accepts —
 * so a caller can both audit an edit and feed an entry straight back to undo it.
 *
 * Each diff entry: { path, kind: "changed" | "added" | "removed", old, new }.
 * A record that is not an override answers isOverride:false with no diffs.
 */
export function makeDiffAgainstMasterHandler(opts: DiffAgainstMasterOptions) {
  return async (args: Record<string, unknown>): Promise<Envelope> => {
    const ctx = opts.getContext();
    if (!ctx) {
      return refuse({
        tool: "xedit_diff_against_master",
        summary: "Session not established",
        code: MCP_ERROR_CODES.STATE_VIOLATION,
        hint: "Call xedit_session first.",
      });
    }

    const v = validateArgs(Args, args, { tool: "xedit_diff_against_master" });
    if (v) {
      await emitAudit({ audit: opts.audit, tool: "xedit_diff_against_master", args, env: v, ctx });
      return v;
    }

    const p = precheck({ tool: "xedit_diff_against_master", args }, { ctx, needs: { daemon: true } });
    if (p) {
      await emitAudit({ audit: opts.audit, tool: "xedit_diff_against_master", args, env: p, ctx });
      return p;
    }

    const r = await runRules({ tool: "xedit_diff_against_master", args, ctx, registry: opts.registry });
    if (r.refusal) {
      await emitAudit({
        audit: opts.audit,
        tool: "xedit_diff_against_master",
        args,
        env: r.refusal,
        ctx,
        ruleHits: r.ruleHits,
      });
      return r.refusal;
    }

    const daemonArgs: Record<string, unknown> = stripFormIdPrefix(args);
    const reply = await opts.adapter.call({ command: "records.diff_against_master", args: daemonArgs });
    if (!reply.ok) {
      const env = refuse({
        tool: "xedit_diff_against_master",
        summary: `records.diff_against_master failed: ${reply.error.code}`,
        code: MCP_ERROR_CODES.DAEMON_ERROR,
        hint: reply.error.message,
        detail: { daemonCode: reply.error.code, daemonDetails: reply.error.details },
      });
      await emitAudit({ audit: opts.audit, tool: "xedit_diff_against_master", args, env, ctx });
      return env;
    }

    const result = reply.result as
      | {
          diffCount?: number;
          truncated?: boolean;
          isOverride?: boolean;
          diffs?: unknown[];
          record?: { formId?: string };
        }
      | undefined;
    const diffCount = typeof result?.diffCount === "number" ? result.diffCount : (result?.diffs?.length ?? 0);
    const env = okEnv({
      tool: "xedit_diff_against_master",
      summary:
        result?.isOverride === false
          ? `${String(args.file)}:${String(args.formId)} is not an override; nothing to diff`
          : `${diffCount} element change(s) between the override and its master`,
      status: "completed",
      data: {
        ...(result ?? {}),
        // Keep the count and the truncation flag structurally present so a caller never has to
        // distinguish "absent" from "zero changes".
        diffCount,
        truncated: result?.truncated === true,
        isOverride: result?.isOverride !== false,
      },
      warnings: r.warnings,
    });
    await emitAudit({
      audit: opts.audit,
      tool: "xedit_diff_against_master",
      args,
      env,
      ctx,
      ruleHits: r.ruleHits.length ? r.ruleHits : undefined,
    });
    return env;
  };
}
