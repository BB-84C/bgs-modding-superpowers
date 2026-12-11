import { existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, unlinkSync, writeFileSync } from "node:fs";
import { join } from "node:path";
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
        hostPid: row.hostPid,
        startedAt: row.startedAt,
        deviceName: typeof row.deviceName === "string" ? row.deviceName : "",
        captureSize: Array.isArray(row.captureSize) && row.captureSize.length === 2
            ? [Number(row.captureSize[0]), Number(row.captureSize[1])] : null,
        xeditSession: typeof row.xeditSession === "string" ? row.xeditSession : undefined,
        game: typeof row.game === "string" ? row.game : undefined,
        xeditPid: typeof row.xeditPid === "number" ? row.xeditPid : undefined,
        outDir: typeof row.outDir === "string" ? row.outDir : undefined,
        resident: typeof row.resident === "boolean" ? row.resident : undefined,
        ...(row.closeReason === "idle_timeout" || row.closeReason === "parent_exited" ? { closeReason: row.closeReason } : {}),
    };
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
/** Remove one session's work directory. Only ever called for this registry's own ids. */
export function removeSessionWorkRoot(workRoot, id) {
    if (!/^sc_[0-9a-f]+$/.test(id))
        return { removed: false, reason: "refused: session id is not a scene session id" };
    const target = join(workRoot, id);
    if (!existsSync(target))
        return { removed: false, reason: "already absent" };
    try {
        rmSync(target, { recursive: true, force: true, maxRetries: 3 });
        return { removed: true };
    }
    catch (error) {
        return { removed: false, reason: error.message };
    }
}
//# sourceMappingURL=registry.js.map