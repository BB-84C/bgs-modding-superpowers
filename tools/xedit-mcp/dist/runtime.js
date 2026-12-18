import { tmpdir } from "node:os";
import { join, dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { mkdirSync } from "node:fs";
import { createAuditLogger } from "./audit.js";
import { defaultRegistry } from "./rules/registry.js";
import { forgetXeditSession, recordXeditSession } from "./session-registry.js";
import { xeditSessionTool } from "./tools/session.js";
import { xeditListCapabilitiesTool } from "./tools/list-capabilities.js";
import { makeFindRecordHandler } from "./tools/find-record.js";
import { makeReadRecordHandler } from "./tools/read-record.js";
import { makeDiffAgainstMasterHandler } from "./tools/diff-against-master.js";
import { makeBuildReferencesHandler } from "./tools/build-references.js";
import { makeInspectConflictsHandler } from "./tools/inspect-conflicts.js";
import { makeInspectConflictsDeepHandler } from "./tools/inspect-conflicts-deep.js";
import { makeFindRecordsByPatternHandler } from "./tools/find-records-by-pattern.js";
import { makeCreateChildRecordHandler } from "./tools/create-child-record.js";
import { makeNavigateAncestryHandler } from "./tools/navigate-ancestry.js";
import { makeCallHandler } from "./tools/call.js";
import { refuse } from "./envelope.js";
import { MCP_ERROR_CODES } from "./types.js";
import { ExitJournal, observeExit } from './unexpected-exit.js';
import { launchDaemon, RetainedLaunchError } from "./launch.js";
import { PendingSaveTracker, dirtyFileNames, pendingSaveLifecycleRisk, refreshPendingSaveAuthority, withPendingShutdownSave, } from "./pending-save.js";
import { hashArgs } from "./audit-line.js";
import { makeFlushHandler, retryFailedFlushExit } from "./flush.js";
import { stockOccupancy, openStockOwned, OwnedFailure, ownerEvidence } from "./owned.js";
import { resolveSelection, resolveStockApproval } from "./targets.js";
import { dirtyProbeLifecycleDecision, launchKickoffDecision, lifecycleNotReadyHint, } from "./lifecycle-decisions.js";
function dirtyPluginIdentity(value) {
    const v = value;
    if (typeof v?.fileName !== "string" || !/^[^\\/:\x00-\x1f]+\.(esp|esm|esl)$/i.test(v.fileName) ||
        typeof v.loadOrderFileId !== "string" || !v.loadOrderFileId)
        return undefined;
    return { name: v.fileName, id: v.loadOrderFileId };
}
function explicitDiscardCandidates(raw, created) {
    const { dirty, dirtyFiles, unsavedChangeCount, pendingShutdownCount, pendingShutdownFiles } = raw;
    if (pendingShutdownCount !== 0 || !Array.isArray(pendingShutdownFiles) || pendingShutdownFiles.length ||
        !Array.isArray(dirtyFiles) || unsavedChangeCount !== dirtyFiles.length || dirty !== (dirtyFiles.length > 0))
        return undefined;
    const observed = new Map();
    for (const entry of dirtyFiles) {
        const file = dirtyPluginIdentity(entry);
        if (!file)
            return undefined;
        const key = file.name.toLowerCase();
        if (created.get(key) !== file.id || observed.has(key))
            return undefined;
        observed.set(key, file.name);
    }
    return [...observed.values()];
}
export function buildServerToolset(opts) {
    const audit = opts.audit ?? createAuditLogger({
        baseDir: opts.auditDir ?? join(tmpdir(), "xedit-mcp-audit"),
    });
    const registry = defaultRegistry();
    const session = xeditSessionTool({
        adapter: opts.adapter,
        sessionId: opts.sessionId,
        daemonPid: opts.daemonPid ?? process.pid,
        mcpModeActive: opts.mcpModeActive,
        audit,
        onDirtyStateReadback: (result) => opts.pendingSaveTracker?.observeDirtyState(result),
    });
    // In-memory plugins created by this session (files.create). LOAD001 must not treat them
    // as unloaded files while the owned-edit workflow builds a patch in memory.
    const createdFiles = new Set();
    const unsavedCreatedFiles = new Map();
    const baseGetCtx = session.getContext;
    const getCtx = () => {
        const ctx = baseGetCtx();
        return ctx ? { ...ctx, createdFiles: [...createdFiles] } : ctx;
    };
    const listCaps = xeditListCapabilitiesTool({ adapter: opts.adapter, getContext: getCtx, audit });
    const find = makeFindRecordHandler({ adapter: opts.adapter, registry, audit, getContext: getCtx });
    const read = makeReadRecordHandler({ adapter: opts.adapter, registry, audit, getContext: getCtx });
    const diffAgainstMaster = makeDiffAgainstMasterHandler({
        adapter: opts.adapter,
        registry,
        audit,
        getContext: getCtx,
    });
    const buildReferences = makeBuildReferencesHandler({
        adapter: opts.adapter,
        registry,
        audit,
        getContext: getCtx,
    });
    const inspect = makeInspectConflictsHandler({ adapter: opts.adapter, registry, audit, getContext: getCtx });
    const inspectDeep = makeInspectConflictsDeepHandler({ adapter: opts.adapter, registry, audit, getContext: getCtx });
    const findByPattern = makeFindRecordsByPatternHandler({ adapter: opts.adapter, registry, audit, getContext: getCtx });
    const createChild = makeCreateChildRecordHandler({ adapter: opts.adapter, registry, audit, getContext: getCtx });
    const navigateAncestry = makeNavigateAncestryHandler({ adapter: opts.adapter, registry, audit, getContext: getCtx });
    const call = makeCallHandler({
        adapter: opts.adapter,
        registry,
        audit,
        getContext: getCtx,
        getPoseEpoch: opts.getPoseEpoch,
        onSuccessfulSessionSave: (result) => opts.pendingSaveTracker?.observeSuccessfulSave(result),
    });
    // xedit_flush is intentionally absent: it is owned by the stdio lifecycle
    // controller because managed-process exit cannot be handled by this toolset.
    let persistenceEpoch = 0;
    let persistenceInFlight = 0;
    const trackCreated = async (args) => {
        const command = typeof args.command === "string" ? args.command : "";
        const canPersist = /^(session\.save|scripts\.run)$/i.test(command);
        if (canPersist) {
            // Even an error/timeout may follow a side effect. Do not use old proof.
            persistenceEpoch++;
            persistenceInFlight++;
            unsavedCreatedFiles.clear();
        }
        const epoch = persistenceEpoch;
        const mightRace = persistenceInFlight !== 0;
        try {
            const envelope = await call(args);
            if (command === "files.create" && envelope.ok) {
                const inner = (args.args ?? {});
                if (typeof inner.fileName === "string")
                    createdFiles.add(inner.fileName);
                const data = envelope.data;
                const file = dirtyPluginIdentity(data?.file);
                if (file && data?.changed === true) {
                    createdFiles.add(file.name);
                    if (!mightRace && epoch === persistenceEpoch)
                        unsavedCreatedFiles.set(file.name.toLowerCase(), file.id);
                }
            }
            return envelope;
        }
        finally {
            if (canPersist)
                persistenceInFlight--;
        }
    };
    const handlers = {
        xedit_session: session.tool,
        xedit_list_capabilities: listCaps,
        xedit_find_record: find,
        xedit_read_record: read,
        xedit_inspect_conflicts: inspect,
        xedit_inspect_conflicts_deep: inspectDeep,
        xedit_find_records_by_pattern: findByPattern,
        xedit_create_child_record: createChild,
        xedit_navigate_ancestry: navigateAncestry,
        xedit_diff_against_master: diffAgainstMaster,
        xedit_build_references: buildReferences,
        xedit_call: trackCreated,
    };
    return {
        list: () => Object.keys(handlers),
        unsavedCreatedFiles: () => unsavedCreatedFiles,
        contextEstablished: () => session.getContext() !== undefined,
        referencesReport: () => {
            const caps = session.getContext()?.capabilities;
            if (!caps)
                return undefined;
            if (caps.referencesBuilt === undefined)
                return undefined;
            return { built: caps.referencesBuilt, source: caps.referencesSource ?? "contract" };
        },
        invoke: async (name, args) => {
            const h = handlers[name];
            if (!h) {
                return refuse({
                    tool: name,
                    summary: `Unknown tool: ${name}`,
                    code: MCP_ERROR_CODES.INVALID_REQUEST,
                    hint: "List available tools via the MCP listTools request.",
                });
            }
            return h(args);
        },
    };
}
function resolveLaunchOpts(overrides) {
    const productRoot = resolve(dirname(fileURLToPath(import.meta.url)), "..", "..", "..");
    return resolveSelection(overrides, process.env, resolve(productRoot, "tools/mo2-vfs-launcher/xedit-client.ps1"));
}
// IMPORTANT: every parameterized tool MUST declare its `properties` and (where the
// handler enforces them) `required` explicitly. OpenCode's tool-routing layer
// inspects this JSON Schema to decide whether to forward args at all; a tool
// whose schema lacks `properties` receives `{}` on every call regardless of what
// the user/model wrote. See bgs-kb-mcp commit 15adaa7 for the parallel fix that
// landed this rule on the sibling KB MCP. Keep these schemas in sync with the
// Zod schemas in `src/tools/*.ts`. Tools with no inputs use the explicit empty
// `properties: {}` form so the schema is still introspectable.
const FORM_ID_PATTERN = "^(0x)?[0-9a-fA-F]{1,8}$";
const LAUNCH_OVERRIDE_PROPERTIES = {
    launchMode: { type: "string", enum: ["mo2", "stock-read-only"], description: "Explicit owner-attested read-only Stock route (requires a host-approved target), or the existing MO2 route." },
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
        description: "MO2 profile name in that instance (for example 'JueLun V3'). A configured host can cold-start MO2 under this profile via its desktop shortcut. The live broker must confirm it before xEdit launches; when the managed MO2 exits its original selection is restored.",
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
        description: "Default false. Passes xEdit's -buildrefs so the daemon builds its reference table at startup; without it records.referenced_by refuses with code references_not_built. The build costs startup time on a large load order, so opt in per launch, and call xedit_restart to change it on a live session.",
    },
};
/** Only the native Stock conflict check attests that this PID holds the target.
 * A later readiness error can also mention a PID: that is the failed launch's
 * own child and must not be presented as the blocker. */
export function stockDataOccupancy(reason) {
    const marker = "Another editor/game already holds this target; no Stock process was started:";
    const offset = reason.indexOf(marker);
    if (offset < 0)
        return undefined;
    const match = /\bpid ([1-9][0-9]*) ([^\s;]+\.exe) holds the same Data directory\b/i.exec(reason.slice(offset + marker.length));
    return match ? { pid: Number(match[1]), executable: match[2] } : undefined;
}
// Helper to build the MCP CallTool response. Return type is loose so the
// SDK's expected ServerResult shape is satisfied without import-coupling.
export function jsonResult(body, isError = false) {
    return {
        content: [{ type: "text", text: JSON.stringify(body) }],
        isError,
    };
}
export function statusFields(state, daemon, lastFlush) {
    const out = { status: state.status };
    if (lastFlush) {
        const previousSession = state.status === "ready"
            && daemon !== null
            && lastFlush.daemonPid !== undefined
            && lastFlush.daemonPid !== daemon.pid;
        out[previousSession ? "previousSessionFlush" : "lastFlush"] = lastFlush;
    }
    if (state.status === "starting") {
        out.startedAt = state.startedAt;
        out.elapsedSeconds = Math.round((Date.now() - state.startedAt) / 1000);
    }
    else if (state.status === "ready") {
        out.pid = state.pid;
        out.readySince = state.since;
        if (daemon)
            out.daemonPid = daemon.pid;
    }
    else if (state.status === "failed") {
        out.error = state.error;
        if (state.blocker) {
            out.code = "data_occupied";
            out.holder = state.blocker;
            out.hint = `PID ${state.blocker.pid} (${state.blocker.executable}) already holds this Data. `
                + "Use xedit_status to match the PID to a session. Reuse that session if it is yours and compatible, "
                + "or stop it with xedit_stop after resolving pending changes. If it is not your session, "
                + "coordinate with its owner or choose a different approved Data directory, then retry xedit_start. Do not kill by process name.";
        }
        out.failedAt = state.at;
        if (daemon)
            out.daemonPid = daemon.pid;
    }
    return out;
}
/** Cheap liveness probe for a pinned daemon pid. EPERM means the process exists. */
export function isPidAlive(pid) {
    try {
        process.kill(pid, 0);
        return true;
    }
    catch (error) {
        return error.code === "EPERM";
    }
}
const TARGET_KEYS = ["launchMode", "moRoot", "moProfile", "launcherPath", "gameMode", "dataPath", "pluginsFile"];
/**
 * Fields whose requested value differs from the session's current target.
 * Starting again on a live session must not silently keep the old target.
 */
export function targetChangeConflict(current, overrides) {
    if (!current)
        return [];
    const changed = [];
    for (const key of TARGET_KEYS) {
        const requested = overrides[key];
        if (requested === undefined)
            continue;
        const existing = current[key];
        if (String(existing ?? "").toLowerCase() !== String(requested ?? "").toLowerCase())
            changed.push(key);
    }
    return changed;
}
export class XeditSessionRuntime {
    id;
    audit;
    target;
    state = { status: "not_started" };
    toolset = null;
    daemonRef = null;
    launchGeneration = 0;
    closing = false;
    activeCalls = 0;
    ordinaryCloseUnconfirmed;
    stockResidual;
    pendingSaveTracker = new PendingSaveTracker();
    lastFlush;
    notReadyHint = () => lifecycleNotReadyHint(this.state.status, this.daemonRef !== null, this.lastFlush);
    observeExit;
    journal;
    stopObserving;
    expectedExit = false;
    unexpectedExit;
    exitReady;
    exitAudit;
    monitor(daemon) {
        this.stopObserving?.();
        this.unexpectedExit = undefined;
        this.expectedExit = false;
        this.exitAudit = undefined;
        const journal = this.journal = new ExitJournal(daemon.pid);
        daemon.adapter = journal.wrap(daemon.adapter);
        let observed;
        this.exitReady = new Promise(resolve => { observed = resolve; });
        this.stopObserving = this.observeExit(daemon.pid, daemon.createdUtcTicks, fact => {
            if (this.daemonRef === daemon && !this.expectedExit)
                this.recordUnexpectedExit(fact);
            observed();
        });
    }
    recordUnexpectedExit(fact) {
        if (this.unexpectedExit || !this.journal || this.expectedExit)
            return;
        const exit = this.unexpectedExit = this.journal.snapshot(fact);
        this.exitAudit = this.audit.append({ tool: 'xedit_status', argsHash: hashArgs({}), decision: 'warned',
            ok: false, code: 'unexpected_exit', daemonExited: true, daemonPid: exit.daemonPid, unexpectedExit: exit }).catch(() => { });
    }
    // Registry sweeps can win the race against the process-handle observer.
    // Bound the wait; if the handle could not be pinned report that explicitly.
    async terminalEvidence() {
        const journal = this.journal;
        if (!this.expectedExit && journal && !this.unexpectedExit) {
            if (this.exitReady)
                await Promise.race([this.exitReady, new Promise(resolve => setTimeout(resolve, 1000))]);
            if (journal !== this.journal)
                return undefined;
            this.recordUnexpectedExit({ exitCode: null, exitedAt: new Date().toISOString(), timeSource: 'observed' });
        }
        const evidence = this.unexpectedExit;
        await this.exitAudit;
        if (this.journal === journal) {
            this.stopObserving?.();
            this.stopObserving = undefined;
        }
        return evidence;
    }
    async requestStop(current, force) {
        this.expectedExit = true;
        try {
            await current.stop(force);
        }
        catch (e) {
            this.expectedExit = false;
            throw e;
        }
    }
    constructor(opts) {
        this.id = opts.id;
        this.observeExit = opts.observeExit ?? observeExit;
        // Every audit row carries the session id so concurrent sessions stay separable.
        const base = opts.audit;
        this.audit = {
            append: (record) => base.append({ ...record, sessionId: this.id }),
            appendDecision: base.appendDecision
                ? (decide) => base.appendDecision(() => ({ ...decide(), sessionId: this.id }))
                : undefined,
        };
    }
    statusFields() {
        return { ...statusFields(this.state, this.daemonRef, this.lastFlush), ...this.referencesFields(),
            ...(this.unexpectedExit ? { unexpectedExit: this.unexpectedExit } : {}),
            ...(this.target ? { launchMode: this.target.launchMode ?? "mo2" } : {}) };
    }
    /**
     * Reference-table facts for status/session receipts. `buildRefs` is what this
     * session asked the launcher for; `referencesBuilt` is what the daemon reports
     * (null when its contract does not say). The two are separate on purpose: a
     * launch without -buildrefs is not evidence that no table exists.
     */
    referencesFields() {
        const observed = this.toolset?.referencesReport?.();
        return {
            buildRefs: this.target?.buildRefs === true,
            referencesBuilt: observed?.built ?? null,
            referencesSource: observed?.source ?? (this.state.status === "ready" ? "not_observed" : "daemon_not_ready"),
        };
    }
    snapshot() {
        return { sessionId: this.id, ...this.statusFields(), target: this.target };
    }
    /**
     * Bind this runtime to a daemon that is already running (owned stock session left
     * behind by an earlier MCP process). The session id is preserved because the id is
     * chosen by the caller before adoption; everything else matches a normal launch.
     */
    adopt(daemon, target) {
        this.target = target;
        this.daemonRef = daemon;
        this.monitor(daemon);
        this.launchGeneration += 1;
        this.toolset = buildServerToolset({
            adapter: daemon.adapter,
            sessionId: this.id,
            daemonPid: daemon.pid,
            getPoseEpoch: () => !this.closing && this.state.status === "ready" && this.daemonRef === daemon && this.state.pid === daemon.pid
                ? { daemonPid: this.state.pid, readySince: this.state.since, launchGeneration: this.launchGeneration }
                : undefined,
            pendingSaveTracker: this.pendingSaveTracker,
            audit: this.audit,
        });
        this.state = { status: "ready", pid: daemon.pid, since: Date.now() };
    }
    /** Owned-edit sessions discard in-memory edits on close; closing needs no force. */
    discardOnClose() {
        return this.daemonRef?.discardEdits === true;
    }
    /** A failed launch that left no daemon behind: nothing left to inspect or stop. */
    isDefunct() {
        return this.state.status === "failed" && this.daemonRef === null;
    }
    failureError() {
        return this.state.status === "failed" ? this.state.error : undefined;
    }
    /**
     * Detect a daemon that died outside the MCP (crash, taskkill, MO2 close).
     * A dead session is retired so it cannot stay "ready" forever or eat a slot.
     */
    refreshLiveness() {
        const daemon = this.daemonRef;
        if (!daemon || (this.state.status !== "ready" && this.state.status !== "starting"))
            return "idle";
        if (!this.unexpectedExit && isPidAlive(daemon.pid))
            return "alive";
        const pid = daemon.pid;
        if (!this.expectedExit)
            this.recordUnexpectedExit({ exitCode: null, exitedAt: new Date().toISOString(), timeSource: 'observed' });
        this.clearRuntimeState({ status: "failed", error: `daemon pid ${pid} exited unexpectedly`, at: Date.now() });
        return "dead";
    }
    async dispose() {
        if (this.daemonRef) {
            try {
                await this.requestStop(this.daemonRef);
            }
            catch { /* best effort */ }
            finally {
                this.stopObserving?.();
            }
        }
    }
    /** Drop the published liveness record for this session. */
    forgetPublishedSession() {
        forgetXeditSession(this.id);
    }
    clearRuntimeState(next = { status: "not_started" }) {
        this.stopObserving?.();
        this.stopObserving = undefined;
        this.journal = undefined;
        forgetXeditSession(this.id);
        this.launchGeneration += 1;
        this.state = next;
        this.toolset = null;
        this.daemonRef = null;
        this.ordinaryCloseUnconfirmed = undefined;
        this.pendingSaveTracker.clearForSessionTransition();
    }
    async getDirtyState() {
        if (this.state.status !== "ready" || !this.daemonRef) {
            return {
                ok: false,
                body: {
                    ok: true,
                    tool: "xedit_dirty",
                    data: withPendingShutdownSave({
                        ...this.statusFields(), responsive: false,
                        observed: false, pendingShutdownSaveSource: "local_tracker",
                    }, this.pendingSaveTracker.snapshot()),
                    hint: this.notReadyHint(),
                },
            };
        }
        try {
            const probe = await refreshPendingSaveAuthority(this.daemonRef.adapter, this.pendingSaveTracker);
            if (!probe.ok) {
                const daemonError = probe.error !== null && typeof probe.error === "object"
                    ? probe.error
                    : undefined;
                const code = typeof daemonError?.code === "string" ? daemonError.code : "daemon_error";
                const message = typeof daemonError?.message === "string"
                    ? daemonError.message
                    : probe.error instanceof Error
                        ? probe.error.message
                        : "session.get_dirty_state failed";
                return {
                    ok: false,
                    body: {
                        ok: false,
                        tool: "xedit_dirty",
                        code,
                        summary: message,
                        hint: message,
                        data: withPendingShutdownSave({ ...this.statusFields(), responsive: false }, this.pendingSaveTracker.snapshot()),
                    },
                };
            }
            const result = probe.result;
            const dirtyFiles = dirtyFileNames(result.dirtyFiles);
            const unsavedChangeCount = typeof result.unsavedChangeCount === "number" && Number.isFinite(result.unsavedChangeCount)
                ? result.unsavedChangeCount
                : dirtyFiles.length;
            return {
                ok: true,
                nativeDirtyState: probe.result,
                body: {
                    ok: true,
                    tool: "xedit_dirty",
                    data: withPendingShutdownSave({
                        ...this.statusFields(),
                        dirty: result.dirty === true,
                        dirtyFiles,
                        unsavedChangeCount,
                    }, this.pendingSaveTracker.snapshot()),
                },
            };
        }
        catch (err) {
            const msg = err instanceof Error ? err.message : String(err);
            return {
                ok: false,
                body: {
                    ok: false,
                    tool: "xedit_dirty",
                    code: "daemon_error",
                    summary: msg,
                    hint: msg,
                    data: withPendingShutdownSave({ ...this.statusFields(), responsive: false }, this.pendingSaveTracker.snapshot()),
                },
            };
        }
    }
    kickoffLaunch(overrides = {}) {
        const decision = launchKickoffDecision(this.state.status, this.daemonRef !== null);
        if (!decision.allowed)
            return { kicked: false, reason: decision.reason };
        const opts = resolveLaunchOpts(overrides);
        if ("error" in opts) {
            this.clearRuntimeState({ status: "failed", error: opts.error, at: Date.now() });
            return { kicked: false, reason: opts.error };
        }
        this.target = opts;
        const launchGen = ++this.launchGeneration;
        this.state = { status: "starting", startedAt: Date.now() };
        // Fire-and-forget: this promise resolves in the background while tool calls
        // return immediately. State is mutated in the closures below.
        void (async () => {
            try {
                let daemon;
                if (opts.launchMode === "stock-read-only" || opts.launchMode === "stock-owned-edit") {
                    const approved = resolveStockApproval(opts, process.env);
                    // Owned-stock occupancy is a per-session lease: two stock sessions on
                    // different Data directories must not fight over one latch file.
                    approved.stateDir = join(approved.stateDir, "sessions", this.id);
                    mkdirSync(approved.stateDir, { recursive: true });
                    const lease = stockOccupancy(approved.stateDir);
                    if (lease.retained())
                        throw new OwnedFailure(`Owned stock occupancy already retained: ${lease.file}`, "unknown");
                    lease.acquire();
                    try {
                        const v = await openStockOwned(approved);
                        daemon = { pid: v.owner.pid, createdUtcTicks: v.owner.ticks, adapter: v.adapter, readOnly: true, discardEdits: opts.launchMode === "stock-owned-edit", owner: ownerEvidence(v.owner), waitForExit: async () => false,
                            stop: async () => { await v.close(); lease.release(); } };
                        lease.update(daemon.owner ?? {});
                    }
                    catch (e) {
                        if (e instanceof OwnedFailure && e.residual === "none")
                            lease.release();
                        else {
                            this.stockResidual = { occupancyFile: lease.file, detail: e instanceof OwnedFailure && e.owner ? ownerEvidence(e.owner) : undefined };
                            lease.update(this.stockResidual);
                        }
                        throw e;
                    }
                }
                else
                    daemon = await launchDaemon(opts);
                if (launchGen !== this.launchGeneration) {
                    try {
                        await daemon.stop();
                    }
                    catch {
                        /* best effort */
                    }
                    return;
                }
                this.daemonRef = daemon;
                this.monitor(daemon);
                this.toolset = buildServerToolset({
                    adapter: daemon.adapter,
                    sessionId: this.id,
                    daemonPid: daemon.pid,
                    getPoseEpoch: () => !this.closing && this.state.status === "ready" &&
                        this.launchGeneration === launchGen && this.daemonRef === daemon && this.state.pid === daemon.pid
                        ? { daemonPid: this.state.pid, readySince: this.state.since, launchGeneration: launchGen }
                        : undefined,
                    pendingSaveTracker: this.pendingSaveTracker,
                    audit: this.audit,
                });
                this.state = { status: "ready", pid: daemon.pid, since: Date.now() };
                // Sibling MCPs (bgs-scene) resolve this session id to the daemon pid,
                // the game and the Data directory from this record.
                try {
                    recordXeditSession({
                        sessionId: this.id,
                        daemonPid: daemon.pid,
                        createdUtcTicks: daemon.createdUtcTicks,
                        gameMode: opts.gameMode ?? "",
                        dataPath: opts.dataPath,
                        pluginsFile: opts.pluginsFile,
                        launchMode: opts.launchMode ?? "mo2",
                        moRoot: opts.moRoot,
                        moProfile: opts.moProfile,
                        readySince: this.state.since,
                    });
                }
                catch {
                    // Registry publication is advisory; a failed write must not fail the launch.
                }
            }
            catch (err) {
                const msg = err instanceof Error ? err.message : String(err);
                if (launchGen !== this.launchGeneration) {
                    return;
                }
                this.state = { status: "failed", error: msg, at: Date.now(), blocker: err instanceof OwnedFailure ? stockDataOccupancy(msg) : undefined };
                forgetXeditSession(this.id);
                if (err instanceof RetainedLaunchError)
                    this.ordinaryCloseUnconfirmed = err;
                this.daemonRef = null;
                this.toolset = null;
            }
        })();
        return { kicked: true };
    }
    async handleTool(name, args) {
        if (this.closing)
            return jsonResult({ ok: false, tool: name, code: "lifecycle_busy", summary: "Waiting for owned daemon exit." }, true);
        const closeRequest = name === "xedit_stop" || name === "xedit_restart";
        const discard = name === "xedit_stop" && args.discard === true;
        if (discard && (args.force === true || args.session !== this.id)) {
            return jsonResult({ ok: false, tool: name, code: "invalid_request", summary: "discard:true requires the exact session ID and cannot be combined with force:true." }, true);
        }
        if (discard && this.activeCalls !== 0) {
            return jsonResult({ ok: false, tool: name, code: "lifecycle_busy", summary: "Wait for this session's in-flight calls before discarding edits." }, true);
        }
        if (closeRequest)
            this.closing = true;
        else
            this.activeCalls++;
        try {
            if (this.ordinaryCloseUnconfirmed) {
                // Retain the original launcher identity until a later probe proves exit.
                // Do not ask a recycled PID for dirty this.state or issue a second close after exit.
                if (closeRequest || name === "xedit_health") {
                    if (await this.ordinaryCloseUnconfirmed.waitForExit(1_000))
                        this.clearRuntimeState();
                }
                if (this.ordinaryCloseUnconfirmed && (name === "xedit_start" || !this.daemonRef && closeRequest)) {
                    return jsonResult({ ok: false, tool: name, code: "close_unconfirmed", summary: "Waiting for confirmed original xEdit exit.", data: this.statusFields() }, true);
                }
            }
            if (this.stockResidual)
                return jsonResult({ ok: false, tool: name, code: "retained_owned_process", data: { ...this.statusFields(), residual: this.stockResidual }, summary: "An owned read-only attempt remains unresolved; inspect the occupancy evidence. No new process was started." }, true);
            // ---- LIFECYCLE / HEALTH tools (always non-blocking) ----
            if (name === "xedit_status") {
                if (this.refreshLiveness() === "dead") {
                    return jsonResult({
                        ok: false,
                        tool: name,
                        code: "session_dead",
                        summary: `Session ${this.id}: the xEdit daemon exited unexpectedly; the session is retired.`,
                        data: this.statusFields(),
                    }, true);
                }
                return jsonResult({ ok: true, tool: name, data: this.statusFields() });
            }
            if (name === "xedit_start") {
                // Extract override args (all optional). Unknown extra keys ignored.
                const overrides = {
                    launchMode: args.launchMode,
                    moRoot: typeof args.moRoot === "string" ? args.moRoot : undefined,
                    launcherPath: typeof args.launcherPath === "string" ? args.launcherPath : undefined,
                    gameMode: typeof args.gameMode === "string" ? args.gameMode : undefined,
                    dataPath: typeof args.dataPath === "string" ? args.dataPath : undefined,
                    pluginsFile: typeof args.pluginsFile === "string" ? args.pluginsFile : undefined,
                    iKnowWhatImDoing: args.iKnowWhatImDoing === true ? true : undefined,
                    starfieldRedPill: args.starfieldRedPill === false ? false : undefined,
                    moProfile: typeof args.moProfile === "string" ? args.moProfile : undefined,
                    buildRefs: typeof args.buildRefs === "boolean" ? args.buildRefs : undefined,
                };
                // The reference build is fixed at launch. Telling the caller to restart is more
                // useful than silently starting a session whose referenced_by will refuse.
                if (typeof args.buildRefs === "boolean" && this.state.status === "ready"
                    && args.buildRefs !== (this.target?.buildRefs === true)) {
                    return jsonResult({
                        ok: false,
                        tool: name,
                        code: "restart_required",
                        summary: `Session ${this.id} is already ready with buildRefs=${this.target?.buildRefs === true}; the reference build is chosen at launch.`,
                        data: { ...this.statusFields(), requestedBuildRefs: args.buildRefs },
                        hint: `Call xedit_restart({ buildRefs: ${args.buildRefs}, force: true }) to relaunch with the reference build ${args.buildRefs ? "on" : "off"}.`,
                    }, true);
                }
                const changed = this.state.status === "not_started" ? [] : targetChangeConflict(this.target, overrides);
                if (changed.length) {
                    return jsonResult({
                        ok: false,
                        tool: name,
                        code: "target_change_requires_stop",
                        summary: `Session ${this.id} is already ${this.state.status} for its current target; stop or restart it before changing ${changed.join(", ")}.`,
                        data: { ...this.statusFields(), target: this.target, changed },
                    }, true);
                }
                const kick = this.kickoffLaunch(overrides);
                const body = {
                    ok: true,
                    tool: name,
                    data: this.statusFields(),
                    kicked: kick.kicked,
                    message: kick.kicked
                        ? "Daemon launch initiated in the background. Poll xedit_status until status='ready'."
                        : kick.reason === "already_ready"
                            ? "Daemon is already ready."
                            : kick.reason === "already_starting"
                                ? "Daemon launch already in progress. Poll xedit_status until status='ready'."
                                : kick.reason === "retained_managed_process"
                                    ? lifecycleNotReadyHint(this.state.status, this.daemonRef !== null, this.lastFlush)
                                    : (kick.reason ?? "Launch could not be initiated."),
                };
                return jsonResult(body);
            }
            if (name === "xedit_health") {
                if (this.state.status === "failed" && this.daemonRef && this.lastFlush?.daemonExited === false) {
                    const current = this.daemonRef;
                    const updated = await retryFailedFlushExit({
                        waitForExit: current.waitForExit,
                        tracker: this.pendingSaveTracker,
                        lastFlush: this.lastFlush,
                        timeoutMs: 1_000,
                        onConfirmedExit: (summary) => {
                            this.lastFlush = summary;
                            this.clearRuntimeState();
                        },
                    });
                    if (updated) {
                        return jsonResult({
                            ok: true,
                            tool: name,
                            data: { ...this.statusFields(), responsive: false },
                            message: "Delayed xEdit exit confirmed; lifecycle state cleared.",
                        });
                    }
                }
                if (this.state.status !== "ready" || !this.daemonRef) {
                    return jsonResult({
                        ok: true,
                        tool: name,
                        data: { ...this.statusFields(), responsive: false },
                        hint: this.notReadyHint(),
                    });
                }
                try {
                    const ping = await this.daemonRef.adapter.call({ command: "system.ping", args: {} });
                    return jsonResult({
                        ok: true,
                        tool: name,
                        data: {
                            ...this.statusFields(),
                            responsive: ping.ok === true,
                            pingEnvelope: ping,
                        },
                    });
                }
                catch (err) {
                    const msg = err instanceof Error ? err.message : String(err);
                    return jsonResult({
                        ok: true,
                        tool: name,
                        data: {
                            ...this.statusFields(),
                            responsive: false,
                            pingError: msg,
                        },
                        hint: "Daemon claimed ready but did not respond to system.ping. It may be a zombie; consider restarting MO2.",
                    });
                }
            }
            if (name === "xedit_dirty") {
                const dirty = await this.getDirtyState();
                return jsonResult(dirty.body, !dirty.body.ok);
            }
            // An owned-edit session discards its in-memory edits by design: a plain stop is the
            // only close path it offers, and force/flush stay refused.
            if (this.daemonRef?.readOnly && ((name === "xedit_stop" || name === "xedit_restart") && args.force === true || name === "xedit_flush")) {
                return jsonResult({ ok: false, tool: name, code: "readonly_policy_denied", summary: "Owned Stock sessions never force-close, flush or save." }, true);
            }
            if (name === "xedit_flush") {
                if (this.state.status !== "ready" || !this.daemonRef) {
                    return jsonResult({
                        ok: false,
                        tool: name,
                        code: "not_ready",
                        summary: `Daemon is not ready (status='${this.state.status}').`,
                        data: this.statusFields(),
                        hint: "Call xedit_start, then poll xedit_status until status='ready'.",
                    }, true);
                }
                const current = this.daemonRef;
                const flush = makeFlushHandler({
                    adapter: current.adapter,
                    tracker: this.pendingSaveTracker,
                    waitForExit: current.waitForExit,
                    getContext: () => ({ sessionId: this.id, daemonPid: current.pid }),
                    audit: this.audit,
                    onConfirmedExit: (summary) => {
                        this.lastFlush = summary;
                        this.clearRuntimeState();
                    },
                    onExitFailure: (message, summary) => {
                        if (summary)
                            this.lastFlush = summary;
                        this.state = { status: "failed", error: message, at: Date.now() };
                        this.toolset = null;
                    },
                });
                this.expectedExit = true;
                try {
                    const env = await flush(args);
                    return jsonResult(env, !env.ok);
                }
                finally {
                    if (this.daemonRef === current && this.state.status === 'ready')
                        this.expectedExit = false;
                }
            }
            if (name === "xedit_stop") {
                const force = args.force === true;
                if (discard && (this.state.status !== "ready" || this.target?.launchMode !== "mo2" || !this.toolset || !this.daemonRef || this.daemonRef.readOnly)) {
                    return jsonResult({ ok: false, tool: name, code: "discard_not_safe", summary: "Scoped discard requires a ready MO2 session with tracked in-memory edits." }, true);
                }
                const dirty = this.state.status === "ready" ? await this.getDirtyState() : undefined;
                const dirtyDecision = this.state.status === "ready"
                    ? dirtyProbeLifecycleDecision("stop", dirty?.ok === true, force)
                    : { allowed: true, operation: "stop" };
                if (!dirtyDecision.allowed) {
                    await this.audit.append({
                        tool: name,
                        argsHash: hashArgs(args),
                        decision: "refused",
                        ok: false,
                        code: dirtyDecision.code,
                        daemonPid: this.daemonRef?.pid,
                        force,
                        risk: "dirty_state_probe_unavailable",
                        dirtyStateProbeUnavailable: true,
                    });
                    return jsonResult({
                        ok: false,
                        tool: name,
                        code: dirtyDecision.code,
                        summary: "Could not verify xEdit dirty this.state. Refusing to stop without force=true.",
                        data: dirty?.body.data,
                        hint: "Retry xedit_dirty, or use force=true to explicitly accept the unavailable dirty-this.state readback risk.",
                    }, true);
                }
                const dirtyStateProbeRisk = dirtyDecision.risk
                    ? { risk: dirtyDecision.risk, force: true }
                    : undefined;
                const pendingRisk = this.discardOnClose() ? undefined : pendingSaveLifecycleRisk("stop", this.pendingSaveTracker.snapshot(), force);
                if (pendingRisk && "code" in pendingRisk) {
                    return jsonResult({ ok: false, tool: name, ...pendingRisk }, true);
                }
                const discardedFiles = discard && dirty?.ok && this.toolset
                    ? explicitDiscardCandidates(dirty.nativeDirtyState, this.toolset.unsavedCreatedFiles()) : undefined;
                if (discard && !discardedFiles) {
                    await this.audit.append({ tool: name, argsHash: hashArgs(args), decision: "refused", ok: false,
                        code: "discard_not_safe", daemonPid: this.daemonRef?.pid });
                    return jsonResult({ ok: false, tool: name, code: "discard_not_safe",
                        summary: "Cannot verify that all changes belong to unsaved plugins created by this MCP session.", data: dirty?.body.data }, true);
                }
                if (this.state.status === "not_started") {
                    if (pendingRisk && "abandonment" in pendingRisk) {
                        await this.audit.append({
                            tool: name,
                            argsHash: hashArgs(args),
                            decision: "warned",
                            ok: true,
                            risk: pendingRisk.risk,
                            pendingShutdownSave: pendingRisk.pendingShutdownSave,
                            force,
                            dirtyStateProbeUnavailable: dirtyStateProbeRisk !== undefined,
                        });
                        this.clearRuntimeState();
                    }
                    return jsonResult({
                        ok: true,
                        tool: name,
                        data: this.statusFields(),
                        message: "Daemon already stopped.",
                        ...(pendingRisk && "abandonment" in pendingRisk ? { risk: pendingRisk } : {}),
                        ...(dirtyStateProbeRisk ? { dirtyStateProbeRisk } : {}),
                    });
                }
                if (this.state.status === "ready") {
                    if (dirty?.ok) {
                        const data = dirty.body.data;
                        // Owned-edit sessions are meant to be closed while dirty: the edits are in-memory only.
                        if (data.dirty && !force && !discard && !this.discardOnClose()) {
                            return jsonResult({
                                ok: false,
                                tool: name,
                                code: "dirty_state",
                                summary: "xEdit has unsaved changes. Refusing to stop without force=true.",
                                data,
                                hint: "To throw away only new, unsaved test plugins created by this session, call xedit_stop with the session ID and discard:true. Otherwise resolve the dirty files before closing.",
                            }, true);
                        }
                    }
                }
                if (this.state.status === "starting")
                    return jsonResult({ ok: false, tool: name, code: "lifecycle_busy", summary: "Launch in progress; no second launch was started." }, true);
                const current = this.daemonRef;
                if (pendingRisk && "abandonment" in pendingRisk) {
                    await this.audit.append({
                        tool: name,
                        argsHash: hashArgs(args),
                        decision: "warned",
                        ok: true,
                        daemonPid: this.state.status === "ready" ? this.state.pid : undefined,
                        risk: pendingRisk.risk,
                        pendingShutdownSave: pendingRisk.pendingShutdownSave,
                        force,
                        dirtyStateProbeUnavailable: dirtyStateProbeRisk !== undefined,
                    });
                }
                else if (dirtyStateProbeRisk) {
                    await this.audit.append({
                        tool: name,
                        argsHash: hashArgs(args),
                        decision: "warned",
                        ok: true,
                        daemonPid: this.state.status === "ready" ? this.state.pid : undefined,
                        risk: dirtyStateProbeRisk.risk,
                        force,
                        dirtyStateProbeUnavailable: true,
                    });
                }
                if (current) {
                    // A normal GUI close invokes SaveChanged on a dirty daemon. After the
                    // narrow discard check, use the pinned no-save stop primitive instead.
                    try {
                        await this.requestStop(current, force || Boolean(discardedFiles?.length));
                    }
                    catch (e) {
                        if (!current.readOnly)
                            this.ordinaryCloseUnconfirmed = current;
                        return jsonResult({ ok: false, tool: name, code: current.readOnly ? "owned_close_unconfirmed" : "close_unconfirmed", summary: String(e), data: this.statusFields() }, true);
                    }
                }
                this.clearRuntimeState();
                if (discardedFiles?.length)
                    await this.audit.append({ tool: name, argsHash: hashArgs(args), decision: "ok", ok: true,
                        daemonPid: current?.pid, daemonExited: true, discardedFiles });
                return jsonResult({
                    ok: true,
                    tool: name,
                    data: { status: "not_started", ...(discardedFiles ? { discardedFiles } : {}) },
                    message: "Daemon stopped and MCP runtime state cleared.",
                    ...(pendingRisk && "abandonment" in pendingRisk ? { risk: pendingRisk } : {}),
                    ...(dirtyStateProbeRisk ? { dirtyStateProbeRisk } : {}),
                });
            }
            if (name === "xedit_restart") {
                const force = args.force === true;
                const dirty = this.state.status === "ready" ? await this.getDirtyState() : undefined;
                const dirtyDecision = this.state.status === "ready"
                    ? dirtyProbeLifecycleDecision("restart", dirty?.ok === true, force)
                    : { allowed: true, operation: "restart" };
                if (!dirtyDecision.allowed) {
                    await this.audit.append({
                        tool: name,
                        argsHash: hashArgs(args),
                        decision: "refused",
                        ok: false,
                        code: dirtyDecision.code,
                        daemonPid: this.daemonRef?.pid,
                        force,
                        risk: "dirty_state_probe_unavailable",
                        dirtyStateProbeUnavailable: true,
                    });
                    return jsonResult({
                        ok: false,
                        tool: name,
                        code: dirtyDecision.code,
                        summary: "Could not verify xEdit dirty this.state. Refusing to restart without force=true.",
                        data: dirty?.body.data,
                        hint: "Retry xedit_dirty, or use force=true to explicitly accept the unavailable dirty-this.state readback risk.",
                    }, true);
                }
                const dirtyStateProbeRisk = dirtyDecision.risk
                    ? { risk: dirtyDecision.risk, force: true }
                    : undefined;
                const pendingRisk = pendingSaveLifecycleRisk("restart", this.pendingSaveTracker.snapshot(), force);
                if (pendingRisk && "code" in pendingRisk) {
                    return jsonResult({ ok: false, tool: name, ...pendingRisk }, true);
                }
                const overrides = {
                    launchMode: args.launchMode,
                    moRoot: typeof args.moRoot === "string" ? args.moRoot : undefined,
                    launcherPath: typeof args.launcherPath === "string" ? args.launcherPath : undefined,
                    gameMode: typeof args.gameMode === "string" ? args.gameMode : undefined,
                    dataPath: typeof args.dataPath === "string" ? args.dataPath : undefined,
                    pluginsFile: typeof args.pluginsFile === "string" ? args.pluginsFile : undefined,
                    iKnowWhatImDoing: args.iKnowWhatImDoing === true ? true : undefined,
                    starfieldRedPill: args.starfieldRedPill === false ? false : undefined,
                    moProfile: typeof args.moProfile === "string" ? args.moProfile : undefined,
                    buildRefs: typeof args.buildRefs === "boolean" ? args.buildRefs : undefined,
                };
                if (this.state.status === "ready") {
                    if (dirty?.ok) {
                        const data = dirty.body.data;
                        if (data.dirty && !force) {
                            return jsonResult({
                                ok: false,
                                tool: name,
                                code: "dirty_state",
                                summary: "xEdit has unsaved changes. Refusing to restart without force=true.",
                                data,
                                hint: "Either save the dirty files first, or call xedit_restart({ force: true, ... }) to abandon the in-memory edits and relaunch with the new overrides.",
                            }, true);
                        }
                    }
                }
                if (this.state.status === "starting")
                    return jsonResult({ ok: false, tool: name, code: "lifecycle_busy", summary: "Launch in progress; no second launch was started." }, true);
                const current = this.daemonRef;
                if (pendingRisk && "abandonment" in pendingRisk) {
                    await this.audit.append({
                        tool: name,
                        argsHash: hashArgs(args),
                        decision: "warned",
                        ok: true,
                        daemonPid: this.state.status === "ready" ? this.state.pid : undefined,
                        risk: pendingRisk.risk,
                        pendingShutdownSave: pendingRisk.pendingShutdownSave,
                        force,
                        dirtyStateProbeUnavailable: dirtyStateProbeRisk !== undefined,
                    });
                }
                else if (dirtyStateProbeRisk) {
                    await this.audit.append({
                        tool: name,
                        argsHash: hashArgs(args),
                        decision: "warned",
                        ok: true,
                        daemonPid: this.state.status === "ready" ? this.state.pid : undefined,
                        risk: dirtyStateProbeRisk.risk,
                        force,
                        dirtyStateProbeUnavailable: true,
                    });
                }
                if (current) {
                    try {
                        await this.requestStop(current, force);
                    }
                    catch (e) {
                        if (!current.readOnly)
                            this.ordinaryCloseUnconfirmed = current;
                        return jsonResult({ ok: false, tool: name, code: current.readOnly ? "owned_close_unconfirmed" : "close_unconfirmed", summary: String(e), data: this.statusFields() }, true);
                    }
                }
                this.clearRuntimeState();
                const kick = this.kickoffLaunch(overrides);
                return jsonResult({
                    ok: true,
                    tool: name,
                    data: this.statusFields(),
                    kicked: kick.kicked,
                    message: kick.kicked
                        ? "Daemon restart initiated in the background. Poll xedit_status until status='ready'."
                        : (kick.reason ?? "Restart could not be initiated."),
                    ...(pendingRisk && "abandonment" in pendingRisk ? { risk: pendingRisk } : {}),
                    ...(dirtyStateProbeRisk ? { dirtyStateProbeRisk } : {}),
                });
            }
            // ---- DOMAIN tools ----
            if (name === "xedit_session") {
                if (this.state.status === "ready" && this.toolset) {
                    try {
                        const env = await this.toolset.invoke("xedit_session", args);
                        return jsonResult(env, !env.ok);
                    }
                    catch (err) {
                        const msg = err instanceof Error ? err.message : String(err);
                        return jsonResult({ ok: false, tool: name, code: "internal_error", summary: msg, hint: msg }, true);
                    }
                }
                // Not ready: auto-kick the launch if not yet started, then surface status.
                if (this.state.status === "not_started") {
                    this.kickoffLaunch();
                }
                return jsonResult({
                    ok: true,
                    tool: name,
                    data: this.statusFields(),
                    // A pre-ready xedit_session builds no context (there is no daemon to read),
                    // so it cannot be counted as "the one xedit_session call". Say so here
                    // instead of letting the next domain tool refuse with state_violation.
                    contextEstablished: false,
                    hint: this.state.status === "starting" || this.state.status === "not_started"
                        ? `${this.notReadyHint()} The session context is built only once the daemon is ready; call xedit_session again after status='ready' (other domain tools also re-observe automatically).`
                        : this.notReadyHint(),
                });
            }
            // Other domain tools require ready
            if (this.state.status !== "ready" || !this.toolset) {
                return jsonResult({
                    ok: false,
                    tool: name,
                    code: "not_ready",
                    summary: `Daemon is not ready (status='${this.state.status}').`,
                    data: this.statusFields(),
                    hint: this.notReadyHint(),
                }, true);
            }
            // The domain tools read the session context that xedit_session builds. It is
            // per-toolset, so it is lost when the toolset is rebuilt (adoption after an MCP
            // restart, a relaunch) and it was never built if xedit_session ran while the
            // daemon was still starting. Re-observe here rather than refusing a call the
            // caller has already prepared.
            let contextAutoObserved = false;
            if (!this.toolset.contextEstablished()) {
                try {
                    const observed = await this.toolset.invoke("xedit_session", {});
                    contextAutoObserved = observed.ok === true;
                }
                catch {
                    // Fall through: the tool itself reports a precise state_violation.
                }
            }
            try {
                const env = await this.toolset.invoke(name, args);
                if (contextAutoObserved && env.ok) {
                    return jsonResult({
                        ...env,
                        data: env.data && typeof env.data === "object" && !Array.isArray(env.data)
                            ? { ...env.data, contextAutoObserved: true }
                            : { contextAutoObserved: true, result: env.data },
                    }, !env.ok);
                }
                return jsonResult(env, !env.ok);
            }
            catch (err) {
                const msg = err instanceof Error ? err.message : String(err);
                return jsonResult({ ok: false, tool: name, code: "internal_error", summary: msg, hint: msg }, true);
            }
        }
        finally {
            if (closeRequest)
                this.closing = false;
            else
                this.activeCalls--;
        }
    }
}
//# sourceMappingURL=runtime.js.map