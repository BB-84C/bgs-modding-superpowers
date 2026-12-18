export const WORKER_COMMANDS = [
    "start",
    "camera",
    "capture",
    "apply-records",
    "status",
    "close",
    "world-capture",
    "view",
];
export const MAX_CAPTURE_POSES = 8;
const sessionArgs = (config) => [
    "--work-root",
    config.workRoot,
    "--session-id",
    config.sessionId,
    "--timeout",
    String(config.timeoutSeconds),
];
const cameraArgs = (camera) => ["--camera", JSON.stringify(camera)];
const joinPath = (base, name) => `${base.replace(/[\\/]+$/, "")}\\${name}`;
/**
 * Build the exact argv for one worker CLI command. Pure so the MCP tool surface
 * can be tested without launching Godot.
 */
export function buildWorkerArgv(config, command, extras = {}) {
    const argv = ["-B", config.script, command];
    switch (command) {
        case "start": {
            if (!extras.scene)
                throw new Error("start requires a scene package path");
            argv.push(...sessionArgs(config), "--scene", extras.scene, "--device", config.device, "--adapter-index", String(config.adapterIndex), "--device-name", config.deviceName);
            if (config.godot)
                argv.push("--godot", config.godot);
            if (config.productRoot)
                argv.push("--product-root", config.productRoot);
            if (extras.captureConfig)
                argv.push("--capture-config", extras.captureConfig);
            else {
                if (config.width !== null)
                    argv.push("--width", String(config.width));
                if (config.height !== null)
                    argv.push("--height", String(config.height));
                if (config.msaa !== null)
                    argv.push("--msaa", String(config.msaa));
            }
            if (extras.camera)
                argv.push(...cameraArgs(extras.camera));
            argv.push("--ready-timeout", String(config.readyTimeoutSeconds));
            return argv;
        }
        case "camera": {
            if (!extras.camera)
                throw new Error("camera requires a camera object");
            argv.push(...sessionArgs(config), ...cameraArgs(extras.camera));
            return argv;
        }
        case "capture":
            argv.push(...sessionArgs(config));
            if (extras.fastCapture)
                argv.push("--fast");
            if (extras.poses)
                argv.push("--poses", JSON.stringify(extras.poses));
            return argv;
        case "status":
            argv.push(...sessionArgs(config));
            return argv;
        case "apply-records": {
            if (extras.records?.length && extras.xeditPid && !extras.batch) {
                argv.push(...sessionArgs(config), "--xedit-pid", String(extras.xeditPid));
                for (const record of extras.records)
                    argv.push("--record", record);
                return argv;
            }
            if (!extras.batch)
                throw new Error("apply-records requires a record update batch file");
            argv.push(...sessionArgs(config), "--batch", extras.batch);
            return argv;
        }
        case "close":
            argv.push(...sessionArgs(config), "--exit-timeout", String(config.exitTimeoutSeconds));
            return argv;
        case "view": {
            const hasWorldspace = typeof extras.worldspace === "string" && extras.worldspace.trim() !== "";
            // A worldspace view runs the exterior chain, which freezes its own assets from the game's
            // archives: it needs neither a frozen root nor a record/cell, only the grid and the Data
            // directory the session already runs against.
            const required = hasWorldspace
                ? { game: extras.game, xeditPid: extras.xeditPid, exporter: extras.exporter }
                : { game: extras.game, xeditPid: extras.xeditPid,
                    ...(extras.assetArchives?.length ? {} : { root: extras.root }), exporter: extras.exporter };
            for (const [field, value] of Object.entries(required)) {
                if (value === undefined || value === null || (Array.isArray(value) && value.length === 0) || value === "") {
                    throw new Error(`view requires ${field}`);
                }
            }
            const hasRecords = Array.isArray(extras.records) && extras.records.length > 0;
            const hasCell = typeof extras.cell === "string" && extras.cell.trim() !== "";
            if (!hasRecords && !hasCell && !hasWorldspace)
                throw new Error("view requires records, cell or worldspace+grid");
            if (extras.inlineReceipt)
                argv.push("--inline-receipt");
            if (hasWorldspace) {
                const grid = extras.grid ?? [];
                if (grid.length !== 4 || grid.some((value) => !Number.isInteger(value))) {
                    throw new Error("view --worldspace requires grid [x0, y0, x1, y1]");
                }
                if (!extras.dataDir)
                    throw new Error("view --worldspace requires the session's Data directory");
                argv.push(...sessionArgs(config), "--game", extras.game, "--xedit-pid", String(extras.xeditPid), "--worldspace", String(extras.worldspace), "--grid", ...grid.map(String));
                argv.push("--exporter", String(extras.exporter), "--data-dir", extras.dataDir);
                if (extras.frozenMembers)
                    argv.push("--frozen-members", extras.frozenMembers);
                if (extras.cdb)
                    argv.push("--cdb", extras.cdb);
                if (extras.diagnostic)
                    argv.push("--diagnostic", extras.diagnostic);
                if (extras.ring)
                    argv.push("--ring", extras.ring);
                // A profile-backed exterior resolves every asset (meshes, materials, terrain pages, BTR/BTO
                // dependencies) through MO2 priority instead of the stock archives.
                if (extras.assetSource)
                    argv.push("--asset-source", extras.assetSource);
                if (extras.bgsArchive)
                    argv.push("--bgs-archive", extras.bgsArchive);
                if (extras.camera)
                    argv.push(...cameraArgs(extras.camera));
                if (extras.cameraHeight !== undefined)
                    argv.push("--camera-height", String(extras.cameraHeight));
                if (extras.cameraDistance !== undefined)
                    argv.push("--camera-distance", String(extras.cameraDistance));
                if (extras.cameraYaw !== undefined)
                    argv.push("--camera-yaw", String(extras.cameraYaw));
                if (extras.overview)
                    argv.push("--overview");
                if (extras.grass)
                    argv.push("--grass");
                if (extras.lighting)
                    argv.push("--lighting", extras.lighting);
                if (extras.objectLod !== undefined)
                    argv.push(extras.objectLod ? "--object-lod" : "--no-object-lod");
                argv.push("--out", extras.out ?? joinPath(config.workRoot, "view"), "--device", config.device, "--adapter-index", String(config.adapterIndex), "--device-name", config.deviceName);
                if (config.godot)
                    argv.push("--godot", config.godot);
                if (config.productRoot)
                    argv.push("--product-root", config.productRoot);
                if (config.width !== null)
                    argv.push("--width", String(config.width));
                if (config.height !== null)
                    argv.push("--height", String(config.height));
                if (config.msaa !== null)
                    argv.push("--msaa", String(config.msaa));
                if (extras.jobTimeout !== undefined)
                    argv.push("--job-timeout", String(extras.jobTimeout));
                if (extras.keepPackage)
                    argv.push("--keep-package");
                return argv;
            }
            if (hasRecords && hasCell)
                throw new Error("view accepts records or cell, not both");
            argv.push(...sessionArgs(config), "--game", extras.game, "--xedit-pid", String(extras.xeditPid));
            for (const record of (extras.records ?? []))
                argv.push("--record", record);
            if (hasCell) {
                // Bounded Stock Starfield scales the actual ready allowance after export,
                // using only the remainder of the 1,250-second parent deadline.
                const dynamicReady = extras.game === "starfield" && extras.assetArchives?.length;
                argv.push("--cell", String(extras.cell), "--ready-timeout", dynamicReady ? "1250" : "480", "--asset-time-budget", "650");
                if (extras.fov !== undefined)
                    argv.push("--fov", String(extras.fov));
            }
            if (extras.root)
                argv.push("--root", extras.root);
            for (const archive of extras.assetArchives ?? [])
                argv.push("--asset-archive", archive);
            if (extras.bgsArchive)
                argv.push("--bgs-archive", extras.bgsArchive);
            if (extras.game === "starfield" && extras.cell && extras.assetArchives?.length)
                argv.push("--bounded-starfield-cell");
            if (extras.assetSource)
                argv.push("--asset-source", extras.assetSource);
            if (extras.cdb)
                argv.push("--cdb", extras.cdb);
            argv.push("--exporter", extras.exporter);
            if (extras.rootBlock !== undefined)
                argv.push("--root-block", String(extras.rootBlock));
            if (extras.diagnostic)
                argv.push("--diagnostic", extras.diagnostic);
            if (extras.camera)
                argv.push(...cameraArgs(extras.camera));
            argv.push("--out", extras.out ?? joinPath(config.workRoot, "view"), "--device", config.device, "--adapter-index", String(config.adapterIndex), "--device-name", config.deviceName);
            if (config.godot)
                argv.push("--godot", config.godot);
            if (config.productRoot)
                argv.push("--product-root", config.productRoot);
            if (config.width !== null)
                argv.push("--width", String(config.width));
            if (config.height !== null)
                argv.push("--height", String(config.height));
            if (config.msaa !== null)
                argv.push("--msaa", String(config.msaa));
            if (extras.keepSession)
                argv.push("--keep-session");
            if (extras.keepPackage)
                argv.push("--keep-package");
            return argv;
        }
        case "world-capture": {
            if (!extras.config)
                throw new Error("world-capture requires a job config path");
            argv.push(...sessionArgs(config), "--config", extras.config, "--device-name", config.deviceName, "--adapter-index", String(config.adapterIndex));
            if (config.godot)
                argv.push("--godot", config.godot);
            if (config.productRoot)
                argv.push("--product-root", config.productRoot);
            argv.push("--job-timeout", String(config.jobTimeoutSeconds));
            if (extras.dryRun)
                argv.push("--dry-run");
            return argv;
        }
    }
}
const EXIT_CODES = {
    2: "worker_usage",
    3: "worker_rejected",
    4: "worker_timeout",
    5: "worker_process",
};
/** Parse the single JSON line the worker CLI prints on success. */
export function parseWorkerStdout(stdout) {
    const lines = stdout.trim().split(/\r?\n/).filter((line) => line.trim().startsWith("{"));
    for (let index = lines.length - 1; index >= 0; index -= 1) {
        try {
            const value = JSON.parse(lines[index]);
            if (value && typeof value === "object" && !Array.isArray(value))
                return value;
        }
        catch {
            // not the JSON line; try the previous one
        }
    }
    return undefined;
}
/** Map a failed CLI invocation onto a stable MCP-facing error envelope. */
export function classifyWorkerFailure(exitCode, stdout, stderr) {
    const lines = stderr.trim().split(/\r?\n/).filter(Boolean);
    const last = lines.length ? lines[lines.length - 1] : "";
    let message = last || `worker exited with code ${exitCode}`;
    let code = EXIT_CODES[exitCode] ?? "worker_crash";
    try {
        const parsed = JSON.parse(last);
        if (typeof parsed.code === "string" && parsed.code)
            code = parsed.code;
        if (typeof parsed.error === "string" && parsed.error)
            message = parsed.error;
        if (code === "gpu_memory_unavailable")
            return { ok: false, code, message, exitCode, detail: parsed.detail };
    }
    catch {
        // plain-text stderr keeps the legacy mapping and the last line
    }
    return {
        ok: false,
        code,
        message,
        exitCode,
        detail: { stderrTail: lines.slice(-8) },
    };
}
/** Normalize the accepted camera argument shapes. */
export function normalizeCamera(input) {
    if (input === undefined || input === null)
        return undefined;
    if (typeof input !== "object" || Array.isArray(input))
        throw new Error("camera must be an object with eye/look_at/up/span");
    const value = input;
    const vector = (name) => {
        const raw = value[name];
        if (Array.isArray(raw) && raw.length === 3 && raw.every((part) => typeof part === "number" && Number.isFinite(part))) {
            return raw;
        }
        if (typeof raw === "string") {
            const parts = raw.split(",").map((part) => Number(part.trim()));
            if (parts.length === 3 && parts.every((part) => Number.isFinite(part)))
                return parts;
        }
        throw new Error(`camera.${name} needs three finite numbers (array or "x,y,z")`);
    };
    const span = value.span;
    if (typeof span !== "number" || !Number.isFinite(span) || span <= 0)
        throw new Error("camera.span needs a finite positive number");
    return { eye: vector("eye"), look_at: vector("look_at"), up: vector("up"), span };
}
export function normalizeCapturePoses(input) {
    if (!Array.isArray(input) || input.length < 1 || input.length > MAX_CAPTURE_POSES) {
        throw new Error(`poses must be an array of 1 to ${MAX_CAPTURE_POSES} absolute poses`);
    }
    return input.map((row, i) => {
        const label = `poses[${i}]`;
        if (!row || typeof row !== "object" || Array.isArray(row) || Object.keys(row).some((key) => !["eye", "look_at", "fov"].includes(key))) {
            throw new Error(`${label} needs eye/look_at and optional fov`);
        }
        const vector = (name) => {
            const raw = row[name];
            if (!Array.isArray(raw) || raw.length !== 3 || raw.some((v) => typeof v !== "number" || !Number.isFinite(Math.fround(v)))) {
                throw new Error(`${label}.${name} needs three finite f32 coordinates`);
            }
            return raw;
        };
        const pose = { eye: vector("eye"), look_at: vector("look_at") };
        if (Object.hasOwn(row, "fov")) {
            if (typeof row.fov !== "number" || !Number.isFinite(row.fov) || row.fov < 1 || row.fov > 179) {
                throw new Error(`${label}.fov must be 1 to 179 degrees`);
            }
            pose.fov = row.fov;
        }
        return pose;
    });
}
/**
 * Registry of live worker sessions inside one MCP server process. Resolution is
 * deliberately explicit: a missing selector is only accepted when exactly one
 * session exists, so two agents can never silently share a renderer.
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
        return "No scene session exists. Call scene_start first.";
    if (code === "ambiguous_session")
        return `More than one scene session exists (${known}); pass the session id explicitly.`;
    return `Unknown scene session${requested ? ` '${requested}'` : ""}; known sessions: ${known}.`;
}
export function withSessionSelector(tools) {
    return tools.map((tool) => {
        const schema = (tool.inputSchema ?? { type: "object", properties: {} });
        return {
            ...tool,
            inputSchema: {
                ...schema,
                properties: {
                    ...(schema.properties ?? {}),
                    session: schema.properties?.session ?? {
                        type: "string",
                        description: "Resident scene id (sc_...) returned by scene_start. Omit on scene_status to list sessions; on other controls omit only when exactly one scene exists.",
                    },
                },
            },
        };
    });
}
//# sourceMappingURL=worker.js.map