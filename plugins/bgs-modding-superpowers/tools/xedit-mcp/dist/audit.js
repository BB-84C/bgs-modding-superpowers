import { mkdir, appendFile } from "node:fs/promises";
import { join } from "node:path";
export function createAuditLogger(opts) {
    const now = opts.now ?? (() => new Date());
    const onError = opts.onError ?? (() => { });
    const reportError = (err) => {
        try {
            onError(err);
        }
        catch { /* Auditing is best-effort. */ }
    };
    return {
        async appendDecision(decide) {
            let directoryReady = false;
            try {
                await mkdir(opts.baseDir, { recursive: true });
                directoryReady = true;
            }
            catch (err) {
                reportError(err);
            }
            const record = decide();
            if (!directoryReady)
                return;
            try {
                const stamp = now().toISOString();
                const filePath = join(opts.baseDir, `${stamp.slice(0, 10)}.jsonl`);
                await appendFile(filePath, JSON.stringify({ ...record, ts: stamp }) + "\n", "utf8");
            }
            catch (err) {
                reportError(err);
            }
        },
        async append(record) {
            try {
                const ts = now();
                const day = ts.toISOString().slice(0, 10);
                const line = JSON.stringify({ ...record, ts: ts.toISOString() }) + "\n";
                const filePath = join(opts.baseDir, `${day}.jsonl`);
                await mkdir(opts.baseDir, { recursive: true });
                await appendFile(filePath, line, "utf8");
            }
            catch (err) {
                try {
                    onError(err);
                }
                catch {
                    /* swallow callback's own throws to honour the never-throws contract */
                }
            }
        },
    };
}
//# sourceMappingURL=audit.js.map