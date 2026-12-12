import { Server } from "@modelcontextprotocol/sdk/server/index.js";
import { StdioServerTransport } from "@modelcontextprotocol/sdk/server/stdio.js";
import { CallToolRequestSchema, ListToolsRequestSchema } from "@modelcontextprotocol/sdk/types.js";
import { spawn } from "node:child_process";
import { randomBytes } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, isAbsolute, join } from "node:path";
import { fileURLToPath } from "node:url";
import { ExteriorStream, streamCamera, streamStderrTail } from "./exterior-stream.js";
import { WarmWorker } from "./warm-worker.js";
import { buildWorkerArgv, classifyWorkerFailure, normalizeCamera, parseWorkerStdout, sessionRefusalSummary, SessionTable, withSessionSelector, } from "./worker.js";
import { FROZEN_CACHE_MAX_BYTES, isPidAlive, materializeAssetRoot, leaseExteriorMembers, pruneFrozenCache, readRoster, readXeditSession, resolveViewCdb, resolveViewGame, stockStarfieldCellArchives, xeditSourceIdentity, xeditRegistryRoot, } from "./zero-config.js";
import { readdirSync as readRegistryDir } from "node:fs";
import { deleteSceneSessionRecord, observeSceneSessionClose, observeWorkerStarts, sweepStaleSceneSessions, planAdoption, readSceneSessionRecords, removeSessionWorkRoot, writeSceneSessionRecord, } from "./registry.js";
import { buildRecordBatch, mergeRecordSelectors, framePosition, isRecordSelector, moveCamera, orbitCamera, positionFromFields, } from "./interactive.js";
const settings = (() => {
    const env = process.env;
    const productRoot = env.BGS_SCENE_PRODUCT_ROOT?.trim()
        || join(dirname(fileURLToPath(import.meta.url)), "..", "..", "bgs-scene");
    const number = (value, fallback) => {
        const parsed = Number(value);
        return Number.isFinite(parsed) ? parsed : fallback;
    };
    const optionalNumber = (value) => {
        if (value === undefined || value.trim() === "")
            return null;
        const parsed = Number(value);
        return Number.isFinite(parsed) ? parsed : null;
    };
    const cacheBytes = number(env.BGS_SCENE_FROZEN_CACHE_MAX_BYTES, FROZEN_CACHE_MAX_BYTES);
    return {
        cacheMaxBytes: Number.isSafeInteger(cacheBytes) && cacheBytes >= 0 ? cacheBytes : FROZEN_CACHE_MAX_BYTES,
        productRoot,
        script: env.BGS_SCENE_SCRIPT?.trim() || join(productRoot, "scripts", "bgs_scene_worker.py"),
        python: env.BGS_SCENE_PYTHON?.trim() || "python",
        godot: env.BGS_SCENE_GODOT?.trim() || "",
        workRoot: env.BGS_SCENE_WORK_ROOT?.trim() || join(tmpdir(), "bgs-scene-mcp"),
        device: env.BGS_SCENE_DEVICE?.trim() || "hardware",
        adapterIndex: number(env.BGS_SCENE_ADAPTER_INDEX, 1),
        deviceName: env.BGS_SCENE_DEVICE_NAME?.trim() || "NVIDIA GeForce RTX 4090",
        width: optionalNumber(env.BGS_SCENE_WIDTH) ?? 1280,
        height: optionalNumber(env.BGS_SCENE_HEIGHT) ?? 720,
        msaa: optionalNumber(env.BGS_SCENE_MSAA) ?? 0,
        readyTimeoutSeconds: number(env.BGS_SCENE_READY_TIMEOUT_SECONDS, 300),
        timeoutSeconds: number(env.BGS_SCENE_REQUEST_TIMEOUT_SECONDS, 120),
        exitTimeoutSeconds: number(env.BGS_SCENE_EXIT_TIMEOUT_SECONDS, 60),
        jobTimeoutSeconds: number(env.BGS_SCENE_JOB_TIMEOUT_SECONDS, 3600),
        // Same release build as the product, so the exporter contract and the Godot
        // budget validator can never drift apart (toolchain ships it with -BuildSceneExporter).
        exporter: env.BGS_SCENE_EXPORTER?.trim() || join(productRoot, "bin", "bgs-scene-export.exe"),
        bgsArchive: env.BGS_SCENE_BGS_ARCHIVE?.trim() || env.BGS_ARCHIVE_EXE?.trim() || "bgs-archive",
        assetsEngineSrc: env.BGS_SCENE_ASSETS_ENGINE_SRC?.trim()
            || join(productRoot, "..", "mo2-assets-engine", "src"),
        assetsTimeoutSeconds: number(env.BGS_SCENE_ASSETS_TIMEOUT_SECONDS, 1800),
    };
})();
const jsonResult = (body, isError = false) => ({
    content: [{ type: "text", text: JSON.stringify(body) }],
    ...(isError ? { isError: true } : {}),
});
class SceneSession {
    id;
    workRoot;
    scenePath;
    sessionDir;
    startedAt;
    deviceName;
    pid;
    workerStartedMs;
    captureSize;
    /** Directory captured PNGs are copied to when the caller named one. */
    outDir;
    /** Re-attached from the on-disk registry after an MCP restart. */
    adopted = false;
    /** False for an exterior job: one finite render, no resident worker to drive. */
    resident = true;
    stream;
    /** Zero-config session facts: the xEdit session it renders, and its preset/last camera. */
    xeditSession;
    game;
    xeditPid;
    xeditSource;
    trackedRecords = [];
    recordUpdatePending = false;
    presetInterior;
    lastCamera;
    cellFile;
    closed = false;
    constructor(init) {
        this.id = init.id;
        this.workRoot = init.workRoot;
        this.scenePath = init.scenePath;
        this.sessionDir = init.sessionDir;
        this.pid = init.pid;
        this.captureSize = init.captureSize;
        this.deviceName = init.deviceName;
        this.startedAt = new Date().toISOString();
    }
    config() {
        return {
            python: settings.python,
            script: settings.script,
            godot: settings.godot,
            productRoot: settings.productRoot,
            workRoot: this.workRoot,
            sessionId: this.id,
            timeoutSeconds: settings.timeoutSeconds,
            device: settings.device,
            adapterIndex: settings.adapterIndex,
            deviceName: this.deviceName,
            width: settings.width,
            height: settings.height,
            msaa: settings.msaa,
            readyTimeoutSeconds: settings.readyTimeoutSeconds,
            exitTimeoutSeconds: settings.exitTimeoutSeconds,
            jobTimeoutSeconds: settings.jobTimeoutSeconds,
        };
    }
    markClosed() {
        this.closed = true;
    }
    get isClosed() {
        return this.closed;
    }
    xeditStatus() {
        if (!this.xeditSession)
            return null;
        const record = readXeditSession(this.xeditSession);
        const connected = !!record && record.daemonPid === this.xeditPid && isPidAlive(record.daemonPid)
            && (!this.xeditSource || xeditSourceIdentity(record) === this.xeditSource);
        return { status: connected ? "connected" : "disconnected", session: this.xeditSession,
            pid: this.xeditPid ?? null, trackedRecords: this.trackedRecords.length };
    }
    snapshot() {
        return {
            sessionId: this.id,
            pid: this.pid,
            workRoot: this.workRoot,
            sessionDir: this.sessionDir,
            scene: this.scenePath,
            captureSize: this.captureSize ? { width: this.captureSize[0], height: this.captureSize[1] } : null,
            deviceName: this.deviceName,
            startedAt: this.startedAt,
            closed: this.closed,
            outDir: this.outDir ?? null,
            adopted: this.adopted,
            resident: this.resident,
            xedit: this.xeditStatus(),
            streaming: !!this.stream,
        };
    }
    /** The durable facts another MCP process needs to re-attach this session. */
    record(hostPid) {
        return {
            schema: "bgs-scene-session/v1",
            id: this.id,
            workRoot: this.workRoot,
            sessionDir: this.sessionDir,
            scenePath: this.scenePath,
            workerPid: this.pid,
            workerStartedMs: this.workerStartedMs,
            hostPid,
            startedAt: this.startedAt,
            deviceName: this.deviceName,
            captureSize: this.captureSize,
            xeditSession: this.xeditSession,
            game: this.game,
            xeditPid: this.xeditPid,
            xeditSource: this.xeditSource,
            trackedRecords: this.trackedRecords,
            outDir: this.outDir,
            resident: this.resident,
        };
    }
}
const warmWorkers = new Map();
const residentQueue = new Map();
function runWorker(config, command, extras = {}) {
    if (!["camera", "capture", "status", "apply-records", "reconnect", "close"].includes(command)) {
        return runWorkerOnce(config, command, extras);
    }
    const key = JSON.stringify([config.workRoot, config.sessionId]);
    const next = (residentQueue.get(key) ?? Promise.resolve()).then(async () => {
        if (command === "close") {
            warmWorkers.get(key)?.close();
            warmWorkers.delete(key);
        }
        if (command !== "camera" && command !== "capture")
            return runWorkerOnce(config, command, extras);
        let argv;
        try {
            argv = buildWorkerArgv(config, command, extras).slice(2);
        }
        catch (error) {
            return { ok: false, code: "invalid_request", message: String(error) };
        }
        let client = warmWorkers.get(key);
        if (!client?.alive) {
            const temp = join(dirname(config.workRoot), "tmp", `${config.sessionId}-interaction`);
            mkdirSync(temp, { recursive: true });
            client = new WarmWorker(config.python, config.script, config.productRoot, {
                ...process.env, TEMP: temp, TMP: temp, TMPDIR: temp, BGS_SCENE_OWNER_PID: String(process.pid),
            });
            warmWorkers.set(key, client);
        }
        return client.request(argv, config.timeoutSeconds + 30);
    });
    residentQueue.set(key, next);
    const settled = () => { if (residentQueue.get(key) === next)
        residentQueue.delete(key); };
    void next.then(settled, settled);
    return next;
}
function runWorkerOnce(config, command, extras = {}) {
    let argv;
    try {
        argv = buildWorkerArgv(config, command, extras);
    }
    catch (error) {
        return Promise.resolve({ ok: false, code: "invalid_request", message: error.message });
    }
    const budgetSeconds = command === "start" ? config.readyTimeoutSeconds + 30
        // A worldspace view is a whole pipeline (roster, terrain, pages, export, a Godot job),
        // not one worker request: it needs the job budget, not the per-request budget.
        : command === "view" && extras.worldspace ? config.jobTimeoutSeconds + 300
            // 490 s of worker phases + 20 s host cleanup, separate from CDB resolution.
            : command === "view" && extras.game === "starfield" && extras.cell && extras.assetArchives?.length ? 510
                : command === "close" ? config.exitTimeoutSeconds + 20
                    : command === "world-capture" ? config.jobTimeoutSeconds + 60
                        : config.timeoutSeconds + 30;
    // The worker rejects a TEMP/TMP that contains (or sits inside) its session work
    // root, so give every CLI child a sibling scratch directory instead of the
    // inherited TEMP (which may be the session work root's parent).
    const spawnTemp = join(dirname(config.workRoot), "tmp", `${config.sessionId}-${Date.now()}`);
    mkdirSync(spawnTemp, { recursive: true });
    return new Promise((resolve) => {
        const child = spawn(config.python, argv, {
            cwd: config.productRoot,
            env: { ...process.env, BGS_SCENE_OWNER_PID: String(process.pid), TEMP: spawnTemp, TMP: spawnTemp, TMPDIR: spawnTemp,
                BGS_MO2_ASSETS_ENGINE: settings.assetsEngineSrc },
            windowsHide: true,
            stdio: ["ignore", "pipe", "pipe"],
        });
        let stdout = "";
        let stderr = "";
        const timer = setTimeout(() => {
            child.kill();
            resolve({ ok: false, code: "worker_timeout", message: `${command} exceeded ${budgetSeconds}s`, exitCode: -1 });
        }, budgetSeconds * 1000);
        child.stdout.setEncoding("utf8");
        child.stderr.setEncoding("utf8");
        child.stdout.on("data", (chunk) => { stdout += chunk; });
        child.stderr.on("data", (chunk) => { stderr += chunk; });
        child.once("error", (error) => {
            clearTimeout(timer);
            resolve({ ok: false, code: "worker_process", message: `failed to start ${config.python}: ${error.message}` });
        });
        child.once("close", (code) => {
            clearTimeout(timer);
            if (command === "view" && config.sessionId.startsWith("sv_")) {
                try {
                    rmSync(spawnTemp, { recursive: true, force: true, maxRetries: 3 });
                }
                catch (error) {
                    console.error(`scene_view ${config.sessionId} temp cleanup failed: ${String(error)}`);
                }
            }
            if (code === 0) {
                const parsed = parseWorkerStdout(stdout);
                if (!parsed) {
                    resolve({ ok: false, code: "worker_contract", message: `${command} printed no JSON result`, detail: { stdoutTail: stdout.trim().split(/\r?\n/).slice(-5) } });
                    return;
                }
                resolve({ ok: true, data: parsed });
                return;
            }
            resolve(classifyWorkerFailure(code ?? -1, stdout, stderr));
        });
    });
}
/**
 * Where captured PNGs go when the caller names a directory. Kept absolute on
 * purpose: the default lives inside the session work root, which scene_close
 * removes, so a caller that wants the image must be able to point somewhere else.
 */
function captureDimensions(data) {
    const size = data.png?.size;
    return Array.isArray(size) && size.length === 2 && size.every(n => Number.isSafeInteger(n) && n > 0)
        ? [size[0], size[1]] : null;
}
function resolveOutDir(value) {
    if (value === undefined || value === null)
        return undefined;
    if (typeof value !== "string" || value.trim() === "")
        throw new Error("out must be an absolute directory path");
    const resolved = value.trim();
    if (!isAbsolute(resolved))
        throw new Error(`out must be an absolute directory path (got "${resolved}")`);
    mkdirSync(resolved, { recursive: true });
    return resolved;
}
const TOOL_DEFINITIONS = [
    {
        name: "scene_start",
        description: "Launch a Godot scene worker for a finished CPU scene package (scene.json) and return its session id. The worker stays resident; use scene_camera / scene_capture / scene_apply_records / scene_close with the returned id. Blocks until the worker publishes ready (default 300 s).",
        inputSchema: {
            type: "object",
            properties: {
                session: { type: "string", description: "Pass an xs_... xEdit id to render live records, or an existing sc_... scene id by itself to retrieve that scene without launching a second worker." },
                xeditSession: { type: "string", description: "Alias for session when starting a scene from an xs_... xEdit id." },
                cell: { type: "string", description: "CELL form id for a zero-config start (render every REFR of that cell)." },
                record: { type: "array", items: { type: "string" }, description: "FILE:FORMID records for a zero-config start." },
                preset: { type: "string", description: "Camera preset for a zero-config start: \"interior\" (the cell hall camera)." },
                package: { type: "string", description: "Absolute path to the package scene.json (bgs-scene-cpu-package/v1)." },
                camera: { type: "object", description: "Initial {eye:[x,y,z],look_at:[x,y,z],up:[x,y,z]} plus span for an orthographic view, or fov in degrees for a perspective exterior." },
                width: { type: "number", description: "Capture width; defaults to 1280 (720p)." },
                height: { type: "number", description: "Capture height; defaults to 720." },
                msaa: { type: "number", description: "MSAA sample count; defaults to 0 for 720p." },
                deviceName: { type: "string", description: "Exact qualified GPU adapter name; defaults from host config." },
                adapterIndex: { type: "number", description: "Qualified GPU ordinal; defaults from host config." },
                scene: { type: "string", description: "Alias for package." },
                out: { type: "string", description: "Absolute directory that receives captured PNGs. Default: a folder inside the session work root, which scene_close deletes — pass this when the image must outlive the session." },
                receipt: { type: "string", enum: ["file", "inline"], description: "Use inline to write only the first PNG to out. The receipt still appears in the response. Default: file (also writes a JSON sidecar when starting from xEdit)." },
                worldspace: { type: "string", description: "WRLD form id (e.g. \"0000003C\" for Tamriel): render an exterior cell grid of that worldspace in one call. Also accepted by scene_start." },
                stream: { type: "boolean", description: "Resident exterior streaming: FO4 / Skyrim SE (Classic and NG), Stock read-only or MO2; Starfield, Stock read-only only." },
                windowSize: { type: "integer", minimum: 1, maximum: 9, description: "Odd resident near-window side length. Starfield defaults to 3; FO4 / Skyrim SE default to 5." },
                grid: { type: "array", items: { type: "number" }, description: "Inclusive cell grid [x0, y0, x1, y1] for worldspace, e.g. [4, -12, 6, -10]." },
                ring: { type: "string", description: "Absolute path to a pinned bgs-scene-lod-tiles/v1 document; the chain builds LOD 4 and 16 bands itself when omitted." },
                cameraHeight: { type: "number", description: "Exterior overview eye height above the ground in game units (default 750)." },
                cameraDistance: { type: "number", description: "Exterior overview aim distance in game units (default 2600)." },
                overview: { type: "boolean", description: "Finite FO4/Skyrim exterior only: frame the authored world map. grid still selects the near LAND window (up to 5x5)." },
                grass: { type: "boolean", description: "Opt in to authored near LAND grass in a Fallout 4 or Skyrim exterior (up to 3x3 cells)." },
                objectLod: { type: "boolean", description: "Opt in to the bounded FO4/Skyrim exterior object LOD layer. Enabled by default with overview only; false disables only distant objects." },
                cameraYaw: { type: "number", description: "Exterior overview bearing in degrees. Default: the least occluded of 0/90/180/270, scored with the room camera view hint." },
                fov: { type: "number", description: "Exterior camera field of view in degrees (default 70)." },
            },
            required: [],
        },
    },
    {
        name: "scene_camera",
        description: "Apply one absolute camera (eye/look_at/up/span) to a running scene worker.",
        inputSchema: {
            type: "object",
            properties: {
                camera: { type: "object", description: "{eye:[x,y,z],look_at:[x,y,z],up:[x,y,z],span}." },
                eye: { type: "array", items: { type: "number" }, description: "Camera position." },
                look_at: { type: "string", description: "REFR selector (\"FILE:FORMID\" or a bare form id): frame the camera on that object, keeping the current view direction and distance." },
                preset: { type: "string", description: "Camera preset: \"interior\" reapplies the hall camera computed for this session." },
                orbit: { type: "object", description: "Relative orbit around the current look-at point: {yaw?:deg, pitch?:deg, distance?:units}." },
                move: { type: "object", description: "Relative rig translation in the camera frame: {right?:units, up?:units, forward?:units}." },
                up: { type: "array", items: { type: "number" }, description: "Camera up vector (default 0,0,1)." },
                span: { type: "number", description: "Vertical view span." },
            },
            required: [],
        },
    },
    {
        name: "scene_capture",
        description: "Capture the current frame. The default is a single colour draw. Request diagnostic to audit normals, or delivery:file to return PNG pins and a local path without inline image bytes.",
        inputSchema: {
            type: "object",
            properties: {
                out: { type: "string", description: "Absolute directory that receives a copy of the PNG. Default: the capture stays in the session work root, which scene_close deletes." },
                diagnostic: { type: "boolean", description: "Run the additional normals diagnostic draw for a resident package (default false)." },
                delivery: { type: "string", enum: ["inline", "file"], description: "Inline PNG by default; file returns only the verified host-local PNG path and pins." },
            },
            required: [],
        },
    },
    {
        name: "scene_apply_records",
        description: "Apply one xEdit record update batch (bgs-scene-record-updates/v1) to a running scene worker.",
        inputSchema: {
            type: "object",
            properties: {
                records: { type: "array", items: { type: "string" }, description: "FILE:FORMID records to re-read from the xEdit session and push into the resident worker (zero-config apply)." },
                xeditSession: { type: "string", description: "Rebind this resident scene to a live xEdit session on the same game/Data. Re-read previously applied records from the replacement session without restarting Godot." },
                batch: { type: "object", description: "Inline record update batch object." },
                batchPath: { type: "string", description: "Absolute path to a record update batch JSON file instead of `batch`." },
            },
            required: [],
        },
    },
    {
        name: "scene_status",
        description: "Read scene session state without changing it. Without a session selector it lists every live session.",
        inputSchema: { type: "object", properties: {}, required: [] },
    },
    {
        name: "scene_close",
        description: "Orderly close a scene worker and prove its process exited. The session work directory and its registry record are removed afterwards (a caller-named out directory is left alone).",
        inputSchema: { type: "object", properties: {}, required: [] },
    },
    {
        name: "scene_view",
        description: "Render one view from a live xEdit session: read CELL/REFR records over the daemon pipe, export a package and capture it (bgs-scene-view/v1). Returns the PNG inline plus the view receipt. Requires the worker's `view` command (godot-product slice).",
        inputSchema: {
            type: "object",
            properties: {
                session: { type: "string", description: "Live xEdit session id (xs_...). The daemon pid, game and Data directory are read from that session; pass it and the render needs nothing else." },
                cell: { type: "string", description: "CELL form id (e.g. \"000133C6\"): render every REFR in that cell instead of explicit records." },
                game: { type: "string", description: "starfield | fallout4 | skyrim-se-classic | skyrim-ng (default: from the xEdit session)." },
                xeditPid: { type: "number", description: "xEdit daemon pid (default: from the xEdit session)." },
                record: { type: "array", items: { type: "string" }, description: "One or more FILE:FORMID records, e.g. [\"Skyrim.esm:0001A2B3\"]." },
                root: { type: "string", description: "Frozen asset root (default: materialized on demand from the session's archives)." },
                cdb: { type: "string", description: "CDB file (starfield only)." },
                exporter: { type: "string", description: "bgs-scene-export.exe path (default: the release build in <tools>/bgs-scene/bin)." },
                camera: { type: "object", description: "{eye:[x,y,z],look_at:[x,y,z],up:[x,y,z]} plus span for an orthographic view, or fov in degrees for a perspective exterior." },
                eye: { type: "array", items: { type: "number" } },
                look_at: { type: "array", items: { type: "number" } },
                up: { type: "array", items: { type: "number" } },
                span: { type: "number" },
                width: { type: "integer", minimum: 1, description: "Capture width (default 1280)." },
                height: { type: "integer", minimum: 1, description: "Capture height (default 720)." },
                out: { type: "string", description: "Absolute output directory (default under the session work root)." },
                receipt: { type: "string", enum: ["file", "inline"], description: "Use inline to write only the PNG to out. The receipt still appears in the response. Default: file (also writes a JSON sidecar)." },
                worldspace: { type: "string", description: "WRLD form id: render an exterior cell grid instead of a record or cell." },
                grid: { type: "array", items: { type: "number" }, description: "Inclusive cell grid [x0, y0, x1, y1] for worldspace." },
                ring: { type: "string", description: "Absolute path to a pinned bgs-scene-lod-tiles/v1 document for the far ring." },
                cameraHeight: { type: "number", description: "Exterior overview eye height above the ground in game units (default 750)." },
                cameraDistance: { type: "number", description: "Exterior overview aim distance in game units (default 2600)." },
                overview: { type: "boolean", description: "Finite FO4/Skyrim exterior only: frame the authored world map. grid still selects the near LAND window (up to 5x5)." },
                grass: { type: "boolean", description: "Opt in to authored near LAND grass in a Fallout 4 or Skyrim exterior (up to 3x3 cells)." },
                objectLod: { type: "boolean", description: "Opt in to the bounded FO4/Skyrim exterior object LOD layer. Enabled by default with overview only; false disables only distant objects." },
                cameraYaw: { type: "number", description: "Exterior overview bearing in degrees; default picks the least occluded of 0/90/180/270." },
                fov: { type: "number", description: "Exterior camera field of view in degrees (default 70)." },
                rootBlock: { type: "number", description: "Explicit NIF footer root block (omitted = auto)." },
                diagnostic: { type: "string", description: "bgs-scene.exe used to discover Starfield footer roots and model bounds." },
                keepSession: { type: "boolean", description: "Keep the worker session after capture." },
                keepPackage: { type: "boolean", description: "Keep the exported package after capture." },
            },
            required: [],
        },
    }, {
        name: "scene_world_capture",
        description: "Run one pinned world-capture job (bgs-scene-world-capture/v1 or bgs-scene-exterior-view/v1); load once and capture up to 16 ordered poses. Returns frame pins and the first image inline.",
        inputSchema: {
            type: "object",
            properties: {
                config: { type: "object", description: "Inline world-capture job config." },
                configPath: { type: "string", description: "Absolute path to a world-capture job config instead of `config`." },
                dryRun: { type: "boolean", description: "Validate the job without launching Godot." },
            },
            required: [],
        },
    },
];
function requireAbsoluteFile(value, field) {
    if (typeof value !== "string" || !value.trim())
        throw new Error(`${field} must be an absolute path`);
    const resolved = value.trim();
    if (!isAbsolute(resolved))
        throw new Error(`${field} must be an absolute path`);
    statSync(resolved); // throws ENOENT for callers
    return resolved;
}
function exteriorCamera(args) {
    const camera = args.camera;
    if (!camera || typeof camera !== "object" || Array.isArray(camera))
        return undefined;
    const value = camera;
    if (typeof args.fov === "number" && Number.isFinite(args.fov))
        return { ...value, fov: args.fov };
    return value;
}
/** The exterior overview knobs, forwarded to the worker's own camera selection. */
function cellAssetSource(record) {
    if (record.launchMode === "mo2" && record.moRoot && record.moProfile)
        return `mo2:${record.moRoot}:${record.moProfile}`;
    if (!record.dataPath || !["stock-read-only", "stock-owned-edit"].includes(record.launchMode))
        return undefined;
    return `data:${record.dataPath}${record.pluginsFile ? `|${record.pluginsFile}` : ""}`;
}
function lodKnobs(args) {
    return { overview: args.overview === true, objectLod: args.objectLod, grass: args.grass === true };
}
function overviewKnobs(args) {
    const number = (name) => {
        const value = args[name];
        return typeof value === "number" && Number.isFinite(value) ? value : undefined;
    };
    return { height: number("cameraHeight"), distance: number("cameraDistance"), yaw: number("cameraYaw") };
}
function viewWorkMayBeActive(workRoot, id, outcome) {
    if (outcome?.code === "worker_timeout")
        return true;
    const dir = join(workRoot, id);
    try {
        const control = join(dir, "control.json");
        if (!existsSync(control))
            return existsSync(join(dir, "startup.json"));
        const { pid } = JSON.parse(readFileSync(control, "utf8"));
        return !pid || !Number.isSafeInteger(pid) || pid < 0 || isPidAlive(pid);
    }
    catch {
        return true;
    }
}
function imageEnvelope(pngPath, meta) {
    const raw = readFileSync(pngPath);
    return {
        content: [
            { type: "image", data: raw.toString("base64"), mimeType: "image/png" },
            { type: "text", text: JSON.stringify(meta) },
        ],
    };
}
function captureEnvelope(pngPath, meta, fileOnly, timing) {
    const started = performance.now();
    if (fileOnly)
        return jsonResult({ ...meta, delivery: { mode: "file", path: pngPath, inline_bytes: 0 }, timing });
    const raw = readFileSync(pngPath);
    const read = performance.now();
    const base64 = raw.toString("base64");
    return { content: [
            { type: "image", data: base64, mimeType: "image/png" },
            { type: "text", text: JSON.stringify({ ...meta, delivery: { mode: "inline", path: pngPath, inline_bytes: base64.length },
                    timing: { ...timing, png_read_ms: read - started, base64_ms: performance.now() - read } }) },
        ] };
}
async function main() {
    const server = new Server({ name: "bgs-scene-mcp", version: "0.1.0" }, { capabilities: { tools: {} } });
    const sessions = new SessionTable();
    const inputs = join(settings.workRoot, "inputs");
    mkdirSync(inputs, { recursive: true });
    const maintainFrozenCache = () => {
        try {
            let live;
            try {
                live = new Set();
                for (const entry of readRegistryDir(xeditRegistryRoot())) {
                    if (!/^xs_[0-9a-f]+\.json$/.test(entry))
                        continue;
                    const id = entry.slice(0, -5);
                    const record = readXeditSession(id);
                    // Treat an unreadable registry row as unknown, not as a death signal.
                    if (!record || !Number.isSafeInteger(record.daemonPid) || record.daemonPid <= 0 || isPidAlive(record.daemonPid))
                        live.add(id);
                }
            }
            catch (error) {
                live = error.code === "ENOENT" ? new Set() : undefined;
            }
            pruneFrozenCache(settings.workRoot, live, { maxBytes: settings.cacheMaxBytes });
        }
        catch {
            // Maintenance is best-effort: a locked entry is retried next sweep.
        }
    };
    maintainFrozenCache();
    setInterval(maintainFrozenCache, 60_000).unref();
    // Persist resident ownership and audit receipts. Legacy workers may still be
    // adopted after a restart; newly launched workers watch their owner.
    const persist = (session) => {
        if (session.pid !== null && session.workerStartedMs === undefined && !session.adopted) {
            session.workerStartedMs = observeWorkerStarts([session.pid]).get(session.pid);
        }
        writeSceneSessionRecord(settings.workRoot, session.record(process.pid));
    };
    const staleAtStartup = sweepStaleSceneSessions(settings.workRoot);
    const adoptedSessions = [];
    const reclaimedSessions = [];
    const reconcileClose = (record) => {
        const updated = observeSceneSessionClose(record);
        if (updated !== record && !writeSceneSessionRecord(settings.workRoot, updated))
            return record;
        return updated;
    };
    const reapClosed = () => {
        for (const session of sessions.all()) {
            if (reconcileClose(session.record(process.pid)).closeReason)
                sessions.delete(session.id);
        }
    };
    const leftoverSessions = planAdoption(readSceneSessionRecords(settings.workRoot).map((record) => isPidAlive(record.hostPid) ? record : reconcileClose(record)));
    // Record autonomous closure even if no further tool call arrives.
    setInterval(reapClosed, 1000).unref();
    for (const record of leftoverSessions.adopt) {
        const session = new SceneSession({
            id: record.id,
            workRoot: record.workRoot,
            scenePath: record.scenePath,
            pid: record.workerPid,
            sessionDir: record.sessionDir,
            captureSize: record.captureSize,
            deviceName: record.deviceName,
        });
        session.adopted = true;
        session.workerStartedMs = record.workerStartedMs;
        session.xeditSession = record.xeditSession;
        session.game = record.game;
        session.xeditPid = record.xeditPid;
        session.xeditSource = record.xeditSource;
        session.trackedRecords = record.trackedRecords ?? [];
        session.outDir = record.outDir;
        if (record.resident === false) {
            // A finite exterior job has no worker to re-attach: drop its record and its frames.
            removeSessionWorkRoot(settings.workRoot, record.id);
            deleteSceneSessionRecord(settings.workRoot, record.id);
            reclaimedSessions.push({ id: record.id, reason: "finite exterior job; record and work directory removed" });
            continue;
        }
        // Ask the resident worker itself whether the session is still there; a recorded
        // pid alone can name a recycled process, and re-attaching to nothing would make
        // every later call look like a worker bug.
        const probe = await runWorker(session.config(), "status");
        if (probe.ok) {
            sessions.add(session);
            persist(session);
            adoptedSessions.push(session.id);
            continue;
        }
        // A failed IPC probe does not prove death. Retire only with OS evidence.
        staleAtStartup.push(...sweepStaleSceneSessions(settings.workRoot, isPidAlive, undefined, [record]));
    }
    const tools = withSessionSelector(TOOL_DEFINITIONS);
    function sessionRefusal(code, requested) {
        const all = sessions.all();
        return jsonResult({
            ok: false,
            tool: "session",
            code,
            summary: sessionRefusalSummary(code, all, requested),
            data: { sessions: all.map((session) => session.snapshot()) },
        }, true);
    }
    function failure(tool, outcome, resolved) {
        return jsonResult({
            ok: false,
            tool,
            code: outcome.code ?? "worker_failure",
            summary: outcome.message ?? "scene worker command failed",
            exitCode: outcome.exitCode ?? null,
            detail: outcome.detail ?? null,
            ...(resolved ? { resolved } : {}),
        }, true);
    }
    server.setRequestHandler(ListToolsRequestSchema, async () => ({ tools }));
    async function callTool(name, args, scratch = {}) {
        function allocateWork(prefix) {
            const id = `${prefix}_${randomBytes(8).toString("hex")}`;
            const workRoot = join(settings.workRoot, id);
            // No recursive creation: an existing directory is never ours to remove.
            mkdirSync(workRoot);
            scratch.id = id;
            return { id, workRoot };
        }
        const runCapture = async (...parameters) => {
            const outcome = await runWorker(...parameters);
            scratch.worker = outcome;
            return outcome;
        };
        if ((name === "scene_start" || name === "scene_view") && args.receipt !== undefined &&
            args.receipt !== "inline" && args.receipt !== "file") {
            return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: 'receipt must be "file" or "inline"' }, true);
        }
        const inlineReceipt = args.receipt === "inline";
        if (name === "scene_start") {
            if (typeof args.session === "string" && args.session.trim().startsWith("sc_")) {
                if (args.xeditSession || args.cell || args.record || args.worldspace || args.package || args.scene) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "Pass an existing sc_ scene by itself, or start a new scene from an xs_ session or package." }, true);
                }
                const id = args.session.trim();
                const existing = sessions.get(id);
                if (!existing)
                    return sessionRefusal("unknown_session", id);
                return jsonResult({ ok: true, tool: name, sessionId: id, data: { session: existing.snapshot() } });
            }
            const xeditArg = typeof args.xeditSession === "string" ? args.xeditSession : args.session;
            const xeditSelector = typeof xeditArg === "string" && xeditArg.trim().startsWith("xs_") ? xeditArg.trim() : "";
            if (typeof args.worldspace === "string" && args.worldspace.trim() !== "") {
                // Exterior start: the same one-command grid render as scene_view. The exterior job
                // is finite (it poses and captures, then exits), so the session is a record of that
                // frame rather than a resident worker — `resident:false` says so.
                if (!xeditSelector) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "scene_start {worldspace, grid} needs the xEdit session as session/xeditSession (xs_…)" }, true);
                }
                const xsession = readXeditSession(xeditSelector);
                if (!xsession) {
                    return jsonResult({ ok: false, tool: name, code: "unknown_session", summary: `No live xEdit session ${xeditSelector} is registered.` }, true);
                }
                if (!isPidAlive(xsession.daemonPid)) {
                    return jsonResult({ ok: false, tool: name, code: "session_dead", summary: `xEdit session ${xeditSelector} daemon pid ${xsession.daemonPid} is gone.` }, true);
                }
                const game = (typeof args.game === "string" ? args.game : resolveViewGame(xsession));
                if (game === "starfield" && (args.overview !== undefined || args.objectLod !== undefined)) {
                    return jsonResult({ ok: false, tool: name, code: "worldspace_lod", summary: "BTO and overview require a FO4 or Skyrim exterior" }, true);
                }
                if (!game)
                    return jsonResult({ ok: false, tool: name, code: "unsupported_game", summary: `gameMode "${xsession.gameMode}" has no scene product profile.` }, true);
                const grid = Array.isArray(args.grid) ? args.grid.map((value) => Number(value)) : [];
                if (grid.length !== 4 || grid.some((value) => !Number.isInteger(value))) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "worldspace needs grid [x0, y0, x1, y1] (inclusive cell grid)" }, true);
                }
                // The exterior chain freezes assets straight out of the game's archives, so the one fact
                // it needs from the session is the Data directory the daemon loaded.
                if (!xsession.dataPath) {
                    return jsonResult({ ok: false, tool: name, code: "assets", summary: `Session ${xeditSelector} records no Data directory to freeze exterior assets from.` }, true);
                }
                let outDir;
                try {
                    outDir = resolveOutDir(args.out);
                }
                catch (error) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: error.message }, true);
                }
                const { id, workRoot } = allocateWork("sc");
                const config = {
                    python: settings.python, script: settings.script, godot: settings.godot, productRoot: settings.productRoot,
                    workRoot, sessionId: id, timeoutSeconds: settings.timeoutSeconds, device: settings.device,
                    adapterIndex: settings.adapterIndex, deviceName: settings.deviceName, width: settings.width,
                    height: settings.height, msaa: settings.msaa, readyTimeoutSeconds: settings.readyTimeoutSeconds,
                    exitTimeoutSeconds: settings.exitTimeoutSeconds, jobTimeoutSeconds: settings.jobTimeoutSeconds,
                };
                if (args.stream === true) {
                    let stream;
                    let memberLease;
                    try {
                        if (game !== "fallout4" && game !== "skyrim-se-classic" && game !== "skyrim-ng" && game !== "starfield") {
                            throw new Error("unsupported exterior streaming game");
                        }
                        if (game !== resolveViewGame(xsession))
                            throw new Error("streaming game differs from xEdit session");
                        let assetSource;
                        if (xsession.launchMode === "mo2") {
                            if (!xsession.moRoot || !xsession.moProfile)
                                throw new Error("MO2 streaming requires an identified instance and profile");
                            assetSource = `mo2:${xsession.moRoot}:${xsession.moProfile}`;
                        }
                        else if (xsession.launchMode !== "stock-read-only") {
                            throw new Error("streaming requires an MO2 or stock-read-only xEdit session");
                        }
                        if (game === "starfield" && assetSource)
                            throw new Error("Starfield streaming currently requires stock-read-only");
                        const worldspace = String(args.worldspace).trim();
                        if (grid[2] < grid[0] || grid[3] < grid[1] || grid[2] - grid[0] >= 32 || grid[3] - grid[1] >= 32) {
                            throw new Error("streaming grid must be ordered and at most 32x32 cells");
                        }
                        const size = args.windowSize ?? (game === "starfield" ? 3 : 5);
                        if (typeof size !== "number" || !Number.isInteger(size) || size < 1 || size > 9 || size % 2 === 0)
                            throw new Error("windowSize must be odd, in 1..9");
                        const halfCell = game === "starfield" ? 50 : 2048;
                        const x = (grid[0] + grid[2] + 1) * halfCell;
                        const z = -(grid[1] + grid[3] + 1) * halfCell;
                        const defaults = game === "starfield"
                            ? { eye: [x, 85, z], look_at: [x + 38, 30, z - 20], fov: args.fov ?? 70 }
                            : { eye: [x, 0, z], look_at: [x + 800, -28, z], fov: args.fov ?? 68 };
                        const camera = streamCamera(args.camera ?? defaults);
                        for (const key of ["width", "height"]) {
                            if (args[key] === undefined)
                                continue;
                            const n = args[key];
                            if (typeof n !== "number" || !Number.isInteger(n) || n < 64 || n > 4096)
                                throw new Error(`${key} must be an integer in 64..4096`);
                            config[key] = n;
                        }
                        if (game === "starfield")
                            memberLease = leaseExteriorMembers(settings.workRoot, game, xsession);
                        stream = new ExteriorStream(config, { worldspace, game, assetSource, grid, size, camera, ...(game === "starfield" ? {} : lodKnobs(args)), dataDir: xsession.dataPath,
                            xeditPid: xsession.daemonPid, exporter: settings.exporter,
                            terrain: game === "starfield" ? process.env.BGS_SCENE_BTD : process.env.BGS_SCENE_TERRAIN,
                            frozenMembers: memberLease?.root,
                            archive: settings.bgsArchive });
                        const ready = await stream.ready;
                        if (typeof ready.pid !== "number" || !isPidAlive(ready.pid))
                            throw new Error("stream renderer PID is not live");
                        const session = sessions.add(new SceneSession({ id, workRoot, scenePath: "", pid: ready.pid,
                            sessionDir: join(workRoot, id), captureSize: [config.width ?? 1280, config.height ?? 720], deviceName: config.deviceName }));
                        session.stream = stream;
                        session.xeditSession = xeditSelector;
                        session.xeditPid = xsession.daemonPid;
                        session.outDir = outDir;
                        session.game = game;
                        stream.exited.then(() => {
                            sessions.delete(id);
                            removeSessionWorkRoot(settings.workRoot, id);
                            memberLease?.release();
                            maintainFrozenCache();
                        });
                        // Stdio EOF closes this owner-bound session; no legacy resident re-adoption.
                        return jsonResult({ ok: true, tool: name, sessionId: id, data: { ...ready, session: session.snapshot() } });
                    }
                    catch (error) {
                        if (stream) {
                            try {
                                await stream.close(60_000);
                            }
                            catch { /* preserve in-flight diagnostics */ }
                        }
                        const stderrTail = streamStderrTail(workRoot);
                        // The shared finally may clean this only once the controller and its child are down.
                        if (stream?.active) {
                            scratch.keep = true;
                            stream.exited.then(() => memberLease?.release());
                        }
                        else
                            memberLease?.release();
                        return jsonResult({ ok: false, tool: name, code: "exterior_stream_start", summary: error.message,
                            ...(stderrTail ? { stderrTail } : {}) }, true);
                    }
                }
                const outcome = await runCapture(config, "view", {
                    game, xeditPid: xsession.daemonPid, worldspace: String(args.worldspace).trim(), grid,
                    ring: typeof args.ring === "string" ? args.ring : undefined, dataDir: xsession.dataPath,
                    exporter: settings.exporter, out: outDir ?? join(workRoot, "out"), inlineReceipt,
                    camera: exteriorCamera(args), jobTimeout: settings.jobTimeoutSeconds, ...overviewKnobs(args), ...(game === "starfield" ? {} : lodKnobs(args)),
                });
                if (!outcome.ok)
                    return failure(name, outcome);
                const data = outcome.data ?? {};
                const session = sessions.add(new SceneSession({
                    id, workRoot,
                    scenePath: String(data.package?.path ?? ""),
                    pid: null, sessionDir: workRoot, captureSize: null, deviceName: settings.deviceName,
                }));
                session.resident = false;
                session.xeditSession = xeditSelector;
                session.game = game;
                session.xeditPid = xsession.daemonPid;
                session.outDir = outDir;
                persist(session);
                const body = {
                    ok: true, tool: name, sessionId: id,
                    data: { ...data, exterior: { worldspace: String(args.worldspace).trim(), grid, resident: false }, session: session.snapshot() },
                };
                const png = data.png?.path;
                if (typeof png === "string") {
                    try {
                        return imageEnvelope(png, body);
                    }
                    catch { /* fall through to text */ }
                }
                return jsonResult(body);
            }
            if (xeditSelector) {
                // Zero-configuration start: everything (pid, game, assets, cache) comes from
                // the xEdit session; the worker is left resident and becomes a sc_ session.
                const xsession = readXeditSession(xeditSelector);
                if (!xsession) {
                    return jsonResult({ ok: false, tool: name, code: "unknown_session", summary: `No live xEdit session ${xeditSelector} is registered.` }, true);
                }
                if (!isPidAlive(xsession.daemonPid)) {
                    return jsonResult({ ok: false, tool: name, code: "session_dead", summary: `xEdit session ${xeditSelector} daemon pid ${xsession.daemonPid} is gone.` }, true);
                }
                const game = (typeof args.game === "string" ? args.game : resolveViewGame(xsession));
                if (!game)
                    return jsonResult({ ok: false, tool: name, code: "unsupported_game", summary: `gameMode "${xsession.gameMode}" has no scene product profile.` }, true);
                if (typeof args.preset === "string" && args.preset !== "interior") {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: `unknown preset "${args.preset}" (supported: interior)` }, true);
                }
                const xeditPid = xsession.daemonPid;
                const wantsCell = typeof args.cell === "string" && args.cell.trim() !== "";
                const wantsWorldspace = typeof args.worldspace === "string" && args.worldspace.trim() !== "";
                const records = Array.isArray(args.record) ? args.record.filter((entry) => typeof entry === "string" && entry.includes(":")) : [];
                if (!wantsCell && !wantsWorldspace && records.length === 0) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "pass record, cell or worldspace+grid with the xEdit session" }, true);
                }
                let preset;
                try {
                    preset = normalizeCamera(args.camera ?? (args.eye || args.span ? { eye: args.eye, look_at: args.look_at, up: args.up ?? [0, 0, 1], span: args.span } : undefined));
                }
                catch (error) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: error.message }, true);
                }
                let outDir;
                try {
                    outDir = resolveOutDir(args.out);
                }
                catch (error) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: error.message }, true);
                }
                const { id, workRoot } = allocateWork("sc");
                let root;
                let rosterNifs = 0;
                let assetsCached = false;
                try {
                    const roster = await readRoster({
                        python: settings.python, script: settings.script, game,
                        xeditPid, record: records.length > 0 ? records : undefined,
                        cell: wantsCell ? String(args.cell).trim() : undefined,
                    });
                    const materialized = await materializeAssetRoot({
                        python: settings.python, assetsEngineSrc: settings.assetsEngineSrc,
                        workRoot, cacheRoot: settings.workRoot, sessionKey: id, game, session: xsession,
                        nifs: roster.nifs, timeoutMs: settings.assetsTimeoutSeconds * 1000,
                    });
                    scratch.releaseAssets = materialized.release;
                    root = materialized.root;
                    rosterNifs = roster.nifs.length;
                    assetsCached = materialized.cached;
                }
                catch (error) {
                    return jsonResult({ ok: false, tool: name, code: "assets", summary: `Could not prepare the scene assets: ${error.message}` }, true);
                }
                const config = {
                    python: settings.python, script: settings.script, godot: settings.godot, productRoot: settings.productRoot,
                    workRoot, sessionId: id, timeoutSeconds: settings.timeoutSeconds, device: settings.device,
                    adapterIndex: settings.adapterIndex, deviceName: settings.deviceName, width: settings.width,
                    height: settings.height, msaa: settings.msaa, readyTimeoutSeconds: settings.readyTimeoutSeconds,
                    exitTimeoutSeconds: settings.exitTimeoutSeconds, jobTimeoutSeconds: settings.jobTimeoutSeconds,
                };
                if (typeof args.width === "number")
                    config.width = args.width;
                if (typeof args.height === "number")
                    config.height = args.height;
                const outcome = await runCapture(config, "view", {
                    game, xeditPid, records, cell: wantsCell ? String(args.cell).trim() : undefined,
                    root, exporter: settings.exporter, out: outDir ?? join(workRoot, "out"), inlineReceipt,
                    assetSource: wantsCell ? cellAssetSource(xsession) : undefined,
                    camera: preset, keepSession: true,
                });
                if (!outcome.ok)
                    return failure(name, outcome);
                const data = outcome.data ?? {};
                const receiptCamera = data.camera;
                let startCamera;
                try {
                    startCamera = normalizeCamera(receiptCamera);
                }
                catch {
                    startCamera = preset;
                }
                const session = sessions.add(new SceneSession({
                    id, workRoot, scenePath: data.package?.path ?? join(workRoot, `${id}-pkg`, "scene.json"),
                    pid: data.worker?.start?.pid ?? null,
                    sessionDir: workRoot,
                    captureSize: captureDimensions(data),
                    deviceName: settings.deviceName,
                }));
                session.xeditSession = xeditSelector;
                session.game = game;
                session.xeditPid = xeditPid;
                session.xeditSource = xeditSourceIdentity(xsession);
                const startedCell = data.cell?.file;
                if (typeof startedCell === "string" && startedCell)
                    session.cellFile = startedCell;
                session.presetInterior = startCamera;
                session.lastCamera = startCamera;
                session.outDir = outDir;
                persist(session);
                const png = data.png?.path;
                const body = {
                    ok: true, tool: name, sessionId: id,
                    data: { ...data, session: session.snapshot(), zeroConfig: { session: xeditSelector, game, pid: xeditPid, assets: { root, cached: assetsCached, files: rosterNifs } } },
                };
                if (typeof png === "string") {
                    try {
                        return imageEnvelope(png, body);
                    }
                    catch { /* fall through */ }
                }
                return jsonResult(body);
            }
            const packagePath = requireAbsoluteFile(args.package ?? args.scene, "package");
            let packageOutDir;
            try {
                packageOutDir = resolveOutDir(args.out);
            }
            catch (error) {
                return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: error.message }, true);
            }
            const { id, workRoot } = allocateWork("sc");
            const deviceName = typeof args.deviceName === "string" && args.deviceName.trim() ? args.deviceName.trim() : settings.deviceName;
            const adapterIndex = typeof args.adapterIndex === "number" && Number.isFinite(args.adapterIndex) ? args.adapterIndex : settings.adapterIndex;
            const config = {
                python: settings.python,
                script: settings.script,
                godot: settings.godot,
                productRoot: settings.productRoot,
                workRoot,
                sessionId: id,
                timeoutSeconds: settings.timeoutSeconds,
                device: settings.device,
                adapterIndex,
                deviceName,
                width: typeof args.width === "number" ? args.width : settings.width,
                height: typeof args.height === "number" ? args.height : settings.height,
                msaa: typeof args.msaa === "number" ? args.msaa : settings.msaa,
                readyTimeoutSeconds: settings.readyTimeoutSeconds,
                exitTimeoutSeconds: settings.exitTimeoutSeconds,
                jobTimeoutSeconds: settings.jobTimeoutSeconds,
            };
            let camera;
            try {
                camera = normalizeCamera(args.camera);
            }
            catch (error) {
                return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: error.message }, true);
            }
            const outcome = await runCapture(config, "start", { scene: packagePath, camera });
            if (!outcome.ok)
                return failure(name, outcome);
            const data = outcome.data ?? {};
            const session = sessions.add(new SceneSession({
                id,
                workRoot,
                scenePath: packagePath,
                pid: typeof data.pid === "number" ? data.pid : null,
                sessionDir: typeof data.session_dir === "string" ? data.session_dir : workRoot,
                captureSize: Array.isArray(data.capture_size) ? [Number(data.capture_size[0]), Number(data.capture_size[1])] : null,
                deviceName,
            }));
            session.outDir = packageOutDir;
            persist(session);
            return jsonResult({ ok: true, tool: name, sessionId: id, data: { ...data, session: session.snapshot() } });
        }
        if (name === "scene_world_capture") {
            const configPath = args.configPath
                ? requireAbsoluteFile(args.configPath, "configPath")
                : (() => {
                    const inline = args.config;
                    if (!inline || typeof inline !== "object" || Array.isArray(inline))
                        throw new Error("pass config or configPath");
                    const file = join(inputs, `world-${Date.now()}.json`);
                    writeFileSync(file, JSON.stringify(inline, null, 2), { flag: "wx" });
                    return file;
                })();
            const base = {
                python: settings.python,
                script: settings.script,
                godot: settings.godot,
                productRoot: settings.productRoot,
                workRoot: settings.workRoot,
                sessionId: `world_${randomBytes(8).toString("hex")}`,
                timeoutSeconds: settings.timeoutSeconds,
                device: settings.device,
                adapterIndex: settings.adapterIndex,
                deviceName: settings.deviceName,
                width: settings.width,
                height: settings.height,
                msaa: settings.msaa,
                readyTimeoutSeconds: settings.readyTimeoutSeconds,
                exitTimeoutSeconds: settings.exitTimeoutSeconds,
                jobTimeoutSeconds: settings.jobTimeoutSeconds,
            };
            const outcome = await runWorker(base, "world-capture", { config: configPath, dryRun: args.dryRun === true });
            if (!outcome.ok)
                return failure(name, outcome);
            const data = outcome.data ?? {};
            const frames = Array.isArray(data.frames) ? data.frames : [];
            const firstPng = frames[0]?.png?.path ?? frames[0]?.path;
            if (typeof firstPng === "string") {
                try {
                    return imageEnvelope(firstPng, { ok: true, tool: name, data });
                }
                catch {
                    // fall through to the text result when the frame cannot be read inline
                }
            }
            return jsonResult({ ok: true, tool: name, data });
        }
        if (name === "scene_view") {
            const invalidSize = [args.width, args.height].some(n => n !== undefined && (typeof n !== "number" || !Number.isSafeInteger(n) || n <= 0));
            if (invalidSize)
                return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "width and height must be positive integers" }, true);
            const { id, workRoot } = allocateWork("sv");
            const keepSession = args.keepSession === true && !args.worldspace;
            const records = Array.isArray(args.record) ? args.record.filter((entry) => typeof entry === "string" && entry.includes(":")) : [];
            const wantsCell = typeof args.cell === "string" && args.cell.trim() !== "";
            const wantsWorldspace = typeof args.worldspace === "string" && args.worldspace.trim() !== "";
            const worldspaceGrid = Array.isArray(args.grid) ? args.grid.map((value) => Number(value)) : undefined;
            if (wantsWorldspace && (!worldspaceGrid || worldspaceGrid.length !== 4 || worldspaceGrid.some((value) => !Number.isInteger(value)))) {
                return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "worldspace needs grid [x0, y0, x1, y1] (inclusive cell grid)" }, true);
            }
            const xeditSessionId = typeof args.session === "string" && args.session.trim().startsWith("xs_") ? args.session.trim() : "";
            let resolvedGame = typeof args.game === "string" ? args.game : undefined;
            let resolvedPid = typeof args.xeditPid === "number" ? args.xeditPid : undefined;
            let resolvedRoot = typeof args.root === "string" ? args.root : undefined;
            let assetSource;
            let assetArchives;
            let cdb = undefined;
            const explicitCdb = typeof args.cdb === "string" ? args.cdb : undefined;
            let resolvedExporter = typeof args.exporter === "string" ? args.exporter : settings.exporter;
            let derived;
            if (xeditSessionId) {
                const sessionRecord = readXeditSession(xeditSessionId);
                if (!sessionRecord) {
                    return jsonResult({
                        ok: false, tool: name, code: "unknown_session",
                        summary: `No live xEdit session ${xeditSessionId} is registered (registry ${xeditRegistryRoot()}). Start one with xedit_start first.`,
                    }, true);
                }
                if (!isPidAlive(sessionRecord.daemonPid)) {
                    return jsonResult({
                        ok: false, tool: name, code: "session_dead",
                        summary: `xEdit session ${xeditSessionId} registered daemon pid ${sessionRecord.daemonPid}, which is no longer running.`,
                    }, true);
                }
                resolvedGame = resolvedGame ?? resolveViewGame(sessionRecord);
                if (!resolvedGame) {
                    return jsonResult({
                        ok: false, tool: name, code: "unsupported_game",
                        summary: `Session ${xeditSessionId} runs gameMode "${sessionRecord.gameMode}", which has no scene product profile.`,
                    }, true);
                }
                resolvedPid = resolvedPid ?? sessionRecord.daemonPid;
                derived = { session: xeditSessionId, pid: resolvedPid, game: resolvedGame, launchMode: sessionRecord.launchMode };
                const stockStarfieldCell = resolvedGame === "starfield" && wantsCell && !wantsWorldspace
                    && !resolvedRoot && cellAssetSource(sessionRecord)?.startsWith("data:");
                try {
                    cdb = await resolveViewCdb({ game: resolvedGame, explicit: explicitCdb, dataPath: sessionRecord.dataPath,
                        workRoot: settings.workRoot, archiveTool: settings.bgsArchive });
                    if (stockStarfieldCell && sessionRecord.dataPath) {
                        assetArchives = stockStarfieldCellArchives(sessionRecord.dataPath);
                        if (assetArchives.length === 0)
                            throw new Error("No stock Starfield cell archives in session Data");
                    }
                }
                catch (error) {
                    return jsonResult({ ok: false, tool: name, code: "assets",
                        summary: `Could not prepare Starfield assets for ${xeditSessionId}: ${error.message}` }, true);
                }
                if (!resolvedRoot && !wantsWorldspace && !assetArchives?.length) {
                    try {
                        const roster = await readRoster({
                            python: settings.python, script: settings.script, game: resolvedGame,
                            xeditPid: resolvedPid,
                            record: records.length > 0 ? records : undefined,
                            cell: wantsCell ? String(args.cell).trim() : undefined,
                        });
                        const materialized = await materializeAssetRoot({
                            python: settings.python, assetsEngineSrc: settings.assetsEngineSrc,
                            workRoot, cacheRoot: settings.workRoot, sessionKey: id, game: resolvedGame, session: sessionRecord,
                            nifs: roster.nifs, timeoutMs: settings.assetsTimeoutSeconds * 1000,
                        });
                        scratch.releaseAssets = materialized.release;
                        resolvedRoot = materialized.root;
                        if (wantsCell)
                            assetSource = cellAssetSource(sessionRecord);
                        derived = {
                            ...derived,
                            assets: {
                                root: materialized.root, cached: materialized.cached, files: roster.nifs.length,
                                missing: materialized.missing.length, stats: materialized.stats,
                            },
                            roster: { kind: roster.cell ? "cell" : "records", nifs: roster.nifs.length },
                        };
                    }
                    catch (error) {
                        return jsonResult({
                            ok: false, tool: name, code: "assets",
                            summary: `Could not prepare the asset root for ${xeditSessionId}: ${error.message}`,
                        }, true);
                    }
                }
                if (!wantsCell && !wantsWorldspace && records.length === 0) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "pass record, cell or worldspace+grid with the xEdit session" }, true);
                }
            }
            let camera;
            if (!wantsWorldspace) {
                try {
                    camera = normalizeCamera(args.camera ?? (args.eye || args.look_at || args.span
                        ? { eye: args.eye, look_at: args.look_at, up: args.up ?? [0, 0, 1], span: args.span }
                        : undefined));
                }
                catch (error) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: error.message }, true);
                }
            }
            const exteriorSession = wantsWorldspace ? readXeditSession(xeditSessionId) : undefined;
            if (resolvedGame === "starfield" && (args.overview !== undefined || args.objectLod !== undefined)) {
                return jsonResult({ ok: false, tool: name, code: "worldspace_lod", summary: "BTO and overview require a FO4 or Skyrim exterior" }, true);
            }
            const exteriorGame = exteriorSession ? resolveViewGame(exteriorSession) : undefined;
            const exteriorMembers = exteriorSession && exteriorGame && exteriorGame === resolvedGame
                ? leaseExteriorMembers(settings.workRoot, exteriorGame, exteriorSession) : undefined;
            if (exteriorMembers)
                scratch.releaseAssets = exteriorMembers.release;
            const config = {
                python: settings.python, script: settings.script, godot: settings.godot, productRoot: settings.productRoot,
                workRoot, sessionId: id, timeoutSeconds: settings.timeoutSeconds, device: settings.device,
                adapterIndex: settings.adapterIndex, deviceName: settings.deviceName,
                width: typeof args.width === "number" ? args.width : settings.width,
                height: typeof args.height === "number" ? args.height : settings.height,
                msaa: settings.msaa, readyTimeoutSeconds: settings.readyTimeoutSeconds,
                exitTimeoutSeconds: settings.exitTimeoutSeconds, jobTimeoutSeconds: settings.jobTimeoutSeconds,
            };
            const outcome = await runCapture(config, "view", {
                game: resolvedGame,
                xeditPid: resolvedPid,
                records,
                cell: wantsCell ? String(args.cell).trim() : undefined,
                root: resolvedRoot,
                assetSource,
                assetArchives,
                bgsArchive: assetArchives?.length ? settings.bgsArchive : undefined,
                cdb: cdb?.path ?? explicitCdb,
                exporter: resolvedExporter,
                out: typeof args.out === "string" ? args.out : undefined,
                inlineReceipt,
                rootBlock: typeof args.rootBlock === "number" ? args.rootBlock : undefined,
                diagnostic: typeof args.diagnostic === "string" ? args.diagnostic : undefined,
                camera: wantsWorldspace ? exteriorCamera(args) : camera,
                worldspace: wantsWorldspace ? String(args.worldspace).trim() : undefined,
                grid: wantsWorldspace ? worldspaceGrid : undefined,
                ring: typeof args.ring === "string" ? args.ring : undefined,
                dataDir: exteriorSession?.dataPath,
                frozenMembers: exteriorMembers?.root,
                ...(wantsWorldspace ? { ...overviewKnobs(args), ...(resolvedGame === "starfield" ? {} : lodKnobs(args)), jobTimeout: settings.jobTimeoutSeconds } : {}),
                keepSession,
                keepPackage: args.keepPackage === true,
            });
            if (!outcome.ok)
                return failure(name, outcome, derived);
            scratch.keep = keepSession || args.keepPackage === true;
            const data = { ...(outcome.data ?? {}), ...(derived ? { zeroConfig: derived } : {}),
                ...(cdb ? { cdb } : {}) };
            const png = data.png?.path;
            if (typeof png === "string") {
                try {
                    return imageEnvelope(png, { ok: true, tool: name, data });
                }
                catch {
                    // fall through to the text result when the frame cannot be read inline
                }
            }
            return jsonResult({ ok: true, tool: name, data });
        }
        reapClosed();
        const requested = typeof args.session === "string" ? args.session.trim() : "";
        if (name === "scene_status" || requested) {
            const closedSessions = readSceneSessionRecords(settings.workRoot).filter((row) => row.closeReason);
            const closed = closedSessions.find((row) => row.id === requested);
            if (closed) {
                const data = { status: "closed", closeReason: closed.closeReason, session: closed };
                if (name === "scene_status")
                    return jsonResult({ ok: true, tool: name, sessionId: closed.id, data });
                if (name === "scene_close") {
                    const cleanup = removeSessionWorkRoot(settings.workRoot, closed.id);
                    if (cleanup.removed || cleanup.reason === "already absent")
                        deleteSceneSessionRecord(settings.workRoot, closed.id);
                    return jsonResult({ ok: true, tool: name, sessionId: closed.id, data: { ...data, cleanup } });
                }
                return jsonResult({ ok: false, tool: name, code: closed.closeReason, sessionClosed: true, data }, true);
            }
            if (name === "scene_status" && !requested) {
                return jsonResult({
                    ok: true,
                    tool: name,
                    data: {
                        status: sessions.size === 0 ? "not_started" : sessions.size === 1 ? "single" : "multiple",
                        sessions: sessions.all().map((session) => session.snapshot()),
                        closedSessions,
                        // Sessions this process re-attached to, and dead ones it reclaimed at startup.
                        adoptedAtStartup: adoptedSessions,
                        reclaimedAtStartup: reclaimedSessions,
                    },
                    hint: sessions.size === 0 ? "Call scene_start with a package scene.json." : undefined,
                });
            }
        }
        const picked = sessions.resolve(args);
        if (!picked.ok)
            return sessionRefusal(picked.code, picked.requested);
        const session = picked.session;
        if (session.isClosed)
            return jsonResult({ ok: false, tool: name, code: "session_closed", summary: `Session ${session.id} is already closed.` }, true);
        const config = session.config();
        if (session.stream) {
            try {
                if (name === "scene_camera") {
                    const camera = streamCamera(args.camera ?? { eye: args.eye, look_at: args.look_at, up: args.up, fov: args.fov });
                    const data = await session.stream.request("camera", { camera });
                    return jsonResult({ ok: true, tool: name, sessionId: session.id, data });
                }
                if (name === "scene_status") {
                    const details = await session.stream.request("status");
                    return jsonResult({ ok: true, tool: name, sessionId: session.id, data: { ...details, session: session.snapshot() } });
                }
                if (name === "scene_capture") {
                    if (args.diagnostic === true)
                        return jsonResult({ ok: false, tool: name, code: "diagnostic_unsupported", summary: "The exterior stream does not have the resident package normals audit." }, true);
                    const out = resolveOutDir(args.out) ?? session.outDir;
                    const start = performance.now();
                    const data = await session.stream.request("capture");
                    const copied = performance.now();
                    const frame = data.frame;
                    let outFile;
                    if (out) {
                        outFile = join(out, `${session.id}-shot-${String(data.seq)}.png`);
                        copyFileSync(frame.path, outFile);
                    }
                    return captureEnvelope(outFile ?? frame.path, { ok: true, tool: name, sessionId: session.id, data: { ...data, outFile } }, args.delivery === "file", { worker_ms: copied - start, file_copy_ms: performance.now() - copied });
                }
                if (name === "scene_close") {
                    const exitCode = await session.stream.close(settings.exitTimeoutSeconds * 1000);
                    if (exitCode !== 0 || (session.pid !== null && isPidAlive(session.pid)))
                        throw new Error("exterior renderer did not confirm orderly close");
                    sessions.delete(session.id);
                    const cleanup = removeSessionWorkRoot(settings.workRoot, session.id);
                    return jsonResult({ ok: true, tool: name, sessionId: session.id, data: { status: "closed", exitCode, cleanup } });
                }
                throw new Error("streaming supports perspective camera, capture, status and close; record edits are not live in this cache");
            }
            catch (error) {
                return jsonResult({ ok: false, tool: name, code: "exterior_stream", summary: error.message }, true);
            }
        }
        if (!session.resident) {
            // An exterior job posed and captured once and exited; there is no worker to drive.
            if (name === "scene_status") {
                return jsonResult({
                    ok: true, tool: name, sessionId: session.id,
                    data: {
                        session: session.snapshot(), status: "exterior_finite",
                        adoptedAtStartup: adoptedSessions, reclaimedAtStartup: reclaimedSessions,
                    },
                });
            }
            if (name === "scene_close") {
                session.markClosed();
                sessions.delete(session.id);
                deleteSceneSessionRecord(settings.workRoot, session.id);
                const cleanup = removeSessionWorkRoot(settings.workRoot, session.id);
                return jsonResult({ ok: true, tool: name, sessionId: session.id, data: { status: "closed", cleanup } });
            }
            return jsonResult({
                ok: false, tool: name, code: "exterior_finite", sessionClosed: false,
                summary: `Session ${session.id} is one finite exterior render; it has no resident worker for ${name}.`,
                hint: "Call scene_view or scene_start with worldspace+grid (and camera/fov) to render another frame.",
            }, true);
        }
        switch (name) {
            case "scene_camera": {
                const literalLookAt = Array.isArray(args.look_at) ? args.look_at : undefined;
                const selector = isRecordSelector(args.look_at) ? args.look_at.trim() : "";
                let camera;
                try {
                    camera = normalizeCamera(args.camera ?? (args.eye || literalLookAt
                        ? { eye: args.eye, look_at: literalLookAt, up: args.up ?? [0, 0, 1], span: args.span }
                        : undefined));
                }
                catch (error) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: error.message }, true);
                }
                if (!camera && typeof args.preset === "string") {
                    if (args.preset !== "interior") {
                        return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: `unknown preset "${args.preset}" (supported: interior)` }, true);
                    }
                    camera = session.presetInterior;
                    if (!camera) {
                        return jsonResult({ ok: false, tool: name, code: "preset_unavailable", summary: "this session has no interior preset; start it with cell: or pass a camera" }, true);
                    }
                }
                if (!camera && selector) {
                    if (!session.xeditSession || !session.game || session.xeditPid === undefined) {
                        return jsonResult({ ok: false, tool: name, code: "not_zero_config", summary: "look_at by record needs a session started from an xEdit session" }, true);
                    }
                    const [file, formId] = selector.includes(":")
                        ? selector.split(/:(.+)/)
                        : [session.cellFile ?? "", selector];
                    if (!file) {
                        return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "pass FILE:FORMID for look_at on a session that has no cell file" }, true);
                    }
                    let position;
                    try {
                        const roster = await readRoster({
                            python: settings.python, script: settings.script, game: session.game,
                            xeditPid: session.xeditPid, record: [`${file}:${formId.trim()}`],
                        });
                        const row = (roster.records ?? [])[0];
                        if (!row?.fields)
                            throw new Error("roster returned no placement for that record");
                        position = positionFromFields(row.fields);
                    }
                    catch (error) {
                        return jsonResult({ ok: false, tool: name, code: "framing", summary: `Could not frame ${selector}: ${error.message}` }, true);
                    }
                    camera = framePosition(position, session.lastCamera);
                }
                if (!camera && (args.orbit || args.move || typeof args.span === "number")) {
                    const current = session.lastCamera;
                    if (!current) {
                        return jsonResult({ ok: false, tool: name, code: "camera_unset", summary: "orbit/move/span need a current camera; set one first or use preset: interior" }, true);
                    }
                    camera = args.orbit
                        ? orbitCamera(current, args.orbit)
                        : args.move
                            ? moveCamera(current, args.move)
                            : current;
                    // A relative move and a new span are two independent adjustments; allow both.
                    if (typeof args.span === "number")
                        camera = { ...camera, span: args.span };
                }
                if (!camera) {
                    return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "pass camera, eye/look_at/up/span, preset, look_at: <record> or orbit/move" }, true);
                }
                const outcome = await runWorker(config, "camera", { camera });
                if (!outcome.ok)
                    return failure(name, outcome);
                try {
                    session.lastCamera = normalizeCamera(outcome.data.camera) ?? camera;
                }
                catch {
                    session.lastCamera = camera;
                }
                return jsonResult({ ok: true, tool: name, sessionId: session.id, data: outcome.data });
            }
            case "scene_capture": {
                const started = performance.now();
                const outcome = await runWorker(config, "capture", { fastCapture: args.diagnostic !== true });
                const workerDone = performance.now();
                if (!outcome.ok) {
                    // The worker quits when a frame shows no valid shaded geometry (its own
                    // shader diagnostic). For an interactive session that is a framing problem,
                    // not a dead worker: say so and drop the session so the caller can restart.
                    const detail = JSON.stringify(outcome.detail ?? {});
                    if (outcome.exitCode === 79 || detail.includes("shader_diagnostic") || detail.includes("Invalid visible normal")) {
                        session.markClosed();
                        sessions.delete(session.id);
                        return jsonResult({
                            ok: false, tool: name, code: "invalid_frame", sessionClosed: true,
                            summary: "the frame has no visible shaded geometry; the worker closed itself. The camera or a record edit took everything out of view — restart the session (or reframe) and retry.",
                            exitCode: outcome.exitCode ?? null, detail: outcome.detail ?? null,
                        }, true);
                    }
                    return failure(name, outcome);
                }
                const data = outcome.data ?? {};
                const png = data.png;
                if (typeof png !== "string")
                    return jsonResult({ ok: false, tool: name, code: "worker_contract", summary: "capture result has no png path" }, true);
                if (Array.isArray(data.size))
                    session.captureSize = [Number(data.size[0]), Number(data.size[1])];
                // The capture itself succeeds or fails above; copying it somewhere durable is
                // an extra, so a copy problem is reported next to the image, not instead of it.
                let outFile = null;
                let outError;
                try {
                    const dir = resolveOutDir(args.out) ?? session.outDir;
                    if (dir) {
                        outFile = join(dir, `${session.id}-${new Date().toISOString().replace(/[:.]/g, "-")}.png`);
                        copyFileSync(png, outFile);
                    }
                }
                catch (error) {
                    outError = error.message;
                }
                persist(session);
                return captureEnvelope(outFile && !outError ? outFile : png, {
                    ok: true, tool: name, sessionId: session.id, data,
                    ...(outFile && !outError ? { outFile } : {}),
                    ...(outError ? { outError } : {}),
                }, args.delivery === "file", { worker_ms: workerDone - started, file_copy_and_persist_ms: performance.now() - workerDone });
            }
            case "scene_apply_records": {
                const applySelectors = Array.isArray(args.records)
                    ? args.records.filter((entry) => typeof entry === "string" && entry.includes(":"))
                    : [];
                const rebind = typeof args.xeditSession === "string" ? args.xeditSession.trim() : undefined;
                if (applySelectors.length > 0 || rebind !== undefined) {
                    const reject = (code, summary) => jsonResult({ ok: false, tool: name, code, summary }, true);
                    if (!session.xeditSession || !session.game || session.xeditPid === undefined || !session.resident) {
                        return reject("not_zero_config", "Record updates need a resident scene started from xEdit");
                    }
                    if (args.batch !== undefined || args.batchPath !== undefined)
                        return reject("invalid_request", "Use records/xeditSession or a batch, not both");
                    if (session.recordUpdatePending)
                        return reject("record_update_busy", "A record update is already in progress");
                    const selector = rebind ?? session.xeditSession;
                    if (!/^xs_[a-f0-9]+$/.test(selector))
                        return reject("invalid_request", "xeditSession must be an xs_ session id");
                    const target = readXeditSession(selector);
                    const changing = selector !== session.xeditSession;
                    if (!target || !isPidAlive(target.daemonPid) || (!changing && target.daemonPid !== session.xeditPid)) {
                        return reject("xedit_disconnected", `xEdit session ${selector} is disconnected; supply a live replacement session`);
                    }
                    if (changing && (!session.xeditSource || xeditSourceIdentity(target) !== session.xeditSource)) {
                        return reject("xedit_incompatible", "Replacement must use the same game, Data directory and asset profile as the resident scene");
                    }
                    const previous = session.xeditSession;
                    session.recordUpdatePending = true;
                    try {
                        const refresh = mergeRecordSelectors(applySelectors, changing ? session.trackedRecords : []);
                        let applied;
                        let extra = {};
                        if (refresh.length) {
                            const status = await runWorker(config, "status");
                            if (!status.ok)
                                return failure(name, status);
                            const revision = Number(status.data?.state_revision ?? 0);
                            const roster = await readRoster({ python: settings.python, script: settings.script, game: session.game,
                                xeditPid: target.daemonPid, record: refresh, winning: true });
                            const batch = buildRecordBatch((roster.records ?? []), revision);
                            const file = join(session.workRoot, `batch-records-${randomBytes(8).toString("hex")}.json`);
                            writeFileSync(file, JSON.stringify(batch, null, 2), { flag: "wx" });
                            const outcome = await runWorker(config, "apply-records", { batch: file });
                            if (!outcome.ok)
                                return failure(name, outcome);
                            applied = outcome.data;
                            extra = { batchPath: file, batch };
                            session.trackedRecords = mergeRecordSelectors(batch.updates.map(({ record }) => `${record.file}:${record.formId}`), session.trackedRecords);
                        }
                        session.xeditSession = selector;
                        session.xeditPid = target.daemonPid;
                        persist(session);
                        return jsonResult({ ok: true, tool: name, sessionId: session.id, ...extra,
                            data: { ...applied, xedit: session.xeditStatus(),
                                ...(changing ? { reboundFrom: previous, refreshedRecords: refresh,
                                    refreshScope: "placements previously applied via records, plus requested records; other geometry and raw batches were not refreshed" } : {}) } });
                    }
                    catch (error) {
                        return reject("batch", `Could not refresh records: ${error.message}`);
                    }
                    finally {
                        session.recordUpdatePending = false;
                    }
                }
                const batchPath = args.batchPath
                    ? requireAbsoluteFile(args.batchPath, "batchPath")
                    : (() => {
                        const inline = args.batch;
                        if (!inline || typeof inline !== "object" || Array.isArray(inline))
                            throw new Error("pass batch or batchPath");
                        const file = join(session.workRoot, `batch-${Date.now()}.json`);
                        writeFileSync(file, JSON.stringify(inline, null, 2), { flag: "wx" });
                        return file;
                    })();
                const outcome = await runWorker(config, "apply-records", { batch: batchPath });
                if (!outcome.ok)
                    return failure(name, outcome);
                return jsonResult({ ok: true, tool: name, sessionId: session.id, data: outcome.data, batchPath });
            }
            case "scene_status": {
                const outcome = await runWorker(config, "status");
                if (!outcome.ok)
                    return failure(name, outcome);
                // Adoption facts belong on every status answer: with exactly one session the
                // caller gets the worker detail above, and that is precisely the moment it
                // must learn whether this session was re-attached after an MCP restart.
                return jsonResult({
                    ok: true, tool: name, sessionId: session.id,
                    data: {
                        ...(outcome.data ?? {}),
                        xedit: session.xeditStatus(),
                        adopted: session.adopted,
                        adoptedAtStartup: adoptedSessions,
                        reclaimedAtStartup: reclaimedSessions,
                    },
                });
            }
            case "scene_close": {
                const outcome = await runWorker(config, "close");
                session.markClosed();
                sessions.delete(session.id);
                if (!outcome.ok) {
                    // The worker may still be alive. Keep its registry record so the next MCP
                    // process can adopt or reclaim it instead of losing a live renderer.
                    return failure(name, outcome);
                }
                deleteSceneSessionRecord(settings.workRoot, session.id);
                // Frames, packages and logs stay behind otherwise: one interactive session
                // can hold hundreds of megabytes. A caller-named out directory is spared.
                const cleaned = removeSessionWorkRoot(settings.workRoot, session.id);
                return jsonResult({
                    ok: true, tool: name, sessionId: session.id,
                    data: {
                        ...(outcome.data ?? {}),
                        cleanup: {
                            workRoot: session.workRoot,
                            removed: cleaned.removed,
                            ...(cleaned.reason ? { reason: cleaned.reason } : {}),
                        },
                        outDir: session.outDir ?? null,
                    },
                });
            }
            default:
                return jsonResult({ ok: false, tool: name, code: "unknown_tool", summary: `Unknown tool ${name}` }, true);
        }
    }
    async function captureTool(name, args) {
        const scratch = {};
        let result;
        let cleanup;
        try {
            result = await callTool(name, args, scratch);
        }
        catch (error) {
            if (!scratch.id)
                throw error;
            result = jsonResult({ ok: false, tool: name, code: "capture_failed", summary: String(error) }, true);
        }
        finally {
            scratch.releaseAssets?.();
            if (scratch.id && !sessions.get(scratch.id) && !scratch.keep) {
                const root = join(settings.workRoot, scratch.id);
                cleanup = viewWorkMayBeActive(root, scratch.id, scratch.worker)
                    ? { removed: false, reason: "worker exit not confirmed" }
                    : removeSessionWorkRoot(settings.workRoot, scratch.id, typeof args.out === "string" ? args.out.trim() : undefined);
            }
        }
        // The PNG has been read into the response before the private work is removed.
        // An explicit out and the sibling frozen cache are not owned by this attempt.
        if (cleanup && "isError" in result && result.isError) {
            const text = result.content.find(row => row.type === "text");
            if (text)
                text.text = JSON.stringify({ ...JSON.parse(text.text), cleanup });
        }
        if (scratch.worker?.ok)
            maintainFrozenCache();
        return result;
    }
    server.setRequestHandler(CallToolRequestSchema, async (request) => {
        const { name } = request.params;
        const args = (request.params.arguments ?? {});
        if (name === "scene_view" || name === "scene_start") {
            const supplied = args.overview !== undefined || args.objectLod !== undefined;
            if ((args.grass !== undefined && typeof args.grass !== "boolean") ||
                (args.grass === true && (typeof args.worldspace !== "string" || !args.worldspace.trim() || args.overview || args.ring || args.cell || args.record))) {
                return jsonResult({ ok: false, tool: name, code: "worldspace_grass",
                    summary: "grass is a boolean option for native Fallout 4/Skyrim exteriors only" }, true);
            }
            if ((args.overview !== undefined && typeof args.overview !== "boolean") ||
                (args.objectLod !== undefined && typeof args.objectLod !== "boolean") ||
                (supplied && (typeof args.worldspace !== "string" || !args.worldspace.trim() || args.cell || args.record)) ||
                (args.overview === true && args.stream === true)) {
                return jsonResult({ ok: false, tool: name, code: "worldspace_lod",
                    summary: "overview and objectLod are boolean exterior-only options; overview cannot stream" }, true);
            }
        }
        if (name === "scene_view")
            return captureTool(name, args);
        if (name !== "scene_status" && name !== "scene_start")
            return callTool(name, args);
        const stale = [...staleAtStartup.splice(0), ...sweepStaleSceneSessions(settings.workRoot)];
        for (const row of stale)
            sessions.delete(row.id);
        const requested = stale.find(row => row.id === args.session);
        if (name === "scene_status" && requested) {
            return jsonResult({ ok: true, tool: name, sessionId: requested.id, data: { ...requested, reclaimed: stale } });
        }
        const result = name === "scene_start" ? await captureTool(name, args) : await callTool(name, args);
        const text = result.content.find(row => row.type === "text");
        if (text && stale.length) {
            const body = JSON.parse(text.text);
            text.text = JSON.stringify({ ...body, data: { ...body.data, reclaimed: stale } });
        }
        return result;
    });
    const shutdown = async () => {
        for (const session of sessions.all()) {
            if (session.isClosed)
                continue;
            const outcome = await runWorker(session.config(), "close");
            session.markClosed();
            sessions.delete(session.id);
            // Only a confirmed exit proves the work directory is ours to remove.
            if (outcome.ok) {
                deleteSceneSessionRecord(settings.workRoot, session.id);
                removeSessionWorkRoot(settings.workRoot, session.id);
            }
        }
        process.exit(0);
    };
    process.on("SIGINT", () => void shutdown());
    process.on("SIGTERM", () => void shutdown());
    process.stdin.once("end", () => {
        for (const client of warmWorkers.values())
            client.close();
        warmWorkers.clear();
    });
    await server.connect(new StdioServerTransport());
}
main().catch((error) => {
    process.stderr.write(`bgs-scene-mcp failed: ${error.message}\n`);
    process.exit(1);
});
//# sourceMappingURL=index.js.map