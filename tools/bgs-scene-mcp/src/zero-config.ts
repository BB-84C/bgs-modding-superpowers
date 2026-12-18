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
import { createHash, randomUUID } from "node:crypto";
import { spawn } from "node:child_process";
import { createReadStream, existsSync, lstatSync, mkdirSync, mkdtempSync, readdirSync, readFileSync, renameSync, rmdirSync, rmSync, unlinkSync, utimesSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { isAbsolute, join, resolve } from "node:path";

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

export function xeditSourceIdentity(record: XeditSessionRecord): string | undefined {
  const game = resolveViewGame(record);
  if (!game || !record.dataPath || !isAbsolute(record.dataPath)) return undefined;
  const key = (path: string) => resolve(path).toLowerCase();
  const stock = record.launchMode === "stock-owned-edit" || record.launchMode === "stock-read-only";
  if (!stock && (!record.moRoot || !isAbsolute(record.moRoot))) return undefined;
  return JSON.stringify([game, key(record.dataPath), stock ? "stock" : key(record.moRoot!),
    stock ? "" : (record.moProfile ?? "Default").toLowerCase()]);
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
  release: () => void;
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
    archiveSource: stockArchiveSourceId(game, session),
    nifs: [...new Set(nifs.map((entry) => entry.toLowerCase()))].sort(),
  });
  return createHash("sha256").update(material).digest("hex").slice(0, 20);
}

/** Same on-disk namespace/lease as snapshot roots. Stock member keys are scoped
 * by Data identity and the archive revision; each relative member path is a leaf.
 * MO2 continues through its profile-aware snapshot path. */
export function stockArchiveSourceId(game: ViewGame, session: XeditSessionRecord): string | undefined {
  if (!session.dataPath || session.launchMode === "mo2" || !existsSync(session.dataPath)) return undefined;
  const dir = session.dataPath;
  const archives = readdirSync(dir, { withFileTypes: true })
    .filter((row) => row.isFile() && /\.(ba2|bsa)$/i.test(row.name))
    .map((row) => {
      const info = lstatSync(join(dir, row.name));
      return [row.name.toLowerCase(), info.size, info.mtimeMs];
    }).sort((a, b) => String(a[0]).localeCompare(String(b[0])));
  if (!archives.length) return undefined;
  return createHash("sha256").update(JSON.stringify([game, dir.toLowerCase(), archives])).digest("hex");
}

const CONTENT_ENTRY = /^(stock-[0-9a-f]{64}|(?:snapshot|mo2)-[0-9a-f]{20})$/;

export function leaseExteriorMembers(workRoot: string, game: ViewGame, session: XeditSessionRecord) {
  const key = stockArchiveSourceId(game, session);
  if (!key || !["starfield", "fallout4", "skyrim-se-classic", "skyrim-ng"].includes(game)) return undefined;
  const shared = frozenCacheRoot(workRoot);
  mkdirSync(shared, { recursive: true });
  if (!lstatSync(shared).isDirectory()) throw new Error("Frozen cache root must be an ordinary directory");
  const root = join(shared, `stock-${key}`);
  const release = tryLeaseCacheEntry(root);
  if (!release) return undefined;
  try {
    mkdirSync(root, { recursive: true });
    if (!lstatSync(root).isDirectory()) throw new Error("Frozen stock member root must be ordinary");
    const marker = join(root, ".complete.json");
    writeFileSync(marker, JSON.stringify({ key, game, kind: "archive-member-cache" }), "utf8");
    return { root, release };
  } catch (error) { release(); throw error; }
}

export const FROZEN_CACHE_MAX_BYTES = 2 * 1024 ** 3;
const ORPHAN_GRACE_MS = 60 * 60 * 1000;
const CACHE_ENTRY = /^(xs_[0-9a-f]+)-[0-9a-f]{20}$/;
const CDB_ENTRY = /^cdb-[0-9a-f]{64}$/;
const CDB_ARCHIVE = "Starfield - Materials.ba2";
const CDB_MEMBER = "materials/materialsbeta.cdb";

async function sha256File(path: string): Promise<string> {
  const hash = createHash("sha256");
  for await (const chunk of createReadStream(path)) hash.update(chunk);
  return hash.digest("hex");
}

/** Stock Starfield cell inputs, in the freezer's first-provider-wins order. */
export function stockStarfieldCellArchives(dataPath: string): string[] {
  const priority = /patch/i;
  return readdirSync(dataPath, { withFileTypes: true })
    .filter((entry) => entry.isFile() && /^starfield - (?:meshes|materials|misc|generatedtextures|textures)[\w ]*\.ba2$/i.test(entry.name))
    .map((entry) => entry.name)
    .sort((a, b) => Number(priority.test(b)) - Number(priority.test(a)) || a.localeCompare(b))
    .map((name) => join(dataPath, name));
}

interface ViewCdbOptions {
  game?: string;
  explicit?: string;
  dataPath?: string;
  workRoot: string;
  /** Retain the eviction lease beyond resolution, until the last exporter is done. */
  retain?: (release: () => void) => void;
  privateRoot?: string;
  archiveTool: string;
  extract?: (exe: string, archive: string, out: string) => Promise<void>;
  publish?: (stage: string, entry: string) => void;
}

function completeCdb(entry: string): boolean {
  if (!existsSync(entry)) return false;
  const materials = join(entry, "materials");
  const file = join(entry, CDB_MEMBER);
  if (!lstatSync(entry).isDirectory() || !existsSync(materials) || !lstatSync(materials).isDirectory()
    || !existsSync(file) || !lstatSync(file).isFile() || lstatSync(file).size < 8) {
    throw new Error(`Incomplete or non-ordinary CDB target already exists: ${entry} (expected ${CDB_MEMBER})`);
  }
  return true;
}

async function publishCdb(stage: string, entry: string, publish: (stage: string, entry: string) => void) {
  for (let attempt = 1; ; ++attempt) {
    try { publish(stage, entry); return; }
    catch (error) {
      // On Windows even a pre-existing empty destination directory produces EPERM.
      // Never replace it. Only retry a sharing violation while our stage still exists.
      if (completeCdb(entry)) return;
      const { code, message } = error as NodeJS.ErrnoException;
      if (attempt >= 5 || !existsSync(stage) || !["EPERM", "EACCES", "EBUSY"].includes(code ?? "")) {
        throw new Error(`CDB publish failed (${code}, ${attempt} attempt(s)): ${stage} -> ${entry}: ${message}`, { cause: error });
      }
      await new Promise(resolve => setTimeout(resolve, 25 * 2 ** (attempt - 1)));
    }
  }
}

export async function resolveViewCdb(options: ViewCdbOptions): Promise<{ source: "auto" | "explicit"; path: string; archive?: string; sha256?: string; cached?: boolean } | undefined> {
  const { explicit, game, dataPath } = options;
  if (explicit?.trim()) return { source: "explicit", path: explicit };
  // Lacking a session Data path is the existing manual CLI route, not auto mode.
  if (game !== "starfield" || !dataPath) return undefined;
  if (!isAbsolute(dataPath)) throw new Error("Starfield session Data directory must be absolute");
  const archive = join(dataPath, CDB_ARCHIVE);
  if (!existsSync(archive) || !lstatSync(archive).isFile()) throw new Error(`Missing ${CDB_ARCHIVE} in session Data: ${dataPath}`);
  const archiveSha = await sha256File(archive);
  const cache = frozenCacheRoot(options.workRoot);
  mkdirSync(cache, { recursive: true });
  if (!lstatSync(cache).isDirectory()) throw new Error("Frozen cache root must be an ordinary directory");
  const shared = join(cache, `cdb-${archiveSha}`);
  const release = tryLeaseCacheEntry(shared);
  // Parallel views need not wait for a multi-minute export. As for snapshot roots,
  // a contending caller uses its own disposable directory, not the live entry.
  if (!release && !options.privateRoot) throw new Error(`CDB cache lease unavailable: ${shared}`);
  const directory = release ? cache : options.privateRoot!;
  try {
    const result = await materializeCdb(options, directory, archive, archiveSha);
    if (release && options.retain) options.retain(release);
    else release?.();
    return result;
  } catch (error) { release?.(); throw error; }
}

async function materializeCdb(options: ViewCdbOptions, cache: string, archive: string, archiveSha: string) {
  const entry = join(cache, `cdb-${archiveSha}`);
  const path = join(entry, CDB_MEMBER);
  const cached = completeCdb(entry);
  if (!cached) {
    const stage = mkdtempSync(join(cache, ".cdb-stage-"));
    try {
      const extract = options.extract ?? (async (exe, input, out) => {
        const r = await run(exe, ["--json", "extract", input, "--filter", CDB_MEMBER, "--out", out,
          "--allow-game-data"], process.env, 30000);
        if (r.code !== 0 || JSON.parse(r.stdout)?.ok !== true) {
          throw new Error(`bgs-archive could not extract ${CDB_MEMBER}: ${(r.stderr || r.stdout).slice(-600)}`);
        }
      });
      await extract(options.archiveTool, archive, stage);
      const stagedPath = join(stage, CDB_MEMBER);
      if (!existsSync(stagedPath) || !lstatSync(stagedPath).isFile() || lstatSync(stagedPath).size < 8) {
        throw new Error(`Archive did not yield ${CDB_MEMBER}`);
      }
      if (await sha256File(archive) !== archiveSha) throw new Error(`${CDB_ARCHIVE} changed during extraction`);
      await publishCdb(stage, entry, options.publish ?? renameSync);
    } finally { rmSync(stage, { recursive: true, force: true, maxRetries: 3, retryDelay: 25 }); }
  }
  if (!completeCdb(entry)) throw new Error(`CDB missing after publication: ${path}`);
  const now = new Date();
  utimesSync(entry, now, now);
  return { source: "auto" as const, path, archive, sha256: await sha256File(path), cached };
}

/** The same per-entry lease protects materialization/export and eviction, even
 * with separate MCP processes. Publish a nonempty claim atomically by rename. */
export function tryLeaseCacheEntry(path: string): (() => void) | undefined {
  const lock = `${path}.lock`;
  try {
    if (lstatSync(lock).isDirectory()) {
      for (const file of readdirSync(lock)) {
        const holder = /^owner-([1-9]\d*)-[0-9a-f-]+$/.exec(file);
        if (!holder || isPidAlive(Number(holder[1]))) continue;
        const marker = join(lock, file);
        // An orphan child may still finish reading after its MCP host dies.
        if (Date.now() - lstatSync(marker).mtimeMs < ORPHAN_GRACE_MS) continue;
        unlinkSync(marker);
      }
      try { rmdirSync(lock); } catch { /* still claimed */ }
    }
  } catch { /* absent or another process already retired it */ }

  const token = `owner-${process.pid}-${randomUUID()}`;
  const staging = `${lock}.${token}`;
  try {
    mkdirSync(staging);
    writeFileSync(join(staging, token), "", { flag: "wx" });
    renameSync(staging, lock);
  } catch {
    rmSync(staging, { recursive: true, force: true });
    return undefined;
  }
  return () => {
    try { unlinkSync(join(lock, token)); } catch { /* already gone */ }
    try { rmdirSync(lock); } catch { /* absent or claimed by the next owner */ }
  };
}

function directoryBytes(path: string): number {
  return readdirSync(path, { withFileTypes: true }).reduce((sum, entry) => {
    const child = join(path, entry.name);
    if (entry.isDirectory()) return sum + directoryBytes(child);
    return sum + (entry.isFile() ? lstatSync(child).size : 0);
  }, 0);
}

type CacheUnit = { name: string; path: string; at: number; size: number; owner?: string; generation?: number; index?: boolean };

/** Stock and MO2 roots are lease namespaces, not eviction units. Raw members
 * stand alone. Keep the MO2 index until the ordinary LRU is exhausted; it is
 * shared across every member and is considerably more expensive to regenerate.
 * A native package or decoded tile includes every payload and its marker. */
function cacheUnits(root: string, name: string, generation: number): CacheUnit[] {
  const mo2 = name.startsWith("mo2-");
  const units: CacheUnit[] = [];
  const visit = (directory: string, prefix: string) => {
    for (const entry of readdirSync(directory, { withFileTypes: true })) {
      const relative = prefix + entry.name;
      if (relative === ".complete.json") continue;
      const path = join(directory, entry.name);
      const record = (at: number, size: number, index = false) => units.push({
        name: `${name}/${relative}`, path, at, size, owner: root, generation, index,
      });
      if (entry.isFile()) {
        const info = lstatSync(path);
        const index = mo2 && /^mo2-assets-index-[0-9a-f]{16}\.json\.gz$/.test(relative);
        record(index ? generation : info.mtimeMs, info.size, index);
      } else if (entry.isDirectory()) {
        const packageUnit = /^(?:classic-packages|starfield-v1\/[^/]+)\/[^/]+$/.test(relative);
        const tile = /^decoded-lod\/[^/]+\/[^/]+\/[^/]+$/.test(relative);
        if (packageUnit || tile) {
          const marker = join(path, tile ? "page.json" : "complete.json");
          record(lstatSync(existsSync(marker) ? marker : path).mtimeMs, directoryBytes(path));
        } else visit(path, `${relative}/`);
      }
    }
  };
  visit(root, "");
  return units;
}

/** Sweep confirmed orphans after an hour, then trim idle entries by last use. */
export function pruneFrozenCache(workRoot: string, liveSessionIds: Set<string> | undefined,
  { now = Date.now(), maxBytes = FROZEN_CACHE_MAX_BYTES }: { now?: number; maxBytes?: number } = {},
): string[] {
  const root = frozenCacheRoot(workRoot);
  if (!existsSync(root) || !lstatSync(root).isDirectory()) return [];
  const removed: string[] = [];
  const entries: CacheUnit[] = [];
  const access = (path: string) => {
    const marker = join(path, ".complete.json");
    return existsSync(marker) ? lstatSync(marker).mtimeMs : lstatSync(path).mtimeMs;
  };
  const drop = (name: string, path: string) => {
    rmSync(path, { recursive: true, force: true });
    removed.push(name);
  };
  for (const entry of readdirSync(root, { withFileTypes: true })) {
    const match = CACHE_ENTRY.exec(entry.name);
    const content = CONTENT_ENTRY.test(entry.name);
    if (!entry.isDirectory() || (!match && !content && !CDB_ENTRY.test(entry.name))) continue;
    const path = join(root, entry.name);
    try {
      const orphan = join(path, ".orphaned");
      const marked = existsSync(orphan);
      if (content && now - access(path) >= ORPHAN_GRACE_MS) {
        const release = tryLeaseCacheEntry(path);
        if (release) {
          try {
            if (now - access(path) >= ORPHAN_GRACE_MS) { drop(entry.name, path); continue; }
          } finally { release(); }
        }
      }
      if (match && liveSessionIds && (marked || !liveSessionIds.has(match[1]))) {
        const release = tryLeaseCacheEntry(path);
        if (release) {
          try {
            if (liveSessionIds.has(match[1])) rmSync(orphan, { force: true });
            else if (!existsSync(orphan)) writeFileSync(orphan, String(now), { flag: "wx" });
            else if (now - Number(readFileSync(orphan, "utf8")) >= ORPHAN_GRACE_MS) {
              drop(entry.name, path);
              continue;
            }
          } finally { release(); }
        }
      }
      if (content && (entry.name.startsWith("stock-") || entry.name.startsWith("mo2-"))) {
        for (const item of cacheUnits(path, entry.name, access(path))) entries.push(item);
      } else entries.push({ name: entry.name, path, at: access(path), size: directoryBytes(path) });
    } catch { /* raced another sweep, a writer, or a filesystem error */ }
  }
  let total = entries.reduce((sum, row) => sum + row.size, 0);
  // Publication and pruning take exactly the same lease, including across
  // processes. Recheck the namespace generation once it is ours. One claim
  // per namespace avoids creating two lock directories per archive member.
  const claims = new Map<string, (() => void) | undefined>();
  try {
    for (const entry of entries.sort((a, b) => Number(!!a.index) - Number(!!b.index)
      || a.at - b.at || a.name.localeCompare(b.name))) {
      if (total <= maxBytes) break;
      const owner = entry.owner ?? entry.path;
      if (!claims.has(owner)) claims.set(owner, tryLeaseCacheEntry(owner));
      if (!claims.get(owner)) continue;
      try {
        if (!lstatSync(owner).isDirectory() || access(owner) !== (entry.generation ?? entry.at)) continue;
        drop(entry.name, entry.path);
        total -= entry.size;
      } catch { /* retry next sweep */ }
    }
  } finally {
    for (const release of claims.values()) release?.();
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
  const { workRoot, game, session, nifs } = options;
  const key = frozenCacheKey(game, session, nifs);
  const legacyName = `${session.sessionId}-${key}`;
  if (!CACHE_ENTRY.test(legacyName)) throw new Error("Invalid xEdit cache session id");
  // Scope the index and immutable archive members to the MO2 profile, not to
  // a disposable sc_ work root. Re-resolve winners for every new scene.
  const name = session.launchMode === "mo2" ? `mo2-${frozenCacheKey(game, session, [])}`
    : stockArchiveSourceId(game, session) ? `snapshot-${key}` : legacyName;
  const shared = frozenCacheRoot(options.cacheRoot ?? workRoot);
  mkdirSync(shared, { recursive: true });
  if (!lstatSync(shared).isDirectory()) throw new Error("Frozen cache root must be an ordinary directory");
  const path = join(shared, name);
  const release = tryLeaseCacheEntry(path);
  // A parallel view can still render without waiting on or writing into the
  // first one's leased cache entry. Its own work root is already disposable.
  const cacheEntry = release ? path : join(workRoot, `private-${name}`);
  try {
    return { ...(await materializeInto(options, key, cacheEntry)), release: release ?? (() => {}) };
  } catch (error) {
    release?.();
    throw error;
  }
}

async function materializeInto(options: ResolveAssetsOptions, key: string, cacheEntry: string): Promise<Omit<FrozenRootResult, "release">> {
  const { python, assetsEngineSrc, workRoot, sessionKey, game, session, nifs } = options;
  const marker = join(cacheEntry, ".complete.json");
  const useRealInstance = session.launchMode === "mo2";
  if (!useRealInstance && existsSync(marker) && nifs.every((nif) => existsSync(join(cacheEntry, nif)))) {
    const now = new Date();
    utimesSync(marker, now, now);
    return { root: cacheEntry, cached: true, cacheEntry, report: "", stats: undefined, missing: [] };
  }
  const instanceDir = join(workRoot, `${sessionKey}-instance`);
  const root = useRealInstance ? join(workRoot, `${sessionKey}-frozen`) : cacheEntry;
  const pathsFile = join(workRoot, `${sessionKey}-frozen-paths.txt`);
  const reportPath = join(workRoot, `${sessionKey}-frozen-resolve.json`);
  if (useRealInstance && (!session.moRoot || !session.moProfile || !existsSync(join(session.moRoot, "ModOrganizer.ini")))) {
    throw new Error(`MO2 session ${session.sessionId} must publish its instance root and profile; refusing to render with Stock assets`);
  }
  if (!useRealInstance) {
    if (!session.dataPath) throw new Error(`session ${session.sessionId} has no Data directory to resolve assets from`);
    buildStockInstance({ instanceDir, game, dataPath: session.dataPath, pluginsFile: session.pluginsFile });
  }
  if (useRealInstance) {
    mkdirSync(cacheEntry, { recursive: true });
    if (!lstatSync(cacheEntry).isDirectory()) throw new Error("MO2 index must be an ordinary directory");
    mkdirSync(root);
  } else {
    rmSync(root, { recursive: true, force: true });
    mkdirSync(root, { recursive: true });
  }
  writeFileSync(pathsFile, `${nifs.join("\n")}\n`, { encoding: "utf8" });
  const shared = [
    "--paths-file", pathsFile,
    "--include-nif-textures",
    "--materialize", root,
    "--json-out", reportPath,
    "--cache-dir", useRealInstance ? cacheEntry : join(workRoot, "assets-cache"),
    ...(useRealInstance ? ["--scene-cache"] : []),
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
  const cached = useRealInstance && Number(stats?.archive_members_reused) > 0
    && stats?.archive_members_reused === stats?.from_archive;
  return { root, cached, cacheEntry, report: reportPath, stats, missing };
}

/** A base appearance belongs to one daemon generation, never the profile-wide
 * asset cache. Reuse the normal lease and orphan/byte-budget sweep. */
export function leaseActorCache(workRoot: string, session: XeditSessionRecord, game: ViewGame) {
  if ((game !== 'fallout4' && game !== 'skyrim-ng') || session.launchMode === 'stock-owned-edit'
      || !/^xs_[0-9a-f]+$/.test(session.sessionId) || !session.readySince) return undefined;
  const key = createHash('sha256').update(JSON.stringify([
    'actor.appearance/v1', game, session.daemonPid, session.readySince, session.dataPath,
    session.launchMode, session.moRoot, session.moProfile,
  ])).digest('hex').slice(0, 20);
  const parent = frozenCacheRoot(workRoot);
  mkdirSync(parent, { recursive: true });
  if (!lstatSync(parent).isDirectory()) return undefined;
  const root = join(parent, `${session.sessionId}-${key}`);
  const release = tryLeaseCacheEntry(root);
  if (!release) return undefined;
  try {
    mkdirSync(root, { recursive: true });
    if (!lstatSync(root).isDirectory()) throw new Error('Actor cache must be an ordinary directory');
    return { root, release };
  } catch (error) { release(); throw error; }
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
  winning?: boolean;
  actorCache?: string;
}): Promise<RosterResult> {
  const args = ["-B", options.script, "roster", "--game", options.game, "--xedit-pid", String(options.xeditPid)];
  for (const record of options.record ?? []) args.push("--record", record);
  if (options.cell) args.push("--cell", options.cell);
  if (options.winning) args.push("--winning");
  const result = await run(options.python, args, { ...process.env, PYTHONUTF8: "1",
    BGS_SCENE_ACTOR_CACHE: options.actorCache ?? "" }, options.timeoutMs ?? 300_000);
  if (result.code !== 0) {
    throw new Error(`roster failed (${result.code}): ${(result.stderr || result.stdout).slice(-400)}`);
  }
  const line = result.stdout.trim().split(/\r?\n/).filter((entry) => entry.startsWith("{")).pop();
  if (!line) throw new Error("roster printed no JSON line");
  const payload = JSON.parse(line) as RosterResult;
  if (!Array.isArray(payload.nifs)) throw new Error("roster output has no nifs list");
  return payload;
}
