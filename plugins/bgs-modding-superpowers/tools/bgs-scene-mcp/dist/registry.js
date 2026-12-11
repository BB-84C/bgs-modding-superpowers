import { spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readdirSync, readFileSync, realpathSync, rmSync, statSync, unlinkSync, writeFileSync } from "node:fs";
import { isAbsolute, join, relative, sep } from "node:path";
import { isPidAlive } from "./zero-config.js";
/** Reconcile only a matching terminal receipt, and only after the worker is gone. */
export function observeSceneSessionClose(record, alive = isPidAlive) {
    if (record.closeReason || record.resident === false || record.workerPid === null || alive(record.workerPid))
        return record;
    try {
        const path = join(record.sessionDir, "worker", "closed.json");
        const info = statSync(path);
        if (!info.isFile() || info.size > 65536)
            return record;
        const receipt = JSON.parse(readFileSync(path, "utf8"));
        if (receipt.schema === "bgs-scene-godot-closed/v1" && receipt.session_id === record.id && receipt.ok === true
            && (receipt.reason === "idle_timeout" || receipt.reason === "parent_exited")) {
            return { ...record, closeReason: receipt.reason };
        }
    }
    catch { /* Worker may still be publishing or an old record may have no receipt. */ }
    return record;
}
export const sceneRegistryDir = (workRoot) => join(workRoot, "sessions");
export function writeSceneSessionRecord(workRoot, record) {
    try {
        const dir = sceneRegistryDir(workRoot);
        mkdirSync(dir, { recursive: true });
        writeFileSync(join(dir, `${record.id}.json`), JSON.stringify(record, null, 2), "utf8");
        return true;
    }
    catch {
        // The registry is advisory: a failed write must not fail the session itself.
        return false;
    }
}
export function deleteSceneSessionRecord(workRoot, id) {
    try {
        unlinkSync(join(sceneRegistryDir(workRoot), `${id}.json`));
        return true;
    }
    catch {
        return false;
    }
}
function parseRecord(value) {
    if (!value || typeof value !== "object" || Array.isArray(value))
        return undefined;
    const row = value;
    if (row.schema !== "bgs-scene-session/v1")
        return undefined;
    if (typeof row.id !== "string" || !/^sc_[0-9a-f]+$/.test(row.id))
        return undefined;
    if (typeof row.workRoot !== "string" || typeof row.sessionDir !== "string")
        return undefined;
    if (typeof row.scenePath !== "string" || typeof row.startedAt !== "string")
        return undefined;
    if (typeof row.hostPid !== "number" || !Number.isInteger(row.hostPid) || row.hostPid <= 0)
        return undefined;
    return {
        schema: "bgs-scene-session/v1",
        id: row.id,
        workRoot: row.workRoot,
        sessionDir: row.sessionDir,
        scenePath: row.scenePath,
        workerPid: typeof row.workerPid === "number" && Number.isInteger(row.workerPid) && row.workerPid > 0 ? row.workerPid : null,
        ...(typeof row.workerStartedMs === "number" && Number.isFinite(row.workerStartedMs) ? { workerStartedMs: row.workerStartedMs } : {}),
        hostPid: row.hostPid,
        startedAt: row.startedAt,
        deviceName: typeof row.deviceName === "string" ? row.deviceName : "",
        captureSize: Array.isArray(row.captureSize) && row.captureSize.length === 2
            ? [Number(row.captureSize[0]), Number(row.captureSize[1])] : null,
        xeditSession: typeof row.xeditSession === "string" ? row.xeditSession : undefined,
        game: typeof row.game === "string" ? row.game : undefined,
        xeditPid: typeof row.xeditPid === "number" ? row.xeditPid : undefined,
        xeditSource: typeof row.xeditSource === "string" ? row.xeditSource : undefined,
        trackedRecords: Array.isArray(row.trackedRecords)
            ? row.trackedRecords.filter((item) => typeof item === "string") : undefined,
        outDir: typeof row.outDir === "string" ? row.outDir : undefined,
        resident: typeof row.resident === "boolean" ? row.resident : undefined,
        ...(row.closeReason === "idle_timeout" || row.closeReason === "parent_exited" ? { closeReason: row.closeReason } : {}),
    };
}
function readSceneSessionRecord(workRoot, id) {
    if (!/^sc_[0-9a-f]+$/.test(id))
        return undefined;
    try {
        const row = parseRecord(JSON.parse(readFileSync(join(sceneRegistryDir(workRoot), `${id}.json`), "utf8")));
        return row?.id === id ? row : undefined;
    }
    catch {
        return undefined;
    }
}
export function readSceneSessionRecords(workRoot) {
    const dir = sceneRegistryDir(workRoot);
    let names;
    try {
        names = readdirSync(dir);
    }
    catch {
        return [];
    }
    const records = [];
    for (const name of names) {
        if (!name.endsWith(".json"))
            continue;
        try {
            const parsed = parseRecord(JSON.parse(readFileSync(join(dir, name), "utf8")));
            if (parsed && `${parsed.id}.json` === name)
                records.push(parsed);
        }
        catch {
            // A half-written or foreign file is ignored; it is not evidence of a session.
        }
    }
    return records;
}
/**
 * Split records into "safe to adopt" and "someone else still owns this". A record
 * whose host is alive is never adopted: two MCP servers driving one worker would
 * take each other's camera and capture state.
 */
export function planAdoption(records, selfPid = process.pid, alive = isPidAlive) {
    const adopt = [];
    const ownedByLiveHost = [];
    for (const record of records) {
        if (record.hostPid === selfPid || record.closeReason)
            continue;
        if (alive(record.hostPid))
            ownedByLiveHost.push(record);
        else
            adopt.push(record);
    }
    return { adopt, ownedByLiveHost };
}
/** One bounded process-table query per sweep; unavailable identity is not evidence of death. */
export function observeWorkerStarts(pids) {
    const ids = [...new Set(pids)].filter(pid => Number.isSafeInteger(pid) && pid > 0 && isPidAlive(pid));
    const result = new Map();
    if (process.platform !== "win32" || !ids.length)
        return result;
    const probe = spawnSync("pwsh", ["-NoProfile", "-NonInteractive", "-Command",
        `Get-Process -Id ${ids.join(",")} -ErrorAction SilentlyContinue | ForEach-Object { try { '{0} {1}' -f $_.Id, ([DateTimeOffset]$_.StartTime).ToUnixTimeMilliseconds() } catch {} }`], { encoding: "utf8", timeout: 4_000, windowsHide: true });
    if (!probe.stdout)
        return result;
    for (const line of probe.stdout.split(/\r?\n/)) {
        const match = /^(\d+) (\d+)$/.exec(line.trim());
        if (match)
            result.set(Number(match[1]), Number(match[2]));
    }
    return result;
}
export function sweepStaleSceneSessions(workRoot, alive = isPidAlive, starts, records = readSceneSessionRecords(workRoot)) {
    const observed = starts ?? observeWorkerStarts(records.flatMap(r => r.resident !== false && r.workerPid ? [r.workerPid] : []));
    return records.flatMap(record => {
        if (record.resident === false || record.workerPid === null)
            return [];
        const started = observed.get(record.workerPid);
        const cutoff = Date.parse(record.startedAt);
        const mismatch = started !== undefined && (record.workerStartedMs !== undefined
            ? started !== record.workerStartedMs : started > cutoff + 5_000);
        const reason = !alive(record.workerPid) ? "process_exited" : mismatch ? "pid_reused" : undefined;
        if (!reason)
            return [];
        // The process probe may have taken a few seconds. Do not erase work for
        // a record another host has replaced since the snapshot.
        const current = readSceneSessionRecord(workRoot, record.id);
        if (!current || JSON.stringify(current) !== JSON.stringify(record))
            return [];
        const closed = reason === "process_exited" ? observeSceneSessionClose(record, () => false) : record;
        const registryRemoved = deleteSceneSessionRecord(workRoot, record.id);
        return [{ id: record.id, pid: record.workerPid, status: "stale", reason,
                ...(closed.closeReason ? { closeReason: closed.closeReason } : {}),
                registryRemoved, cleanup: registryRemoved ? removeSessionWorkRoot(workRoot, record.id, record.outDir)
                    : { removed: false, reason: "registry entry could not be removed" } }];
    });
}
/** Remove one session's work directory. Only ever called for this registry's own ids. */
export function removeSessionWorkRoot(workRoot, id, outDir) {
    if (!/^s[cv]_[0-9a-f]+$/.test(id))
        return { removed: false, reason: "refused: id is not a scene work directory id" };
    const target = join(workRoot, id);
    if (!existsSync(target))
        return { removed: false, reason: "already absent" };
    try {
        const physical = realpathSync(target);
        if (physical !== join(realpathSync(workRoot), id))
            return { removed: false, reason: "refused: work directory resolves outside work root" };
        if (outDir && existsSync(outDir)) {
            const output = relative(physical, realpathSync(outDir));
            if (!output || (output !== ".." && !output.startsWith(".." + sep) && !isAbsolute(output))) {
                return { removed: false, reason: "retained: caller output is inside work directory" };
            }
        }
        rmSync(target, { recursive: true, force: true, maxRetries: 3 });
        return { removed: true };
    }
    catch (error) {
        return { removed: false, reason: error.message };
    }
}
//# sourceMappingURL=registry.js.map