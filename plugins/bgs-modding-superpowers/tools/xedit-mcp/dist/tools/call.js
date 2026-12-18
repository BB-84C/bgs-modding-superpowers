import { z } from "zod";
import { createHash, randomUUID } from "node:crypto";
import { refuse } from "../envelope.js";
import { MCP_ERROR_CODES } from "../types.js";
import { validateArgs } from "../pipeline/validate.js";
import { precheck } from "../pipeline/state-precheck.js";
import { runRules } from "../pipeline/rules.js";
import { forwardCall } from "../pipeline/forward.js";
import { allDigestCommands } from "../capabilities-digest.js";
import { commitAuditedDecision, emitAudit } from "../audit-line.js";
// Some MCP clients serialize the `args` sub-object to a JSON string before
// sending. Accept either an object (canonical) or a string (which we parse).
const ArgsObject = z.record(z.unknown());
const ArgsStringParsed = z
    .string()
    .transform((s, ctx) => {
    const trimmed = s.trim();
    if (trimmed === "")
        return {};
    try {
        const parsed = JSON.parse(trimmed);
        if (parsed === null || typeof parsed !== "object" || Array.isArray(parsed)) {
            ctx.addIssue({
                code: z.ZodIssueCode.custom,
                message: "args string must parse to a JSON object (not array/null/primitive)",
            });
            return z.NEVER;
        }
        return parsed;
    }
    catch (err) {
        ctx.addIssue({
            code: z.ZodIssueCode.custom,
            message: `args string must be valid JSON: ${err.message}`,
        });
        return z.NEVER;
    }
});
const CallArgs = z.object({
    command: z.string().min(1),
    args: z.union([ArgsObject, ArgsStringParsed]).optional(),
});
const POSE = "records.pose_snapshot";
const projectionSha256 = (projection) => createHash("sha256")
    .update(JSON.stringify(projection), "utf8").digest("hex");
export function makeCallHandler(opts) {
    const knownCommands = new Set(allDigestCommands());
    return async (rawArgs) => {
        const ctx = opts.getContext();
        if (!ctx) {
            return refuse({
                tool: "xedit_call",
                summary: "Session not established",
                code: MCP_ERROR_CODES.STATE_VIOLATION,
                hint: "Call xedit_session first.",
            });
        }
        // Validate AND normalize: if args came in as a string, Zod's transform parses it.
        const parsed = CallArgs.safeParse(rawArgs);
        if (!parsed.success) {
            const v = validateArgs(CallArgs, rawArgs, { tool: "xedit_call" });
            await emitAudit({ audit: opts.audit, tool: "xedit_call", args: rawArgs, env: v, ctx });
            return v;
        }
        const { command, args = {} } = parsed.data;
        if (command === "session.flush") {
            const env = refuse({
                tool: "xedit_call",
                summary: "session.flush is owned by the xEdit lifecycle controller",
                code: MCP_ERROR_CODES.INVALID_REQUEST,
                hint: "Call the first-class xedit_flush tool so process exit and lifecycle state are confirmed safely.",
                detail: { command },
            });
            await emitAudit({ audit: opts.audit, tool: "xedit_call", args: rawArgs, env, ctx });
            return env;
        }
        // Allow live-daemon commands that exist in capabilities but not in the curated digest,
        // and warn. Reject only if both digest AND live capabilities lack the command.
        const liveCommands = new Set(ctx.capabilities?.commands ?? []);
        const knownToDigest = knownCommands.has(command);
        const knownToLive = liveCommands.has(command);
        if (!knownToDigest && !knownToLive) {
            const env = refuse({
                tool: "xedit_call",
                summary: `Unknown command: ${command}`,
                code: MCP_ERROR_CODES.INVALID_REQUEST,
                hint: "Check xedit_list_capabilities for the supported command set.",
                detail: { command },
            });
            await emitAudit({ audit: opts.audit, tool: "xedit_call", args: rawArgs, env, ctx });
            return env;
        }
        // precheck uses daemon only; load-order owned by LOAD001 rule.
        const p = precheck({ tool: "xedit_call", args }, { ctx, needs: { daemon: true } });
        if (p) {
            await emitAudit({ audit: opts.audit, tool: "xedit_call", args: rawArgs, env: p, ctx });
            return p;
        }
        const seen = command === POSE ? opts.getPoseEpoch?.() : undefined;
        const epoch = seen && { ...seen };
        const sameEpoch = () => {
            const now = opts.getPoseEpoch?.();
            return !!epoch && !!now && epoch.daemonPid === ctx.daemonPid &&
                now.daemonPid === epoch.daemonPid && now.readySince === epoch.readySince &&
                now.launchGeneration === epoch.launchGeneration;
        };
        const epochRefusal = () => refuse({
            tool: "xedit_call", summary: "Pose epoch unavailable or changed before publication",
            code: MCP_ERROR_CODES.STATE_CONFLICT,
        });
        // Rules opt-in by listing "xedit_call" in appliesTo. LOAD001 lists it already.
        const r = await runRules({ tool: "xedit_call", args, ctx, registry: opts.registry });
        if (command === POSE && !sameEpoch()) {
            const env = epochRefusal();
            await emitAudit({ audit: opts.audit, tool: "xedit_call", args: rawArgs, env, ctx });
            return env;
        }
        if (r.refusal) {
            await emitAudit({
                audit: opts.audit,
                tool: "xedit_call",
                args: rawArgs,
                env: r.refusal,
                ctx,
                ruleHits: r.ruleHits,
            });
            return r.refusal;
        }
        // Use the same forwarder, rules and adapter, but correlate only this read.
        // The ID is service-owned and is supplied before dispatch, not inferred from a reply.
        const correlationFailure = (reason) => ({
            ok: false, command,
            error: { code: "pose_correlation_refused", message: "Pose was not admitted", details: { reason } },
        });
        let correlation;
        const adapter = command !== POSE ? opts.adapter : {
            async call(input) {
                if (!epoch || !sameEpoch())
                    return correlationFailure("epoch_unavailable_or_changed");
                const requestId = randomUUID();
                const requestProjectionSha256 = projectionSha256({ command: POSE, args, requestId });
                const native = await opts.adapter.call({ ...input, requestId });
                if (!sameEpoch())
                    return correlationFailure("epoch_unavailable_or_changed");
                if (!native || typeof native !== "object" || Array.isArray(native) || typeof native.ok !== "boolean") {
                    return correlationFailure("invalid_native_reply");
                }
                if (!native.ok) {
                    const error = native.error;
                    if (!error || typeof error !== "object" || Array.isArray(error) ||
                        typeof error.code !== "string" || !error.code.trim() ||
                        typeof error.message !== "string" || !error.message.trim()) {
                        return correlationFailure("invalid_native_error");
                    }
                    // A local route refusal has no inner response ID and never returns data.
                    if (error.code === "readonly_policy_denied" && native.requestId === undefined && native.command === POSE) {
                        return { ok: false, command, error: { code: error.code, message: error.message } };
                    }
                }
                if (typeof native.requestId !== "string" || !native.requestId)
                    return correlationFailure("response_id_missing_or_invalid");
                if (native.requestId !== requestId || native.command !== POSE)
                    return correlationFailure("response_id_or_command_mismatch");
                if (native.ok !== true)
                    return native;
                if (!native.result || typeof native.result !== "object" ||
                    native.result.native_process_id !== epoch.daemonPid) {
                    return correlationFailure("native_pid_mismatch");
                }
                correlation = {
                    schema: "xedit-pose-correlation/v1", command: POSE, ...epoch,
                    requestId, responseRequestId: native.requestId, requestProjectionSha256,
                    resultProjectionSha256: projectionSha256(native.result),
                };
                return native;
            },
        };
        const env = await forwardCall({
            tool: "xedit_call",
            command,
            args,
            adapter,
            summary: `passthrough ${command}`,
        });
        if (env.ok && !knownToDigest) {
            env.warnings.push({
                code: "DIGEST_DRIFT",
                message: `Command ${command} present in live daemon but missing from curated digest. Consider updating capabilities-digest.ts.`,
                severity: "MEDIUM",
            });
        }
        if (env.ok && r.warnings.length) {
            env.warnings.push(...r.warnings);
        }
        // References were never built for this daemon: name the opt-in launch flag rather
        // than leaving the caller to guess why referenced_by refuses.
        if (!env.ok && env.detail?.daemonCode === "references_not_built") {
            env.hint = "This daemon was launched without xEdit's -buildrefs, so it has no reference table. "
                + "Call xedit_restart({ buildRefs: true }) (or xedit_start({ buildRefs: true }) for a fresh session) "
                + "to build it; the build adds startup time.";
        }
        if (env.ok && command === "session.save") {
            opts.onSuccessfulSessionSave?.(env.data);
        }
        // A named element path comes back as the daemon's index locator. Echo the name the
        // caller used so a receipt can be read without reverse-mapping the indices.
        if (env.ok && command.startsWith("elements.") && typeof args.path === "string") {
            const data = env.data && typeof env.data === "object" && !Array.isArray(env.data) ? env.data : {};
            env.data = {
                ...data,
                requestedPath: args.path,
                pathNote: "locator is the daemon's index path; requestedPath is the name passed to this call",
            };
        }
        const audit = {
            audit: opts.audit,
            tool: "xedit_call",
            args: rawArgs,
            ctx,
            ruleHits: r.ruleHits.length ? r.ruleHits : undefined,
        };
        if (env.ok && command === POSE) {
            return commitAuditedDecision(audit, () => {
                if (!correlation || !sameEpoch())
                    return epochRefusal();
                return { ...env, nativeCorrelation: correlation };
            });
        }
        await emitAudit({ ...audit, env });
        return env;
    };
}
//# sourceMappingURL=call.js.map