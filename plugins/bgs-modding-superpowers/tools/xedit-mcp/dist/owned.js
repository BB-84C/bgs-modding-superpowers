import { spawn } from "node:child_process";
import { randomUUID } from "node:crypto";
import { closeSync, openSync, readFileSync, unlinkSync, writeFileSync } from "node:fs";
import { mkdtemp, readFile, rmdir, stat, unlink, writeFile } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join, win32 } from "node:path";
import { WORLD_EXPORT_TIMEOUT_SECONDS } from "./daemon-adapter.js";
import { BUILD_REFERENCES_TIMEOUT_SECONDS } from "./tools/build-references.js";
// In-memory edits an explicit owned-edit launch may perform. Anything that saves or writes
// files stays denied: this mode exists to look at an edited scene, not to publish changes.
const STOCK_EDIT = new Set(["elements.set_value", "elements.set_values", "records.create", "records.copy_into", "records.delete", "records.mark_deleted", "files.create", "terrain.set_heights", "terrain.paint_layer"]);
const STOCK_DENY = /(?:^|\.)(?:save|write|flush|backup)(?:$|_)/;
const STOCK_READ = new Set([
    "system.ping", "system.describe", "system.capabilities", "session.get_dirty_state",
    "files.list", "files.get", "files.get_header", "files.get_masters",
    "records.find_by_editor_id", "records.find_by_form_id", "records.get", "records.list",
    "records.base_record", "records.winning_override", "records.conflict_status",
    "records.referenced_by", "records.references", "records.children", "records.master_or_self",
    "records.apply_filter", "elements.get", "elements.children",
    // Contract 0.30/0.31 read-only commands. They were missing here, so an owned-edit
    // session refused them as if they were writes and the cell roster fell back to a
    // Pascal script for no reason.
    "cell.references", "terrain.land_layers", "world.large_references", "actor.appearance", "world.cell_summary", "records.subrecord_bytes", "records.diff_against_master",
    // Builds an index in process memory; does not edit or save plugins.
    "system.build_references",
    // Fresh datasets only below the launch-time export root, never a caller-
    // selected filename or a plugin write.
    "world.export_placements", "world.export_terrain",
]);
/**
 * Which commands each Stock route admits. Read-only commands are shared; the editing
 * route additionally admits in-memory element/record edits, and saving/writing is
 * denied on both routes.
 */
export function ownedCommandAllowed(command, mutationConsent) {
    if (STOCK_DENY.test(command))
        return false;
    if (STOCK_READ.has(command))
        return true;
    return mutationConsent && STOCK_EDIT.has(command);
}
export class OwnedFailure extends Error {
    residual;
    owner;
    kind;
    constructor(message, residual, owner, kind = "other") {
        super(message);
        this.residual = residual;
        this.owner = owner;
        this.kind = kind;
    }
}
/** Parse the launcher's structured refusal lines (`status:`, `code:`, `bytes:`, `limit:`). */
export function parseOwnedClientFailure(stdout) {
    const parsed = fields(stdout);
    const bytes = Number(parsed.get("bytes"));
    const limit = Number(parsed.get("limit"));
    return {
        status: parsed.get("status"),
        code: parsed.get("code"),
        message: parsed.get("message"),
        bytes: Number.isFinite(bytes) && bytes > 0 ? bytes : undefined,
        limit: Number.isFinite(limit) && limit > 0 ? limit : undefined,
    };
}
/** Boot probes (describe/capabilities/load order) always get the generous cap. */
export const PROBE_REPLY_MAX_BYTES = 64 * 1024 * 1024;
/** Configured cap for one owned reply; mirrors BGS_XEDIT_OWNED_REPLY_MAX_BYTES (default 64 MiB). */
export function ownedReplyMaxBytes(env = process.env) {
    const parsed = Number(env.BGS_XEDIT_OWNED_REPLY_MAX_BYTES);
    return Number.isFinite(parsed) && parsed >= 4096 && parsed <= 1024 * 1024 * 1024 ? parsed : 64 * 1024 * 1024;
}
/** Per-command read budget for owned reads. The native side needs time to build
 * heavy answers (conflict_status on a large child group takes ~34 s), so the old
 * hard-coded 8 s refused replies that were merely slow rather than oversized. */
export function ownedReadTimeoutSeconds(env = process.env, command) {
    if (command === "system.build_references")
        return BUILD_REFERENCES_TIMEOUT_SECONDS;
    if (command === "world.export_placements" || command === "world.export_terrain")
        return WORLD_EXPORT_TIMEOUT_SECONDS;
    const parsed = Number(env.BGS_XEDIT_OWNED_READ_TIMEOUT_SECONDS);
    return Number.isFinite(parsed) && parsed >= 1 && parsed <= 60 ? Math.floor(parsed) : 60;
}
export async function runOwnedCommand(executable, args, timeout, env) {
    const dir = await mkdtemp(join(tmpdir(), "xedit-owned-result-"));
    const result = join(dir, "stdout.txt");
    let fd;
    try {
        fd = openSync(result, "wx", 0o600);
        // On Windows the editor may retain a standard handle after PowerShell exits.
        // Read the bounded result already published by the parent, not a descendant's EOF.
        const child = spawn(executable, args, { env, windowsHide: true, stdio: ["ignore", fd, "ignore"] });
        closeSync(fd);
        fd = undefined;
        const success = await new Promise(resolve => {
            const timer = setTimeout(() => { child.kill(); resolve(false); }, timeout);
            const finish = (v) => { clearTimeout(timer); resolve(v); };
            child.once("error", () => finish(false));
            child.once("exit", (code) => finish(code === 0));
        });
        const length = (await stat(result)).size;
        if (length > 1024 * 1024)
            throw new Error("Owned launcher result exceeds 1 MiB");
        return { success, stdout: (await readFile(result, "utf8")).replace(/^\uFEFF/, "") };
    }
    finally {
        if (fd !== undefined)
            closeSync(fd);
        // A descendant can temporarily retain the result file. Leave it in private
        // scratch if Windows refuses deletion; this never blocks the lifecycle ack.
        await unlink(result).catch(() => { });
        await rmdir(dir).catch(() => { });
    }
}
function run(script, args, timeout, env) {
    return runOwnedCommand("pwsh", ["-NoProfile", "-NonInteractive", "-File", script, ...args], timeout, env);
}
function fields(stdout) {
    const out = new Map();
    for (const line of stdout.split(/\r?\n/)) {
        const match = /^([a-z][a-z0-9-]*): (.+)$/.exec(line);
        if (!match)
            continue;
        if (out.has(match[1]))
            throw new OwnedFailure("Duplicate owned launcher receipt field", "unknown");
        out.set(match[1], match[2]);
    }
    return out;
}
function sameWindowsPath(expected, observed) {
    return typeof observed === "string" && /^[a-z]:[\\/]/i.test(observed)
        && win32.normalize(observed).replace(/[\\/]$/, "").toLowerCase() === expected.toLowerCase();
}
function ownerFrom(f, token, image) {
    const sessionId = f.get("session-id");
    const pid = f.get("xedit-pid");
    const ticks = f.get("owner-created-utc-ticks");
    const launchId = f.get("mo2-launch-id");
    const receipt = f.get("owner-receipt");
    if (f.get("owner-token") !== token || !sessionId || !/^xedit-client-[0-9a-f]{32}$/.test(sessionId)
        || !pid || !/^[1-9][0-9]{0,9}$/.test(pid) || Number(pid) > 0x7fffffff
        || !ticks || !/^\d{18}$/.test(ticks) || !launchId || !/^launch-[0-9a-f]{32}$/.test(launchId)
        || !receipt || !/^[a-z]:[\\/]/i.test(receipt)
        || !sameWindowsPath(image, f.get("xedit-executable-path")))
        return undefined;
    return { token, sessionId, pid: Number(pid), ticks, image, receipt, launchId };
}
function sameOwner(expected, actual) {
    return actual !== undefined && expected.sessionId === actual.sessionId && expected.pid === actual.pid
        && expected.ticks === actual.ticks && expected.launchId === actual.launchId
        && sameWindowsPath(expected.receipt, actual.receipt);
}
function record(value) {
    return value !== null && typeof value === "object" && !Array.isArray(value)
        ? value : undefined;
}
export function explicitClean(value) {
    const result = record(value);
    return result?.dirty === false && result.unsavedChangeCount === 0 && result.pendingShutdownCount === 0
        && Array.isArray(result.dirtyFiles) && result.dirtyFiles.length === 0
        && Array.isArray(result.pendingShutdownFiles) && result.pendingShutdownFiles.length === 0;
}
export function ownerEvidence(owner) {
    const { pid, sessionId, ticks, receipt, launchId } = owner;
    return { pid, sessionId, createdUtcTicks: ticks, ownerReceipt: receipt, mo2LaunchId: launchId };
}
/** Cross-stdio occupancy latch. Never overwritten on acquisition and never
 * released merely because the MCP process, launcher or pipe disappeared. */
export function stockOccupancy(dir) {
    const file = join(dir, "xedit-stock-owner-occupancy.json");
    let held = false;
    return {
        file,
        retained() {
            try {
                readFileSync(file);
                return true;
            }
            catch (error) {
                return error.code !== "ENOENT";
            }
        },
        acquire() {
            const fd = openSync(file, "wx", 0o600);
            held = true;
            try {
                writeFileSync(fd, JSON.stringify({ status: "starting", residual: "unknown", at: new Date().toISOString() }));
            }
            finally {
                closeSync(fd);
            }
        },
        update(data) {
            if (held)
                writeFileSync(file, JSON.stringify(data));
        },
        release() {
            if (!held)
                throw new OwnedFailure("Stock occupancy was not acquired by this MCP", "unknown");
            unlinkSync(file);
            held = false;
        },
    };
}
/**
 * Attach to an owned daemon that is already running and was launched by an earlier
 * MCP process (identified by its client receipt). The same readiness attestations
 * run against the live daemon, so an adopted session is exactly as trustworthy as a
 * freshly launched one; only the launch step is skipped.
 */
export async function attachStockOwned(binding, adopted) {
    const owner = {
        token: adopted.ownerToken,
        sessionId: adopted.clientSessionId,
        pid: adopted.pid,
        ticks: adopted.createdUtcTicks ?? "",
        image: binding.executable,
        receipt: adopted.receiptPath,
        launchId: adopted.launchId ?? "",
    };
    return stockOwnedCore(binding, owner);
}
export async function openStockOwned(binding) {
    const token = randomUUID();
    const launched = await run(binding.client, ["process", "launch-owned",
        "--launcher-path", binding.executable, "--game-mode", binding.game,
        "--executable-sha256", binding.executableSha256, "--native-mode", binding.nativeMode, "--data-path", binding.data, "--plugins-file", binding.plugins,
        "--plugins-sha256", binding.pluginsSha256, "--owner-token", token,
        ...(binding.mutationConsent ? ["--mutation-consent"] : []),
        ...(binding.buildRefs ? ["--build-refs"] : []),
    ], (binding.readyTimeoutSeconds + 30) * 1000, { ...process.env, BGS_XEDIT_READY_TIMEOUT_SECONDS: String(binding.readyTimeoutSeconds) });
    const answer = fields(launched.stdout);
    const owner = ownerFrom(answer, token, binding.executable);
    const consentExpected = binding.mutationConsent ? "enabled" : "disabled";
    if (!launched.success || answer.get("status") !== "ok" || !owner
        || answer.get("owned-launch-mode") !== "stock-read-only"
        || (answer.get("mutation-consent") ?? "disabled") !== consentExpected) {
        // The launcher knows why the start was refused (target held by another editor,
        // pin mismatch, readiness timeout, ...). Surface that reason instead of a bare
        // readiness sentence: without it a held Data directory looks like a daemon bug.
        const status = answer.get("status") ?? "unknown";
        const reason = answer.get("reason");
        const suffix = reason ? ` (${status}: ${reason})` : ` (${status})`;
        // A refused start can still leave the editor alive holding the Data directory.
        // Close it here and name its pid, so a failed launch never becomes an orphan
        // that no session table knows about.
        const pidText = answer.get("xedit-pid");
        const pid = pidText && /^[1-9][0-9]{0,9}$/.test(pidText) ? Number(pidText) : undefined;
        const reaped = await reapFailedLaunch(binding, token, answer, pid);
        throw new OwnedFailure("Strict native launcher did not confirm owned readiness" + suffix
            + (pid === undefined ? "" : ` [xedit pid ${pid} ${reaped}]`), answer.get("residual") === "none" ? "none" : owner && answer.get("residual") === "owned-running" ? "owned-running" : "unknown", owner);
    }
    return stockOwnedCore(binding, owner);
}
/** Close the editor a failed launch left behind, in the same call, and describe it. */
async function reapFailedLaunch(binding, token, answer, pid) {
    if (pid === undefined)
        return "was not reported by the launcher, so it could not be reaped";
    if (answer.get("reaped") === "yes")
        return "was closed by the launcher";
    const sessionId = answer.get("session-id");
    if (!sessionId || !/^xedit-client-[0-9a-f]{32}$/.test(sessionId)) {
        return "is still running; the launcher reported no session id to close it with";
    }
    try {
        const response = await run(binding.client, ["process", "close-owned", "--owner-token", token,
            "--session-id", sessionId, "--timeout-seconds", "20",
        ], 30_000);
        const fieldsOut = fields(response.stdout);
        if (response.success && fieldsOut.get("residual") === "none")
            return "was closed";
        return `is still running (close-owned reported status ${fieldsOut.get("status") ?? "unknown"}, residual ${fieldsOut.get("residual") ?? "unknown"})`;
    }
    catch (error) {
        return `is still running (close-owned failed: ${String(error).slice(0, 120)})`;
    }
}
async function stockOwnedCore(binding, owner) {
    const token = owner.token;
    const ownerArgs = ["--owner-token", token, "--session-id", owner.sessionId];
    async function lifecycle(verb) {
        const closing = verb === "close-owned";
        const response = await run(binding.client, ["process", verb, ...ownerArgs,
            ...(closing ? ["--timeout-seconds", "15"] : []),
        ], closing ? 20_000 : 6_000);
        const f = fields(response.stdout);
        if (!sameOwner(owner, ownerFrom(f, token, binding.executable)))
            return "unknown";
        if (response.success && f.get("status") === "exited" && f.get("residual") === "none")
            return "none";
        if (f.get("residual") === "owned-running" && (closing || (response.success && f.get("status") === "owned-running")))
            return "owned-running";
        return "unknown";
    }
    let queue = Promise.resolve();
    let identityFailure;
    const enqueue = (work) => {
        const invoke = queue.then(work);
        queue = invoke.then(() => { }, () => { });
        return invoke;
    };
    const invokeRead = async (call, capBytes) => {
        if (STOCK_DENY.test(call.command))
            return { ok: false, command: call.command, error: { code: "readonly_policy_denied", message: "Owned Stock never saves or writes files" } };
        if (!ownedCommandAllowed(call.command, binding.mutationConsent)) {
            return { ok: false, command: call.command, error: { code: "readonly_policy_denied", message: binding.mutationConsent
                        ? "Owned edit allows only in-memory element/record edits; saving is denied"
                        : "Owned Stock allows only explicit read commands" } };
        }
        if (identityFailure)
            throw identityFailure;
        try {
            const dir = await mkdtemp(join(tmpdir(), "xedit-mcp-owned-"));
            const request = join(dir, "request.json");
            const reply = join(dir, "response.json");
            const requestId = randomUUID();
            try {
                await writeFile(request, JSON.stringify({ command: call.command, args: call.args ?? {}, requestId }), { flag: "wx" });
                const readTimeoutSeconds = ownedReadTimeoutSeconds(process.env, call.command);
                const result = await run(binding.client, ["automation", "read-owned", ...ownerArgs,
                    "--request-file", request, "--response-file", reply, "--timeout-seconds", String(readTimeoutSeconds)], readTimeoutSeconds * 1000 + 10_000, { ...process.env, BGS_XEDIT_OWNED_REPLY_MAX_BYTES: String(capBytes) });
                const failure = parseOwnedClientFailure(result.stdout);
                if (failure.code === "reply_too_large") {
                    // One oversized answer fails only this command; the session stays usable.
                    return {
                        ok: false,
                        command: call.command,
                        error: {
                            code: "reply_too_large",
                            message: failure.message ?? "Owned reply exceeds the configured cap; narrow the request or raise BGS_XEDIT_OWNED_REPLY_MAX_BYTES",
                            details: { bytes: failure.bytes ?? null, limit: failure.limit ?? capBytes },
                        },
                    };
                }
                if (!result.success || failure.status !== "ok" || !sameOwner(owner, ownerFrom(fields(result.stdout), token, binding.executable))) {
                    // Diagnostics stay behind an env switch: the generic message must keep
                    // refusing without leaking argv or paths in normal operation.
                    const detail = process.env.BGS_XEDIT_OWNED_DEBUG === "1"
                        ? ` [exit=${result.success ? 0 : 1} status=${failure.status ?? "?"} code=${failure.code ?? "?"} owner=${ownerFrom(fields(result.stdout), token, binding.executable) ? "differs" : "missing"} out=${result.stdout.trim().split(/\r?\n/).slice(-3).join(" | ").slice(0, 300)}]`
                        : "";
                    const identity = failure.code === "identity_mismatch"
                        || !sameOwner(owner, ownerFrom(fields(result.stdout), token, binding.executable));
                    throw new OwnedFailure("Owned read was refused or did not attest the original daemon" + detail, "unknown", owner, identity ? "identity" : "other");
                }
                const replySize = (await stat(reply)).size;
                if (replySize > capBytes) {
                    return {
                        ok: false,
                        command: call.command,
                        error: { code: "reply_too_large", message: "Owned response file exceeds the configured cap", details: { bytes: replySize, limit: capBytes } },
                    };
                }
                const raw = (await readFile(reply, "utf8")).replace(/^\uFEFF/, "");
                const response = record(JSON.parse(raw));
                const error = record(response?.error);
                if (response?.requestId !== requestId || response.command !== call.command || typeof response.ok !== "boolean"
                    || (response.ok === true ? !Object.hasOwn(response, "result")
                        : typeof error?.code !== "string" || typeof error?.message !== "string")) {
                    throw new OwnedFailure("Native reply does not match the bound request", "unknown", owner);
                }
                return response;
            }
            finally {
                await Promise.all([unlink(request).catch(() => { }), unlink(reply).catch(() => { })]);
                await rmdir(dir).catch(() => { });
            }
        }
        catch (error) {
            if (error instanceof OwnedFailure) {
                if (error.kind === "identity")
                    identityFailure = error;
                throw error;
            }
            throw new OwnedFailure("Bound native automation identity unavailable", "unknown", owner);
        }
    };
    const adapter = {
        // User reads honour the configured cap.
        call: (call) => enqueue(() => invokeRead(call, ownedReplyMaxBytes())),
    };
    const get = async (command) => {
        // The adapter's own boot probes (describe/capabilities/load order) must not
        // fail because an operator lowered the user read cap for a test.
        const response = await enqueue(() => invokeRead({ command, args: {} }, PROBE_REPLY_MAX_BYTES));
        if (!response.ok)
            throw new OwnedFailure(`Bound native command refused: ${command}`, "owned-running", owner);
        return response.result;
    };
    try {
        const observed = record(await get("system.describe"));
        if (observed?.gameMode !== binding.nativeMode || !sameWindowsPath(binding.data, observed.dataPath)) {
            throw new OwnedFailure("Native game mode or Data path differs from the Stock binding", "owned-running", owner);
        }
        const caps = record(record(await get("system.capabilities"))?.supports);
        const expectedConsent = binding.mutationConsent;
        if (record(caps?.elementsMutation)?.iKnowWhatImDoing !== expectedConsent
            || record(record(caps?.scripts)?.execution)?.iKnowWhatImDoing !== expectedConsent) {
            throw new OwnedFailure(`Both native consent flags must be explicitly ${expectedConsent}`, "owned-running", owner);
        }
        const files = record(await get("files.list"))?.files;
        const names = Array.isArray(files) ? files.map((row) => record(row)?.name) : [];
        if (!binding.requiredFiles.every(name => names.some(row => typeof row === "string" && row.toLowerCase() === name.toLowerCase()))) {
            throw new OwnedFailure("Native files.list does not include the caller's frozen Stock active files", "owned-running", owner);
        }
        if (!explicitClean(await get("session.get_dirty_state"))) {
            throw new OwnedFailure("Fresh native dirty or pending state is not explicitly clean", "owned-running", owner);
        }
    }
    catch (error) {
        // The daemon is already running at this point. If a post-launch attestation
        // fails we must not leave it holding the Data directory: close it, then report
        // the original failure with the residual this close actually proved.
        let residual = "unknown";
        try {
            const closed = await lifecycle("close-owned");
            if (closed === "none" || closed === "owned-running")
                residual = closed;
        }
        catch {
            // best effort: the failure below still carries the original reason
        }
        if (error instanceof OwnedFailure) {
            throw new OwnedFailure(error.message, residual, error.owner ?? owner, error.kind);
        }
        throw new OwnedFailure("Stock startup attestations unavailable; a close was attempted", residual, owner);
    }
    return {
        owner, adapter,
        async close() {
            // Both layers check: TypeScript needs fresh readback, and the launcher
            // independently rechecks against the original owned handle before close.
            // An owned-edit session is closed by discarding its in-memory edits, so the
            // clean-state precondition only applies to the read-only route.
            if (!binding.mutationConsent && !explicitClean(await get("session.get_dirty_state"))) {
                throw new OwnedFailure("Fresh native dirty or pending state is not explicitly clean; no close sent", "owned-running", owner);
            }
            const result = await lifecycle("close-owned");
            if (result !== "none")
                throw new OwnedFailure("Normal close did not confirm original daemon exit", result, owner);
        },
    };
}
//# sourceMappingURL=owned.js.map