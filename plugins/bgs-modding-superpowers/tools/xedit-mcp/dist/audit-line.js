import { createHash } from "node:crypto";
function auditRecord(opts) {
    const decision = opts.decision ?? (opts.env.ok ? (warningCount(opts.env.warnings) > 0 ? "warned" : "ok") : "refused");
    return {
        tool: opts.tool,
        argsHash: hashArgs(opts.args),
        decision,
        ok: opts.env.ok,
        code: opts.env.ok ? undefined : opts.env.code,
        ruleHits: opts.ruleHits,
        daemonPid: opts.ctx?.daemonPid,
        sessionId: opts.ctx?.sessionId,
    };
}
export async function emitAudit(opts) {
    await opts.audit.append(auditRecord(opts));
}
/** For a late publication decision, return exactly the envelope whose audit was committed. */
export async function commitAuditedDecision(opts, decide) {
    let committed;
    const record = () => {
        if (committed)
            throw new Error("Audit decision already committed");
        committed = decide();
        return auditRecord({ ...opts, env: committed });
    };
    if (opts.audit.appendDecision)
        await opts.audit.appendDecision(record);
    else
        await opts.audit.append(record());
    if (!committed)
        throw new Error("Audit decision was not committed");
    return committed;
}
function warningCount(warnings) {
    return Array.isArray(warnings) ? warnings.length : 0;
}
export function hashArgs(args) {
    try {
        return createHash("sha256").update(JSON.stringify(args)).digest("hex").slice(0, 16);
    }
    catch {
        return "unhashable";
    }
}
//# sourceMappingURL=audit-line.js.map