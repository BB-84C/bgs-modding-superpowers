import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, statSync, realpathSync, writeFileSync } from "node:fs";
import { win32 } from "node:path";
import type { LaunchOptions } from "./launch.js";

export type TargetOverrides = Partial<Pick<LaunchOptions, "launchMode" | "moRoot" | "launcherPath" | "gameMode" | "moProfile" | "dataPath" | "pluginsFile" | "iKnowWhatImDoing" | "starfieldRedPill" | "buildRefs">>;
const abs = (p: unknown): p is string => typeof p === "string" && /^[A-Z]:[\\/][^\x00-\x1f]+$/i.test(p);
const loc = (p: string) => win32.normalize(p).replace(/\\$/, "");
const same = (a: unknown, b: string) => abs(a) && loc(a).toLowerCase() === loc(b).toLowerCase();

/** Official masters and DLC per game, in load order. Used to build a roster when the
 * caller does not pass `pluginsFile`; a stock route needs a roster, but making the
 * caller hand-write one was the single most common launch failure. */
const OFFICIAL_PLUGINS: Record<string, string[]> = {
  skyrimse: ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"],
  skyrim: ["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm"],
  fallout4: ["Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCworkshop02.esm", "DLCworkshop03.esm", "DLCNukaWorld.esm"],
  starfield: ["Starfield.esm"],
};

/**
 * Write (once) and return a plugins.txt listing the official masters/DLC that actually
 * exist in `dataPath`. The file is kept beside the Stock state directory so repeated
 * launches reuse the same roster.
 */
function officialRosterFile(gameMode: string, dataPath: string, scratch: string | undefined): string | { error: string } {
  const candidates = OFFICIAL_PLUGINS[gameMode.trim().toLowerCase()];
  if (!candidates) return { error: `Cannot synthesize a roster for gameMode "${gameMode}"; pass pluginsFile explicitly.` };
  const present = candidates.filter(name => existsSync(win32.join(dataPath, name)));
  if (present.length === 0) return { error: `No official plugin of "${gameMode}" exists under ${dataPath}; pass pluginsFile explicitly.` };
  if (!scratch || !abs(scratch)) return { error: "No pluginsFile was passed and no BGS_XEDIT_STOCK_STATE_DIR is configured to generate one; pass pluginsFile explicitly." };
  const dir = win32.join(scratch, "generated-rosters");
  mkdirSync(dir, { recursive: true });
  const key = createHash("sha256").update(`${gameMode}\n${dataPath}`.toLowerCase()).digest("hex").slice(0, 12);
  const file = win32.join(dir, `${gameMode.toLowerCase()}-${key}.txt`);
  writeFileSync(file, present.map(name => `*${name}`).join("\r\n") + "\r\n", "utf8");
  return file;
}

export function resolveSelection(o: TargetOverrides, env: NodeJS.ProcessEnv, defaultClient: string): LaunchOptions | { error: string } {
  const launchMode = o.launchMode ?? "mo2";
  if (launchMode !== "mo2" && launchMode !== "stock-read-only" && launchMode !== "stock-owned-edit") return { error: "Unknown launchMode." };
  const clientScript = env.BGS_XEDIT_CLIENT_SCRIPT ?? defaultClient;
  const explicit = [o.moRoot, o.gameMode, o.launcherPath, o.dataPath, o.pluginsFile, o.moProfile].some(x => x !== undefined);
  if (!explicit && env.BGS_XEDIT_REQUIRE_EXPLICIT_TARGET === "1") return { error:"This host requires an explicit xEdit target. Call xedit_start with the complete target." };
  // Never complete an explicit new target using the previous instance's paths.
  const gameMode = o.gameMode ?? (!explicit ? env.BGS_XEDIT_GAME_MODE : undefined);
  const moRoot = o.moRoot ?? (!explicit ? env.BGS_MO2_ROOT : undefined);
  let dataPath = o.dataPath ?? (!explicit ? env.BGS_XEDIT_DATA_PATH : undefined);
  const stock = launchMode !== "mo2";
  // Stock routes default to the host's trusted xEdit runtime; the caller only names a
  // different executable when it deliberately wants one.
  const launcherPath = o.launcherPath
    ?? (stock ? env.BGS_XEDIT_STOCK_EXECUTABLE : undefined)
    ?? (!explicit ? env.BGS_XEDIT_LAUNCHER_PATH : undefined)
    ?? (moRoot ? win32.join(moRoot,"tools/xEdit/xEdit.exe") : undefined);
  let pluginsFile = o.pluginsFile ?? (!explicit ? env.BGS_XEDIT_PLUGINS_FILE : undefined);
  let generatedRoster: string | undefined;
  let profile = o.moProfile ?? (!explicit ? env.BGS_MO2_PROFILE : undefined);
  if (launchMode === "mo2" && abs(moRoot) && (!dataPath || !profile)) {
    try {
      const ini = readFileSync(win32.join(moRoot,"ModOrganizer.ini"),"utf8");
      const field = (key: string) => { const s = new RegExp(`^${key}=(.*)$`,"im").exec(ini)?.[1]?.trim(); return s?.startsWith("@ByteArray(") && s.endsWith(")") ? s.slice(11,-1).replace(/\\\\/g,"\\") : s; };
      const gamePath = field("gamePath");
      if (!dataPath && abs(gamePath)) dataPath = win32.join(gamePath,"Data");
      profile ??= field("selected_profile");
    } catch { /* With no readable INI, caller must specify Data. */ }
  }
  // Name the field that is actually missing; a launch is retried for a reason.
  if (!abs(clientScript)) return { error:"No xEdit client script: pass the target's client script or configure BGS_XEDIT_CLIENT_SCRIPT." };
  if (!gameMode) return { error:"No gameMode: pass gameMode (SkyrimSE, Fallout4, Starfield)." };
  if (!abs(dataPath)) return { error:`No dataPath: pass dataPath, the game's Data directory (${gameMode}).` };
  if (!abs(launcherPath)) return { error:"No xEdit executable: pass launcherPath or configure BGS_XEDIT_STOCK_EXECUTABLE for this host." };
  if (stock && pluginsFile === undefined) {
    const roster = officialRosterFile(gameMode, loc(dataPath), env.BGS_XEDIT_STOCK_STATE_DIR);
    if (typeof roster !== "string") return roster;
    pluginsFile = roster;
    generatedRoster = roster;
  }
  if (pluginsFile !== undefined && !abs(pluginsFile)) return { error:"pluginsFile must be an absolute local path." };
  if (launchMode === "stock-read-only" && (!explicit || !pluginsFile || o.moRoot !== undefined || o.moProfile !== undefined || o.iKnowWhatImDoing || o.starfieldRedPill === true)) return { error:"Stock read-only requires an explicit Data, exe and roster; no MO2 root/profile, consent or save-unlock flags." };
  // In-memory editing needs its own explicit consent; it never inherits MO2 paths or save-unlock flags.
  if (launchMode === "stock-owned-edit" && (!explicit || !pluginsFile || o.moRoot !== undefined || o.moProfile !== undefined || !o.iKnowWhatImDoing || o.starfieldRedPill === true)) return { error:"Stock owned-edit requires an explicit Data, exe, roster and iKnowWhatImDoing:true; no MO2 root/profile or save-unlock flags." };
  if (launchMode === "mo2" && !abs(moRoot)) return { error:"Supply moRoot for the MO2 target." };
  void generatedRoster;
  return { launchMode, clientScript:loc(clientScript), launcherPath:loc(launcherPath), gameMode, moRoot, dataPath:loc(dataPath), pluginsFile:pluginsFile && loc(pluginsFile), moProfile:profile ?? "Default", iKnowWhatImDoing:o.iKnowWhatImDoing === true, starfieldRedPill:o.starfieldRedPill, buildRefs:o.buildRefs === true };
}

export interface StockApproval {
  client: string; executable: string; executableSha256: string; game: string; nativeMode: string;
  data: string; plugins: string; pluginsSha256: string; requiredFiles: string[]; stateDir: string; readyTimeoutSeconds: number; mutationConsent: boolean;
  /** Opt-in xEdit `-buildrefs`; without it `records.referenced_by` refuses. */
  buildRefs: boolean;
}

/** One trusted executable and physical root scope per host, not an approval per roster.
 * Freeze the actual caller-selected roster for launch; do not trust a stale env profile. */
export function resolveStockApproval(o: LaunchOptions, env: NodeJS.ProcessEnv): StockApproval {
  const exe = env.BGS_XEDIT_STOCK_EXECUTABLE;
  const scratch = env.BGS_XEDIT_STOCK_STATE_DIR;
  const roots: unknown = JSON.parse(env.BGS_XEDIT_ALLOWED_STOCK_ROOTS ?? "[]");
  const canonical = (p: string) => loc(realpathSync(p));
  if (!abs(exe) || !abs(scratch) || !statSync(scratch).isDirectory() || !o.dataPath || !o.pluginsFile || !Array.isArray(roots) || !roots.length || !roots.every(abs)) throw new Error("Host must configure trusted Stock executable, permitted physical game roots and stable private state directory.");
  const image = canonical(exe);
  const data = canonical(o.dataPath);
  const plugins = canonical(o.pluginsFile);
  const allowedRoots = roots.map(p => {
    if (!existsSync(p)) throw new Error(`Configured allowed Stock root does not exist: ${loc(p)}`);
    return canonical(p);
  });
  const listedRoots = allowedRoots.map(p => loc(p)).join(", ");
  // Name the check that failed and list the roots: "outside the trusted scope" alone
  // gave a user nothing to correct, and Windows compares these paths case-insensitively.
  if (!same(image,o.launcherPath)) throw new Error(`Stock executable resolves to ${image}, which differs from the requested launcherPath ${loc(o.launcherPath)}.`);
  if (!same(data,o.dataPath)) throw new Error(`Stock Data resolves to ${data}, which differs from the requested dataPath ${loc(o.dataPath)}.`);
  if (!same(plugins,o.pluginsFile)) throw new Error(`Stock plugins list resolves to ${plugins}, which differs from the requested pluginsFile ${loc(o.pluginsFile)}.`);
  if (win32.basename(data).toLowerCase() !== "data") throw new Error(`Stock Data directory must be named "Data"; got "${win32.basename(data)}".`);
  if (!allowedRoots.some(p => same(win32.dirname(data),p))) throw new Error(`Data parent "${win32.dirname(data)}" is not one of the host's allowed Stock roots: ${listedRoots}. Paths compare case-insensitively, so check the drive letter and folder spelling against that list.`);
  // Mirrors xedit-client.common.ps1's supported game mode spellings, not a target allowlist.
  const nativeModes: Record<string,string> = {fallout4:"gmFO4",skyrim:"gmTES5",skyrimse:"gmSSE",starfield:"gmSF1"};
  const nativeMode = nativeModes[o.gameMode.toLowerCase()];
  if (!nativeMode) throw new Error("This Stock launcher does not know the native mode token for the selected game.");
  const sha = (b: Buffer) => createHash("sha256").update(b).digest("hex");
  const list = readFileSync(plugins);
  if (list.length > 1024*1024) throw new Error("Stock plugins list exceeds the admission limit.");
  const active = list.toString("utf8").replace(/^\uFEFF/, "").split(/\r?\n/).filter(l=>l.startsWith("*")).map(l=>l.slice(1));
  if (!active.length || !active.every(v=>/^[^\\/:\x00-\x1f]+\.(?:esm|esl|esp)$/i.test(v) && statSync(win32.join(data,v)).isFile()) || new Set(active.map(v=>v.toLowerCase())).size!==active.length) throw new Error("Stock plugins list does not identify distinct physical plugin files.");
  const secs = Number(env.BGS_XEDIT_READY_TIMEOUT_SECONDS ?? 900);
  if (!Number.isInteger(secs) || secs < 1 || secs > 900) throw new Error("Readiness timeout must be 1–900 seconds.");
  return { executable:image, executableSha256:sha(readFileSync(image)), data, plugins, pluginsSha256:sha(list), nativeMode, game:o.gameMode, requiredFiles:active, client:o.clientScript, stateDir:canonical(scratch), readyTimeoutSeconds:secs, mutationConsent:o.launchMode === "stock-owned-edit", buildRefs:o.buildRefs === true };
}
