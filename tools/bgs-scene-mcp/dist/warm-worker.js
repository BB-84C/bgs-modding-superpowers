import { spawn } from "node:child_process";
import { StringDecoder } from "node:string_decoder";
// One in-flight frame per process. stdout is a bounded private transport, not logs.
export class WarmWorker {
    child;
    decoder = new StringDecoder("utf8");
    buffer = "";
    id = 0;
    dead = false;
    pending;
    idle;
    get alive() { return !this.dead; }
    constructor(executable, entry, cwd, env) {
        this.child = spawn(executable, ["-B", entry, "--interactive-stdio"], { cwd, env, windowsHide: true });
        this.child.stderr.resume();
        this.child.stdin.on("error", () => this.fail("worker_process", "Interaction stdin closed"));
        this.child.stdout.on("data", (chunk) => this.read(this.decoder.write(chunk)));
        this.child.on("error", (error) => this.fail("worker_process", error.message));
        this.child.on("close", (code) => this.fail("worker_process", `Interaction client exited (${code})`));
    }
    read(chunk) {
        if (this.dead)
            return;
        this.buffer += chunk;
        if (this.buffer.length > 4 * 1024 * 1024) {
            this.fail("worker_contract", "Interaction reply exceeded 4 MiB");
            return;
        }
        const end = this.buffer.indexOf("\n");
        if (end < 0)
            return;
        const item = this.pending;
        if (!item || end !== this.buffer.length - 1) {
            this.fail("worker_contract", "Unexpected interaction reply");
            return;
        }
        try {
            const result = JSON.parse(this.buffer.slice(0, end));
            if (result.id !== item.id || typeof result.ok !== "boolean" || (result.ok && (!result.data || typeof result.data !== "object")))
                throw new Error("Interaction reply has the wrong identity or shape");
            this.buffer = "";
            this.pending = undefined;
            clearTimeout(item.timer);
            this.idle = setTimeout(() => this.close(), 60000);
            this.idle.unref();
            const { id: _id, ...outcome } = result;
            item.done(outcome);
        }
        catch (error) {
            this.fail("worker_contract", String(error));
        }
    }
    request(argv, budgetSeconds) {
        if (this.dead || this.pending)
            return Promise.resolve({ ok: false, code: "worker_process", message: "Interaction client unavailable or busy" });
        if (this.idle)
            clearTimeout(this.idle);
        const id = ++this.id;
        return new Promise((done) => {
            this.pending = { id, done, timer: setTimeout(() => this.fail("worker_timeout", "Interaction request timed out"), budgetSeconds * 1000) };
            this.child.stdin.write(JSON.stringify({ id, argv }) + "\n");
        });
    }
    fail(code, message) {
        if (this.dead)
            return;
        this.dead = true;
        if (this.idle)
            clearTimeout(this.idle);
        const item = this.pending;
        this.pending = undefined;
        if (item) {
            clearTimeout(item.timer);
            // A request may already have reached Godot. Never replay it on another child.
            item.done({ ok: false, code, message: `${message}; request outcome may be unknown (not replayed)` });
        }
        if (this.child.exitCode === null && this.child.pid !== undefined)
            this.child.kill();
        this.child.stdin.destroy();
    }
    close() {
        if (this.pending) {
            this.fail("worker_process", "Interaction channel closed");
            return;
        }
        if (this.dead)
            return;
        this.dead = true;
        if (this.idle)
            clearTimeout(this.idle);
        this.child.stdin.end(); // Python exits normally on EOF.
    }
}
//# sourceMappingURL=warm-worker.js.map