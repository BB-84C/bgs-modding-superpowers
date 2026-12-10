/**
 * mo2_list_executables — T1 read ModOrganizer.ini customExecutables.
 *
 * Returns the array of {title, binary, arguments, workingDirectory, ...} as
 * parsed by readMoIni().
 */
import { z } from "zod";
import { join } from "node:path";
import { registerTool } from "../tool-registry.js";
import { readMoIni } from "../mo-ini.js";
import { classifyToolItem } from "../tool-item-warnings.js";
import { requireBoundContext } from "../binding.js";
const inputSchema = z.object({});
registerTool({
    name: "mo2_list_executables",
    tier: "T1",
    description: "List configured customExecutables from ModOrganizer.ini (title, binary, arguments, workingDirectory, steamAppID, ownicon, hide, ...).",
    inputSchema,
    handler: async (_args, ctx) => {
        const bound = requireBoundContext(ctx);
        const ini = await readMoIni(join(bound.config.mo2Root, "ModOrganizer.ini"));
        // Annotate each item: a batch wrapper returns a valid handle from
        // start_application without spawning anything, so the caller has to see that
        // before it plans a launch (this view is T1, visible at any ceiling).
        const executables = await Promise.all(ini.customExecutables.map(async (item) => {
            const classification = await classifyToolItem(item.title, item.binary ?? "");
            return {
                ...item,
                binary_kind: classification.kind,
                binary_exists: classification.exists,
                wrapper_launch: classification.wrapper_launch,
                warnings: classification.warnings,
            };
        }));
        const warnings = executables.flatMap((item) => item.warnings.map((w) => `${item.title}: ${w}`));
        return {
            ok: true,
            result: {
                executables,
                count: executables.length,
                wrapper_items: executables.filter((item) => item.binary_kind === "batch_wrapper").map((item) => item.title),
                missing_items: executables.filter((item) => item.binary_kind === "missing").map((item) => item.title),
                warnings,
            },
            error: null,
        };
    },
});
