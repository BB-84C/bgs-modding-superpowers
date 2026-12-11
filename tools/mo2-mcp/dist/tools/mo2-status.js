/**
 * mo2_status — T1 read tool.
 *
 * Reports MO2 instance state: paths, game, profile, 7-signal detection result,
 * counts, MCP permission ceiling, sidecar + broker connection state.
 */
import { z } from "zod";
import { join } from "node:path";
import { registerTool } from "../tool-registry.js";
import { detectMo2Running } from "../detection.js";
import { readProfile } from "../profile-reader.js";
import { readMoIni } from "../mo-ini.js";
import { requireBoundContext, bindingSnapshot, diskProfileDir } from "../binding.js";
import { resolveGameKey } from "../mo-ini.js";
import { readDialogEvents, readStartupDiagnostics, watcherLiveness, } from "../mo2-dialog-state.js";
const inputSchema = z.object({ profile: z.string().optional() });
function nonEmpty(value) {
    return typeof value === "string" && value.trim() ? value.trim() : undefined;
}
function resolveActiveProfile(args, ctx, ini) {
    const bound = requireBoundContext(ctx);
    return (nonEmpty(args.profile) ??
        nonEmpty(ctx.binding?.getSnapshot().profile) ??
        nonEmpty(ini.general.selectedProfile) ??
        nonEmpty(bound.config.allowedProfiles[0]) ??
        null);
}
registerTool({
    name: "mo2_status",
    tier: "T1",
    description: "Report MO2 instance state: paths, game, active profile, MO2-running detection (3-tier ladder), mod/plugin counts, MCP permission ceiling, broker+sidecar connectivity.",
    inputSchema,
    handler: async (args, ctx) => {
        if (bindingSnapshot(ctx).state !== "bound") {
            return {
                ok: true,
                bound: false,
                snapshot: bindingSnapshot(ctx),
                hint: "call mo2_session({ mo2Root }) to bind",
            };
        }
        const bound = requireBoundContext(ctx);
        const ini = await readMoIni(join(bound.config.mo2Root, "ModOrganizer.ini"));
        // A bound profile is a disk selection, not proof of the organizer's live
        // profile after a restart. An explicit profile still selects a disk view.
        let liveProfile;
        if (!nonEmpty(args.profile) && bound.pipeClient?.isConnected()) {
            try {
                const live = await bound.pipeClient.call("profile.active", {}, 2000);
                if (live.ok)
                    liveProfile = nonEmpty(live.result?.name);
            }
            catch { /* Broker absent or stale; fall back to the offline view. */ }
        }
        const profileName = liveProfile ?? resolveActiveProfile(args, ctx, ini);
        if (!profileName) {
            return {
                ok: false,
                result: null,
                error: {
                    code: "no_profile_available",
                    message: "No profile from args.profile, current binding, ModOrganizer.ini selected_profile, or allowed_profiles[0]",
                },
            };
        }
        const profileDir = diskProfileDir(bound.config.mo2Root, ini, profileName);
        const detection = await detectMo2Running({
            mo2Root: bound.config.mo2Root,
            profileDir,
        });
        let profile;
        try {
            profile = await readProfile(profileDir);
        }
        catch (e) {
            const message = e instanceof Error ? e.message : String(e);
            return {
                ok: false,
                result: null,
                error: { code: "profile_not_found", message: `${profileName}: ${message}` },
            };
        }
        // Startup diagnostics: the machine-level watchdog owns the live view of MO2
        // (dialogs + the E/W lines of the current run), so these fields are read
        // from its snapshot instead of probing a second time. Every read is
        // best-effort: a missing/absent watchdog must never break mo2_status.
        const [diagnostics, dialogEvents, watcher] = await Promise.all([
            readStartupDiagnostics(bound.config.mo2Root).catch((e) => ({
                startupErrors: {
                    available: false,
                    source: "unavailable",
                    probe_used: false,
                    mo2_running: false,
                    pid: null,
                    instance: null,
                    main_window_visible: false,
                    state: null,
                    window_start_utc: null,
                    log_path: null,
                    snapshot_age_seconds: null,
                    error_count: 0,
                    warning_count: 0,
                    records: [],
                    hint: `startup diagnostics unavailable: ${e instanceof Error ? e.message : String(e)}`,
                },
                blockingDialogs: {
                    available: false,
                    probe_used: false,
                    dialogs: [],
                    main_window_visible: false,
                    main_window_title: null,
                    state: null,
                    snapshot_age_seconds: null,
                    hint: "startup diagnostics unavailable",
                },
            })),
            readDialogEvents(bound.config.mo2Root, 10).catch(() => []),
            watcherLiveness().catch(() => ({
                running: false,
                lastSnapshotAgeSeconds: null,
                lastEventAgeSeconds: null,
                stateDir: "",
                hint: "watcher liveness unavailable",
            })),
        ]);
        const { startupErrors, blockingDialogs } = diagnostics;
        return {
            ok: true,
            result: {
                mo2_root: bound.config.mo2Root,
                game: resolveGameKey(ini.general),
                game_name: ini.general.gameName,
                game_path: ini.general.gamePath,
                profile: profile.name ?? profileName,
                permission_ceiling: bound.config.permissionCeiling,
                deny_patterns: bound.config.deny.length,
                detection: {
                    process_running: detection.processRunning,
                    shared_memory_present: detection.sharedMemoryPresent,
                    profile_lock_held: detection.profileLockHeld,
                    mo2_pid: detection.pid,
                    online: detection.online,
                },
                counts: {
                    mods_total: profile.mods.length,
                    mods_enabled: profile.mods.filter((m) => m.enabled).length,
                    plugins_total: profile.plugins.length,
                    plugins_enabled: profile.plugins.filter((p) => p.enabled).length,
                },
                // A dialog that needs a human decision blocks MO2 exactly like a crash:
                // report it at the top level so a caller cannot miss it while waiting for
                // the broker/sidecar to come up.
                blocked_by_dialog: blockingDialogs.dialogs.length > 0,
                blockingDialogs: blockingDialogs.dialogs,
                blockingDialogsState: {
                    available: blockingDialogs.available,
                    state: blockingDialogs.state,
                    main_window_visible: blockingDialogs.main_window_visible,
                    main_window_title: blockingDialogs.main_window_title,
                    snapshot_age_seconds: blockingDialogs.snapshot_age_seconds,
                    ...(blockingDialogs.hint ? { hint: blockingDialogs.hint } : {}),
                },
                startupErrors,
                dialogEvents,
                startupWatcher: watcher,
                broker_connected: detection.online && !!bound.pipeClient?.isConnected(),
                sidecar_ready: !!bound.sidecar,
            },
            error: null,
        };
    },
});
