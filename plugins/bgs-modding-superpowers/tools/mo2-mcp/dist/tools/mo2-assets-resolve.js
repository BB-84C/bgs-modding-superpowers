/**
 * mo2_assets_resolve — T1 resolution of virtual Data paths via sidecar.
 *
 * Two coverage modes, both reading only the instance's profile/modlist/plugins and
 * (when asked) the archives themselves; no MO2 process is required:
 *
 *   default            projected loose files only ("which enabled mod's file wins").
 *                      Fast, and all the old single-path contract guaranteed.
 *   include_archives   the full engine answer: loose files beat archive entries, and
 *                      archives are ranked by load order (profile INI lists first,
 *                      then archives attached to enabled plugins, later wins). The
 *                      winner then names the mod, the archive and the entry inside
 *                      it — which is what a scene exporter needs to serve bytes.
 */
import { z } from "zod";
import { resolveReadProfile } from "../path-helpers.js";
import { registerTool } from "../tool-registry.js";
import { requireBoundContext } from "../binding.js";
// Both resolver modes can index an entire profile on the first request. Reserve
// headroom for dispatch and delivery under the host's 240 s tool deadline.
const RESOLVE_TIMEOUT_MS = 210_000;
const inputSchema = z
    .object({
    profile: z.string().optional(),
    virtual_path: z.string().min(1).optional(),
    virtual_paths: z.array(z.string().min(1)).min(1).optional(),
    /** Resolve archive members too (loose-vs-archive + archive load order). */
    include_archives: z.boolean().default(false),
    /** Enumerate every losing provider, not just the winner (slower: indexes more). */
    collect_losers: z.boolean().default(false),
})
    .refine((value) => Boolean(value.virtual_path) || Boolean(value.virtual_paths?.length), {
    message: "pass virtual_path or virtual_paths",
});
registerTool({
    name: "mo2_assets_resolve",
    tier: "T1",
    description: "Resolve a virtual path (e.g. 'Data/textures/foo.dds') — or a list of them — to the winning mod and provider chain. With include_archives=true the answer also covers BSA/BA2 members (which mod, which archive, which entry) using MO2 priority and archive load order. Offline: reads modlist/plugins/ini only.",
    inputSchema,
    handler: async (args, ctx) => {
        const bound = requireBoundContext(ctx);
        if (!bound.sidecar) {
            return {
                ok: false,
                error: { code: "sidecar_not_ready", message: "Python sidecar not available" },
            };
        }
        const { profileDir } = await resolveReadProfile(ctx, args.profile);
        if (args.include_archives) {
            const paths = args.virtual_paths ?? (args.virtual_path ? [args.virtual_path] : []);
            const result = await bound.sidecar.call("assets.resolve_paths", {
                profile_dir: profileDir,
                paths,
                collect_losers: args.collect_losers,
            }, RESOLVE_TIMEOUT_MS);
            return {
                ok: true,
                result: { ...(result ?? {}) },
                error: null,
            };
        }
        if (args.virtual_paths) {
            return {
                ok: false,
                error: {
                    code: "invalid_arguments",
                    message: "virtual_paths needs include_archives=true; the loose-only mode resolves one path at a time",
                },
            };
        }
        if (!args.virtual_path) {
            return {
                ok: false,
                error: { code: "invalid_arguments", message: "pass virtual_path" },
            };
        }
        const result = await bound.sidecar.call("assets.resolve_file", {
            profile_dir: profileDir,
            virtual_path: args.virtual_path,
        }, RESOLVE_TIMEOUT_MS);
        return { ok: true, result, error: null };
    },
});
