/**
 * Cross-MCP session registry.
 *
 * A scene render needs the daemon pid, the game and the Data directory of a live
 * xEdit session. Those facts live inside this MCP process, but the call arrives at
 * the *scene* MCP server, which is a separate process. Publish the minimal facts to
 * a shared directory so a sibling MCP can resolve `xs_...` without the caller
 * passing pid/paths/game by hand; remove the record as soon as the session is gone.
 *
 * The registry is a cache of live state, never an authority: consumers must still
 * verify the pid is alive (and the daemon answers) before using it.
 */
import { existsSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { tmpdir } from "node:os";
export function registryRoot(env = process.env) {
    const configured = env.BGS_XEDIT_SESSION_REGISTRY?.trim();
    return configured && configured.length > 0 ? configured : join(tmpdir(), "xedit-mcp-sessions");
}
/** This process's own start time, in epoch ms (`process.uptime()` is whole seconds). */
export function processStartedAtMs() {
    return Date.now() - Math.round(process.uptime() * 1000);
}
function recordPath(sessionId, env) {
    return join(registryRoot(env), `${sessionId}.json`);
}
export function recordXeditSession(record) {
    const root = registryRoot();
    mkdirSync(root, { recursive: true });
    const value = {
        schema: "xedit-session-registry/v1",
        ...record,
        recordedAt: Date.now(),
        hostPid: process.pid,
        hostStartedAt: processStartedAtMs(),
    };
    const target = recordPath(record.sessionId);
    const pending = `${target}.pending`;
    writeFileSync(pending, `${JSON.stringify(value, null, 1)}\n`, "utf8");
    renameSync(pending, target);
}
export function forgetXeditSession(sessionId, env = process.env) {
    const target = recordPath(sessionId, env);
    try {
        rmSync(target, { force: true });
    }
    catch {
        // A registry write failure must never break session teardown.
    }
}
export function readXeditSession(sessionId, env) {
    const target = recordPath(sessionId, env);
    if (!existsSync(target))
        return undefined;
    try {
        const value = JSON.parse(readFileSync(target, "utf8"));
        return value?.schema === "xedit-session-registry/v1" ? value : undefined;
    }
    catch {
        return undefined;
    }
}
export function listXeditSessions(env) {
    const root = registryRoot(env);
    if (!existsSync(root))
        return [];
    const records = [];
    for (const entry of readdirSync(root)) {
        if (!entry.endsWith(".json"))
            continue;
        const value = readXeditSession(entry.slice(0, -5), env);
        if (value)
            records.push(value);
    }
    return records;
}
//# sourceMappingURL=session-registry.js.map