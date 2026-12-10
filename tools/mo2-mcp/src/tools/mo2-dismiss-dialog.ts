/**
 * mo2_dismiss_dialog — T2 plan/apply: click an acknowledgement button of a modal
 * MO2 dialog so startup can continue, without a human touching the desktop.
 *
 * Why this exists: a failing MO2 Python plugin makes MO2 raise a modal error box
 * BEFORE it creates its main window, so the organizer never finishes starting and
 * an agent that waits for the control-plane bridge waits forever. The machine-level
 * watchdog (scheduled task DSH-Mo2DialogWatcher) already dismisses informational
 * dialogs on its own; this tool is the explicit, audited path for an agent that
 * wants to see and confirm the action.
 *
 * Safety rule (load-bearing): only a dialog whose buttons are ALL acknowledgements
 * (OK / Close / 确定 / 关闭 ...) is clickable. A dialog that offers a real choice
 * (yes/no/cancel, save/discard, delete, overwrite ...) is reported as
 * `dialog_requires_manual_decision` and never clicked — neither here nor in the
 * watchdog.
 *
 * The dialog reading/clicking itself lives in `mo2-dialogs\probe.ps1` (dot-sources
 * lib.ps1, the same implementation the watchdog and mo2-launch.ps1 use).
 */
import { z } from "zod";
import { execFile } from "node:child_process";
import { existsSync } from "node:fs";
import { join } from "node:path";
import { promisify } from "node:util";
import { registerTool } from "../tool-registry.js";
import { routeToPlanApply, type PlanApplyHandler } from "../plan-apply.js";
import { requireBoundContext } from "../binding.js";
import { dialogsStateDir, readStartupErrors } from "../mo2-dialog-state.js";

const execFileP = promisify(execFile);

const inputSchema = z.discriminatedUnion("mode", [
  z.object({
    mode: z.literal("plan"),
    /** Only consider dialogs whose title contains this substring. */
    title_contains: z.string().optional(),
    /** Target one specific dialog handle (from mo2_status.blockingDialogs[].hwnd). */
    hwnd: z.string().optional(),
    /** Force a specific button label; must still be an acknowledgement button. */
    button: z.string().optional(),
  }),
  z.object({ mode: z.literal("apply"), plan_id: z.string().min(1), lease_token: z.string().min(1) }),
]);

export interface ProbeDialog {
  title: string;
  body: string;
  buttons: string[];
  disposition: "dismiss" | "dismissed" | "dismiss_failed" | "blocking" | string;
  reason?: string;
  clickedButton?: string | null;
  recommendedButton?: string;
  hwnd?: string;
  class?: string;
  source?: string;
}

export interface ProbeResult {
  at?: string;
  mo2Running: boolean;
  root?: string;
  instance?: string | null;
  pid?: number;
  mainWindowVisible?: boolean;
  mainWindowTitle?: string;
  dialogs: ProbeDialog[];
  startupErrors?: unknown[];
  logPath?: string;
  windowStartUtc?: string | null;
}

export function probeScriptPath(): string {
  const explicit = process.env.BGS_MO2_DIALOG_PROBE?.trim();
  if (explicit) return explicit;
  return join(dialogsStateDir(), "probe.ps1");
}

type ProbeRunner = (args: string[]) => Promise<string>;

let probeRunner: ProbeRunner = async (args) => {
  const { stdout } = await execFileP("pwsh", args, { timeout: 30_000, windowsHide: true });
  return stdout.toString();
};

/** Test seam: replace the pwsh invocation with a fake. */
export function _setProbeRunnerForTests(runner: ProbeRunner | null): void {
  probeRunner = runner ?? (async (args) => {
    const { stdout } = await execFileP("pwsh", args, { timeout: 30_000, windowsHide: true });
    return stdout.toString();
  });
}

async function runProbe(root: string, opts: { dismiss?: boolean; hwnd?: string } = {}): Promise<ProbeResult> {
  const script = probeScriptPath();
  if (!existsSync(script)) {
    throw new Error(`mo2_dialog_probe_missing: ${script} (set BGS_MO2_DIALOG_PROBE or install D:\\RE\\.dsh\\tools\\mo2-dialogs)`);
  }
  const args = ["-NoProfile", "-File", script, "-Root", root, "-Json"];
  if (opts.dismiss) args.push("-Dismiss");
  if (opts.hwnd) args.push("-OnlyHwnd", opts.hwnd);
  const raw = await probeRunner(args);
  const trimmed = raw.trim();
  if (!trimmed) throw new Error("mo2_dialog_probe_empty: probe returned no JSON");
  return JSON.parse(trimmed) as ProbeResult;
}

function bodyLines(text: string | undefined): string[] {
  if (!text) return [];
  return text.split(/\r?\n/).map((l) => l.trim()).filter((l) => l.length > 0);
}

function firstLine(text: string | undefined): string {
  const line = bodyLines(text)[0] ?? "";
  return line.slice(0, 300);
}

/**
 * Plan-time body summary. A plugin-init failure body is a traceback, so the useful
 * pair is the header line ("failed to initialize plugin ...") plus the final
 * exception line ("NameError: ..."); showing only the first line hides the reason.
 */
function bodySummary(text: string | undefined): string {
  const lines = bodyLines(text);
  if (lines.length === 0) return "";
  const first = lines[0].slice(0, 240);
  if (lines.length === 1) return first;
  const last = lines[lines.length - 1].slice(0, 240);
  return `${first} ... ${last}`;
}

function selectDialog(
  probe: ProbeResult,
  args: Record<string, unknown>,
): ProbeDialog | null {
  let dialogs = probe.dialogs ?? [];
  const title = typeof args.title_contains === "string" ? args.title_contains.trim() : "";
  const hwnd = typeof args.hwnd === "string" ? args.hwnd.trim() : "";
  if (hwnd) dialogs = dialogs.filter((d) => d.hwnd === hwnd);
  if (title) dialogs = dialogs.filter((d) => d.title.toLowerCase().includes(title.toLowerCase()));
  if (dialogs.length === 0) return null;
  return dialogs[0];
}

const handler: PlanApplyHandler = {
  toolName: "mo2_dismiss_dialog",
  // The plan phase is pure read and the mutation touches no files, so no
  // filesystem lease lock should be taken for a profile-level surface.
  acquirePlanLock: false,
  async buildPlan(args, ctx) {
    const bound = requireBoundContext(ctx);
    const probe = await runProbe(bound.config.mo2Root);
    if (!probe.mo2Running) {
      throw new Error("mo2_not_running: no ModOrganizer.exe is running for this instance, so there is no dialog to dismiss");
    }
    const dialog = selectDialog(probe, args);
    if (!dialog) {
      throw new Error(
        `no_matching_dialog: no modal dialog is open (dialogs seen: ${(probe.dialogs ?? []).map((d) => `'${d.title}'`).join(", ") || "none"})`,
      );
    }
    if (dialog.disposition !== "dismiss") {
      throw new Error(
        `dialog_requires_manual_decision: '${dialog.title}' offers [${(dialog.buttons ?? []).join(" / ")}] - that is a real choice, so it is recorded and never clicked. Body: ${firstLine(dialog.body)}`,
      );
    }
    const requested = typeof args.button === "string" ? args.button.trim() : "";
    if (requested && !(dialog.buttons ?? []).includes(requested)) {
      throw new Error(
        `unknown_button: '${requested}' is not one of the dialog's buttons [${(dialog.buttons ?? []).join(" / ")}]`,
      );
    }
    const body = bodySummary(dialog.body);
    return {
      diff:
        `dismiss '${dialog.title}' (dialog ${dialog.hwnd}) by clicking '${dialog.recommendedButton ?? dialog.buttons[0]}'` +
        (body ? ` — dialog body: ${body}` : ""),
      affectedFiles: [],
      targets: [],
    };
  },
  async applyMutation(plan, ctx) {
    const bound = requireBoundContext(ctx);
    const planned = plan.args;
    const root = bound.config.mo2Root;
    // Re-read right before clicking: the dialog may already be gone (the
    // watchdog or a human answered it), in which case there is nothing to click.
    const before = await runProbe(root);
    const dialog = selectDialog(before, planned);
    if (!dialog) {
      const startup = await readStartupErrors(root).catch(() => null);
      return {
        dismissed: false,
        already_gone: true,
        note: "the dialog was already gone before this apply (the watcher or a human answered it)",
        mainWindowVisible: before.mainWindowVisible ?? false,
        startupErrors: startup?.records ?? [],
      };
    }
    if (dialog.disposition !== "dismiss") {
      throw new Error(
        `dialog_requires_manual_decision: '${dialog.title}' now offers [${(dialog.buttons ?? []).join(" / ")}]; not clicking`,
      );
    }
    const clicked = typeof planned.button === "string" && planned.button.trim()
      ? planned.button.trim()
      : (dialog.recommendedButton ?? dialog.buttons[0]);
    const after = await runProbe(root, { dismiss: true, hwnd: dialog.hwnd });
    const afterDialog = (after.dialogs ?? []).find((d) => d.hwnd === dialog.hwnd) ?? null;
    const dismissed = afterDialog?.disposition === "dismissed" || afterDialog === null;
    // Give MO2 a moment, then confirm the dialog is really gone and report where
    // startup got to, so the caller can decide whether to keep waiting.
    await new Promise((resolve) => setTimeout(resolve, 600));
    const confirm = await runProbe(root);
    const stillPresent = (confirm.dialogs ?? []).some((d) => d.hwnd === dialog.hwnd);
    const startup = await readStartupErrors(root).catch(() => null);
    return {
      dismissed: dismissed && !stillPresent,
      clickedButton: dismissed ? clicked : null,
      still_present: stillPresent,
      title: dialog.title,
      dialog_body: dialog.body,
      buttons: dialog.buttons,
      main_window_visible: confirm.mainWindowVisible ?? false,
      main_window_title: confirm.mainWindowTitle ?? "",
      mo2_running: confirm.mo2Running,
      startup_errors_count: (startup?.records ?? []).length,
      startup_errors: (startup?.records ?? []).slice(-5),
    };
  },
};

registerTool({
  name: "mo2_dismiss_dialog",
  tier: "T2",
  description:
    "Click an acknowledgement button (OK/Close) on a modal MO2 dialog that is blocking startup, after showing its title/body/buttons in the plan. Refuses dialogs that offer a consequential choice (yes/no/save/delete/...): those are reported for a human. Plan/apply.",
  inputSchema,
  handler: (args, ctx) =>
    routeToPlanApply(handler, args, ctx, ctx.plans, ctx.snapshots) as Promise<unknown>,
});


