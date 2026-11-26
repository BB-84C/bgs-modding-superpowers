/**
 * mo2_assets_summary — T1 sidecar-backed counts.
 *
 * Delegates to the Python sidecar's `assets.summary` JSON-RPC method
 * (S1b sidecar wraps mo2_assets_engine).
 */
import { z } from "zod";
import { resolveReadProfile } from "../path-helpers.js";
import { registerTool } from "../tool-registry.js";
import { requireBoundContext } from "../binding.js";
const inputSchema = z.object({
    profile: z.string().optional(),
});
registerTool({
    name: "mo2_assets_summary",
    tier: "T1",
    description: "Summary counts (mod_count, enabled_mod_count, game) via Python sidecar (mo2_assets_engine).",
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
        const result = await bound.sidecar.call("assets.summary", { profile_dir: profileDir });
        return { ok: true, result, error: null };
    },
});
