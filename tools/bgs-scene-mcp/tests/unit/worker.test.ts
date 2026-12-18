import { describe, expect, test } from "vitest";

import {
  buildWorkerArgv,
  classifyWorkerFailure,
  normalizeCamera,
  normalizeCapturePoses,
  parseWorkerStdout,
  sessionRefusalSummary,
  SessionTable,
  withSessionSelector,
  type WorkerConfig,
} from "../../src/worker.js";

const config = (overrides: Partial<WorkerConfig> = {}): WorkerConfig => ({
  python: "python",
  script: "D:\\tools\\bgs-scene\\scripts\\bgs_scene_worker.py",
  godot: "D:\\tools\\godot\\Godot.exe",
  productRoot: "D:\\tools\\bgs-scene",
  workRoot: "D:\\work\\sc_abc",
  sessionId: "sc_abc",
  timeoutSeconds: 120,
  device: "hardware",
  adapterIndex: 1,
  deviceName: "NVIDIA GeForce RTX 4090",
  width: 1280,
  height: 720,
  msaa: 0,
  readyTimeoutSeconds: 300,
  exitTimeoutSeconds: 60,
  jobTimeoutSeconds: 3600,
  ...overrides,
});

const flagValue = (argv: string[], flag: string): string | undefined => {
  const index = argv.indexOf(flag);
  return index >= 0 ? argv[index + 1] : undefined;
};

describe("buildWorkerArgv", () => {
  test("start pins the scene, device, 720p capture and readiness budget", () => {
    const argv = buildWorkerArgv(config(), "start", { scene: "D:\\pkg\\scene.json" });
    expect(argv.slice(0, 3)).toEqual(["-B", config().script, "start"]);
    expect(flagValue(argv, "--work-root")).toBe("D:\\work\\sc_abc");
    expect(flagValue(argv, "--session-id")).toBe("sc_abc");
    expect(flagValue(argv, "--scene")).toBe("D:\\pkg\\scene.json");
    expect(flagValue(argv, "--device")).toBe("hardware");
    expect(flagValue(argv, "--adapter-index")).toBe("1");
    expect(flagValue(argv, "--device-name")).toBe("NVIDIA GeForce RTX 4090");
    expect(flagValue(argv, "--width")).toBe("1280");
    expect(flagValue(argv, "--height")).toBe("720");
    expect(flagValue(argv, "--msaa")).toBe("0");
    expect(flagValue(argv, "--ready-timeout")).toBe("300");
  });

  test("start forwards one absolute camera as JSON", () => {
    const camera = { eye: [1, 2, 3] as [number, number, number], look_at: [0, 0, 0] as [number, number, number], up: [0, 0, 1] as [number, number, number], span: 5 };
    const argv = buildWorkerArgv(config(), "start", { scene: "D:\\pkg\\scene.json", camera });
    expect(JSON.parse(flagValue(argv, "--camera") as string)).toEqual(camera);
  });

  test("start uses an explicit capture config instead of width/height/msaa", () => {
    const argv = buildWorkerArgv(config({ width: null, height: null, msaa: null }), "start", {
      scene: "D:\\pkg\\scene.json",
      captureConfig: "D:\\pkg\\capture.json",
    });
    expect(flagValue(argv, "--capture-config")).toBe("D:\\pkg\\capture.json");
    expect(flagValue(argv, "--width")).toBeUndefined();
  });

  test("camera, capture, status and close reuse the session arguments", () => {
    const camera = { eye: [1, 0, 0] as [number, number, number], look_at: [0, 0, 0] as [number, number, number], up: [0, 0, 1] as [number, number, number], span: 4 };
    const cameraArgv = buildWorkerArgv(config(), "camera", { camera });
    expect(cameraArgv[2]).toBe("camera");
    expect(JSON.parse(flagValue(cameraArgv, "--camera") as string)).toEqual(camera);
    for (const command of ["capture", "status"] as const) {
      const argv = buildWorkerArgv(config(), command);
      expect(argv[2]).toBe(command);
      expect(flagValue(argv, "--session-id")).toBe("sc_abc");
      expect(flagValue(argv, "--timeout")).toBe("120");
    }
    expect(flagValue(buildWorkerArgv(config(), "close"), "--exit-timeout")).toBe("60");
  });

  test("capture sends ordered poses in one worker request, keeping legacy argv unchanged", () => {
    const first = { eye: [1, 2, 3], look_at: [0, 0, 0], fov: 65 };
    const second = { eye: [2, 3, 4], look_at: [1, 2, 2] };
    const poses = normalizeCapturePoses([first, second]);
    const argv = buildWorkerArgv(config(), "capture", { poses, fastCapture: true });
    expect(argv).toContain("--fast");
    expect(JSON.parse(flagValue(argv, "--poses")!)).toEqual([first, second]);
    expect(buildWorkerArgv(config(), "capture")).not.toContain("--poses");
    for (const bad of [[], Array(9).fill(first), [{ ...first, up: [0, 0, 1] }],
      [{ ...first, eye: [0, 1, 1e80] }], [{ ...first, fov: 0 }]]) {
      expect(() => normalizeCapturePoses(bad)).toThrow(/pose/);
    }
  });

  test("winning record updates bind to the current daemon and never send an untrusted package path", () => {
    const argv = buildWorkerArgv(config(), "apply-records", { records: ["Patch.esp:05000800", "Patch.esp:0005ED9A"], xeditPid: 420 });
    expect(argv.slice(-6)).toEqual(["--xedit-pid", "420", "--record", "Patch.esp:05000800", "--record", "Patch.esp:0005ED9A"]);
    expect(argv).not.toContain("--batch");
  });

  test("apply-records and world-capture carry their batch/config pins", () => {
    const records = buildWorkerArgv(config(), "apply-records", { batch: "D:\\work\\batch.json" });
    expect(flagValue(records, "--batch")).toBe("D:\\work\\batch.json");
    const world = buildWorkerArgv(config(), "world-capture", { config: "D:\\work\\world.json", dryRun: true });
    expect(flagValue(world, "--config")).toBe("D:\\work\\world.json");
    expect(flagValue(world, "--adapter-index")).toBe("1");
    expect(flagValue(world, "--job-timeout")).toBe("3600");
    expect(world).toContain("--dry-run");
    expect(flagValue(world, "--session-id")).toBe("sc_abc");
    expect(flagValue(world, "--work-root")).toBe("D:\\work\\sc_abc");
  });

  test("Starfield stock cell launch takes the resolved CDB and archives without a frozen root", () => {
    const argv = buildWorkerArgv(config(), "view", { game: "starfield", xeditPid: 20,
      cell: "00000025", exporter: "D:\\tools\\export.exe", cdb: "D:\\cache\\materialsbeta.cdb",
      assetArchives: ["D:\\Data\\Starfield - Meshes01.ba2", "D:\\Data\\Starfield - Materials.ba2"],
      bgsArchive: "D:\\tools\\bgs-archive.exe" });
    expect(flagValue(argv, "--cdb")).toBe("D:\\cache\\materialsbeta.cdb");
    expect(flagValue(argv, "--bgs-archive")).toBe("D:\\tools\\bgs-archive.exe");
    expect(argv).toContain("--bounded-starfield-cell");
    expect(flagValue(argv, "--ready-timeout")).toBe("1250");
    expect(argv.filter(arg => arg === "--asset-archive")).toHaveLength(2);
    expect(argv).not.toContain("--root");
  });

  test("interior FOV and long-view startup budget survive view and keep-session", () => {
    for (const keepSession of [true, false]) {
      const argv = buildWorkerArgv(config(), "view", { game: "starfield", xeditPid: 123,
        cell: "0006BB29", cdb: "materials.cdb", root: "frozen", exporter: "export.exe", fov: 59, keepSession });
      expect(flagValue(argv, "--fov")).toBe("59");
      expect(flagValue(argv, "--ready-timeout")).toBe("480");
      expect(flagValue(argv, "--asset-time-budget")).toBe("650");
      expect(argv.includes("--keep-session")).toBe(keepSession);
    }
  });

  test("missing required extras fail before spawning", () => {
    expect(() => buildWorkerArgv(config(), "camera")).toThrow(/camera requires/);
    expect(() => buildWorkerArgv(config(), "start")).toThrow(/scene package/);
    expect(() => buildWorkerArgv(config(), "apply-records")).toThrow(/batch file/);
    expect(() => buildWorkerArgv(config(), "world-capture")).toThrow(/job config/);
  });
});

describe("parseWorkerStdout", () => {
  test("reads the single JSON line even after plain-text noise", () => {
    const parsed = parseWorkerStdout("BGS_SCENE line\n{\"ok\": true, \"session_id\": \"sc_abc\"}\n");
    expect(parsed).toMatchObject({ ok: true, session_id: "sc_abc" });
  });

  test("returns undefined when no JSON object was printed", () => {
    expect(parseWorkerStdout("only text\n")).toBeUndefined();
  });
});

describe("classifyWorkerFailure", () => {
  test("maps the documented exit codes", () => {
    expect(classifyWorkerFailure(2, "", "code: message").code).toBe("worker_usage");
    expect(classifyWorkerFailure(3, "", "{\"ok\":false,\"error\":\"nope\",\"code\":\"camera_span\"}").code).toBe("camera_span");
    expect(classifyWorkerFailure(3, "", "{\"ok\":false,\"error\":\"nope\",\"code\":\"camera_span\"}").message).toBe("nope");
    expect(classifyWorkerFailure(4, "", "timeout").code).toBe("worker_timeout");
    expect(classifyWorkerFailure(5, "", "process").code).toBe("worker_process");
    expect(classifyWorkerFailure(9, "", "boom").code).toBe("worker_crash");
  });

  test("keeps GPU memory facts structured and does not expose raw diagnostics", () => {
    const detail = { adapterIndex: 1, deviceName: "NVIDIA GPU", freeMiB: 22, requiredMiB: 2048,
      processes: [{ name: "python.exe", pid: 12 }], phase: "preflight" };
    const output = JSON.stringify({ ok: false, code: "gpu_memory_unavailable", error: "GPU 1 is full", detail });
    const failed = classifyWorkerFailure(5, "", `private log\n${output}\n`);
    expect(failed).toMatchObject({ code: "gpu_memory_unavailable", message: "GPU 1 is full", detail });
    expect(JSON.stringify(failed)).not.toContain("private log");
  });

  test("keeps a bounded stderr tail", () => {
    const stderr = Array.from({ length: 12 }, (_, index) => `line ${index}`).join("\n");
    const failure = classifyWorkerFailure(4, "", stderr);
    expect((failure.detail as { stderrTail: string[] }).stderrTail).toHaveLength(8);
  });
});

describe("normalizeCamera", () => {
  test("accepts arrays and comma-separated strings", () => {
    expect(normalizeCamera({ eye: [1, 2, 3], look_at: "0,0,0", up: [0, 0, 1], span: 5 })).toEqual({
      eye: [1, 2, 3], look_at: [0, 0, 0], up: [0, 0, 1], span: 5,
    });
  });

  test("rejects malformed cameras", () => {
    expect(() => normalizeCamera({ eye: [1, 2], look_at: [0, 0, 0], up: [0, 0, 1], span: 5 })).toThrow(/eye/);
    expect(() => normalizeCamera({ eye: [1, 2, 3], look_at: [0, 0, 0], up: [0, 0, 1], span: 0 })).toThrow(/span/);
    expect(normalizeCamera(undefined)).toBeUndefined();
  });
});

interface FakeSession { readonly id: string; snapshot(): unknown }
const fake = (id: string): FakeSession => ({ id, snapshot: () => ({ sessionId: id }) });

describe("SessionTable", () => {
  test("refuses without a session, defaults with one, refuses to guess with two", () => {
    const empty = new SessionTable<FakeSession>();
    expect(empty.resolve({}).ok).toBe(false);
    const one = new SessionTable<FakeSession>();
    one.add(fake("sc_a"));
    const picked = one.resolve({});
    expect(picked.ok && picked.session.id).toBe("sc_a");
    const two = new SessionTable<FakeSession>();
    two.add(fake("sc_a"));
    two.add(fake("sc_b"));
    const ambiguous = two.resolve({});
    expect(!ambiguous.ok && ambiguous.code).toBe("ambiguous_session");
    const explicit = two.resolve({ session: "sc_b" });
    expect(explicit.ok && explicit.session.id).toBe("sc_b");
    const unknown = two.resolve({ session: "sc_missing" });
    expect(!unknown.ok && unknown.code).toBe("unknown_session");
  });

  test("close retires exactly one session", () => {
    const table = new SessionTable<FakeSession>();
    table.add(fake("sc_a"));
    table.add(fake("sc_b"));
    expect(table.delete("sc_a")).toBe(true);
    expect(table.ids()).toEqual(["sc_b"]);
  });

  test("refusal summaries name the live sessions", () => {
    expect(sessionRefusalSummary("ambiguous_session", [fake("sc_a"), fake("sc_b")])).toContain("sc_a, sc_b");
    expect(sessionRefusalSummary("unknown_session", [fake("sc_a")], "sc_z")).toContain("sc_z");
    expect(sessionRefusalSummary("session_required", [])).toContain("scene_start");
  });
});

describe("withSessionSelector", () => {
  test("adds the optional session to every published tool", () => {
    const tools = withSessionSelector([{ name: "scene_capture", inputSchema: { type: "object", properties: { foo: { type: "string" } } } }]);
    const schema = tools[0].inputSchema as { properties: Record<string, { type?: string }> };
    expect(schema.properties.session?.type).toBe("string");
    expect(schema.properties.foo).toBeDefined();
  });
});

describe("buildWorkerArgv view", () => {
  const camera = { eye: [-43, 500.6, -172] as [number, number, number], look_at: [-8, 595.6, -252] as [number, number, number], up: [0, 0, 1] as [number, number, number], span: 110 };
  const extras = {
    game: "skyrim-se-classic",
    xeditPid: 1234,
    records: ["Skyrim.esm:0001A2B3", "Skyrim.esm:0001A2B4"],
    root: "D:\\frozen-root",
    exporter: "D:\\export\\bgs-scene-export.exe",
    camera,
    out: "D:\\out",
    keepSession: true,
    keepPackage: true,
  };

  test("pins the xEdit pid, records, asset root, exporter and camera", () => {
    const argv = buildWorkerArgv(config(), "view", extras);
    expect(argv.slice(0, 3)).toEqual(["-B", config().script, "view"]);
    expect(flagValue(argv, "--game")).toBe("skyrim-se-classic");
    expect(flagValue(argv, "--xedit-pid")).toBe("1234");
    const records = argv.reduce<string[]>((acc, part, index) => (part === "--record" ? [...acc, argv[index + 1]] : acc), []);
    expect(records).toEqual(["Skyrim.esm:0001A2B3", "Skyrim.esm:0001A2B4"]);
    expect(flagValue(argv, "--root")).toBe("D:\\frozen-root");
    expect(flagValue(argv, "--exporter")).toBe("D:\\export\\bgs-scene-export.exe");
    expect(flagValue(argv, "--out")).toBe("D:\\out");
    expect(JSON.parse(flagValue(argv, "--camera") as string)).toEqual(camera);
    expect(flagValue(argv, "--adapter-index")).toBe("1");
    expect(flagValue(argv, "--device-name")).toBe("NVIDIA GeForce RTX 4090");
    expect(argv).toContain("--keep-session");
    expect(argv).toContain("--keep-package");
    expect(flagValue(argv, "--width")).toBe("1280");
    expect(flagValue(argv, "--height")).toBe("720");
  });

  test("passes Stock Data for dependencies missing from a frozen cell roster root", () => {
    const assetSource = "data:D:\\Fallout 4\\Data|D:\\session\\plugins.txt";
    const argv = buildWorkerArgv({ ...config(), width: 640, height: 360 }, "view", {
      ...extras, game: "fallout4", records: [], cell: "00001E44", assetSource,
    });
    expect(flagValue(argv, "--root")).toBe("D:\\frozen-root");
    expect(flagValue(argv, "--asset-source")).toBe(assetSource);
    expect(flagValue(argv, "--width")).toBe("640");
    expect(flagValue(argv, "--height")).toBe("360");
  });

  test("inline receipts use the same worker contract for an interior and an exterior", () => {
    const interior = { ...extras, inlineReceipt: true };
    const exterior = { ...interior, records: [], worldspace: "0000003C", grid: [6, 6, 8, 8], dataDir: "D:\\Game\\Data" };
    expect(buildWorkerArgv(config(), "view", interior)).toContain("--inline-receipt");
    expect(buildWorkerArgv(config(), "view", exterior)).toContain("--inline-receipt");
    expect(buildWorkerArgv(config(), "view", extras)).not.toContain("--inline-receipt");
  });

  test("accepts a cdb file for starfield only when provided", () => {
    const argv = buildWorkerArgv(config(), "view", { ...extras, game: "starfield", cdb: "D:\\cdb.json" });
    expect(flagValue(argv, "--cdb")).toBe("D:\\cdb.json");
    const without = buildWorkerArgv(config(), "view", extras);
    expect(without).not.toContain("--cdb");
  });

  test("refuses a view without the required pins", () => {
    expect(() => buildWorkerArgv(config(), "view", { game: "skyrim-se-classic" })).toThrow(/view requires/);
    expect(() => buildWorkerArgv(config(), "view", { ...extras, records: [] })).toThrow(/records/);
    expect(() => buildWorkerArgv(config(), "view", { ...extras, xeditPid: undefined })).toThrow(/xeditPid/);
  });

  test("builds the worldspace view argv without a frozen root", () => {
    const workerConfig = {
      python: "python", script: "worker.py", godot: "godot.exe", productRoot: "C:\\product",
      workRoot: "C:\\work", sessionId: "sv_1", timeoutSeconds: 120, device: "hardware",
      adapterIndex: 1, deviceName: "NVIDIA GeForce RTX 4090", width: 1280, height: 720, msaa: 0,
      readyTimeoutSeconds: 300, exitTimeoutSeconds: 60, jobTimeoutSeconds: 1800,
    };
    const argv = buildWorkerArgv(workerConfig, "view", {
      game: "skyrim-se-classic", xeditPid: 4242, worldspace: "0000003C", grid: [4, -12, 6, -10],
      dataDir: "C:\\Skyrim\\Data",
      exporter: "C:\\product\\bin\\bgs-scene-export.exe", out: "C:\\work\\out",
      jobTimeout: 1800,
    });
    expect(argv).toContain("--worldspace");
    expect(argv[argv.indexOf("--worldspace") + 1]).toBe("0000003C");
    expect(argv.slice(argv.indexOf("--grid"), argv.indexOf("--grid") + 5)).toEqual(["--grid", "4", "-12", "6", "-10"]);
    // The chain freezes assets straight from the game Data the session loaded.
    expect(argv[argv.indexOf("--data-dir") + 1]).toBe("C:\\Skyrim\\Data");
    expect(argv).toContain("--job-timeout");
    // A worldspace view freezes its own assets: no --root, and no --record/--cell either.
    expect(argv).not.toContain("--root");
    expect(argv).not.toContain("--record");
    expect(argv).not.toContain("--cell");
  });

  test("a profile-backed worldspace view forwards the MO2 source and archive tool", () => {
    const workerConfig = config({ sessionId: "sv_1" });
    const assetSource = `mo2:${workerConfig.workRoot}\\GameMO2:Default`;
    const archive = `${workerConfig.productRoot}\\bin\\bgs-archive.exe`;
    const base = {
      game: "fallout4", xeditPid: 4242, worldspace: "0000003C", grid: [6, 6, 8, 8],
      dataDir: `${workerConfig.workRoot}\\Game\\Data`,
      exporter: `${workerConfig.productRoot}\\bin\\bgs-scene-export.exe`, out: `${workerConfig.workRoot}\\out`,
    };
    const argv = buildWorkerArgv(workerConfig, "view", { ...base, assetSource, bgsArchive: archive, jobTimeout: 1800 });
    expect(flagValue(argv, "--asset-source")).toBe(assetSource);
    expect(flagValue(argv, "--bgs-archive")).toBe(archive);
    // Omitting profile and archive options must not synthesize them.
    const stock = buildWorkerArgv(workerConfig, "view", base);
    expect(stock).not.toContain("--asset-source");
    expect(stock).not.toContain("--bgs-archive");
  });

  test("rejects a worldspace view without a grid or a Data directory", () => {
    const workerConfig = {
      python: "python", script: "worker.py", godot: "godot.exe", productRoot: "C:\\product",
      workRoot: "C:\\work", sessionId: "sv_1", timeoutSeconds: 120, device: "hardware",
      adapterIndex: 1, deviceName: "NVIDIA GeForce RTX 4090", width: 1280, height: 720, msaa: 0,
      readyTimeoutSeconds: 300, exitTimeoutSeconds: 60, jobTimeoutSeconds: 1800,
    };
    expect(() => buildWorkerArgv(workerConfig, "view", {
      game: "fallout4", xeditPid: 1, worldspace: "0000003C", grid: [6, 6, 8],
      dataDir: "C:\\Fallout4\\Data", exporter: "C:\\x.exe", out: "C:\\work\\out",
    })).toThrow(/grid/);
    expect(() => buildWorkerArgv(workerConfig, "view", {
      game: "fallout4", xeditPid: 1, worldspace: "0000003C", grid: [6, 6, 8, 8],
      exporter: "C:\\x.exe", out: "C:\\work\\out",
    })).toThrow(/Data directory/);
  });
});
