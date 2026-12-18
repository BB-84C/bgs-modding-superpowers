export const LOAD001 = {
    id: "LOAD001",
    appliesTo: [
        "xedit_find_record",
        "xedit_read_record",
        "xedit_inspect_conflicts",
        "xedit_inspect_conflicts_deep",
        "xedit_navigate_ancestry",
        "xedit_find_records_by_pattern",
        "xedit_call",
    ],
    riskLevel: "CRITICAL",
    description: "Target file is not in the active load order.",
    suggestion: "Add the file to plugins.txt and reload the session first.",
    rationale: "Operations against an unloaded file silently miss records and produce false-negative conflict reports.",
    check({ args, ctx }) {
        const file = typeof args.file === "string" ? args.file : undefined;
        if (!file)
            return null;
        const loadOrder = ctx.loadOrder ?? [];
        if (loadOrder.includes(file))
            return null;
        // A plugin this session created in memory is live in the daemon even though it is
        // not part of the load order read at session start; editing it is the point of the
        // owned-edit workflow (the file is never saved).
        const created = ctx.createdFiles ?? [];
        if (created.some((name) => name.toLowerCase() === file.toLowerCase()))
            return null;
        return {
            ruleId: "LOAD001",
            matched: { file, loadOrderSize: loadOrder.length },
            message: `File ${file} not in load order`,
        };
    },
};
//# sourceMappingURL=LOAD001.js.map