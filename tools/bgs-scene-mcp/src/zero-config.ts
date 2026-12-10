/**
 * Zero-configuration scene rendering.
 *
 * A caller should not have to know the daemon pid, the Data directory, the game
 * code, the exporter path or the frozen asset root. Given a live xEdit session id
 * (`xs_...`) this module resolves all of them:
 *
 *  - session facts come from the shared registry the xedit MCP publishes;
 *  - the exporter defaults to the same release build as the product
 *    (`<tools>/bgs-scene/bin/bgs-scene-export.exe`);
 *  - the asset root is materialized on demand through the team's asset resolver
 *    (MO2 priority for an MO2 session, the game's own BSA/BA2 set for a stock
 *    session), into a scratch directory owned by the scene work root.
 */
import { createHash } from "node:crypto";
import { spawn } from "node:child_process";
import { existsSync, mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

export const VIEW_GAMES = ["starfield", "fallout4", "skyrim-se-classic", "skyrim-ng"] as const;
export type ViewGame = (typeof VIEW_GAMES)[number];

export interface XeditSessionRecord {
  schema: string;
  sessionId: string;
  daemonPid: number;
  gameMode: string;
  dataPath?: string;
  pluginsFile?: string;
  launchMode: string;
  moRoot?: string;
  moProfile?: string;
  readySince?: number;
  recordedAt?: number;
  hostPid?: number;
}

export function xeditRegistryRoot(env: NodeJS.ProcessEnv = process.env): string {
  const configured = env.BGS_XEDIT_SESSION_REGISTRY?.trim();
  return configured && configured.length > 0 ? configured : join(tmpdir(), "xedit-mcp-sessions");
}

export function readXeditSession(sessionId: string, env: NodeJS.ProcessEnv = process.env): XeditSessionRecord | undefined {
  const target = join(xeditRegistryRoot(env), `${sessionId}.json`);
  if (!existsSync(target)) return undefined;
  try {
    const value = JSON.parse(readFileSync(target, "utf8")) as XeditSessionRecord;
    if (value?.sessionId !== sessionId) return undefined;
    return value;
  } catch {
    return undefined;
  }
}

export function isPidAlive(pid: number): boolean {
  try {
    process.kill(pid, 0);
    return true;
  } catch (error) {
    return (error as NodeJS.ErrnoException).code === "EPERM";
  }
}

/** Map an xEdit daemon's game mode (and its Data root) onto the scene product's game code. */
export function resolveViewGame(record: Pick<XeditSessionRecord, "gameMode" | "dataPath">): ViewGame | undefined {
  const mode = (record.gameMode ?? "").toLowerCase();
  const data = (record.dataPath ?? "").toLowerCase().replace(/\\/g, "/");
  if (mode.includes("starfield")) return "starfield";
  if (mode.includes("fallout4") || mode.includes("fallout 4") || mode === "fo4") return "fallout4";
  if (mode.includes("skyrim") || mode.includes("tes5") || mode.includes("sse")) {
    // Skyrim SE exists as two data generations with different record formats; the
    // NG tree keeps its own game folder, the classic stock tree keeps 1.5.97.
    if (/(^|\/)skyrim ng|steamlibrary\/steamapps\/common\/skyrim special edition/.test(data)) return "skyrim-ng";
    return "skyrim-se-classic";
  }
  return undefined;
}

const DEFAULT_INI: Record<ViewGame, string> = {
  starfield: "Starfield.ini",
  fallout4: "Fallout4_Default.ini",
  "skyrim-se-classic": "Skyrim_Default.ini",
  "skyrim-ng": "Skyrim_Default.ini",
};

const ARCHIVE_KEY: Record<ViewGame, string[]> = {
  starfield: ["sResourceArchiveList", "sResourceArchiveList2", "sResourceIndexFileList"],
  fallout4: ["sResourceArchiveList", "sResourceArchiveList2", "sResourceStartUpArchiveList"],
  "skyrim-se-classic": ["sResourceArchiveList", "sResourceArchiveList2", "SArchiveList"],
  "skyrim-ng": ["sResourceArchiveList", "sResourceArchiveList2", "SArchiveList"],
};

const GAME_NAME: Record<ViewGame, string> = {
  starfield: "Starfield",
  fallout4: "Fallout 4",
  "skyrim-se-classic": "Skyrim Special Edition",
  "skyrim-ng": "Skyrim Special Edition",
};

const PROFILE_INI: Record<ViewGame, string> = {
  starfield: "StarfieldCustom.ini",
  fallout4: "Fallout4Custom.ini",
  "skyrim-se-classic": "Skyrim.ini",
  "skyrim-ng": "Skyrim.ini",
};

function archiveSection(game: ViewGame, gameRoot: string): string | undefined {
  const iniPath = join(gameRoot, DEFAULT_INI[game]);
  if (!existsSync(iniPath)) return undefined;
  const lines = readFileSync(iniPath, "utf8").split(/\r?\n/);
  const collected: string[] = [];
  let inArchive = false;
  for (const line of lines) {
    const trimmed = line.trim();
    if (trimmed.startsWith("[")) {
      inArchive = trimmed.toLowerCase() === "[archive]";
      continue;
    }
    if (!inArchive || trimmed === "" || trimmed.startsWith(";")) continue;
    const key = trimmed.split("=")[0]?.trim().toLowerCase() ?? "";
    if (ARCHIVE_KEY[game].some((candidate) => candidate.toLowerCase() === key)) collected.push(trimmed);
  }
  return collected.length > 0 ? collected.join("\n") : undefined;
}

function synthesizeArchiveList(game: ViewGame, dataPath: string): string | undefined {
  const suffixes = game === "fallout4" || game === "starfield" ? [".ba2"] : [".bsa"];
  let names: string[];
  try {
    names = readdirSync(dataPath)
      .filter((name) => suffixes.some((suffix) => name.toLowerCase().endsWith(suffix)))
      .sort((left, right) => left.localeCompare(right));
  } catch {
    return undefined;
  }
  if (names.length === 0) return undefined;
  const key = game === "fallout4" || game === "starfield" ? "sResourceArchiveList" : "SArchiveList";
  return `${key}=${names.join(", ")}`;
}

/**
 * Build a config-only MO2 instance that has no mods and points at one game Data
 * directory, so the shared resolver can answer "which BSA/BA2 carries this path"
 * for a stock session (which has no MO2 instance of its own).
 */
export function buildStockInstance(options: {
  instanceDir: string;
  game: ViewGame;
  dataPath: string;
  pluginsFile?: string;
}): string {
  const { instanceDir, game, dataPath, pluginsFile } = options;
  const gameRoot = join(dataPath, "..");
  rmSync(instanceDir, { recursive: true, force: true });
  mkdirSync(join(instanceDir, "profiles", "Default"), { recursive: true });
  mkdirSync(join(instanceDir, "mods"), { recursive: true });
  writeFileSync(join(instanceDir, "ModOrganizer.ini"),
    [
      "[General]",
      `gameName=${GAME_NAME[game]}`,
      `gamePath=${gameRoot}`,
      "selected_profile=Default",
      "modDirectory=mods",
      "",
    ].join("\r\n"), "utf8");
  writeFileSync(join(instanceDir, "profiles", "Default", "modlist.txt"), "", "utf8");
  writeFileSync(join(instanceDir, "profiles", "Default", "plugins.txt"),
    pluginsFile && existsSync(pluginsFile) ? readFileSync(pluginsFile, "utf8") : "", "utf8");
  const archive = archiveSection(game, gameRoot) ?? synthesizeArchiveList(game, dataPath);
  writeFileSync(join(instanceDir, "profiles", "Default", PROFILE_INI[game]),
    archive ? `[Archive]\r\n${archive}\r\n` : "[Archive]\r\n", "utf8");
  return instanceDir;
}

export interface ResolveAssetsOptions {
  python: string;
  assetsEngineSrc: string;
  workRoot: string;
  sessionKey: string;
  game: ViewGame;
  session: XeditSessionRecord;
  nifs: string[];
  /** Shared cache directory; defaults to the per-call work root (tests only). */
  cacheRoot?: string;
  timeoutMs?: number;
}

export interface FrozenRootResult {
  root: string;
  cached: boolean;
  cacheEntry: string;
  report: string;
  stats?: Record<string, unknown>;
  missing: string[];
}

/** Directory holding materialized asset roots, shared by every view of one work root. */
export function frozenCacheRoot(workRoot: string): string {
  return join(workRoot, "frozen-cache");
}

/**
 * Stable identity of one materialized asset set: the same xEdit session, game, Data
 * directory and logical asset list resolve to the same bytes, so a second view reuses
 * the first one's root instead of re-reading hundreds of megabytes of archives.
 */
export function frozenCacheKey(game: ViewGame, session: XeditSessionRecord, nifs: string[]): string {
  const material = JSON.stringify({
    game,
    dataPath: (session.dataPath ?? "").toLowerCase(),
    launchMode: session.launchMode,
    moRoot: (session.moRoot ?? "").toLowerCase(),
    moProfile: session.moProfile ?? "",
    nifs: [...nifs].map((entry) => entry.toLowerCase()).sort(),
  });
  return createHash("sha256").update(material).digest("hex").slice(0, 20);
}

/**
 * Remove materialized roots whose xEdit session is no longer registered (the session
 * closed or its MCP went away), so a long-lived scene MCP does not keep a closed
 * session's assets on disk. Returns the entries it deleted.
 */
export function pruneFrozenCache(workRoot: string, liveSessionIds: Set<string>): string[] {
  const cacheRoot = frozenCacheRoot(workRoot);
  if (!existsSync(cacheRoot)) return [];
  const removed: string[] = [];
  for (const entry of readdirSync(cacheRoot, { withFileTypes: true })) {
    if (!entry.isDirectory()) continue;
    const sessionId = entry.name.split("-")[0];
    if (liveSessionIds.has(sessionId)) continue;
    try {
      rmSync(join(cacheRoot, entry.name), { recursive: true, force: true });
      removed.push(entry.name);
    } catch {
      // A directory held open by a reader is retried on the next prune.
    }
  }
  return removed;
}

export interface ResolveAssetsResult {
  root: string;
  report: string;
  stats?: Record<string, unknown>;
  missing: string[];
}

function run(command: string, args: string[], env: NodeJS.ProcessEnv, timeoutMs: number): Promise<{ code: number; stdout: string; stderr: string }> {
  return new Promise((resolve, reject) => {
    const child = spawn(command, args, { env, windowsHide: true });
    let stdout = "";
    let stderr = "";
    const timer = setTimeout(() => {
      child.kill();
      reject(new Error(`asset resolution timed out after ${timeoutMs} ms`));
    }, timeoutMs);
    child.stdout.setEncoding("utf8");
    child.stderr.setEncoding("utf8");
    child.stdout.on("data", (chunk) => { stdout += chunk; });
    child.stderr.on("data", (chunk) => { stderr += chunk; });
    child.on("error", (error) => { clearTimeout(timer); reject(error); });
    child.on("close", (code) => { clearTimeout(timer); resolve({ code: code ?? -1, stdout, stderr }); });
  });
}

/**
 * Materialize the winning bytes for every logical NIF (and the textures each NIF
 * references) into `<workRoot>/<sessionKey>-root`, which is what the exporter
 * consumes as its frozen root.
 */
export async function materializeAssetRoot(options: ResolveAssetsOptions): Promise<FrozenRootResult> {
  const { python, assetsEngineSrc, workRoot, sessionKey, game, session, nifs } = options;
  // Reuse an earlier view's materialized root for the same session + asset set; the
  // worker owns `<sessionKey>-root` (cell mirror) and `<sessionKey>-assets` (freeze),
  // so the cache lives in its own tree keyed by the xEdit session id.
  const key = frozenCacheKey(game, session, nifs);
  const cacheEntry = join(frozenCacheRoot(options.cacheRoot ?? workRoot), `${session.sessionId}-${key}`);
  const marker = join(cacheEntry, ".complete.json");
  if (existsSync(marker) && nifs.every((nif) => existsSync(join(cacheEntry, nif)))) {
    return { root: cacheEntry, cached: true, cacheEntry, report: "", stats: undefined, missing: [] };
  }
  rmSync(cacheEntry, { recursive: true, force: true });
  const instanceDir = join(workRoot, `${sessionKey}-instance`);
  const root = cacheEntry;
  const pathsFile = join(workRoot, `${sessionKey}-frozen-paths.txt`);
  const reportPath = join(workRoot, `${sessionKey}-frozen-resolve.json`);
  const useRealInstance = session.launchMode === "mo2" && session.moRoot && existsSync(join(session.moRoot, "ModOrganizer.ini"));
  if (!useRealInstance) {
    if (!session.dataPath) throw new Error(`session ${session.sessionId} has no Data directory to resolve assets from`);
    buildStockInstance({ instanceDir, game, dataPath: session.dataPath, pluginsFile: session.pluginsFile });
  }
  rmSync(root, { recursive: true, force: true });
  mkdirSync(root, { recursive: true });
  writeFileSync(pathsFile, `${nifs.join("\n")}\n`, { encoding: "utf8" });
  const shared = [
    "--paths-file", pathsFile,
    "--include-nif-textures",
    "--materialize", root,
    "--json-out", reportPath,
    "--cache-dir", join(workRoot, "assets-cache"),
  ];
  const env = { ...process.env, PYTHONPATH: assetsEngineSrc, PYTHONUTF8: "1" };
  const resolve = async (source: string[]) => {
    const args = ["-B", "-m", "mo2_assets_engine.cli.app", "resolve-assets", ...source, ...shared];
    return run(python, args, env, options.timeoutMs ?? 1_800_000);
  };
  let result: { code: number; stdout: string; stderr: string };
  if (useRealInstance) {
    const profile = session.moProfile;
    result = await resolve(["--root", session.moRoot as string, ...(profile ? ["--profile", profile] : [])]);
  } else {
    // Preferred: the resolver's own Data-only mode (the game's Data directory is the
    // whole virtual file system). Older engin builds lack it, so fall back to a
    // config-only MO2 instance that points at the same Data directory.
    result = await resolve([
      "--data-dir", session.dataPath as string,
      ...(session.pluginsFile && existsSync(session.pluginsFile) ? ["--plugins", session.pluginsFile] : []),
    ]);
    if (result.code !== 0) {
      const message = `${result.stderr}\n${result.stdout}`;
      if (/no such option|unexpected argument|unknown option|invalid value|Usage:/i.test(message)) {
        if (!session.dataPath) throw new Error(`session ${session.sessionId} has no Data directory to resolve assets from`);
        buildStockInstance({ instanceDir, game, dataPath: session.dataPath, pluginsFile: session.pluginsFile });
        result = await resolve(["--root", instanceDir, "--profile", "Default"]);
      }
    }
  }
  if (result.code !== 0) {
    throw new Error(`asset resolution failed (${result.code}): ${(result.stderr || result.stdout).slice(-600)}`);
  }
  let stats: Record<string, unknown> | undefined;
  const missing: string[] = [];
  if (existsSync(reportPath)) {
    try {
      const report = JSON.parse(readFileSync(reportPath, "utf8")) as Record<string, unknown>;
      stats = (report.stats as Record<string, unknown> | undefined) ?? undefined;
      const rows = Array.isArray(report.missing) ? report.missing : [];
      for (const row of rows) {
        const logical = typeof row === "string" ? row : (row as { logical?: string })?.logical;
        if (typeof logical === "string") missing.push(logical);
      }
    } catch {
      // The materialized root is still usable when only the report is unreadable.
    }
  }
  writeFileSync(marker, JSON.stringify({ key, sessionId: session.sessionId, game, nifs, stats }, null, 1), "utf8");
  // The synthetic instance only exists to answer the resolver once.
  rmSync(instanceDir, { recursive: true, force: true });
  return { root, cached: false, cacheEntry, report: reportPath, stats, missing };
}

export interface RosterResult {
  nifs: string[];
  identity?: Record<string, unknown>;
  cell?: Record<string, unknown>;
  records?: Array<Record<string, unknown>>;
}

/** Ask the worker module for the logical NIFs a record or a whole cell needs. */
export async function readRoster(options: {
  python: string;
  script: string;
  game: ViewGame;
  xeditPid: number;
  record?: string[];
  cell?: string;
  timeoutMs?: number;
}): Promise<RosterResult> {
  const args = ["-B", options.script, "roster", "--game", options.game, "--xedit-pid", String(options.xeditPid)];
  for (const record of options.record ?? []) args.push("--record", record);
  if (options.cell) args.push("--cell", options.cell);
  const result = await run(options.python, args, { ...process.env, PYTHONUTF8: "1" }, options.timeoutMs ?? 300_000);
  if (result.code !== 0) {
    throw new Error(`roster failed (${result.code}): ${(result.stderr || result.stdout).slice(-400)}`);
  }
  const line = result.stdout.trim().split(/\r?\n/).filter((entry) => entry.startsWith("{")).pop();
  if (!line) throw new Error("roster printed no JSON line");
  const payload = JSON.parse(line) as RosterResult;
  if (!Array.isArray(payload.nifs)) throw new Error("roster output has no nifs list");
  return payload;
}
