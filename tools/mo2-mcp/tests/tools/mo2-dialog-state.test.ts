import { describe, it, expect, afterEach } from "vitest";
import { mkdir, writeFile } from "node:fs/promises";
import { join } from "node:path";
import {
  dialogsStateDir,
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
