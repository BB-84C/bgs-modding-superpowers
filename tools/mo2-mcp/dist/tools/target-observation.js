import { execFile } from "node:child_process";
import { lstatSync } from "node:fs";
import { win32 } from "node:path";
import { promisify } from "node:util";
import { fileURLToPath } from "node:url";
import { z } from "zod";
import { registerTool } from "../tool-registry.js";
import { OBSERVER_TOOL } from "../observer-lane.js";
const id = z.string().regex(/^[a-z][a-z0-9-]{0,47}$/);
const launcher = z.string().max(512).refine(v => /^[A-Z]:\\[^<>:"/|?*\x00-\x1f]+$/i.test(v) &&
    win32.normalize(v) === v &&
    win32.basename(v).toLowerCase() === "modorganizer.exe");
let inFlight = false; // A single observer I/O slot, never queued.
const peerCfg = z.object({
    pipe: z.string().max(110).regex(/^\\\\\.\\pipe\\[a-zA-Z0-9-]{1,95}$/),
    pid: z.number().int().positive().max(0xffffffff),
    birth: z.string().regex(/^[1-9][0-9]{13,19}$/),
    image: z.string().max(512).regex(/^[A-Z]:\\[^<>:"/|?*\x00-\x1f]+\.exe$/i),
}).strict();
const profileReply = z.object({ name: z.string().min(1).max(80), path: z.string().min(1).max(512).refine(win32.isAbsolute) }).strict();
const fileReply = z.discriminatedUnion("status", [
    z.object({ status: z.literal("not_granted") }).strict(),
    z.object({ status: z.literal("profile_mismatch") }).strict(),
    z.object({ status: z.literal("unavailable") }).strict(),
    z.object({ status: z.literal("busy") }).strict(),
    z.object({ status: z.literal("deadline_exceeded") }).strict(),
    z.object({ status: z.literal("file_observed"), profile: profileReply,
        resolved: z.string().min(1).max(512).refine(win32.isAbsolute),
        origins: z.array(z.string().min(1).max(96)).min(1).max(16) }).strict(),
]);
async function readPinnedObservation(peer, fileId) {
    const python = process.env.BGS_MO2_PEER_PYTHON;
    if (process.platform !== "win32" || !python || !win32.isAbsolute(python) || !/\.exe$/i.test(python))
        return undefined;
    const helper = fileURLToPath(new URL("../../peer/observe.py", import.meta.url));
    try {
        if (!lstatSync(helper).isFile())
            return undefined;
        // Do not expose the helper's private Win32 identity and transport diagnostics to callers.
        const stdout = await new Promise((resolve, reject) => execFile(python, ["-X", "utf8", "-I", "-B", "-S", helper, JSON.stringify(fileId === undefined ? peer : { ...peer, file_id: fileId })], { timeout: 4500, maxBuffer: 32768, windowsHide: true, encoding: "utf8" }, (e, out) => e ? reject(e) : resolve(out)));
        const raw = JSON.parse(stdout);
        if (fileId !== undefined) {
            const reply = z.object({ state: z.literal("verified_read_only_scoped_file"), retained_process_closed: z.literal(true), file: fileReply }).safeParse(raw);
            return reply.success ? { file: reply.data.file } : undefined;
        }
        const reply = z.object({ state: z.literal("verified_read_only_profile"), retained_process_closed: z.literal(true), profile: profileReply }).safeParse(raw);
        return reply.success ? { profile: reply.data.profile } : undefined;
    }
    catch {
        return undefined;
    }
}
const allowlist = z.array(z.object({ target_id: id, organizer_image: launcher, allow_read: z.boolean(), peer: peerCfg.optional(), file_ids: z.array(id).max(8).optional() }).strict()).max(32)
    .refine(list => new Set(list.map(row => row.target_id)).size === list.length);
const inputSchema = z.object({ target_id: id, file_id: id.optional() }).strict();
const outputRow = z.object({ name: z.literal("ModOrganizer.exe"), path: launcher.nullable(), pid: z.number().int().positive().max(0xffffffff), birth: z.string().regex(/^[1-9][0-9]{13,19}$/).nullable() }).strict();
const query = `$ErrorActionPreference='Stop'
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)
$rows = @(Get-CimInstance -ClassName Win32_Process -Filter "Name = 'ModOrganizer.exe'" -Property Name,ProcessId,CreationDate,ExecutablePath -OperationTimeoutSec 4 -ErrorAction Stop | ForEach-Object {
  @{name=$_.Name;path=$_.ExecutablePath;pid=$_.ProcessId;birth=$(if ($null -ne $_.CreationDate) { [string]$_.CreationDate.ToUniversalTime().ToFileTimeUtc() } else { $null })}
})
ConvertTo-Json -InputObject $rows -Depth 3 -Compress`;
const run = promisify(execFile);
// This is an OS snapshot only. A visible process is not an authenticated
// Organizer owner. Do not return an identity, profile, roster or VFS result.
export function classifyTargetObservation(image, rows) {
    const parsed = z.array(outputRow).max(64).safeParse(rows);
    if (!parsed.success)
        return { status: "unknown", reason: "incomplete_process_snapshot" };
    let n = 0;
    for (const row of parsed.data) {
        if (!row.path)
            return { status: "unknown", reason: "incomplete_process_snapshot" };
        if (row.path.toLowerCase() !== image.toLowerCase())
            continue;
        if (!row.birth)
            return { status: "unknown", reason: "incomplete_process_snapshot" };
        n++;
    }
    if (n > 1)
        return { status: "unknown", reason: "ambiguous_exact_image" };
    if (!n)
        return { status: "not_found", reason: "exact_image_absent_in_this_snapshot" };
    return { status: "unsupported", reason: "same_channel_owner_attestation_not_implemented" };
}
registerTool({
    name: OBSERVER_TOOL,
    tier: "T1",
    description: "Observe one host-allowlisted target ID using a bounded OS snapshot without changing the current binding. Uses same-pipe authentication for profile only when host peer identity is configured; optional file_id reads only a host-preapproved virtual leaf with profile in the same authenticated pipe request; no roster or load attestation.",
    inputSchema,
    handler: async ({ target_id, file_id: rawFileId }) => {
        const file_id = typeof rawFileId === "string" ? rawFileId : undefined;
        let targets;
        try {
            const raw = process.env.BGS_MO2_TARGET_OBSERVATION ?? "[]";
            if (raw.length > 65536)
                throw new Error("allowlist size");
            targets = allowlist.parse(JSON.parse(raw));
        }
        catch {
            return { ok: false, error: { code: "target_observation_policy_invalid" } };
        }
        const target = targets.find(row => row.target_id === target_id && row.allow_read);
        if (!target)
            return { ok: false, error: { code: "target_observation_not_granted" } };
        if (file_id !== undefined && (!target.peer || !target.file_ids?.includes(file_id)))
            return { ok: false, error: { code: "target_file_not_granted" } };
        if (target.peer && (!launcher.safeParse(target.peer.image).success ||
            target.peer.image.toLowerCase() !== target.organizer_image.toLowerCase())) {
            return { ok: false, error: { code: "target_peer_image_mismatch" } };
        }
        if (inFlight)
            return { ok: false, error: { code: "target_observation_busy" } };
        inFlight = true;
        try {
            if (target.peer) {
                const authenticated = await readPinnedObservation({ ...target.peer, image: target.organizer_image }, file_id);
                if (file_id !== undefined) {
                    const file = authenticated?.file;
                    // readPinnedObservation accepts this only after correlation, peer
                    // reauthentication, and the negotiated close ACK.
                    if (file?.status === "not_granted")
                        return { ok: false, error: { code: "scoped_file_not_granted" } };
                    return { ok: true, result: { target_id, file_id, kind: "authenticated_pipe_scoped_file", ...(file ?? { status: "unknown", reason: "scoped_reply_not_verified" }) } };
                }
                const profile = authenticated?.profile;
                return { ok: true, result: profile
                        ? { target_id, kind: "authenticated_pipe_profile_only", status: "verified", profile }
                        : { target_id, kind: "authenticated_pipe_profile_only", status: "unknown", reason: "peer_profile_not_verified" } };
            }
            let result;
            try {
                if (process.platform !== "win32" || !process.env.SystemRoot || !win32.isAbsolute(process.env.SystemRoot))
                    throw new Error("OS probe unavailable");
                const exe = win32.join(process.env.SystemRoot, "System32", "WindowsPowerShell", "v1.0", "powershell.exe");
                const { stdout } = await run(exe, ["-NoProfile", "-NonInteractive", "-Command", query], { timeout: 6500, maxBuffer: 64 * 1024, windowsHide: true, encoding: "utf8" });
                result = classifyTargetObservation(target.organizer_image, JSON.parse(stdout.trim()));
            }
            catch {
                result = { status: "unknown", reason: "process_query_failed" };
            }
            return { ok: true, result: { target_id, kind: "os_snapshot_only", ...result } };
        }
        finally {
            inFlight = false;
        }
    },
});
