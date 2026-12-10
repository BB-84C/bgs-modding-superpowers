/**
 * mo2_assets_materialize — T2: write the winning asset bytes for logical Data paths.
 *
 * Reads nothing from MO2 (no organizer required): the sidecar resolves each path
 * against the bound profile — loose files beat archive entries, archives follow
 * load order — and copies the winner under `target_dir` using the virtual Data
 * layout. The resulting directory can be handed to a renderer/exporter as its asset
 * root, which is how "the renderer sees the modded install" stops requiring a
 * hand-assembled frozen root.
 *
 * Plan lists what would be written (counts, bytes, missing paths) and writes
 * nothing; apply performs the resolution + copy and reports per-path provenance.
 */
import { z } from "zod";
import { readFile } from "node:fs/promises";
import { isAbsolute, resolve as resolvePath } from "node:path";
import { registerTool } from "../tool-registry.js";
import { routeToPlanApply, type PlanApplyHandler } from "../plan-apply.js";
import { resolveReadProfile } from "../path-helpers.js";
import { requireBoundContext } from "../binding.js";
import { logApplyEvent } from "../log-apply.js";

const inputSchema = z.discriminatedUnion("mode", [
  z.object({
    mode: z.literal("plan"),
    profile: z.string().optional(),
    /** Logical Data paths, e.g. "meshes/clutter/common/commontableround01.nif". */
    virtual_paths: z.array(z.string().min(1)).min(1).optional(),
    /** File with one logical path per line (roster rows are accepted by the engine). */
    paths_file: z.string().min(1).optional(),
    /** Directory that receives <logical path> files. Created if missing. */
    target_dir: z.string().min(1),
    /** Overwrite files that already exist in target_dir (default: keep them). */
    overwrite: z.boolean().default(false),
    /** Also resolve the DDS textures the resolved NIFs reference. */
    include_nif_textures: z.boolean().default(false),
    /** Enumerate every losing provider (slower: indexes more archives). */
    collect_losers: z.boolean().default(false),
  }),
  z.object({ mode: z.literal("apply"), plan_id: z.string().min(1), lease_token: z.string().min(1) }),
]);

interface ResolveSource {
  logical: string;
  winner: { kind: string; mod: string; archive?: string } | null;
  bytes?: number;
  conflict?: boolean;
}

interface ResolveResult {
  sources?: ResolveSource[];
  stats?: Record<string, number>;
  missing?: string[];
}

async function readPathsFromFile(pathsFile: string): Promise<string[]> {
  const text = await readFile(pathsFile, "utf8");
  const paths: string[] = [];
  for (const rawLine of text.split(/\r?\n/)) {
    const line = rawLine.trim();
    if (!line || line.startsWith("#")) continue;
    // Roster rows: "<id> <logical path possibly with spaces> <numbers...>".
    const tokens = line.split(/\s+/);
    const prefixes = ["meshes/", "meshes\\", "textures/", "textures\\", "sound/", "sound\\", "interface/", "interface\\"];
    const startIndex = tokens.findIndex((token) => prefixes.some((prefix) => token.toLowerCase().startsWith(prefix)));
    if (startIndex >= 0) {
      const suffixIndex = tokens.findIndex(
        (token, index) => index >= startIndex && /\.(nif|dds|kf|hkx|tga|bgsm|bgem|mat)$/i.test(token),
      );
      paths.push(suffixIndex >= 0 ? tokens.slice(startIndex, suffixIndex + 1).join(" ") : tokens[startIndex]);
      continue;
    }
    if (tokens.length === 1) paths.push(tokens[0]);
  }
  return paths;
}

function collectPaths(args: { virtual_paths?: string[]; paths_file?: string }): Promise<string[]> {
  if (args.virtual_paths?.length) return Promise.resolve(args.virtual_paths);
  if (args.paths_file) return readPathsFromFile(args.paths_file);
  return Promise.resolve([]);
}

function summarize(result: ResolveResult, targetDir: string): string {
  const stats = result.stats ?? {};
  const files = Number(stats.resolved ?? 0);
  const bytes = (result.sources ?? []).reduce((total, source) => total + (source.bytes ?? 0), 0);
  const missing = (result.missing ?? []).length;
  const overridden = Number(stats.overridden ?? 0);
  return (
    `materialize ${files} file(s) / ${(bytes / (1024 * 1024)).toFixed(1)} MB into ${targetDir}` +
    (overridden ? ` (${overridden} won over a lower-priority provider)` : "") +
    (missing ? `; ${missing} path(s) not provided by this profile` : "")
  );
}

const handler: PlanApplyHandler = {
  toolName: "mo2_assets_materialize",
  async buildPlan(args, ctx) {
    const bound = requireBoundContext(ctx);
    if (!bound.sidecar) throw new Error("sidecar_not_ready");
    const targetDir = args.target_dir as string;
    if (!isAbsolute(targetDir)) throw new Error("target_dir must be an absolute path");
    const paths = await collectPaths(args as { virtual_paths?: string[]; paths_file?: string });
    if (paths.length === 0) throw new Error("no paths given (virtual_paths or paths_file)");
    const { profileDir } = await resolveReadProfile(ctx, args.profile as string | undefined);
    const resolved = (await bound.sidecar.call("assets.resolve_paths", {
      profile_dir: profileDir,
      paths,
      collect_losers: (args.collect_losers as boolean | undefined) ?? false,
    })) as ResolveResult;
    const warnings: string[] = [];
    const missing = resolved.missing ?? [];
    if (missing.length) {
      warnings.push(`${missing.length} path(s) are not provided by this profile and will be skipped: ${missing.slice(0, 5).join(", ")}`);
    }
    return {
      diff: summarize(resolved, targetDir),
      affectedFiles: (resolved.sources ?? []).map((source) => resolvePath(targetDir, source.logical)),
      targets: [{ path: targetDir, kind: "directory" }],
      warnings,
    };
  },

  async applyMutation(plan, ctx) {
    const bound = requireBoundContext(ctx);
    if (!bound.sidecar) throw new Error("sidecar_not_ready");
    const targetDir = plan.args.target_dir as string;
    const paths = await collectPaths(plan.args as { virtual_paths?: string[]; paths_file?: string });
    const { profileDir } = await resolveReadProfile(ctx, plan.args.profile as string | undefined);
    const result = (await bound.sidecar.call("assets.materialize_paths", {
      profile_dir: profileDir,
      paths,
      target_dir: targetDir,
      overwrite: (plan.args.overwrite as boolean | undefined) ?? false,
      collect_losers: (plan.args.collect_losers as boolean | undefined) ?? false,
    })) as ResolveResult & { errors?: Array<{ logical: string; error: string }> };
    await logApplyEvent(
      handler.toolName,
      `materialized ${Number(result.stats?.materialized ?? 0)} asset(s) into ${targetDir}`,
      bound,
      plan.planId,
      (plan.args.profile as string | undefined) ?? "",
    );
    return {
      target_dir: targetDir,
      materialized_root: targetDir,
      stats: result.stats ?? {},
      missing: result.missing ?? [],
      errors: result.errors ?? [],
      sources: result.sources ?? [],
    };
  },
};

registerTool({
  name: "mo2_assets_materialize",
  tier: "T2",
  // Writes only into the caller-provided target directory; it never changes MO2
  // state (no modlist, meta.ini, plugin or profile writes), so a read-only ceiling
  // is sufficient - requiring metadata-editable blocked offline consumers.
  requiredCeiling: "read-only",
  description:
    "Write the winning asset bytes for logical Data paths (loose files and BSA/BA2 members, resolved by MO2 priority) into target_dir, laid out as a virtual Data root. Plan reports counts/bytes/missing; apply performs the copy. Offline: needs the profile on disk, not a running MO2.",
  inputSchema,
  handler: (args, ctx) => routeToPlanApply(handler, args, ctx, ctx.plans, ctx.snapshots) as Promise<unknown>,
});
