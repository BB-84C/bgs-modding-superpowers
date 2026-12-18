/**
 * Launch evidence for MO2 tool items.
 *
 * MO2's `organizer.start_application` returns a valid usvfs handle even when
 * nothing useful starts (measured: a `.bat` tool item returns a handle and spawns
 * no child; BUG-11's "Cannot launch program" is the same class). A handle is
 * therefore not proof of a launch, so after starting a tool we look for processes
 * that appeared since the launch and report them (or their absence).
 *
 * Windows only; fails closed (returns [] with an error note) so a probe failure
 * never turns into a false "it did not start".
 */
import { execFile } from "node:child_process";
import { promisify } from "node:util";
const execFileP = promisify(execFile);
const defaultRunner = async (psScript) => {
    const { stdout } = await execFileP("pwsh", ["-NoProfile", "-Command", psScript], {
        timeout: 20_000,
        windowsHide: true,
    });
    return stdout.toString();
};
let runner = defaultRunner;
/** Test seam: replace the process-list probe. */
export function _setEvidenceRunnerForTests(replacement) {
    runner = replacement ?? defaultRunner;
}
export async function findStartedProcesses(options) {
    const names = (options.imageNames ?? [])
        .map((name) => name.toLowerCase().replace(/\.exe$/, ""))
        .filter((name) => name.length > 0);
    const exclude = new Set((options.excludePids ?? []).map((pid) => Number(pid)));
    // PowerShell single-quoted strings escape ' by doubling it.
    const rootLiteral = (options.root ?? "").replace(/'/g, "''");
    const namesLiteral = names.map((name) => name.replace(/'/g, "''"));
    const sinceIso = new Date(options.sinceMs).toISOString();
    const psScript = `
    $since = [DateTime]::Parse('${sinceIso}').ToUniversalTime()
    $rows = Get-CimInstance Win32_Process -OperationTimeoutSec 8 |
      Where-Object { $_.CreationDate -and $_.CreationDate.ToUniversalTime() -ge $since } |
      Select-Object ProcessId, ParentProcessId, Name, ExecutablePath, @{N='Started';E={$_.CreationDate.ToUniversalTime().ToString('o')}}
    if ($rows) { $rows | ConvertTo-Json -Compress }
  `;
    let rows;
    try {
        const raw = (await runner(psScript)).trim();
        if (!raw)
            return { checked: true, launched: [] };
        const parsed = JSON.parse(raw);
        rows = Array.isArray(parsed) ? parsed : [parsed];
    }
    catch (e) {
        return {
            checked: false,
            launched: [],
            error: e instanceof Error ? e.message : String(e),
        };
    }
    const normalize = (path) => path.replace(/\//g, "\\").toLowerCase();
    const rootPrefix = options.root ? `${normalize(options.root).replace(/\\+$/, "")}\\` : null;
    const launched = rows
        .map((row) => ({
        pid: Number(row.ProcessId ?? 0),
        parentPid: row.ParentProcessId === undefined ? null : Number(row.ParentProcessId),
        name: String(row.Name ?? ""),
        path: typeof row.ExecutablePath === "string" ? row.ExecutablePath : null,
        startedAt: typeof row.Started === "string" ? row.Started : null,
    }))
        .filter((row) => row.pid > 0 && !exclude.has(row.pid))
        .filter((row) => {
        const bare = row.name.toLowerCase().replace(/\.exe$/, "");
        if (names.length > 0 && !names.includes(bare))
            return false;
        if (rootPrefix && row.path)
            return normalize(row.path).startsWith(rootPrefix);
        return true;
    });
    return { checked: true, launched };
}
/** Split a Windows command line into argv, honouring double quotes. */
export function splitArguments(commandLine) {
    const args = [];
    const pattern = /"([^"]*)"|(\S+)/g;
    let match;
    while ((match = pattern.exec(commandLine)) !== null) {
        args.push(match[1] !== undefined ? match[1] : match[2]);
    }
    return args;
}
