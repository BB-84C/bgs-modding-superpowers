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

export interface LaunchedProcess {
  pid: number;
  parentPid: number | null;
  name: string;
  path: string | null;
  startedAt: string | null;
}

export interface LaunchEvidence {
  checked: boolean;
  launched: LaunchedProcess[];
  error?: string;
}

type EvidenceRunner = (psScript: string) => Promise<string>;

const defaultRunner: EvidenceRunner = async (psScript) => {
  const { stdout } = await execFileP("pwsh", ["-NoProfile", "-Command", psScript], {
    timeout: 20_000,
    windowsHide: true,
  });
  return stdout.toString();
};

let runner: EvidenceRunner = defaultRunner;

/** Test seam: replace the process-list probe. */
export function _setEvidenceRunnerForTests(replacement: EvidenceRunner | null): void {
  runner = replacement ?? defaultRunner;
}

export interface FindStartedOptions {
  /** Only processes whose executable lives under this root are considered. */
  root?: string;
  /** Case-insensitive image-name matches (with or without .exe). */
  imageNames?: string[];
  /** Consider processes created at/after this ms epoch (launch time minus slack). */
  sinceMs: number;
  /** Ignore the MO2 organizer itself when it happens to match. */
  excludePids?: number[];
  timeoutMs?: number;
}

export async function findStartedProcesses(options: FindStartedOptions): Promise<LaunchEvidence> {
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

  let rows: Array<Record<string, unknown>>;
  try {
    const raw = (await runner(psScript)).trim();
    if (!raw) return { checked: true, launched: [] };
    const parsed = JSON.parse(raw) as Record<string, unknown> | Array<Record<string, unknown>>;
    rows = Array.isArray(parsed) ? parsed : [parsed];
  } catch (e) {
    return {
      checked: false,
      launched: [],
      error: e instanceof Error ? e.message : String(e),
    };
  }

  const normalize = (path: string) => path.replace(/\//g, "\\").toLowerCase();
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
      if (names.length > 0 && !names.includes(bare)) return false;
      if (rootPrefix && row.path) return normalize(row.path).startsWith(rootPrefix);
      return true;
    });

  return { checked: true, launched };
}

/** Split a Windows command line into argv, honouring double quotes. */
export function splitArguments(commandLine: string): string[] {
  const args: string[] = [];
  const pattern = /"([^"]*)"|(\S+)/g;
  let match: RegExpExecArray | null;
  while ((match = pattern.exec(commandLine)) !== null) {
    args.push(match[1] !== undefined ? match[1] : match[2]);
  }
  return args;
}
