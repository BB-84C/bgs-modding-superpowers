import { describe, it, expect, afterEach } from "vitest";
import { mkdir, utimes, writeFile } from "node:fs/promises";
import { join } from "node:path";
import {
  _setProbeRunnerForTests,
  dialogsStateDir,
  readStartupDiagnostics,
  latestSnapshotPath,
  readBlockingDialogs,
  readDialogEvents,
  readLatestSnapshot,
  readStartupErrors,
  rootSlug,
  stateFiles,
  watcherLiveness,
} from "../../src/mo2-dialog-state.js";

const ROOT = "C:\\softwares\\TES Skyrim JL V3\\Mod Organizer 2";
const ORIGINAL_ENV = process.env.BGS_MO2_DIALOGS_DIR;

afterEach(() => {
  _setProbeRunnerForTests(null);
  if (ORIGINAL_ENV === undefined) delete process.env.BGS_MO2_DIALOGS_DIR;
  else process.env.BGS_MO2_DIALOGS_DIR = ORIGINAL_ENV;
});

async function makeStateDir(): Promise<string> {
  const dir = await createTrackedTempDir("mo2-dialog-state-");
  process.env.BGS_MO2_DIALOGS_DIR = dir;
  await mkdir(join(dir, "state"), { recursive: true });
  return dir;
}

function latestFor(overrides: Record<string, unknown> = {}): Record<string, unknown> {
  return {
    at: new Date().toISOString(),
    instance: "classic",
    root: ROOT,
    pid: 65324,
    mo2Running: true,
    mainWindowVisible: true,
    mainWindowTitle: "Skyrim Special Edition – Mod Organizer v2.4.2",
    mainWindowEnabled: true,
    dialogs: [],
    startupErrors: [],
    logPath: join(ROOT, "logs", "mo_interface.log"),
    windowStartUtc: "2026-12-10T06:00:34.000Z",
    state: "running",
    ...overrides,
  };
}

describe("mo2 dialog state reader", () => {
  it("honours BGS_MO2_DIALOGS_DIR and derives the same slug the PowerShell lib uses", async () => {
    const dir = await makeStateDir();
    expect(dialogsStateDir()).toBe(dir);
    expect(stateFiles()).toMatchObject({ stateDir: join(dir, "state") });
    // sha256(lowercase root)/12 for the Classic root — pinned so the MCP reader and
    // lib.ps1's Get-Mo2RootSlug cannot drift apart silently.
    expect(rootSlug(ROOT)).toBe(rootSlug(ROOT.toLowerCase().replace(/\\+$/, "")));
    expect(rootSlug(ROOT)).toMatch(/^[0-9a-f]{12}$/);
    expect(latestSnapshotPath(ROOT)).toBe(join(dir, "state", `latest-${rootSlug(ROOT)}.json`));
  });

  it("reports unavailable (never throws) when the watchdog never ran", async () => {
    await makeStateDir();
    const startup = await readStartupErrors(ROOT);
    expect(startup.available).toBe(false);
    expect(startup.source).toBe("unavailable");
    expect(startup.records).toEqual([]);
    expect(startup.hint).toMatch(/watchdog snapshot/);

    const blocking = await readBlockingDialogs(ROOT);
    expect(blocking.available).toBe(false);
    expect(blocking.dialogs).toEqual([]);
  });

  it("surfaces the startup error records and blocking dialogs from the snapshot", async () => {
    const dir = await makeStateDir();
    const snapshot = latestFor({
      startupErrors: [
        {
          level: "E",
          at: "2026-12-10T06:00:34.9170000Z",
          summary: "failed to initialize plugin C:/softwares/TES Skyrim JL V3/Mod Organizer 2/plugins/mo2_agent_control.py: Traceback (most recent call last):",
          plugin: "mo2_agent_control.py",
          exception: "NameError: name '__file__' is not defined",
          lines: ["Traceback (most recent call last):", "NameError: name '__file__' is not defined"],
        },
        {
          level: "W",
          at: "2026-12-10T06:00:35.0000000Z",
          summary: "QIODevice::read (QSslSocket): device not open",
          plugin: null,
          exception: null,
          lines: [],
        },
      ],
      dialogs: [
        {
          title: "Error",
          body: "failed to initialize plugin ...",
          buttons: ["OK"],
          disposition: "blocking",
          reason: "dialog exposes no readable button",
        },
        { title: "Info", body: "loaded", buttons: ["OK"], disposition: "dismissed" },
      ],
      state: "blocked_by_dialog",
    });
    await writeFile(latestSnapshotPath(ROOT), JSON.stringify(snapshot), "utf8");

    const startup = await readStartupErrors(ROOT);
    expect(startup.available).toBe(true);
    expect(startup.source).toBe("watchdog");
    expect(startup.error_count).toBe(1);
    expect(startup.warning_count).toBe(1);
    expect(startup.records.map((r) => r.exception ?? null)).toContain("NameError: name '__file__' is not defined");
    expect(startup.records[0].plugin).toBe("mo2_agent_control.py");
    expect(startup.window_start_utc).toBe("2026-12-10T06:00:34.000Z");

    const blocking = await readBlockingDialogs(ROOT);
    expect(blocking.available).toBe(true);
    expect(blocking.dialogs.map((d) => d.title)).toEqual(["Error"]);
    expect(blocking.state).toBe("blocked_by_dialog");
  });

  it("reads only the events of the requested instance root", async () => {
    const dir = await makeStateDir();
    const events = [
      { event: "startup_error", at: "2026-12-10T06:00:34Z", pid: 1, root: ROOT, level: "E", exception: "NameError: x" },
      { event: "startup_error", at: "2026-12-10T06:00:35Z", pid: 2, root: "D:\\Starfield MO2", level: "E", exception: "other" },
      { event: "dialog", at: "2026-12-10T06:00:36Z", pid: 1, root: ROOT, title: "Error", disposition: "dismissed" },
    ];
    await writeFile(join(dir, "state", "events.jsonl"), events.map((e) => JSON.stringify(e)).join("\n"), "utf8");

    const rows = await readDialogEvents(ROOT, 10);
    expect(rows).toHaveLength(2);
    expect(rows.map((r) => r.root)).toEqual([ROOT, ROOT]);
    expect(rows.some((r) => r.exception === "other")).toBe(false);
  });

  it("falls back to probe.ps1 when the watchdog snapshot is stale", async () => {
    const dir = await makeStateDir();
    await writeFile(join(dir, "probe.ps1"), "# fake probe\n", "utf8");
    const snapshot = latestFor({ state: "blocked_by_dialog", startupErrors: [] });
    const path = latestSnapshotPath(ROOT);
    await writeFile(path, JSON.stringify(snapshot), "utf8");
    const old = new Date(Date.now() - 120_000);
    await utimes(path, old, old);
    let probed = 0;
    _setProbeRunnerForTests(async () => {
      probed += 1;
      return JSON.stringify({
        at: new Date().toISOString(),
        mo2Running: true,
        root: ROOT,
        instance: "classic",
        pid: 777,
        mainWindowVisible: false,
        mainWindowTitle: "",
        dialogs: [
          {
            title: "Error",
            body: "failed to initialize plugin ... mo2_agent_control.py ... NameError: name '__file__' is not defined",
            buttons: ["OK"],
            disposition: "dismiss",
            reason: "single acknowledgement button set (OK)",
            hwnd: "0x1",
          },
        ],
        startupErrors: [
          {
            level: "E",
            at: "2026-12-10T06:00:34.9170000Z",
            summary: "failed to initialize plugin ...: Traceback (most recent call last):",
            plugin: "mo2_agent_control.py",
            exception: "NameError: name '__file__' is not defined",
            lines: [],
          },
        ],
      });
    });

    const diagnostics = await readStartupDiagnostics(ROOT);
    expect(probed).toBe(1);
    expect(diagnostics.startupErrors.source).toBe("probe_fallback");
    expect(diagnostics.startupErrors.probe_used).toBe(true);
    expect(diagnostics.startupErrors.records[0].exception).toBe("NameError: name '__file__' is not defined");
    // A dismissible error is not "blocking": the watchdog/launcher answers it.
    expect(diagnostics.blockingDialogs.dialogs).toEqual([]);
    expect(diagnostics.startupErrors.hint).toMatch(/old; read live from probe/);
  });

  it("uses the probe when no snapshot exists at all", async () => {
    const dir = await makeStateDir();
    await writeFile(join(dir, "probe.ps1"), "# fake probe\n", "utf8");
    _setProbeRunnerForTests(async () =>
      JSON.stringify({
        mo2Running: true,
        root: ROOT,
        pid: 778,
        mainWindowVisible: false,
        dialogs: [
          {
            title: "Delete mod?",
            body: "This will delete files.",
            buttons: ["Yes", "No"],
            disposition: "blocking",
            reason: "dialog offers a consequential choice (Yes / No); recorded, not clicked",
            hwnd: "0x2",
          },
        ],
        startupErrors: [],
      }),
    );
    const diagnostics = await readStartupDiagnostics(ROOT);
    expect(diagnostics.startupErrors.source).toBe("probe_fallback");
    expect(diagnostics.startupErrors.state).toBe("starting");
    expect(diagnostics.blockingDialogs.dialogs.map((d) => d.title)).toEqual(["Delete mod?"]);
  });

  it("labels a stale snapshot as stale when the probe cannot run", async () => {
    const dir = await makeStateDir();
    await writeFile(join(dir, "probe.ps1"), "# fake probe\n", "utf8");
    const path = latestSnapshotPath(ROOT);
    await writeFile(path, JSON.stringify(latestFor({ startupErrors: [] })), "utf8");
    const old = new Date(Date.now() - 300_000);
    await utimes(path, old, old);
    _setProbeRunnerForTests(async () => {
      throw new Error("pwsh exploded");
    });
    const diagnostics = await readStartupDiagnostics(ROOT);
    expect(diagnostics.startupErrors.available).toBe(true);
    expect(diagnostics.startupErrors.source).toBe("watchdog_stale");
    expect(diagnostics.startupErrors.hint).toMatch(/pwsh exploded/);
  });

  it("reports unavailable when neither the snapshot nor the probe works", async () => {
    const dir = await makeStateDir();
    await writeFile(join(dir, "probe.ps1"), "# fake probe\n", "utf8");
    _setProbeRunnerForTests(async () => {
      throw new Error("no pwsh");
    });
    const diagnostics = await readStartupDiagnostics(ROOT);
    expect(diagnostics.startupErrors.available).toBe(false);
    expect(diagnostics.startupErrors.source).toBe("unavailable");
    expect(diagnostics.startupErrors.hint).toMatch(/no pwsh/);
  });

  it("does not shell out when the watchdog snapshot is fresh", async () => {
    await makeStateDir();
    await writeFile(latestSnapshotPath(ROOT), JSON.stringify(latestFor({ startupErrors: [] })), "utf8");
    let probed = 0;
    _setProbeRunnerForTests(async () => {
      probed += 1;
      return JSON.stringify({ mo2Running: true, dialogs: [], startupErrors: [] });
    });
    const diagnostics = await readStartupDiagnostics(ROOT);
    expect(probed).toBe(0);
    expect(diagnostics.startupErrors.source).toBe("watchdog");
  });

  it("uses the watchdog heartbeat for liveness when no MO2 is running", async () => {
    const dir = await makeStateDir();
    await writeFile(
      join(dir, "state", "heartbeat.json"),
      JSON.stringify({ at: new Date().toISOString(), watcherPid: 1234, intervalSeconds: 2, mo2Pids: [], mo2Roots: [] }),
      "utf8",
    );
    const live = await watcherLiveness();
    expect(live.running).toBe(true);
    expect(live.heartbeatAgeSeconds).not.toBeNull();
    expect(live.heartbeatAgeSeconds!).toBeLessThan(30);
    expect(live.lastSnapshotAgeSeconds).toBeNull();
  });

  it("reports watcher liveness from snapshot freshness", async () => {
    await makeStateDir();
    const fresh = latestFor();
    await writeFile(latestSnapshotPath(ROOT), JSON.stringify(fresh), "utf8");
    const live = await watcherLiveness();
    expect(live.running).toBe(true);
    expect(live.lastSnapshotAgeSeconds).toBeLessThan(30);
    expect(live.hint).toBeUndefined();

    const latest = await readLatestSnapshot(ROOT);
    expect(latest.available).toBe(true);
    expect(latest.snapshot?.pid).toBe(65324);
  });
});
