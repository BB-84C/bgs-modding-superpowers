/**
 * Tool-item (customExecutable) classification for MO2.
 *
 * Why: MO2's `organizer.start_application` accepts a batch wrapper as the binary,
 * returns a valid handle, and spawns nothing useful — measured on the Classic
 * instance, whose "SSEEdit" item points at `runTES5EditCN.bat` (content:
 * `hdtTES5EditUTF8_loader.exe SSEEdit.exe`). An agent that only sees a handle
 * believes the tool started and then waits for a process that never appears.
 *
 * The classification is shared by:
 *   - `mo2_list_executables` (T1): annotate every item so the problem is visible
 *     at any permission ceiling,
 *   - `mo2_run_tool` (T3): emit plan-time `warnings` before the launch is applied.
 */
import { existsSync } from "node:fs";
import { readFile } from "node:fs/promises";
import { dirname, isAbsolute, join } from "node:path";

export type ToolItemKind = "executable" | "batch_wrapper" | "missing" | "unknown";

export interface WrapperLaunch {
  binary: string;
  arguments: string;
}

export interface ToolItemClassification {
  kind: ToolItemKind;
  binary: string;
  exists: boolean;
  /** Decoded form of `binary` when the ini used \xHHHH escapes for non-ASCII. */
  decoded_binary?: string;
  /** For a .bat/.cmd wrapper: the real program read out of the wrapper file. */
  wrapper_launch: WrapperLaunch | null;
  warnings: string[];
}

function toWindowsPath(path: string): string {
  return path.replace(/\//g, "\\");
}

/**
 * MO2 stores non-ASCII path segments as `\xHHHH` escapes in ModOrganizer.ini
 * (measured on the Classic instance: the Nemesis tool item's folder name is a run
 * of `\x590d\x4ec7...`). Comparing the raw value against the filesystem therefore
 * reports existing binaries as missing, so decode before the existence check.
 */
export function decodeIniPath(path: string): string {
  return path.replace(/\\x([0-9a-fA-F]{4})/g, (_m, hex: string) => String.fromCharCode(parseInt(hex, 16)));
}

/**
 * Read a .bat/.cmd wrapper and return the real program it invokes.
 * Returns null when the file cannot be read or contains no `.exe` token.
 */
export async function readWrapperLaunch(wrapperPath: string): Promise<WrapperLaunch | null> {
  try {
    const text = await readFile(wrapperPath, "utf8");
    for (const rawLine of text.split(/\r?\n/)) {
      const trimmed = rawLine.trim();
      if (!trimmed || trimmed.startsWith("::") || trimmed.toLowerCase().startsWith("rem ")) continue;
      const normalized = trimmed.replace(/^@\s*/, "").replace(/^(start|call|cmd(\.exe)?\s*\/c)\s+/i, "");
      const tokens = normalized.match(/"[^"]+\.exe"|\S+\.exe/gi);
      if (!tokens || tokens.length === 0) continue;
      const firstToken = tokens[0].replace(/^"|"$/g, "");
      const resolved = isAbsolute(firstToken) ? firstToken : join(dirname(wrapperPath), firstToken);
      const rest = normalized.slice(normalized.indexOf(tokens[0]) + tokens[0].length).trim();
      return { binary: resolved, arguments: rest };
    }
    return null;
  } catch {
    return null;
  }
}

export async function classifyToolItem(title: string, binary: string): Promise<ToolItemClassification> {
  const display = toWindowsPath(binary ?? "");
  const lower = (binary ?? "").toLowerCase();
  // Existence is checked on the decoded path; the reported `binary` stays verbatim
  // (it is what MO2 will launch), with `decoded_binary` alongside when they differ.
  const decoded = decodeIniPath(binary ?? "");
  const exists = !!decoded && existsSync(decoded);
  const warnings: string[] = [];
  let kind: ToolItemKind = "executable";

  if (!binary) {
    kind = "unknown";
    warnings.push(`'${title}' has no binary configured`);
  } else if (!exists) {
    kind = "missing";
    warnings.push(`binary does not exist on disk: ${display} (the tool item will fail or launch nothing)`);
  }

  if (lower.endsWith(".bat") || lower.endsWith(".cmd")) {
    kind = "batch_wrapper";
    warnings.push(
      `'${title}' runs a batch wrapper (${display}): MO2's start_application accepts it and returns a valid handle, but no real program is spawned. Configure the actual executable instead of the .bat.`,
    );
  }

  let wrapperLaunch: WrapperLaunch | null = null;
  if (kind === "batch_wrapper") {
    wrapperLaunch = await readWrapperLaunch(decoded);
    if (wrapperLaunch) {
      warnings.push(
        `the wrapper launches ${toWindowsPath(wrapperLaunch.binary)}${
          wrapperLaunch.arguments ? ` with arguments "${wrapperLaunch.arguments}"` : ""
        } - prefer that as the tool item's binary.`,
      );
    } else {
      warnings.push(`could not read a .exe out of the wrapper ${display}; inspect it by hand before relying on this item`);
    }
  }

  const decodedDisplay = toWindowsPath(decoded);
  return {
    kind,
    binary: display,
    decoded_binary: decodedDisplay === display ? undefined : decodedDisplay,
    exists,
    wrapper_launch: wrapperLaunch,
    warnings,
  };
}
