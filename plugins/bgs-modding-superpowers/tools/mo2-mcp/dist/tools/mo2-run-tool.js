/**
 * mo2_run_tool — T3 run a configured MO2 executable via VFS.
 *
 * Live path uses the broker's organizer.start_application and optional
 * organizer.wait_for_application calls. Offline fallback launches MO2's CLI
 * entrypoint with `run -e <title>` so the executable still runs through the
 * configured profile/VFS surface.
 */
import { spawn } from "node:child_process";
import { z } from "zod";
import { join } from "node:path";
import { classifyToolItem } from "../tool-item-warnings.js";
import { findStartedProcesses, splitArguments } from "../mo2-launch-evidence.js";
import { registerTool } from "../tool-registry.js";
import { routeToPlanApply } from "../plan-apply.js";
import { readMoIni } from "../mo-ini.js";
import { requireBoundContext } from "../binding.js";
import { logApplyEvent } from "../log-apply.js";
// BUG-10 fix (2026-06-17): executable title + plan_id + lease_token gain .min(1).
const inputSchema = z.discriminatedUnion("mode", [
    z.object({
        mode: z.literal("plan"),
        title: z.string().min(1),
        wait: z.boolean().default(false),
        profile: z.string().default("Default"),
    }),
    z.object({ mode: z.literal("apply"), plan_id: z.string().min(1), lease_token: z.string().min(1) }),
]);
/**
 * Decide what MO2 should actually start for a tool item.
 *
 * A `.bat`/`.cmd` tool item is the Classic SSEEdit shape: MO2 accepts it, returns a
 * handle, and spawns nothing useful. The wrapper's real program + arguments are
 * read out of the file and launched instead - the user's tool-item configuration is
 * never modified (their wrapper may exist for display/localisation reasons).
 */
function resolveLaunchTarget(title, binary, configuredArguments, classification) {
    const configuredArgs = splitArguments(configuredArguments);
    if (classification.kind === "batch_wrapper" && classification.wrapper_launch) {
        const wrapper = classification.wrapper_launch;
        const wrapperArgs = splitArguments(wrapper.arguments);
        const args = [...wrapperArgs, ...configuredArgs];
        return {
            displayBinary: wrapper.binary,
            binary: wrapper.binary,
            arguments: args,
            substitutedFromWrapper: true,
            imageNames: imageNamesFor(wrapper.binary, args),
            warnings: [
                `'${classification.binary}' is a batch wrapper: launching ${wrapper.binary.replace(/\//g, "\\")}${args.length ? ` ${args.join(" ")}` : ""} directly through MO2 VFS. The tool item configuration is left unchanged.`,
                ...classification.warnings.filter((warning) => /could not read a \.exe out of the wrapper/.test(warning)),
            ],
        };
    }
    // A normal tool item keeps the historical title launch: MO2 then applies the
    // item's own working directory / environment configuration.
    return {
        displayBinary: binary,
        binary: title,
        arguments: [],
        substitutedFromWrapper: false,
        imageNames: imageNamesFor(binary, configuredArgs),
        warnings: classification.warnings,
    };
}
function imageNamesFor(binary, args) {
    const names = new Set();
    const base = binary.replace(/\//g, "\\").split("\\").pop();
    if (base)
        names.add(base.toLowerCase());
    for (const arg of args) {
        if (/\.exe$/i.test(arg)) {
            const argBase = arg.replace(/\//g, "\\").split("\\").pop();
            if (argBase)
                names.add(argBase.toLowerCase());
        }
    }
    return [...names];
}
function _configuredTitles(titles) {
    return titles.length > 0 ? titles.join(", ") : "<none>";
}
function _numberHandle(result) {
    const handle = result?.handle;
    if (typeof handle !== "number") {
        throw new Error("start_application_missing_handle");
    }
    // A real usvfs HANDLE is a small integer. mobase reports launch failure as
    // INVALID_HANDLE_VALUE (-1); over JSON that becomes 2**64-1, which is not a
    // safe JS integer. Accepting it made a refused launch look applied (live
    // broker, 2026-12-09), so a non-safe or non-positive value is a failure.
    if (!Number.isSafeInteger(handle) || handle <= 0) {
        throw new Error(`start_application_invalid_handle: ${String(handle)}`);
    }
    return handle;
}
const handler = {
    toolName: "mo2_run_tool",
    async buildPlan(args, ctx) {
        const bound = requireBoundContext(ctx);
        const ini = await readMoIni(join(bound.config.mo2Root, "ModOrganizer.ini"));
        const exe = ini.customExecutables.find((entry) => entry.title === args.title);
        if (!exe) {
            throw new Error(`executable_not_found: ${String(args.title)} (configured: ${_configuredTitles(ini.customExecutables.map((entry) => entry.title))})`);
        }
        const classification = await classifyToolItem(String(args.title), exe.binary ?? "");
        const target = resolveLaunchTarget(String(args.title), exe.binary ?? "", exe.arguments ?? "", classification);
        const rendered = `${target.displayBinary}${target.arguments.length ? ` ${target.arguments.join(" ")}` : ""}`;
        const wrapperNote = target.substitutedFromWrapper
            ? ` (tool item binary is a batch wrapper; the real target above is launched instead - the MO2 tool item configuration is left untouched)`
            : "";
        return {
            diff: `Run ${rendered} via MO2 VFS (wait=${String(args.wait ?? false)})${wrapperNote}`,
            affectedFiles: [],
            targets: [],
            warnings: target.warnings,
        };
    },
    async applyMutation(plan, ctx) {
        const bound = requireBoundContext(ctx);
        const args = plan.args;
        const title = args.title;
        const wait = args.wait ?? false;
        const profile = args.profile ?? "Default";
        if (bound.pipeClient) {
            const ini = await readMoIni(join(bound.config.mo2Root, "ModOrganizer.ini"));
            const exe = ini.customExecutables.find((entry) => entry.title === title);
            if (!exe)
                throw new Error(`executable_not_found: ${title}`);
            const classification = await classifyToolItem(title, exe.binary ?? "");
            const target = resolveLaunchTarget(title, exe.binary ?? "", exe.arguments ?? "", classification);
            const launchStartedAt = Date.now();
            let usedFallbackToTitle = false;
            let started = await bound.pipeClient.call("organizer.start_application", {
                executable: target.binary,
                args: target.arguments,
                cwd: "",
                profile,
                forcedCustomOverwrite: "",
                ignoreCustomOverwrite: false,
            });
            let handle;
            try {
                if (!started.ok)
                    throw new Error(started.error?.message ?? "broker error");
                handle = _numberHandle(started.result);
            }
            catch (error) {
                // A substituted path may be refused by this MO2 build; the documented
                // fallback is the tool item itself (old behaviour), reported honestly.
                if (!target.substitutedFromWrapper)
                    throw error;
                usedFallbackToTitle = true;
                started = await bound.pipeClient.call("organizer.start_application", {
                    executable: title,
                    args: [],
                    cwd: "",
                    profile,
                    forcedCustomOverwrite: "",
                    ignoreCustomOverwrite: false,
                });
                if (!started.ok)
                    throw new Error(started.error?.message ?? "broker error");
                handle = _numberHandle(started.result);
            }
            const launchTarget = {
                binary: usedFallbackToTitle ? title : target.binary,
                arguments: usedFallbackToTitle ? [] : target.arguments,
                substituted_from_wrapper: target.substitutedFromWrapper && !usedFallbackToTitle,
            };
            if (wait) {
                const waited = await bound.pipeClient.call("organizer.wait_for_application", {
                    handle,
                    refresh: true,
                });
                if (!waited.ok)
                    throw new Error(waited.error?.message ?? "broker error");
                const waitResult = waited.result;
                await logApplyEvent(handler.toolName, `ran tool "${title}" wait=${wait}`, bound, plan.planId, profile);
                return {
                    handle,
                    exit_code: typeof waitResult?.exit_code === "number" ? waitResult.exit_code : null,
                    success: waitResult?.success === true,
                    launch_target: launchTarget,
                    warnings: target.warnings,
                };
            }
            // A handle is not proof of a launch (BUG-11, and the .bat wrapper case), so
            // look for processes that actually appeared.
            const evidence = await findStartedProcesses({
                root: bound.config.mo2Root,
                imageNames: launchTarget.substituted_from_wrapper ? target.imageNames : [],
                sinceMs: launchStartedAt - 2_000,
            });
            await logApplyEvent(handler.toolName, `ran tool "${title}" wait=${wait}`, bound, plan.planId, profile);
            return {
                handle,
                waiting: false,
                launch_target: launchTarget,
                launched: evidence.launched,
                launch_verified: evidence.launched.length > 0,
                ...(evidence.error ? { launch_evidence_error: evidence.error } : {}),
                ...(evidence.checked && evidence.launched.length === 0 && launchTarget.substituted_from_wrapper
                    ? {
                        hint: `MO2 accepted the launch of ${launchTarget.binary} but no matching process appeared within a few seconds; ` +
                            "check the wrapper's real target and arguments",
                    }
                    : {}),
                warnings: target.warnings,
            };
        }
        const child = spawn(join(bound.config.mo2Root, "ModOrganizer.exe"), ["-p", profile, "run", "-e", title], { detached: !wait, stdio: "ignore" });
        if (!wait) {
            child.unref();
            const ini = await readMoIni(join(bound.config.mo2Root, "ModOrganizer.ini"));
            const exe = ini.customExecutables.find((entry) => entry.title === title);
            const classification = exe
                ? await classifyToolItem(title, exe.binary ?? "")
                : { kind: "unknown", warnings: [] };
            await logApplyEvent(handler.toolName, `ran tool "${title}" wait=${wait}`, bound, plan.planId, profile);
            return {
                pid: child.pid,
                waiting: false,
                source: "offline_cli",
                warnings: classification.warnings,
                ...(classification.kind === "batch_wrapper"
                    ? { hint: "MO2 is offline here; the batch-wrapper substitution needs the live broker (organizer.start_application)" }
                    : {}),
            };
        }
        const exitCode = await new Promise((resolve) => {
            child.on("exit", (code) => resolve(code ?? -1));
        });
        await logApplyEvent(handler.toolName, `ran tool "${title}" wait=${wait}`, bound, plan.planId, profile);
        return { exit_code: exitCode, source: "offline_cli" };
    },
};
registerTool({
    name: "mo2_run_tool",
    tier: "T3",
    description: "Run a configured customExecutable via MO2 VFS. Live: organizer.start_application. Offline: ModOrganizer run -e.",
    inputSchema,
    handler: (args, ctx) => routeToPlanApply(handler, args, ctx, ctx.plans, ctx.snapshots),
});
