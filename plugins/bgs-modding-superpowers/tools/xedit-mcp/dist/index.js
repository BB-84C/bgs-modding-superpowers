import { Server } from "@modelcontextprotocol/sdk/server/index.js";
import { StdioServerTransport } from "@modelcontextprotocol/sdk/server/stdio.js";
import { CallToolRequestSchema, ListToolsRequestSchema } from "@modelcontextprotocol/sdk/types.js";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { pathToFileURL } from "node:url";
import { createAuditLogger } from "./audit.js";
import { SessionTable, sessionRefusalSummary, withSessionSelector } from "./session-table.js";
import { adoptOrphanedOwnedSessions } from "./adoption.js";
import { reclaimOrphanedOwnedDaemons, sweepStaleXeditSessions } from "./reclaim.js";
import { jsonResult, XeditSessionRuntime } from "./runtime.js";
export { buildServerToolset, statusFields } from "./runtime.js";
// Zod schemas in `src/tools/*.ts`. Tools with no inputs use the explicit empty
// `properties: {}` form so the schema is still introspectable.
const FORM_ID_PATTERN = "^(0x)?[0-9a-fA-F]{1,8}$";
const LAUNCH_OVERRIDE_PROPERTIES = {
    launchMode: { type: "string", enum: ["mo2", "stock-read-only", "stock-owned-edit"], description: "mo2 = existing MO2 route; stock-read-only = owner-attested read-only Stock route (requires a host-approved target); stock-owned-edit = the same Stock route with in-memory editing enabled, which additionally requires iKnowWhatImDoing:true and never saves or writes files." },
    moRoot: {
        type: "string",
        description: "Absolute path to the user's MO2 install root (the directory containing ModOrganizer.exe). " +
            "Defaults to $env:BGS_MO2_ROOT. Used for plugins.txt lookup and as the base for the launcher path default <moRoot>/tools/xEdit/xEdit.exe.",
    },
    launcherPath: {
        type: "string",
        description: "Absolute path to xEdit.exe. Omit to use the host-configured shared runtime when available; MO2 can fall back to its local tools/xEdit/xEdit.exe.",
    },
    gameMode: {
        type: "string",
        description: "xEdit game mode string, e.g. 'Fallout4', 'SkyrimSE', 'Starfield'.",
    },
    dataPath: {
        type: "string",
        description: "-D: flag value: absolute path to the game Data directory. Pass MO2's <gamePath>\\Data to avoid xEdit's registry-discovered Steam path. Use backslashes; the launcher normalizes mixed slashes.",
    },
    pluginsFile: {
        type: "string",
        description: "-P: flag value: absolute path to a custom plugins.txt. Defaults to the active MO2 profile's plugins.txt.",
    },
    moProfile: {
        type: "string",
        description: "MO2 profile name, e.g. 'Default'. Defaults to $env:BGS_MO2_PROFILE or 'Default'.",
    },
    iKnowWhatImDoing: {
        type: "boolean",
        description: "If true, launches xEdit with the -IKnowWhatImDoing flag, enabling mutating automation commands (records.create, records.copy_into, records.delete, records.mark_deleted, elements.set_value, files.create header writes, etc.). Default false; mutating intent tools (e.g. xedit_create_child_record) fast-fail with mutation_requires_iknowwhatimdoing when consent is off. Verify via xedit_session.data.consentEnabled === true after launch.",
    },
    starfieldRedPill: {
        type: "boolean",
        description: "Starfield only: pass the upstream save-unlock trio (-ItJustWorksTM -ThisIsFine -GiveMeTheRedPill) to xEdit. Default true — required to save small/medium/localized ESMs in SF1 mode. Set false to opt out. Side effects when on: window title shows ItJustWorks[TM] Edition; files.create no longer auto-adds Starfield.esm as master (pass initialMasters explicitly).",
    },
    buildRefs: {
        type: "boolean",
        description: "Default false. Passes xEdit's -buildrefs so the daemon builds its reference table at startup; without it records.referenced_by refuses with code references_not_built. The build costs startup time on a large load order, so opt in per launch (xedit_start) and use xedit_restart to change it on a live session.",
    },
};
/** Attach the owning session id to a tool envelope so callers can keep routing. */
export function annotateSessionId(result, sessionId) {
    const envelope = result;
    const text = envelope?.content?.[0]?.text;
    if (typeof text !== "string")
        return result;
    try {
        const body = JSON.parse(text);
        body.sessionId = sessionId;
        if (body.data && typeof body.data === "object" && !Array.isArray(body.data)) {
            body.data = { ...body.data, sessionId };
        }
        return jsonResult(body, envelope?.isError === true);
    }
    catch {
        return result;
    }
}
export const TOOL_DEFINITIONS = [
    {
        name: "xedit_status",
        description: "Returns the current xEdit daemon lifecycle state. status is one of 'not_started' | 'starting' | 'ready' | 'failed'. Poll while waiting for a launch. On an unexpected daemon exit the retiring session reports unexpectedExit with timestamp, exit code (null if unavailable) and last native command/receipt; no command inputs are logged.",
        inputSchema: { type: "object", properties: {}, additionalProperties: false },
    },
    {
        name: "xedit_start",
        description: "Kicks off an asynchronous xEdit daemon launch (if not already starting/ready). Returns immediately with the current status. All arguments are optional and override env-var defaults.",
        inputSchema: {
            type: "object",
            properties: { ...LAUNCH_OVERRIDE_PROPERTIES },
            additionalProperties: false,
        },
    },
    {
        name: "xedit_health",
        description: "When the daemon is ready, sends system.ping through the named pipe to confirm it is still responsive (catches zombie daemons). Otherwise returns the same shape as xedit_status.",
        inputSchema: { type: "object", properties: {}, additionalProperties: false },
    },
    {
        name: "xedit_dirty",
        description: "Returns xEdit's dirty state immediately. Contract-0.23 pending fields authoritatively refresh pendingShutdownSave; older daemons retain MCP-local fail-closed save knowledge. When not ready or probing fails, the last known pendingShutdownSave remains visible alongside lifecycle status.",
        inputSchema: { type: "object", properties: {}, additionalProperties: false },
    },
    {
        name: "xedit_flush",
        description: "Requires a ready contract-0.23 daemon with supports.sessionFlush=true. Drains pending shutdown renames, waits for daemon self-exit, and only then clears lifecycle state.",
        inputSchema: {
            type: "object",
            properties: {
                force: {
                    type: "boolean",
                    description: "Forward force unchanged to session.flush. Default false.",
                },
            },
            additionalProperties: false,
        },
    },
    {
        name: "xedit_stop",
        description: "Refreshes authoritative dirty/pending state, then stops xEdit. Use discard:true to abandon only verified new unsaved plugins in the named MO2 session; existing dirty files and pending saves still block this. force:true explicitly accepts broader loss risk.",
        inputSchema: {
            type: "object",
            properties: {
                discard: {
                    type: "boolean",
                    description: "Discard only new unsaved plugins created through this MO2 session. Requires an explicit session ID, no pending saves, and cannot be combined with force:true.",
                },
                force: {
                    type: "boolean",
                    description: "If true, stop even when xEdit has unsaved changes or pending-shutdown saves. This explicitly abandons the state and returns an auditable risk field. Default false.",
                },
            },
            additionalProperties: false,
        },
    },
    {
        name: "xedit_restart",
        description: "Stops the current daemon (same pending-save and dirty-state safety as xedit_stop) and immediately kicks off a fresh asynchronous launch. Accepts the same overrides as xedit_start plus force?: boolean. force=true explicitly abandons pending-save state and records the risk.",
        inputSchema: {
            type: "object",
            properties: {
                ...LAUNCH_OVERRIDE_PROPERTIES,
                force: {
                    type: "boolean",
                    description: "If true, restart even when xEdit has unsaved changes or pending-shutdown saves. This explicitly abandons the state and returns an auditable risk field. Default false.",
                },
            },
            additionalProperties: false,
        },
    },
    {
        name: "xedit_session",
        description: "Non-blocking. If the daemon is ready: returns gameMode, loadOrderSize, daemonPid. If not_started: auto-initiates launch. Otherwise: returns current status + hint to poll xedit_status.",
        inputSchema: { type: "object", properties: {}, additionalProperties: false },
    },
    {
        name: "xedit_list_capabilities",
        description: "Requires the daemon to be ready. Returns the curated 50-command digest + live drift report. Fast-fails with code='not_ready' otherwise.",
        inputSchema: { type: "object", properties: {}, additionalProperties: false },
    },
    {
        name: "xedit_find_record",
        description: "Requires the daemon to be ready. Locates records by either {file, formId} (exact override lookup) OR {editorId, signature?} (Editor ID search across the load order). Pass EXACTLY ONE search mode and OMIT the unused mode's fields entirely. DO NOT fill the unused mode with empty-string or zero placeholders — the handler will reject empty file or empty editorId. Examples: { file: 'Patch.esp', formId: '00ABCDEF' } OR { editorId: 'PlayerRef' } OR { editorId: 'PlayerRef', signature: 'NPC_' }. If both modes are supplied with valid non-empty values, {file, formId} wins. Fast-fails with code='not_ready' if the daemon is not ready.",
        // NOTE: top-level oneOf/anyOf/allOf/enum/not is forbidden by OpenAI-style
        // strict tool-schema backends; the handler-side Zod branch validation in
        // src/tools/find-record.ts is the real gate that rejects empty placeholders
        // and routes the call into the correct mode. minLength:1 on file and
        // editorId is allowed and still rejects empty-string placeholders at the
        // schema layer for clients that DO enforce that check.
        inputSchema: {
            type: "object",
            properties: {
                file: {
                    type: "string",
                    minLength: 1,
                    description: "Plugin filename including extension, e.g. 'kinggathcreations_spaceship.esm'. Required for the {file, formId} search mode. OMIT this field in editorId mode — do not pass an empty string.",
                },
                formId: {
                    type: "string",
                    pattern: FORM_ID_PATTERN,
                    description: "FormID as hex, with or without 0x prefix, e.g. '0000003C' or '0x0000003C'. Up to 8 hex digits. Required for the {file, formId} search mode. OMIT this field in editorId mode — do not pass a zero placeholder.",
                },
                editorId: {
                    type: "string",
                    minLength: 1,
                    description: "Editor ID to search for, e.g. 'PlayerRef'. Required for the {editorId} search mode. OMIT this field in {file, formId} mode.",
                },
                signature: {
                    type: "string",
                    description: "Optional 4-char record signature filter for editorId search, e.g. 'QUST', 'NPC_', 'WEAP'. Only meaningful in {editorId} mode.",
                },
            },
            additionalProperties: false,
        },
    },
    {
        name: "xedit_read_record",
        description: "Requires the daemon to be ready. Composite read of a specific record: full record + winning override + base record + conflict status. Fast-fails with code='not_ready' if the daemon is not ready.",
        inputSchema: {
            type: "object",
            properties: {
                file: {
                    type: "string",
                    description: "Plugin filename including extension, e.g. 'kinggathcreations_spaceship.esm'.",
                },
                formId: {
                    type: "string",
                    pattern: FORM_ID_PATTERN,
                    description: "FormID as hex, with or without 0x prefix, e.g. '0000003C' or '0x0000003C'. Up to 8 hex digits.",
                },
            },
            required: ["file", "formId"],
            additionalProperties: false,
        },
    },
    {
        name: "xedit_inspect_conflicts",
        description: "Requires the daemon to be ready. Conflict-audit verdict (no_conflict / itpo / itm / minor / breaking) + winning override + referenced_by listing. Fast-fails with code='not_ready' if the daemon is not ready.",
        inputSchema: {
            type: "object",
            properties: {
                file: {
                    type: "string",
                    description: "Plugin filename including extension, e.g. 'kinggathcreations_spaceship.esm'.",
                },
                formId: {
                    type: "string",
                    pattern: FORM_ID_PATTERN,
                    description: "FormID as hex, with or without 0x prefix, e.g. '0000003C' or '0x0000003C'. Up to 8 hex digits.",
                },
            },
            required: ["file", "formId"],
            additionalProperties: false,
        },
    },
    {
        name: "xedit_inspect_conflicts_deep",
        description: "Requires the daemon to be ready. Like xedit_inspect_conflicts, but also returns the new r6 child-group conflict sub-block (supports.conflictStatusChildGroup, contract 0.15) and — when includeReferences=true — chains records.references {recursive:true} (supports.referencesRecursive, contract 0.15) so the agent gets the outgoing reference tree in the same call. Use this for full Phase-15-style conflict + reference audits; use xedit_inspect_conflicts for the lighter envelope.",
        inputSchema: {
            type: "object",
            properties: {
                file: {
                    type: "string",
                    minLength: 1,
                    description: "Plugin filename including extension, e.g. 'kinggathcreations_spaceship.esm'.",
                },
                formId: {
                    type: "string",
                    pattern: FORM_ID_PATTERN,
                    description: "FormID as hex, with or without 0x prefix, e.g. '0000003C' or '0x0000003C'. Up to 8 hex digits.",
                },
                includeReferences: {
                    type: "boolean",
                    description: "If true, also call records.references {recursive:true} and attach the result under data.references. Default false.",
                },
            },
            required: ["file", "formId"],
            additionalProperties: false,
        },
    },
    {
        name: "xedit_find_records_by_pattern",
        description: "Requires the daemon to be ready. Wraps records.apply_filter with the r6/r7 filter args (supports.applyFilterExtensions, contract 0.14 + 0.20 multi-pattern + 0.21 pagination: offset/nextOffset, maxLimit 100, optional MCP-side drainAll). At least one filter predicate is required: parentFormId, signatures, or any of *Regex / *Pattern. For multi-pattern OR, pass either a single regex string or a JSON array of strings; *Pattern and *Regex for the same logical name (editorId / displayName) are mutually exclusive.",
        inputSchema: {
            type: "object",
            properties: {
                file: {
                    type: "string",
                    minLength: 1,
                    description: "Optional plugin filename to scope the filter to a single file.",
                },
                parentFormId: {
                    type: "string",
                    pattern: FORM_ID_PATTERN,
                    description: "Optional parent record FormID (e.g. a CELL FormID) to restrict matches to children of that record (supports.applyFilterExtensions).",
                },
                signatures: {
                    type: "array",
                    items: { type: "string", minLength: 1 },
                    minItems: 1,
                    description: "Optional list of 4-char record signatures to include, e.g. ['REFR','ACHR'].",
                },
                editorIdRegex: {
                    type: "string",
                    description: "Regex against EditorID. Pass an array of strings instead of a single string to OR multiple patterns (contract 0.20 multiPattern). Mutually exclusive with editorIdPattern.",
                },
                displayNameRegex: {
                    type: "string",
                    description: "Regex against display name. Multi-pattern: pass an array. Mutually exclusive with displayNamePattern.",
                },
                fullNameRegex: {
                    type: "string",
                    description: "Regex against FULL name. Multi-pattern: pass an array.",
                },
                baseEditorIdRegex: {
                    type: "string",
                    description: "Regex against base record's EditorID. Multi-pattern: pass an array.",
                },
                baseDisplayNameRegex: {
                    type: "string",
                    description: "Regex against base record's display name. Multi-pattern: pass an array.",
                },
                editorIdPattern: {
                    type: "string",
                    description: "Simple wildcard pattern against EditorID (no regex metachars). Mutually exclusive with editorIdRegex.",
                },
                displayNamePattern: {
                    type: "string",
                    description: "Simple wildcard pattern against display name. Mutually exclusive with displayNameRegex.",
                },
                limit: {
                    type: "integer",
                    minimum: 1,
                    maximum: 100,
                    description: "Maximum matches per page (1..100). Contract 0.21 rejects limit > 100 as invalid_request.",
                },
                offset: {
                    type: "integer",
                    minimum: 0,
                    description: "Skip this many MATCHED records before returning results (contract 0.21 pagination; offset counts matched records, not raw record indices). Response surfaces nextOffset while truncated=true.",
                },
                drainAll: {
                    type: "boolean",
                    description: "If true, the MCP server follows nextOffset pages server-side until truncated=false, aggregating matches. Hard cap 20 pages / 2000 matches (drainCapped=true + nextOffset returned when hit). Default false.",
                },
            },
            additionalProperties: false,
        },
    },
    {
        name: "xedit_create_child_record",
        description: "MUTATING. Requires the daemon to be ready AND launched with -IKnowWhatImDoing (data.consentEnabled=true on xedit_session). Wraps records.create with the r6 parent shape (supports.createParentSpec, contract 0.16, WRLD coords extension 0.18). " +
            "Three valid parent shapes: " +
            "CELL/DIAL/QUST child = { file, formId, subGroup? }; " +
            "WRLD persistent child = { file, formId, subGroup: 'Persistent' }; " +
            "WRLD exterior child = { file, formId, coords: [x, y] }. " +
            "subGroup and coords are mutually exclusive. Fast-fails with code='mutation_requires_iknowwhatimdoing' if consent is not active.",
        inputSchema: {
            type: "object",
            properties: {
                targetFile: {
                    type: "string",
                    minLength: 1,
                    description: "Plugin filename to create the new record in.",
                },
                signature: {
                    type: "string",
                    minLength: 4,
                    maxLength: 4,
                    description: "4-char xEdit record signature, e.g. 'REFR', 'NPC_', 'ACHR'. Must match a supported signature for the chosen parent type.",
                },
                parent: {
                    type: "object",
                    description: "Parent locator + sub-group selector. Use subGroup for CELL/DIAL/QUST/WRLD-persistent, coords for WRLD-exterior cells. Exactly one of (subGroup, coords) — never both.",
                    properties: {
                        file: {
                            type: "string",
                            minLength: 1,
                            description: "Plugin filename of the parent record (matches daemon records.create parent.file).",
                        },
                        formId: {
                            type: "string",
                            pattern: FORM_ID_PATTERN,
                            description: "FormID of the parent record, hex with or without 0x prefix (matches daemon records.create parent.formId).",
                        },
                        subGroup: {
                            type: "string",
                            minLength: 1,
                            description: "Sub-group selector, e.g. 'Persistent' for a WRLD persistent child or 'Temporary' for CELL temporary children. Mutually exclusive with coords.",
                        },
                        coords: {
                            type: "array",
                            items: { type: "number" },
                            minItems: 2,
                            maxItems: 2,
                            description: "[x, y] exterior cell coordinates for a WRLD exterior child. Mutually exclusive with subGroup.",
                        },
                    },
                    required: ["file", "formId"],
                    additionalProperties: false,
                },
                editorId: {
                    type: "string",
                    minLength: 1,
                    description: "Optional EditorID to set on the new record.",
                },
                formData: {
                    type: "object",
                    description: "Optional initial element payload for the new record (passed through to records.create).",
                    additionalProperties: true,
                },
            },
            required: ["targetFile", "signature", "parent"],
            additionalProperties: false,
        },
    },
    {
        name: "xedit_navigate_ancestry",
        description: "Requires the daemon to be ready. Resolves the ancestor chain (CELL > WRLD parents, DIAL > INFO parents, QUST sub-tree, etc.) for a single record by forcing includeParents=true on records.get / records.find_by_editor_id (supports.reverseNavigation + supports.childGroupNavigation, contract 0.19 + 0.13). " +
            "Pass EITHER {file, formId} OR {editorId, signature?}. Returns a flat ancestors array, nearest-first, depth-capped at 16 per the r6 contract.",
        inputSchema: {
            type: "object",
            properties: {
                file: {
                    type: "string",
                    minLength: 1,
                    description: "Plugin filename for {file, formId} mode. OMIT in editorId mode — do not pass an empty string.",
                },
                formId: {
                    type: "string",
                    pattern: FORM_ID_PATTERN,
                    description: "FormID as hex, with or without 0x prefix. OMIT in editorId mode — do not pass a zero placeholder.",
                },
                editorId: {
                    type: "string",
                    minLength: 1,
                    description: "EditorID for {editorId} mode. OMIT in {file, formId} mode.",
                },
                signature: {
                    type: "string",
                    description: "Optional 4-char record signature filter for editorId search, e.g. 'CELL', 'REFR'. Only meaningful in {editorId} mode.",
                },
            },
            additionalProperties: false,
        },
    },
    {
        name: "xedit_diff_against_master",
        description: "Requires the daemon to be ready (contract 0.36+). Element-level difference between an in-memory override and the record it overrides: answers 'what did I actually change' without walking every element twice. Every diff entry carries {path, kind: changed|added|removed, old, new}; path and the values use the same string form xedit_call('elements.set_value') accepts, so an entry can be fed straight back to undo or correct the edit. The record header (flags/formVersion/bookkeeping) is excluded. A record that is not an override answers isOverride:false with diffCount 0. Use limit to cap the walk (default 400, ceiling 4000); truncated reports when it stopped early.",
        inputSchema: {
            type: "object",
            properties: {
                file: {
                    type: "string",
                    minLength: 1,
                    description: "Plugin filename that holds the override, e.g. 'XeDiffTest.esp'.",
                },
                formId: {
                    type: "string",
                    pattern: FORM_ID_PATTERN,
                    description: "FormID of the (overriding) record as hex, with or without 0x prefix.",
                },
                limit: {
                    type: "number",
                    minimum: 1,
                    maximum: 4000,
                    description: "Maximum number of differing elements to return (default 400, ceiling 4000).",
                },
            },
            required: ["file", "formId"],
            additionalProperties: false,
        },
    },
    {
        name: "xedit_build_references",
        description: "Build the daemon's reverse-reference table on demand (contract 0.35+), so a session that started without it (the default since 0.34) can use records.referenced_by without restarting and without losing in-memory edits. BLOCKING: the daemon runs this synchronously and answers no other command until it returns — measured 87 s for TES5 with five masters and 621 s for Starfield with ten stock plugins; this tool owns a 900 s transport budget for that reason. Idempotent: calling it when the table already exists returns alreadyBuilt:true immediately. Prefer xedit_start({buildRefs:true}) when you know up front that references are needed; use this only for a session that is already running.",
        inputSchema: {
            type: "object",
            properties: {},
            additionalProperties: false,
        },
    },
    {
        name: "xedit_call",
        description: "Requires the daemon to be ready. Atomic passthrough for native daemon commands except lifecycle-owned session.flush, still in-harness (audit + rules + precheck still apply). " +
            "Use xedit_list_capabilities to enumerate the live command set. For multi-record read/edit work, prefer the scripts.write + scripts.run recipe: " +
            "xedit_call({ command: 'scripts.write', args: { id: 'Agent/my-procedure', source: '<Pascal>', overwrite: true } }) followed by " +
            "xedit_call({ command: 'scripts.run', args: { id: 'Agent/my-procedure', targets: [{file, formId}, ...], timeoutMs: 30000, maxStatements: 1000000 } }). " +
            "cell.references takes an optional includeLightRadius:true that returns light data per reference in one call instead of one elements.children walk per light. " +
            "TES5/FO4: lightRadius {value, unit:'native BU'} from the reference's own XRDS (stored negated — use abs). " +
            "Starfield: lightRadius is {value, unit:'native', unitNote} because its XRDS is NOT a world-unit radius, plus lightData (REFR XLIG: fovOffAxis/luminousScale/endDistanceCap/nearClip/innerFov/shadowOffset), " +
            "areaLight (REFR XALD: width/height/radius/isDiffuse) and baseLight (LIGH DAT2: radius/falloff/fov/nearClip/luminousPower/radiusFalloffExponent). Do not treat Starfield's XRDS as metres. " +
            "Without the flag the reply is byte-identical. " +
            "Fast-fails with code='not_ready' if the daemon is not ready.",
        inputSchema: {
            type: "object",
            properties: {
                command: {
                    type: "string",
                    description: "Native daemon command name, e.g. 'files.list', 'records.list', 'records.referenced_by', 'scripts.write', 'scripts.run'.",
                },
                args: {
                    type: "object",
                    description: "Args object for the daemon command. Shape depends on the command — see xedit_list_capabilities. Examples: " +
                        "{} for commands like files.list and system.ping; " +
                        "{ file: 'kinggathcreations_spaceship.esm', signature: 'QUST' } for records.list; " +
                        "{ file, formId } for records.get / .winning_override / .base_record / .conflict_status / .referenced_by / .children.",
                    additionalProperties: true,
                },
            },
            required: ["command"],
            additionalProperties: false,
        },
    },
];
export async function main() {
    if (process.env.BGS_XEDIT_ACCESS_MODE)
        throw new Error("Remove obsolete BGS_XEDIT_ACCESS_MODE before initializing the generic server; no policy fallback occurred.");
    const server = new Server({ name: "xedit-mcp", version: "0.1.0" }, { capabilities: { tools: {} } });
    const audit = createAuditLogger({ baseDir: join(tmpdir(), "xedit-mcp-audit") });
    const sessions = new SessionTable();
    const newSessionId = () => "xs_" + Math.random().toString(16).slice(2, 10);
    function createSession() {
        const id = newSessionId();
        return sessions.add(new XeditSessionRuntime({ id, audit }));
    }
    const toolsWithSession = withSessionSelector(TOOL_DEFINITIONS);
    server.setRequestHandler(ListToolsRequestSchema, async () => ({ tools: toolsWithSession }));
    async function callTool(name, args) {
        if (name === "xedit_start") {
            const runtime = createSession();
            const result = await runtime.handleTool(name, args);
            return annotateSessionId(result, runtime.id);
        }
        if (name === "xedit_status") {
            const requested = typeof args.session === "string" ? args.session.trim() : "";
            // Retire sessions whose daemon died outside the MCP before answering, so a
            // stale "ready" cannot linger and a dead id never counts toward ambiguity.
            const deadIds = [];
            const failedIds = [];
            for (const runtime of sessions.all()) {
                if (runtime.refreshLiveness() === "dead")
                    deadIds.push(runtime.id);
                else if (runtime.isDefunct())
                    failedIds.push(runtime.id);
            }
            const retire = (id, code, summary, failure) => {
                sessions.delete(id);
                return jsonResult({
                    ok: false,
                    tool: name,
                    code,
                    summary,
                    ...(typeof failure?.hint === "string" ? { hint: failure.hint } : {}),
                    data: { ...failure, sessions: sessions.all().map((runtime) => runtime.snapshot()) },
                }, true);
            };
            if (requested && deadIds.includes(requested)) {
                return retire(requested, "session_dead", `Session ${requested}: the xEdit daemon exited unexpectedly; the session is retired.`, sessions.get(requested)?.statusFields());
            }
            if (requested && failedIds.includes(requested)) {
                const failed = sessions.get(requested);
                const failure = failed?.failureError() ?? "launch failed";
                const details = failed?.statusFields();
                return retire(requested, details?.code === "data_occupied" ? "data_occupied" : "session_failed", `Session ${requested}: ${failure} (no daemon left; the session is retired).`, details);
            }
            for (const deadId of deadIds)
                sessions.delete(deadId);
            for (const failedId of failedIds)
                sessions.delete(failedId);
            if (!requested && sessions.size !== 1) {
                return jsonResult({
                    ok: true,
                    tool: name,
                    data: {
                        status: sessions.size === 0 ? "not_started" : "multiple",
                        sessions: sessions.all().map((runtime) => runtime.snapshot()),
                    },
                    hint: sessions.size === 0 ? "Call xedit_start, then poll xedit_status until status='ready'." : undefined,
                });
            }
        }
        const picked = sessions.resolve(args);
        if (!picked.ok) {
            return jsonResult({
                ok: false,
                tool: "session",
                code: picked.code,
                summary: sessionRefusalSummary(picked.code, picked.sessions, picked.requested),
                data: { sessions: picked.sessions.map((runtime) => runtime.snapshot()) },
            }, true);
        }
        const runtime = picked.session;
        const result = await runtime.handleTool(name, args);
        if (name === "xedit_stop") {
            const envelope = result;
            if (envelope?.isError !== true)
                sessions.delete(runtime.id);
        }
        return annotateSessionId(result, runtime.id);
    }
    const staleAtStartup = sweepStaleXeditSessions();
    server.setRequestHandler(CallToolRequestSchema, async (req) => {
        const { name } = req.params;
        const args = (req.params.arguments ?? {});
        if (name !== "xedit_status" && name !== "xedit_start")
            return callTool(name, args);
        const stale = await Promise.all([...staleAtStartup.splice(0), ...sweepStaleXeditSessions()].map(async (row) => {
            const owner = sessions.get(row.id);
            const daemon = owner?.daemonRef;
            if (!owner || !daemon || daemon.pid !== row.pid)
                return { ...row, unexpectedExit: undefined };
            const unexpectedExit = await owner.terminalEvidence();
            if (sessions.get(row.id) === owner && owner.daemonRef === daemon)
                sessions.delete(row.id);
            return { ...row, ...(unexpectedExit ? { unexpectedExit } : {}) };
        }));
        const requested = stale.find(row => row.id === args.session);
        if (name === "xedit_status" && requested) {
            return jsonResult({ ok: false, tool: name, code: "session_dead", sessionId: requested.id,
                summary: `Session ${requested.id}: xEdit daemon is stale (${requested.reason}); the session is retired.`,
                data: { ...requested, reclaimed: stale } }, true);
        }
        const result = await callTool(name, args);
        const text = result?.content?.find((row) => row.type === "text");
        if (text && stale.length) {
            const body = JSON.parse(text.text);
            text.text = JSON.stringify({ ...body, data: { ...body.data, reclaimed: stale } });
        }
        return result;
    });
    const shutdown = async (signal) => {
        process.stderr.write(`xedit-mcp received ${signal}, shutting down...\n`);
        for (const runtime of sessions.all())
            await runtime.dispose();
        process.exit(0);
    };
    process.on("SIGINT", () => void shutdown("SIGINT"));
    process.on("SIGTERM", () => void shutdown("SIGTERM"));
    // A restarted MCP process leaves its owned daemons running (they are pinned, not
    // children). Re-adopt the ones our records and receipts prove (same session ids),
    // then close whatever is left and cannot be adopted, before answering any call.
    try {
        const adoption = await adoptOrphanedOwnedSessions((sessionId, daemon, target) => {
            const runtime = sessions.add(new XeditSessionRuntime({ id: sessionId, audit }));
            runtime.adopt(daemon, target);
        });
        if (adoption.adopted.length > 0) {
            process.stderr.write(`xedit-mcp adopted ${adoption.adopted.length} owned session(s): ${adoption.adopted.map((row) => `${row.sessionId} pid=${row.pid}`).join(", ")}\n`);
        }
        for (const row of adoption.failed) {
            process.stderr.write(`xedit-mcp adoption failed for ${row.sessionId} pid=${row.pid}: ${row.reason}\n`);
        }
        for (const row of adoption.skipped) {
            process.stderr.write(`xedit-mcp adoption skipped ${row.sessionId}: ${row.reason}\n`);
        }
    }
    catch (error) {
        process.stderr.write(`xedit-mcp session adoption failed: ${String(error)}\n`);
    }
    try {
        await reclaimOrphanedOwnedDaemons();
    }
    catch (error) {
        process.stderr.write(`xedit-mcp orphan reclaim failed: ${String(error)}\n`);
    }
    await server.connect(new StdioServerTransport());
}
// Detect "invoked as the main entry" cross-platform. On Windows, naive string
// compare against `file://${argv[1]}` fails because of backslash + slash-count
// differences. Use pathToFileURL to normalize. (See earlier P5 bugfix commit.)
const invokedAsMain = (() => {
    const argv = process.argv[1];
    if (!argv)
        return false;
    try {
        return import.meta.url === pathToFileURL(argv).href;
    }
    catch {
        return false;
    }
})();
if (invokedAsMain) {
    main().catch((e) => {
        console.error(e);
        process.exit(1);
    });
}
//# sourceMappingURL=index.js.map