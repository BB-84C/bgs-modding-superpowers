import { createHash } from "node:crypto";
import { readFileSync, statSync, realpathSync } from "node:fs";
import { win32 } from "node:path";
import type { LaunchOptions } from "./launch.js";

export type TargetOverrides = Partial<Pick<LaunchOptions, "launchMode" | "moRoot" | "launcherPath" | "gameMode" | "moProfile" | "dataPath" | "pluginsFile" | "iKnowWhatImDoing" | "starfieldRedPill">>;
const abs = (p: unknown): p is string => typeof p === "string" && /^[A-Z]:[\\/][^\x00-\x1f]+$/i.test(p);
const loc = (p: string) => win32.normalize(p).replace(/\\$/, "");
const same = (a: unknown, b: string) => abs(a) && loc(a).toLowerCase() === loc(b).toLowerCase();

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
  const pluginsFile = o.pluginsFile ?? (!explicit ? env.BGS_XEDIT_PLUGINS_FILE : undefined);
  const launcherPath = o.launcherPath ?? (!explicit ? env.BGS_XEDIT_LAUNCHER_PATH : undefined) ?? (moRoot ? win32.join(moRoot,"tools/xEdit/xEdit.exe") : undefined);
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
  if (!abs(clientScript) || !abs(launcherPath) || !gameMode || !abs(dataPath)) return { error:"Supply explicit gameMode, launcherPath and dataPath for the selected target; no target settings are inherited on an explicit launch." };
  if (pluginsFile !== undefined && !abs(pluginsFile)) return { error:"pluginsFile must be an absolute local path." };
  if (launchMode === "stock-read-only" && (!explicit || !pluginsFile || o.moRoot !== undefined || o.moProfile !== undefined || o.iKnowWhatImDoing || o.starfieldRedPill === true)) return { error:"Stock read-only requires an explicit Data, exe and roster; no MO2 root/profile, consent or save-unlock flags." };
  // In-memory editing needs its own explicit consent; it never inherits MO2 paths or save-unlock flags.
  if (launchMode === "stock-owned-edit" && (!explicit || !pluginsFile || o.moRoot !== undefined || o.moProfile !== undefined || !o.iKnowWhatImDoing || o.starfieldRedPill === true)) return { error:"Stock owned-edit requires an explicit Data, exe, roster and iKnowWhatImDoing:true; no MO2 root/profile or save-unlock flags." };
  if (launchMode === "mo2" && !abs(moRoot)) return { error:"Supply moRoot for the MO2 target." };
  return { launchMode, clientScript:loc(clientScript), launcherPath:loc(launcherPath), gameMode, moRoot, dataPath:loc(dataPath), pluginsFile:pluginsFile && loc(pluginsFile), moProfile:profile ?? "Default", iKnowWhatImDoing:o.iKnowWhatImDoing === true, starfieldRedPill:o.starfieldRedPill };
}

export interface StockApproval {
  client: string; executable: string; executableSha256: string; game: string; nativeMode: string;
  data: string; plugins: string; pluginsSha256: string; requiredFiles: string[]; stateDir: string; readyTimeoutSeconds: number; mutationConsent: boolean;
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
  if (!same(image,o.launcherPath) || !same(data,o.dataPath) || !same(plugins,o.pluginsFile) || win32.basename(data).toLowerCase() !== "data" || !roots.some(p => same(win32.dirname(data),canonical(p)))) throw new Error("Target executable or canonical Data is outside the trusted Stock scope.");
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
  return { executable:image, executableSha256:sha(readFileSync(image)), data, plugins, pluginsSha256:sha(list), nativeMode, game:o.gameMode, requiredFiles:active, client:o.clientScript, stateDir:canonical(scratch), readyTimeoutSeconds:secs, mutationConsent:o.launchMode === "stock-owned-edit" };
}
