/**
 * Registry of live xEdit sessions inside one MCP server process.
 *
 * Resolution rule (one place, never duplicated in a tool):
 *  - an explicit `session` argument must name a live session;
 *  - without it, exactly one live session may be used implicitly;
 *  - zero or several live sessions refuse instead of guessing, because using
 *    another agent's daemon silently is the failure this whole registry exists
 *    to prevent.
 */
export class SessionTable {
    entries = new Map();
    add(session) {
        this.entries.set(session.id, session);
        return session;
    }
    get(id) {
        return this.entries.get(id);
    }
    delete(id) {
        return this.entries.delete(id);
    }
    get size() {
        return this.entries.size;
    }
    all() {
        return [...this.entries.values()];
    }
    ids() {
        return [...this.entries.keys()];
    }
    resolve(args) {
        const requested = typeof args.session === "string" ? args.session.trim() : "";
        if (requested) {
            const session = this.entries.get(requested);
            if (session)
                return { ok: true, session };
            return { ok: false, code: "unknown_session", requested, sessions: this.all() };
        }
        if (this.entries.size === 1)
            return { ok: true, session: this.all()[0] };
        if (this.entries.size === 0)
            return { ok: false, code: "session_required", sessions: [] };
        return { ok: false, code: "ambiguous_session", sessions: this.all() };
    }
}
export function sessionRefusalSummary(code, sessions, requested) {
    const known = sessions.map((session) => session.id).join(", ") || "(none)";
    if (code === "session_required")
        return "No xEdit session exists. Call xedit_start first.";
    if (code === "ambiguous_session")
        return `More than one xEdit session exists (${known}); pass the session id explicitly.`;
    return `Unknown xEdit session${requested ? ` '${requested}'` : ""}; known sessions: ${known}.`;
}
/**
 * Add the optional `session` selector to every tool schema. Kept as a pure
 * transform so the published schemas stay single-sourced in TOOL_DEFINITIONS.
 */
export function withSessionSelector(tools) {
    return tools.map((tool) => {
        const schema = (tool.inputSchema ?? { type: "object", properties: {} });
        return {
            ...tool,
            inputSchema: {
                ...schema,
                properties: {
                    ...(schema.properties ?? {}),
                    session: {
                        type: "string",
                        description: "Session id returned by xedit_start. May be omitted only while exactly one session exists.",
                    },
                },
            },
        };
    });
}
//# sourceMappingURL=session-table.js.map