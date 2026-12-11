/** T3: cold-restart through the shared canonical desktop profile transaction. */
import { execFile } from "node:child_process";
import { existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { promisify } from "node:util";
import { z } from "zod";
import { PipeClient } from "../pipe-client.js";
import { routeToPlanApply } from "../plan-apply.js";
import { resolveProfileDir } from "../path-helpers.js";
import { registerTool } from "../tool-registry.js";
import { requireBoundContext } from "../binding.js";
import { logApplyEvent } from "../log-apply.js";
const inputSchema = z.discriminatedUnion("mode", [
    z.object({ mode: z.literal("plan"), new_profile: z.string().min(1), restore_on_exit: z.boolean().default(true) }),
    z.object({ mode: z.literal("apply"), plan_id: z.string().min(1), lease_token: z.string().min(1) }),
]);
const profileLauncher = fileURLToPath(new URL("../../../mo2-vfs-launcher/mo2-profile-launch.ps1", import.meta.url));
const invoke = promisify(execFile);
async function runProfileLauncher(args) {
    const options = { encoding: "utf8", windowsHide: true, timeout: 210_000, maxBuffer: 1024 * 1024 };
    let output;
    try {
        output = (await invoke("pwsh", ["-NoProfile", "-NonInteractive", "-File", profileLauncher, ...args], options)).stdout;
    }
    catch (error) {
        const detail = error;
        if (!detail.stdout)
            throw new Error(`Canonical MO2 launcher failed: ${detail.stderr || detail.message}`);
        output = detail.stdout;
    }
    return JSON.parse(output);
}
const handler = {
    toolName: "mo2_switch_profile",
    async buildPlan(args, ctx) {
        const bound = requireBoundContext(ctx);
        const profile = args.new_profile;
        if (!bound.config.allowedProfiles.includes(profile))
            throw new Error(`profile_not_allowed: ${profile}`);
        if (!existsSync(resolveProfileDir(ctx, profile)))
            throw new Error(`profile_not_found: ${profile}`);
        const restore = args.restore_on_exit !== false;
        return {
            diff: `Cold-restart MO2 into ${profile} using the host desktop shortcut; change only ModOrganizer.ini selected_profile; ${restore ? "restore the previous value after exit" : "keep the new value if startup succeeds"}.`,
            // The supervisor does a field-scoped restore of the current bytes. Do not
            // put a whole live INI in the generic rollback surface.
            affectedFiles: [], targets: [],
        };
    },
    async applyMutation(plan, ctx) {
        const bound = requireBoundContext(ctx);
        const profile = plan.args.new_profile;
        const restore = plan.args.restore_on_exit !== false;
        if (!bound.config.allowedProfiles.includes(profile))
            throw new Error(`profile_not_allowed: ${profile}`);
        const profileDir = resolveProfileDir(ctx, profile);
        if (!existsSync(profileDir))
            throw new Error(`profile_not_found: ${profile}`);
        const result = await runProfileLauncher(["-Action", "Switch", "-Mo2Root", bound.mo2Root,
            "-Profile", profile, "-Restore", restore ? "yes" : "no"]);
        if (!result.ok || !result.pid || !result.leaseToken) {
            throw new Error(`mo2_profile_start_failed: ${result.error ?? "missing launch identity"}; restore=${result.restoration ?? "not_started"}; slot=${result.slotHolder ?? "none"}`);
        }
        const client = new PipeClient();
        try {
            // Endpoint publication and window readiness are independent. Use the
            // launch PID when connecting, then attest the actual organizer profile.
            const deadline = Date.now() + 15_000;
            for (;;) {
                try {
                    await client.discoverAndConnect(bound.mo2Root, 1500, { expectedPid: result.pid });
                    break;
                }
                catch (error) {
                    if (Date.now() >= deadline)
                        throw error;
                    await new Promise((done) => setTimeout(done, 250));
                }
            }
            const active = await client.call("profile.active", {}, 3000);
            if (!active.ok || active.result?.name !== profile) {
                throw new Error(`broker did not attest requested MO2 profile ${profile}`);
            }
            if (bound.sidecar)
                await bound.sidecar.call("world.invalidate", { profile_dir: profileDir });
            if (!restore) {
                const commit = await runProfileLauncher(["-Action", "Commit", "-Token", result.leaseToken]);
                if (!commit.ok)
                    throw new Error(commit.error ?? "could not commit MO2 profile selection");
            }
            bound.pipeClient?.close();
            bound.pipeClient = client;
            await logApplyEvent(handler.toolName, `switched profile "${result.previousProfile ?? ""}" → "${profile}"`, bound, plan.planId, profile);
            return { new_profile: profile, old_profile: result.previousProfile, new_pipe: client.connectedEndpoint(),
                mo2_pid: result.pid, slot_holder: result.slotHolder, restore_on_exit: restore, launch_state: result.launch?.state };
        }
        catch (error) {
            client.close();
            const rollback = await runProfileLauncher(["-Action", "Abort", "-Token", result.leaseToken]).catch((cause) => ({ restoration: `unconfirmed: ${String(cause)}` }));
            throw new Error(`${String(error)}; selected_profile recovery: ${rollback.restoration ?? "unconfirmed"}`);
        }
    },
};
registerTool({
    name: "mo2_switch_profile",
    tier: "T3",
    description: "Cold-restart through the host MO2 desktop shortcut and attest the new live profile. Default: restore only selected_profile after MO2 exits; set restore_on_exit:false when planning to keep the new selection. Refuses profiles outside allowedProfiles and an occupied MO2 slot.",
    inputSchema,
    handler: (args, ctx) => routeToPlanApply(handler, args, ctx, ctx.plans, ctx.snapshots),
});
