/**
 * Path helpers — derive common paths from ToolContext.
 *
 * Per PLAN-PATCH P-F1: extracted as shared so all S4/S5 tools reuse.
 */
import { join } from "node:path";
import { readMoIni } from "./mo-ini.js";
import { requireBoundContext, diskProfileDir } from "./binding.js";
export async function resolveModMetaPath(modName, ctx) {
    const bound = requireBoundContext(ctx);
    const ini = await readMoIni(join(bound.config.mo2Root, "ModOrganizer.ini"));
    const modsDir = ini.settings.modDirectory ?? join(bound.config.mo2Root, "mods");
    return join(modsDir, modName, "meta.ini");
}
export async function resolveModsDir(ctx) {
    const bound = requireBoundContext(ctx);
    const ini = await readMoIni(join(bound.config.mo2Root, "ModOrganizer.ini"));
    return ini.settings.modDirectory ?? join(bound.config.mo2Root, "mods");
}
export async function resolveReadProfile(ctx, requested) {
    const root = requireBoundContext(ctx).config.mo2Root;
    const profile = typeof requested === "string" && requested.trim() ? requested : undefined;
    const snapshot = ctx.binding?.getSnapshot();
    if (!snapshot) {
        const fallback = profile ?? requireBoundContext(ctx).config.allowedProfiles[0] ?? "Default";
        return { profile: fallback, profileDir: join(root, "profiles", fallback) };
    }
    if (!profile && snapshot?.profile && snapshot.profileDir) {
        return { profile: snapshot.profile, profileDir: snapshot.profileDir };
    }
    const ini = await readMoIni(join(root, "ModOrganizer.ini"));
    const selected = profile ?? snapshot?.profile ?? ini.general.selectedProfile ?? requireBoundContext(ctx).config.allowedProfiles[0] ?? "Default";
    return { profile: selected, profileDir: diskProfileDir(root, ini, selected) };
}
export function resolveProfileDir(ctx, profile) {
    const bound = requireBoundContext(ctx);
    return join(bound.config.mo2Root, "profiles", profile ?? bound.config.allowedProfiles[0]);
}
