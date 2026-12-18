import { spawn } from "node:child_process";
import { openSync, closeSync, fstatSync, readSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { createInterface } from "node:readline";
import { classifyWorkerFailure } from "./worker.js";
/** Carry the diagnostic through both asynchronous startup and resident requests. */
export class StreamGpuError extends Error {
    detail;
    code = "gpu_memory_unavailable";
    constructor(message, detail) {
        super(message);
        this.detail = detail;
    }
}
export function streamCamera(value) {
    if (!value || typeof value !== "object" || Array.isArray(value))
        throw new Error("streaming needs a perspective camera object");
    const camera = value;
    const components = [camera.eye, camera.look_at, camera.up ?? [0, 1, 0]];
    for (const v of components) {
        if (!Array.isArray(v) || v.length !== 3 || v.some((n) => typeof n !== "number" || !Number.isFinite(n))) {
            throw new Error("streaming camera needs finite eye, look_at and up vectors");
        }
    }
    const fov = camera.fov ?? 68;
    if (typeof fov !== "number" || !(1 < fov && fov < 179))
        throw new Error("streaming camera fov must be between 1 and 179");
    const [eye, look_at, up] = components;
    const [x, y, z] = eye.map((n, i) => look_at[i] - n);
    const cross = [y * up[2] - z * up[1], z * up[0] - x * up[2], x * up[1] - y * up[0]];
    if (Math.hypot(...cross) <= .001)
        throw new Error("streaming camera direction cannot be parallel to up");
    return { eye, look_at, up, fov };
}
/** Only selectors cross the controller boundary. The worker reads LAND data from
 * its original daemon; a client cannot inject geometry or opt into edit mode. */
export function streamRecordUpdate(args, allowLand) {
    const { records, affected } = args;
    if (args.batch !== undefined || args.batchPath !== undefined || args.xeditSession !== undefined ||
        (records !== undefined) === (affected !== undefined)) {
        throw new Error("Specify either records or affected on the original exterior stream; no batches or rebinding.");
    }
    if (affected !== undefined) {
        if (!allowLand)
            throw new Error("LAND refresh requires a Fallout 4 or Skyrim stock-owned-edit stream.");
        const form = (id) => typeof id === "string" && /^[0-9a-f]{8}$/i.test(id);
        const file = (s) => typeof s === "string" && /^[^:/\\\x00-\x1f]+\.(esm|esp|esl)$/i.test(s);
        if (!Array.isArray(affected) || affected.length < 1 || affected.length > 16 || affected.some(row => !row || typeof row !== "object" || Object.keys(row).some(k => !["grid", "cell", "land", "sourceFile", "previousSourceFile"].includes(k)) ||
            !Array.isArray(row.grid) || row.grid.length !== 2 || row.grid.some((n) => !Number.isInteger(n) || n < -32768 || n > 32767) ||
            !form(row.cell) || !form(row.land) || !file(row.sourceFile) ||
            (row.previousSourceFile !== undefined && !file(row.previousSourceFile)))) {
            throw new Error("Expected 1..16 entries from the terrain write's affected array.");
        }
        return { affected, allow_land: true };
    }
    if (!Array.isArray(records) || records.length < 1 || records.length > 16 ||
        records.some(r => typeof r !== "string" || !/^[^:/\\\x00-\x1f]+\.(?:esm|esp|esl):(?:0x)?[0-9a-f]{1,8}$/i.test(r))) {
        throw new Error("An exterior stream accepts 1..16 FILE:FORMID records.");
    }
    return allowLand ? { records, allow_land: true } : { records };
}
function waitFor(promise, ms, message) {
    return new Promise((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error(message)), ms);
        promise.then(resolve, reject).finally(() => clearTimeout(timer));
    });
}
const STDERR_LOG = "stream.stderr.log";
/** Copy the diagnostics before cleanup; never read an unbounded worker log. */
export function streamStderrTail(workRoot) {
    try {
        const fd = openSync(join(workRoot, STDERR_LOG), "r");
        try {
            const info = fstatSync(fd);
            if (!info.isFile() || info.size === 0)
                return undefined;
            const buffer = Buffer.alloc(Math.min(info.size, 8192));
            const offset = info.size - buffer.length;
            const read = readSync(fd, buffer, 0, buffer.length, offset);
            let tail = buffer.toString("utf8", 0, read);
            if (offset > 0 && tail.includes("\n"))
                tail = tail.slice(tail.indexOf("\n") + 1);
            return tail.trimEnd().split(/\r?\n/).slice(-40).join("\n") || undefined;
        }
        finally {
            closeSync(fd);
        }
    }
    catch {
        return undefined;
    }
}
export class ExteriorStream {
    seq = 0;
    inflight = new Map();
    tail = Promise.resolve();
    child;
    requestTimeoutMs;
    ready;
    exited;
    constructor(config, input) {
        this.requestTimeoutMs = input.game === "starfield" ? Math.max(50_000, config.jobTimeoutSeconds * 1_000) : 50_000;
        if (!config.godot)
            throw new Error("streaming requires BGS_SCENE_GODOT");
        const path = join(config.workRoot, "stream.json");
        writeFileSync(path, JSON.stringify({ schema: "bgs-scene-exterior-stream/v1", grid: input.grid,
            window_size: input.size, poses: [{ id: "initial", camera: input.camera, ...(input.game === "starfield" ? {} : { ground_offset_bu: 180 }) }] }), { flag: "wx" });
        const err = openSync(join(config.workRoot, "stream.stderr.log"), "wx");
        try {
            this.child = spawn(config.python, ["-X", "utf8", "-B", config.script, "stream-exterior", "--interactive",
                "--config", path, "--work-root", config.workRoot, "--session-id", config.sessionId, "--game", input.game,
                ...(input.assetSource ? ["--asset-source", input.assetSource] : []),
                ...(input.frozenMembers ? ["--frozen-members", input.frozenMembers] : []),
                ...(input.objectLod === undefined ? [] : [input.objectLod ? "--object-lod" : "--no-object-lod"]),
                ...(input.grass ? ["--grass"] : []),
                ...(input.lighting ? ["--lighting", input.lighting] : []),
                "--xedit-pid", String(input.xeditPid), "--worldspace", input.worldspace, "--data-dir", input.dataDir,
                "--exporter", input.exporter, "--terrain", input.terrain || join(dirname(input.exporter), input.game === "starfield" ? "bgs-scene-btd.exe" : "bgs-scene-terrain.exe"),
                "--bgs-archive", input.archive, "--godot", config.godot, "--product-root", config.productRoot,
                "--device-name", config.deviceName, "--adapter-index", String(config.adapterIndex),
                "--width", String(config.width ?? 1280), "--height", String(config.height ?? 720)], { cwd: config.workRoot, windowsHide: true, stdio: ["pipe", "pipe", err] });
        }
        finally {
            closeSync(err);
        }
        this.child.stdin.on("error", () => { });
        this.exited = new Promise(resolve => this.child.once("close", resolve));
        const pendingReady = new Promise((resolve, reject) => {
            const reader = createInterface({ input: this.child.stdout });
            reader.on("line", line => {
                let reply;
                try {
                    reply = JSON.parse(line);
                }
                catch {
                    return;
                }
                if (reply.ready === true && reply.ok === true)
                    return resolve(reply);
                if (typeof reply.seq !== "number")
                    return;
                const promise = this.inflight.get(reply.seq);
                if (!promise)
                    return;
                this.inflight.delete(reply.seq);
                if (reply.ok === true)
                    promise.resolve(reply);
                else if (reply.code === "gpu_memory_unavailable")
                    promise.reject(new StreamGpuError(String(reply.error), reply.detail));
                else
                    promise.reject(new Error(String(reply.error ?? "stream worker refused the request")));
            });
            this.child.once("error", reject);
            this.exited.then(code => {
                const failure = classifyWorkerFailure(code ?? -1, "", streamStderrTail(config.workRoot) ?? "");
                const error = failure.code === "gpu_memory_unavailable"
                    ? new StreamGpuError(failure.message, failure.detail)
                    : new Error(`exterior controller exited (${code}); see stream.stderr.log`);
                reject(error);
                for (const p of this.inflight.values())
                    p.reject(error);
                this.inflight.clear();
                reader.close();
            });
        });
        this.ready = waitFor(pendingReady, config.readyTimeoutSeconds * 1_000, "exterior controller did not become ready");
    }
    get active() { return this.child.exitCode === null && this.child.signalCode === null; }
    request(op, fields = {}) {
        const request = this.tail.then(async () => {
            await this.ready;
            if (!this.active)
                throw new Error("exterior controller has closed");
            const seq = ++this.seq;
            const reply = new Promise((resolve, reject) => this.inflight.set(seq, { resolve, reject }));
            this.child.stdin.write(JSON.stringify({ ...fields, seq, op }) + "\n");
            try {
                return await waitFor(reply, this.requestTimeoutMs, `exterior stream ${op} timed out`);
            }
            finally {
                this.inflight.delete(seq);
            }
        });
        this.tail = request.catch(() => undefined);
        return request;
    }
    async close(timeoutMs) {
        await this.tail;
        this.child.stdin.end(); // EOF stops producer and closes its owned Godot before Python exits.
        return waitFor(this.exited, timeoutMs, "exterior controller exit not confirmed; work directory retained");
    }
}
//# sourceMappingURL=exterior-stream.js.map