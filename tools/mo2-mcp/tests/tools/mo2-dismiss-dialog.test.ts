import { describe, it, expect, afterEach } from "vitest";
import { writeFile, mkdir } from "node:fs/promises";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { getTool } from "../../src/tool-registry.js";
import { BindingManager, type BindingManagerOptions } from "../../src/binding.js";
import { PlanCache } from "../../src/plan-apply.js";
import { SnapshotManager } from "../../src/snapshot.js";
import { AuditLogger } from "../../src/audit.js";
import type { Config, RawConfig } from "../../src/config.js";
import type { ToolContext } from "../../src/types.js";
import { _setProbeRunnerForTests } from "../../src/tools/mo2-dismiss-dialog.js";
// Static side-effect imports: the registry is populated when the module first loads,
// so clearing it later would wipe the registration without re-running the module.
import "../../src/tools/mo2-dismiss-dialog.js";
import "../../src/tools/mo2-session.js";

const ROOT = "C:\\softwares\\TES Skyrim JL V3\\Mod Organizer 2";
const ORIGINAL_PROBE = process.env.BGS_MO2_DIALOG_PROBE;
const ORIGINAL_STATE = process.env.BGS_MO2_DIALOGS_DIR;

afterEach(() => {
  _setProbeRunnerForTests(null);
  if (ORIGINAL_PROBE === undefined) delete process.env.BGS_MO2_DIALOG_PROBE;
  else process.env.BGS_MO2_DIALOG_PROBE = ORIGINAL_PROBE;
  if (ORIGINAL_STATE === undefined) delete process.env.BGS_MO2_DIALOGS_DIR;
  else process.env.BGS_MO2_DIALOGS_DIR = ORIGINAL_STATE;
});

function configFor(root: string): Config {
  return {
    mo2Root: root,
    permissionCeiling: "metadata-editable" as RawConfig["permission_ceiling"],
    allowedProfiles: ["Default"],
    deny: [],
    snapshotRoot: join(root, ".mo2-mcp", "snapshots"),
    auditRoot: join(root, ".mo2-mcp", "audit"),
  };
}

function bindingOpts(): BindingManagerOptions {
  return {
    loadConfig: async ({ mo2Root }) => configFor(mo2Root),
    readMoIni: async () => ({
      general: { game: "skyrimse", gameName: "Skyrim Special Edition", gamePath: "C:/Games/Skyrim" },
      settings: { modDirectory: "C:/MO2/mods" },
    }),
    detectMo2Running: async () => ({
      processRunning: true,
      sharedMemoryPresent: false,
      profileLockHeld: false,
      online: true,
      confidence: "low",
    }),
    createSidecarClient: () => ({ async start() {}, async stop() {}, isReady: () => false }) as never,
    createPipeClient: () => ({ async discoverAndConnect() {}, close() {}, isConnected: () => false }) as never,
    log: () => {},
  };
}

async function boundCtx(): Promise<ToolContext> {
  const dir = await createTrackedTempDir("mo2-dismiss-");
  const ctx: ToolContext = {
    binding: new BindingManager(bindingOpts()),
    sessionId: "dismiss-test",
    plans: new PlanCache(),
    snapshots: new SnapshotManager(join(dir, "snapshots"), "dismiss-test"),
    audit: new AuditLogger(join(dir, "audit"), "dismiss-test"),
  };
  const session = getTool("mo2_session")!;
  await session.handler({ mo2Root: ROOT, profile: "Default" }, ctx);
  return ctx;
}

async function fakeProbeScript(): Promise<void> {
  // probeScriptPath() only needs the file to exist; the runner is faked.
  const dir = await createTrackedTempDir("mo2-dismiss-probe-");
  const path = join(dir, "probe.ps1");
  await mkdir(join(dir, "state"), { recursive: true });
  await writeFile(path, "# fake probe\n", "utf8");
  process.env.BGS_MO2_DIALOG_PROBE = path;
  process.env.BGS_MO2_DIALOGS_DIR = dir;
}

function probeJson(overrides: Record<string, unknown> = {}): string {
  return JSON.stringify({
    at: new Date().toISOString(),
    mo2Running: true,
    root: ROOT,
    instance: "classic",
    pid: 65324,
    mainWindowVisible: false,
    mainWindowTitle: "",
    dialogs: [],
    startupErrors: [],
    ...overrides,
  });
}

const ERROR_DIALOG = {
  title: "Error",
  body: "failed to initialize plugin C:/softwares/TES Skyrim JL V3/Mod Organizer 2/plugins/mo2_agent_control.py: Traceback (most recent call last):\nNameError: name '__file__' is not defined",
  buttons: ["OK"],
  disposition: "dismiss",
  reason: "single acknowledgement button set (OK)",
  recommendedButton: "OK",
  hwnd: "0x721F2A",
  class: "#32770",
};

describe("mo2_dismiss_dialog", () => {

  it("registers as a T2 plan/apply tool", () => {
    const tool = getTool("mo2_dismiss_dialog");
    expect(tool).toBeDefined();
    expect(tool!.tier).toBe("T2");
  });

  it("plans a dismissal for an acknowledgement-only dialog and shows title + body", async () => {
    await fakeProbeScript();
    _setProbeRunnerForTests(async () => probeJson({ dialogs: [ERROR_DIALOG] }));
    const ctx = await boundCtx();
    const tool = getTool("mo2_dismiss_dialog")!;

    const result = (await tool.handler({ mode: "plan" }, ctx)) as {
      ok: boolean;
      result: { plan_id: string; lease_token: string; diff: string; affected_files: string[] };
    };

    expect(result.ok).toBe(true);
    expect(result.result.diff).toContain("dismiss 'Error'");
    expect(result.result.diff).toContain("by clicking 'OK'");
    expect(result.result.diff).toContain("NameError: name '__file__' is not defined");
    expect(result.result.affected_files).toEqual([]);
    expect(result.result.plan_id).toBeTruthy();
  });

  it("refuses a dialog that offers a consequential choice", async () => {
    await fakeProbeScript();
    _setProbeRunnerForTests(async () =>
      probeJson({
        dialogs: [
          {
            title: "Delete mod?",
            body: "This will remove the mod from disk.",
            buttons: ["Yes", "No", "Cancel"],
            disposition: "blocking",
            reason: "dialog offers a consequential choice (Yes / No / Cancel); recorded, not clicked",
            hwnd: "0x1234",
          },
        ],
      }),
    );
    const ctx = await boundCtx();
    const tool = getTool("mo2_dismiss_dialog")!;

    await expect(tool.handler({ mode: "plan" }, ctx)).rejects.toThrow(/dialog_requires_manual_decision/);
  });

  it("refuses when MO2 is not running", async () => {
    await fakeProbeScript();
    _setProbeRunnerForTests(async () => probeJson({ mo2Running: false, pid: 0 }));
    const ctx = await boundCtx();
    const tool = getTool("mo2_dismiss_dialog")!;

    await expect(tool.handler({ mode: "plan" }, ctx)).rejects.toThrow(/mo2_not_running/);
  });

  it("reports no_matching_dialog instead of a plan when nothing is open", async () => {
    await fakeProbeScript();
    _setProbeRunnerForTests(async () => probeJson());
    const ctx = await boundCtx();
    const tool = getTool("mo2_dismiss_dialog")!;

    await expect(tool.handler({ mode: "plan" }, ctx)).rejects.toThrow(/no_matching_dialog/);
  });

  it("clicks the planned button on apply and confirms the dialog is gone", async () => {
    await fakeProbeScript();
    let dismissCalls = 0;
    _setProbeRunnerForTests(async (args) => {
      if (args.includes("-Dismiss")) {
        dismissCalls += 1;
        expect(args).toContain("-OnlyHwnd");
        expect(args).toContain("0x721F2A");
        return probeJson({
          dialogs: [{ ...ERROR_DIALOG, disposition: "dismissed", clickedButton: "OK" }],
        });
      }
      // Before the click the dialog exists; the post-click confirmation sees none.
      if (dismissCalls === 0) return probeJson({ dialogs: [ERROR_DIALOG] });
      return probeJson({ mainWindowVisible: true, mainWindowTitle: "Skyrim Special Edition – Mod Organizer v2.4.2" });
    });
    const ctx = await boundCtx();
    const tool = getTool("mo2_dismiss_dialog")!;

    const plan = (await tool.handler({ mode: "plan" }, ctx)) as {
      result: { plan_id: string; lease_token: string };
    };
    const applied = (await tool.handler(
      { mode: "apply", plan_id: plan.result.plan_id, lease_token: plan.result.lease_token },
      ctx,
    )) as {
      ok: boolean;
      result: {
        dismissed: boolean;
        clickedButton: string | null;
        still_present: boolean;
        main_window_visible: boolean;
        title: string;
      };
    };

    expect(applied.ok).toBe(true);
    expect(applied.result.dismissed).toBe(true);
    expect(applied.result.clickedButton).toBe("OK");
    expect(applied.result.still_present).toBe(false);
    expect(applied.result.main_window_visible).toBe(true);
    expect(applied.result.title).toBe("Error");
    expect(dismissCalls).toBe(1);
  });

  it("reports already_gone when the watchdog or a human answered first", async () => {
    await fakeProbeScript();
    let planned = false;
    _setProbeRunnerForTests(async () =>
      planned
        ? probeJson({ mainWindowVisible: true })
        : probeJson({ dialogs: [ERROR_DIALOG] }),
    );
    const ctx = await boundCtx();
    const tool = getTool("mo2_dismiss_dialog")!;

    const plan = (await tool.handler({ mode: "plan" }, ctx)) as {
      result: { plan_id: string; lease_token: string };
    };
    // Plan saw the dialog; by apply time it is gone.
    planned = true;
    const applied = (await tool.handler(
      { mode: "apply", plan_id: plan.result.plan_id, lease_token: plan.result.lease_token },
      ctx,
    )) as { ok: boolean; result: { dismissed: boolean; already_gone: boolean } };

    expect(applied.ok).toBe(true);
    expect(applied.result.dismissed).toBe(false);
    expect(applied.result.already_gone).toBe(true);
  });
});


