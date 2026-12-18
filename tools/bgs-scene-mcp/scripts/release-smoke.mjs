#!/usr/bin/env node
// Release smoke against the real MCP entrypoints. The one owned-edit test never saves.
import assert from "node:assert/strict";
import { execFile } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, lstatSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, realpathSync, rmSync, statSync, writeFileSync } from "node:fs";
import { createRequire } from "node:module";
import { dirname, isAbsolute, join, resolve, win32 } from "node:path";
import { pathToFileURL } from "node:url";
import { parseArgs, promisify } from "node:util";
import { setTimeout as sleep } from "node:timers/promises";
import { inflateSync } from "node:zlib";

const riverwoodWaterCamera = {
  eye: [21760, 700, 37888], look_at: [23600.654193256807, -250, 39770.8271015242], up: [0, 1, 0], fov: 64,
};
const cases = [
  { id: "tes5-interior", cli: "tes5-data", mode: "SkyrimSE", file: "Skyrim.esm", cell: "000133C6" },
  { id: "tes5-riverwood", cli: "tes5-data", mode: "SkyrimSE", file: "Skyrim.esm", grid: [4, -12, 6, -10] },
  { id: "tes5-ng-riverwood", cli: "tes5-ng-data", mode: "SkyrimSE", renderGame: "skyrim-ng", file: "Skyrim.esm", grid: [4, -12, 6, -10] },
  { id: "fo4-interior", cli: "fo4-data", mode: "Fallout4", file: "Fallout4.esm", cell: "00001E44" },
  { id: "fo4-commonwealth", cli: "fo4-data", mode: "Fallout4", file: "Fallout4.esm", grid: [6, 6, 8, 8] },
  { id: "tes5-owned-edit", cli: "tes5-data", mode: "SkyrimSE", file: "Skyrim.esm", cell: "000133C6", edit: true },
  { id: "mo2-classic-interior", cli: "mo2-data", mode: "SkyrimSE", file: "Skyrim.esm", cell: "000133C6", mo2: true },
  { id: "fo4-mo2-esl-edit", cli: "mo2-data", mode: "Fallout4", file: "Fallout4.esm", cell: "00001E53",
    mo2: true, edit: true, light: true, explicit: true },
  { id: "tes5-scene-rebind", cli: "tes5-ng-data", mode: "SkyrimSE", renderGame: "skyrim-ng",
    file: "Skyrim.esm", cell: "000133C6", edit: true, rebind: true },
  { id: "fo4-exterior-stream", cli: "fo4-data", mode: "Fallout4", file: "Fallout4.esm", grid: [6, 6, 10, 8],
    stream: { x: [32640, 32896], z: -30200, center: [8, 7] } },
  { id: "tes5-ng-exterior-stream", cli: "tes5-ng-data", mode: "SkyrimSE", file: "Skyrim.esm", grid: [4, -12, 6, -10],
    stream: { x: [20352, 20608], z: 47000, center: [5, -12] } },
  { id: "tes5-riverwood-water", cli: "tes5-data", mode: "SkyrimSE", file: "Skyrim.esm", grid: [4, -12, 6, -10],
    water: true, camera: riverwoodWaterCamera },
  { id: "tes5-ng-default-stream", cli: "tes5-ng-data", mode: "SkyrimSE", file: "Skyrim.esm", trialStream: true },
  { id: "starfield-eleos-stream", cli: "starfield-data", mode: "Starfield", file: "Starfield.esm", trialStream: true },
  { id: "starfield-cell", cli: "starfield-data", mode: "Starfield", renderGame: "starfield", file: "Starfield.esm", cell: "00000025" },
  { id: "starfield-eleos", cli: "starfield-data", mode: "Starfield", file: "Starfield.esm", grid: [0, 0, 0, 0],
    worldspace: "Starfield.esm:0017910E", explicit: true },
];
const editCamera = { eye: [-738, -778, 165], look_at: [-655, -711, 30], up: [0, 0, 1], span: 200 };
const usage = `Usage: node release-smoke.mjs --release <tree> --out <evidence dir> --overlay-patch <candidate patch>
  --tes5-data <Skyrim Classic Data> --fo4-data <Fallout 4 Data> --xedit <trusted exe>
  [--tes5-ng-data <Skyrim NG Data> (adds the NG exterior case)]
  [--mo2-data <Classic Data> --mo2-root <MO2 install> --mo2-profile <active profile>]
  MO2 must be started on the selected profile, or pass --mo2-owned-state <overlay profile state dir>
  for a cold canonical launch by xEdit. Hold the Data and render slots. The helper
  acquires the MO2 slot for cold starts and restores the prior profile after exit.
  [--starfield-data <Starfield Data> (adds the zero-config Stock interior)]
  Use --case starfield-eleos separately for the Starfield BTD exterior.
  Use --case fo4-mo2-esl-edit separately with the FO4 MO2 profile containing Fallon's Basement Overhaul.
  --godot <Godot exe> --device-name <exact GPU name> [--adapter-index 0]
  [--python python] [--ready-seconds 900] [--case <name> ...]
  [--keep-images] [--profile-guard <profile-guard.py>]
Cases: ${cases.map(x => x.id).join(", ")}
Run with the Host Node and DSH_INSTALL_DIR (or BGS_DSH_PACKAGE_JSON), with exclusive Data and render slots.
Both children use their deployed Node and the scrubbed Host environment plus all overlay keys. Never redirect the work roots.
Default-camera stream checks retain both frames for visual review. Use --keep-images for other cases.`;

function args(argv) {
  const strings = ["release", "out", "tes5-data", "tes5-ng-data", "fo4-data", "mo2-data", "mo2-root", "mo2-profile", "mo2-owned-state", "starfield-data", "xedit", "godot", "device-name", "adapter-index", "python", "ready-seconds", "profile-guard", "overlay-patch"];
  const options = Object.fromEntries(strings.map(name => [name, { type: "string" }]));
  return parseArgs({ args: argv, options: { ...options, case: { type: "string", multiple: true }, "keep-images": { type: "boolean" }, help: { type: "boolean" } } }).values;
}

function requirePath(value, name, kind) {
  assert.ok(typeof value === "string" && isAbsolute(value), `--${name} must be an absolute path`);
  if (kind) assert.ok(existsSync(value) && statSync(value)[kind](), `--${name} is not an existing ${kind === "isFile" ? "file" : "directory"}: ${value}`);
  return kind ? realpathSync(value) : resolve(value);
}

const textOf = result => JSON.parse(result.content?.find(row => row.type === "text")?.text ?? "null");
function unwrap(result, label) {
  const value = textOf(result);
  assert.ok(!result.isError && value?.ok === true, `${label}: ${JSON.stringify(value).slice(0, 1600)}`);
  return value;
}
const canonicalId = value => String(value ?? "").replace(/^0x/i, "").toUpperCase().padStart(8, "0");
const positive = value => Number.isFinite(value) && value > 0;

// Smoke must exercise the deployed process layout, not an equivalent-looking
// private tree. In particular the scene WORK_ROOT may itself be TEMP.
export function deployedTransport(config, entry) {
  const { transport, command, args, cwd, env, startupTimeoutMs, toolCallTimeoutMs } = config;
  assert.equal(transport, "stdio");
  assert.ok(Array.isArray(args) && args.length === 1 && realpathSync(args[0]) === realpathSync(entry), "overlay entrypoint differs from release");
  // The Host can bundle its own Node; the deployed MCP command remains authoritative.
  requirePath(command, "overlay Node executable", "isFile");
  assert.match(win32.basename(command), /^node(?:\.exe)?$/i, "expected a Node executable");
  requirePath(cwd, "overlay cwd", "isDirectory");
  assert.ok([startupTimeoutMs, toolCallTimeoutMs].every(n => Number.isSafeInteger(n) && n > 0), "missing overlay timeout");
  assert.ok(env && Object.values(env).every(v => typeof v === "string"), "overlay values must be strings");
  assert.equal(new Set(Object.keys(env).map(key => key.toUpperCase())).size, Object.keys(env).length, "ambiguous environment variable names");
  for (const key of ["TEMP", "TMP", "TMPDIR"]) requirePath(env[key], key, "isDirectory");
  return { command, args, cwd, env: { ...env }, stderr: "inherit" };
}

// Merge only at the spawn boundary. The evidence above must list declared keys,
// never the scrubbed parent, and explicit empty strings must survive.
export function hostTransport(options, scrubbedParentEnv) {
  return { ...options, env: { ...scrubbedParentEnv(), ...options.env } };
}

export function trialStart(id, session) {
  switch (id) {
    case "fo4-mo2-esl-edit": return { session, cell: "00001E53", width: 1280, height: 720 };
    case "tes5-ng-default-stream": return { session, worldspace: "0000003C", grid: [4, -12, 6, -10], stream: true };
    case "starfield-eleos-stream": return { session, worldspace: "Starfield.esm:0017910E", grid: [0, 0, 0, 0],
      stream: true, windowSize: 1, width: 320, height: 180 };
    default: throw new Error(`unknown trial ${id}`);
  }
}

export function crossCamera({ eye, look_at, up, fov }, step) {
  const move = ([x, y, z]) => [x + step, y, z];
  assert.ok([eye, look_at, up].every(v => v?.length === 3 && v.every(Number.isFinite)) && positive(fov), "missing initial perspective rig");
  return { eye: move(eye), look_at: move(look_at), up, fov };
}

export async function readyStart(first, rpc) {
  if (first.data?.status !== "starting") return first;
  const session = first.sessionId;
  assert.match(session ?? "", /^sc_[a-f0-9]+$/);
  const end = Date.now() + 3_900_000;
  for (;;) {
    const result = await rpc("scene_status", { session });
    assert.equal(result.sessionId, session, "startup switched sessions");
    const status = result.data?.session?.status ?? result.data?.status;
    if (status === "ready") break;
    assert.equal(status, "starting", `startup failed: ${JSON.stringify(result.data).slice(0, 1200)}`);
    assert.ok(Date.now() < end, "startup did not complete");
    await sleep(1500);
  }
  const ready = await rpc("scene_start", { session });
  assert.equal(ready.sessionId, session, "initial receipt came from a different session");
  assert.notEqual(ready.data?.status, "starting", "initial receipt is still pending");
  return ready;
}

export function checkPng(image, expectedSize = [1280, 720]) {
  const data = Buffer.from(image?.data ?? "", "base64");
  assert.ok(image?.mimeType === "image/png" && data.subarray(0, 8).equals(Buffer.from("89504e470d0a1a0a", "hex")), "missing inline PNG signature");
  assert.ok(data.length >= 45 && data.readUInt32BE(8) === 13 && data.toString("ascii", 12, 16) === "IHDR", "invalid PNG header");
  const width = data.readUInt32BE(16), height = data.readUInt32BE(20);
  assert.deepEqual([width, height], expectedSize, "unexpected capture resolution");
  const format = data[25];
  assert.ok(data[24] === 8 && (format === 2 || format === 6) && data[28] === 0, "expected a non-interlaced RGB/RGBA8 capture");
  const chunks = [];
  let complete = false;
  for (let offset = 8; offset + 12 <= data.length;) {
    const size = data.readUInt32BE(offset), type = data.toString("ascii", offset + 4, offset + 8);
    assert.ok(offset + size + 12 <= data.length, "truncated PNG chunk");
    if (type === "IDAT" && size > 0) chunks.push(data.subarray(offset + 8, offset + 8 + size));
    offset += size + 12;
    if (type === "IEND") { complete = size === 0 && offset === data.length; break; }
  }
  assert.ok(chunks.length && complete, "PNG has no image data or complete IEND");
  const stride = width * (format === 2 ? 3 : 4) + 1;
  const pixels = inflateSync(Buffer.concat(chunks), { maxOutputLength: stride * height });
  assert.equal(pixels.length, stride * height, "invalid PNG image data length");
  for (let row = 0; row < height; row++) assert.ok(pixels[row * stride] <= 4, "invalid PNG row filter");
  return { data, pin: { width, height, bytes: data.length, sha256: createHash("sha256").update(data).digest("hex") } };
}

// These two checks start with the user's default rig. Do not replace it with
// a hand-picked camera: doing so hid a full-screen cliff after the NG crossing.
export async function trialStream(spec, session, rpc, evidence, pids) {
  const start = trialStart(spec.id, session);
  const starfield = spec.mode === "Starfield";
  const origin = starfield ? [0, 0] : [5, -11], target = [origin[0] + 1, origin[1]];
  const first = await rpc("scene_start", start);
  const id = first.sessionId;
  assert.match(id ?? "", /^sc_[a-f0-9]+$/);
  const opened = await readyStart(first, rpc);
  const pid = opened.data.pid;
  try {
    assert.ok(positive(pid) && opened.data.session?.resident && opened.data.session.streaming, "not a resident stream");
    pids.add(pid);
    const status = async () => {
      const state = (await rpc("scene_status", { session: id })).data;
      assert.equal(state.session?.pid, pid, "stream worker was replaced");
      assert.deepEqual(state.failed ?? {}, {}, "a stream cell failed");
      return state;
    };
    const initialDeadline = Date.now() + 420_000;
    for (;;) {
      const initial = await status();
      assert.deepEqual(initial.center, origin, "wrong initial grid");
      if (initial.ready_cells.some(([x, y]) => x === origin[0] && y === origin[1])) break;
      assert.ok(Date.now() < initialDeadline, "initial near cell did not become ready");
      await sleep(1500);
    }
    const capture = async (cell, phase) => {
      const reply = await rpc("scene_capture", { session: id, delivery: "file", out: evidence });
      assert.equal(reply.sessionId, id);
      assert.equal(reply.delivery?.mode, "file");
      const { data } = reply, path = realpathSync(reply.delivery.path);
      assert.equal(dirname(path), realpathSync(evidence));
      assert.deepEqual(data.camera_cell, cell);
      assert.ok(data.camera_cell_near_ready && positive(data.camera_cell_placements), "near objects are missing");
      assert.ok(data.resident_keys.includes(cell.join(",")), "new cell is not mounted");
      if (starfield) assert.deepEqual(data.resident_keys, [cell.join(",")], "stale tile in a single-cell window");
      const { pin } = checkPng({ mimeType: "image/png", data: readFileSync(path).toString("base64") },
        starfield ? [320, 180] : [1280, 720]);
      assert.equal(data.frame.sha256, pin.sha256, `${phase} capture pin differs from disk`);
      return { ...pin, path, cell, camera: data.frame.camera, placements: data.camera_cell_placements, resident: data.resident_keys };
    };
    const before = await capture(origin, "before");
    const camera = crossCamera(before.camera, starfield ? 100 : 4096);
    const { movement } = (await rpc("scene_camera", { session: id, camera })).data;
    assert.deepEqual(movement.center, target);
    const column = x => Array.from({ length: 5 }, (_, i) => [x, i - 13]);
    assert.deepEqual(movement.entered.map(row => row.cell ?? row).sort(), (starfield ? [target] : column(8)).sort());
    assert.deepEqual(movement.left.slice().sort(), (starfield ? [origin] : column(3)).sort());
    const end = Date.now() + 420_000;
    for (;;) {
      const state = await status();
      assert.deepEqual(state.center, target);
      if (state.ready_cells.some(([x, y]) => x === target[0] && y === target[1]) &&
          (starfield || state.ready_cells.length === 25)) break;
      assert.ok(Date.now() < end, "crossed window did not become ready");
      await sleep(1500);
    }
    const after = await capture(target, "after");
    assert.notEqual(before.sha256, after.sha256, "identical frames after movement");
    if (!starfield) assert.deepEqual(after.resident.slice().sort(), [4, 5, 6, 7, 8].flatMap(column).map(v => v.join(",")).sort());
    return { start, sceneId: id, workerPid: pid, camera, before, after, visualReviewRequired: true };
  } finally {
    const closed = await rpc("scene_close", { session: id });
    assert.equal(closed.data?.exitCode, 0, "stream worker did not exit cleanly");
  }
}

export function checkEditFrames(before, after, requested) {
  for (const capture of [before, after]) {
    const { camera } = capture.data;
    const compared = Object.fromEntries(Object.keys(requested).map(key => [key, camera?.[key]]));
    assert.deepEqual(compared, requested, "owned-edit camera drift");
  }
  assert.notEqual(before.pin.sha256, after.pin.sha256, "owned edit produced identical frames");
}

export function checkLightApply(formId, expectedZ, applied, before, after) {
  assert.match(formId, /^FE[0-9A-F]{6}$/, "expected a light FormID");
  assert.equal(applied.updates?.length, 1, "expected exactly one updated placement");
  const [update] = applied.updates;
  assert.equal(canonicalId(update.record?.formId), formId, "apply targeted a different light FormID");
  assert.ok(Math.abs(update.placement?.[11] - expectedZ) < 0.001, "apply did not publish the moved Z");
  assert.ok(Number.isSafeInteger(before.state_revision) && after.state_revision > before.state_revision &&
    applied.state_revision === after.state_revision, "second frame does not attest the applied revision");
  return { beforeRevision: before.state_revision, afterRevision: after.state_revision };
}

export function checkReceipt(spec, data) {
  const expectedGame = spec.renderGame ?? ({ Fallout4: "fallout4", Starfield: "starfield" }[spec.mode] ?? "skyrim-se-classic");
  assert.equal(data?.game, expectedGame, "unexpected render game");
  assert.ok(data.camera?.eye?.length === 3 && data.camera.eye.every(Number.isFinite), "missing camera receipt");
  if (spec.cell) {
    const { cell } = data;
    assert.equal(canonicalId(cell?.formId), spec.cell, "wrong interior CELL");
    assert.equal(cell.file?.toLowerCase(), spec.file.toLowerCase(), "wrong interior plugin");
    assert.equal(cell.rosterSource, "cell.references", "expected native read-only cell roster");
    assert.ok(positive(cell.rows), "empty interior roster");
    if (spec.mode === "Starfield") {
      assert.ok(positive(cell.instances), "Starfield interior has no placed instances");
      assert.equal(data.cdb?.source, "auto", "expected automatic CDB selection");
      assert.ok(positive(data.diagnostic?.covered), "Starfield interior has zero geometry coverage");
      return { cell: spec.cell, rows: cell.rows, instances: cell.instances, covered: data.diagnostic.covered, zeroConfig: true };
    }
    assert.ok(positive(cell.lights), "interior receipt does not report any exported lights (cell.lights)");
    assert.equal(cell.cell_lighting, "package", "interior package has no cell lighting");
    return { cell: spec.cell, rows: cell.rows, lights: cell.lights, cellLighting: cell.cell_lighting };
  }
  assert.equal(canonicalId(data.worldspace?.formId), spec.worldspace?.split(":").at(-1) ?? "0000003C", "wrong WRLD");
  assert.equal(data.worldspace.file?.toLowerCase(), spec.file.toLowerCase(), "wrong worldspace plugin");
  assert.deepEqual(data.worldspace.grid, { min: spec.grid.slice(0, 2), max: spec.grid.slice(2) }, "wrong exterior grid");
  if (spec.mode === "Starfield") {
    assert.ok(data.btd && positive(data.objects?.instances), "missing Starfield BTD or placed objects");
    return { grid: spec.grid, btd: data.btd, objects: data.objects.instances, zeroConfig: true };
  }
  if (spec.camera) assert.deepEqual(data.camera.eye, spec.camera.eye, "exterior camera did not use the requested eye");
  else assert.ok(["grid-centre-overview", "shoreline-overview"].includes(data.camera.source), "missing default overview camera");
  const water = data.terrain?.water_planes;
  if (spec.water) assert.ok(water?.ok === true && positive(water.near) && water.heights_bu?.includes(-250),
    "Riverwood did not draw the authored near water planes");
  assert.equal(data.land?.cells, 9, "missing near LAND cells");
  assert.ok(positive(data.land?.layers) && positive(data.pages?.resolved), "missing near LAND layers/pages");
  assert.ok(positive(data.roster?.instances) && positive(data.package?.instances) && positive(data.objects?.instances), "no placed objects in exterior");
  const ring = data.terrain?.ring;
  assert.ok(positive(ring?.textures), "outer terrain has no bound textures");
  assert.equal(ring.triangles_inside, 0, "LOD triangles intrude into the near block");
  for (const level of [4, 16]) assert.ok(ring.levels?.some(band => band.level === level && positive(band.triangles_drawn)), `no visible LOD${level} band`);
  const occluder = data.camera.occluder;
  if (occluder) {
    assert.ok(Number.isFinite(occluder.after_fraction) && occluder.after_fraction <= 0.20 && occluder.within_limit === true,
      `central near occlusion exceeds 20%: ${JSON.stringify(occluder)}`);
  }
  return { grid: spec.grid, cells: data.land.cells, layers: data.land.layers, pages: data.pages.resolved,
    objects: data.objects.instances, ringTextures: ring.textures, ringSkipped: ring.skipped?.length, ringTriangles: ring.triangles_drawn,
    ...(occluder ? { occluder } : {}), ...(spec.water ? { waterPlanes: water } : {}) };
}

async function editCellInMemory(spec, atomic, callScene, diffRecord, dataPath) {
  // Authored chest in the Sleeping Giant Inn; the fixed rig sees it before and after X+100.
  const patch = "BgsReleaseSmokeMemoryOnly.esp", refr = "0006014C";
  const noDiskPatch = () => assert.ok(!existsSync(join(dataPath, patch)), "memory-only patch exists in Data");
  noDiskPatch();
  const chest = async (winning) => {
    const result = await atomic("cell.references", { file: spec.file, formId: spec.cell, winning, limit: 2000 });
    assert.ok(!result.hasMore, "inn roster did not fit one page");
    const ref = result.references?.find(row => canonicalId(row.formId) === refr);
    assert.ok(ref && Number.isFinite(ref.position?.x), "chest not found in the native inn roster");
    return ref;
  };
  const baseline = await chest(true);
  const before = await callScene({ cell: spec.cell, camera: editCamera });
  await atomic("files.create", { fileName: patch, initialMasters: [spec.file] });
  await atomic("records.copy_into", { source: { file: spec.file, formId: refr }, target: { file: patch },
    mode: "override", deepCopy: true, copyRecordBody: true });
  const x = baseline.position.x + 100;
  await atomic("elements.set_value", { file: patch, formId: refr, path: "DATA\\Position\\X", valueType: "f32", value: String(x) });
  const winning = await chest(true);
  assert.equal(winning.sourceFile?.toLowerCase(), patch.toLowerCase(), "native roster did not pick the in-memory patch");
  assert.ok(Math.abs(winning.position.x - x) < 0.001, "winning placement did not move by 100 BU");
  assert.deepEqual((await chest(false)).position, baseline.position, "base placement changed");
  const diff = await diffRecord({ file: patch, formId: refr });
  assert.ok(diff.isOverride && !diff.truncated && diff.diffCount === 1, "in-memory override must have one changed element");
  const [change] = diff.diffs;
  assert.ok(change.kind === "changed" && Math.abs(Number(change.new) - Number(change.old) - 100) < 0.001,
    "in-memory override diff is not X+100");
  const after = await callScene({ cell: spec.cell, camera: editCamera });
  noDiskPatch();
  checkEditFrames(before, after, editCamera);
  return { before, after, edit: { patch, refr, beforeX: baseline.position.x, afterX: winning.position.x,
    sourceFile: winning.sourceFile, diffCount: diff.diffCount, camera: editCamera, saved: false } };
}

function alive(pid) {
  if (!Number.isSafeInteger(pid) || pid < 1) return false;
  try { process.kill(pid, 0); return true; } catch (error) { return error.code !== "ESRCH"; }
}

export async function run(argv) {
  const opt = args(argv);
  if (opt.help) { console.log(usage); return 0; }
  const selected = cases.filter(c => opt.case ? opt.case.includes(c.id) :
    !c.explicit && (!["tes5-ng-data", "mo2-data", "starfield-data"].includes(c.cli) || opt[c.cli]));
  for (const name of opt.case ?? []) assert.ok(selected.some(c => c.id === name), `unknown --case ${name}`);
  if (selected.some(c => c.light)) assert.equal(selected.length, 1, "run the FO4 MO2 light case separately");
  const tree = requirePath(opt.release, "release", "isDirectory");
  const out = requirePath(opt.out, "out");
  assert.ok(out !== win32.parse(out).root, "--out must not be a drive root");
  const xeditExe = requirePath(opt.xedit, "xedit", "isFile"), godot = requirePath(opt.godot, "godot", "isFile");
  const profileGuard = opt["profile-guard"] && requirePath(opt["profile-guard"], "profile-guard", "isFile");
  const adapter = Number(opt["adapter-index"] ?? 0), ready = Number(opt["ready-seconds"] ?? 900);
  assert.ok(Number.isSafeInteger(adapter) && adapter >= 0, "--adapter-index must be nonnegative");
  assert.ok(Number.isSafeInteger(ready) && ready > 0 && ready <= 900, "--ready-seconds must be 1–900");
  assert.ok(opt["device-name"]?.trim(), "--device-name must be the exact GPU name");
  const entries = ["xedit-mcp", "bgs-scene-mcp"].map(name =>
    requirePath(join(tree, "tools", name, "dist", "index.js"), `${name} entrypoint`, "isFile"));
  const product = join(tree, "tools", "bgs-scene"), worker = join(product, "scripts", "bgs_scene_worker.py");
  const launcher = join(tree, "tools", "mo2-vfs-launcher", "xedit-client.ps1"), exporter = join(product, "bin", "bgs-scene-export.exe");
  const terrain = join(product, "bin", "bgs-scene-terrain.exe");
  for (const file of [...entries, worker, launcher, exporter, ...(selected.some(c => c.grid) ? [terrain] : [])]) {
    assert.ok(existsSync(file) && statSync(file).isFile(), `release file missing: ${file}`);
  }
  const paths = Object.fromEntries(selected.map(c => {
    const path = requirePath(opt[c.cli], c.cli, "isDirectory");
    assert.ok(existsSync(join(path, c.file)), `missing ${c.file} in ${path}`);
    return [c.cli, path];
  }));
  let mo2Target, ownedMo2State, leasesBefore;
  if (selected.some(c => c.mo2)) {
    if (opt["mo2-owned-state"]) {
      ownedMo2State = requirePath(opt["mo2-owned-state"], "mo2-owned-state", "isDirectory");
      leasesBefore = new Set(readdirSync(ownedMo2State));
    }
    const moRoot = requirePath(opt["mo2-root"], "mo2-root", "isDirectory");
    const moProfile = opt["mo2-profile"];
    assert.ok(typeof moProfile === "string" && moProfile.trim() && !/[\\/:\x00-\x1f]/.test(moProfile) &&
      ![".", ".."].includes(moProfile), "--mo2-profile must name an existing profile leaf");
    requirePath(join(moRoot, "ModOrganizer.exe"), "MO2 executable", "isFile");
    requirePath(join(moRoot, "profiles", moProfile, "plugins.txt"), "MO2 profile plugins", "isFile");
    mo2Target = { moRoot, moProfile };
  }
  const { hostRuntime } = await import(pathToFileURL(join(tree, 'scripts', 'dsh', 'runtime.mjs')).href);
  const { version, scrubbedParentEnv } = hostRuntime();
  const require = createRequire(entries[1]);
  const { Client } = require("@modelcontextprotocol/sdk/client/index.js");
  const { StdioClientTransport } = require("@modelcontextprotocol/sdk/client/stdio.js");
  mkdirSync(out, { recursive: true });
  const evidence = mkdtempSync(join(realpathSync(out), "scene-release-"));
  // Do not reuse recursive mkdir's return value: on Windows it can be a
  // namespaced \\?\ path which the Stock launcher refuses.
  const work = join(evidence, "scratch");
  mkdirSync(work);
  assert.ok(lstatSync(work).isDirectory(), "did not create private scratch");
  const patchPath = requirePath(opt["overlay-patch"], "overlay-patch", "isFile");
  const patchBytes = readFileSync(patchPath);
  const overlayRows = JSON.parse(patchBytes.toString("utf8").replace(/^\ufeff/, "")).flatMap(row => row.insert ?? [row]);
  const serverIds = ["bgs-xedit-mcp", "bgs-scene-mcp"];
  const tempKeys = ["TEMP", "TMP", "TMPDIR"];
  const configs = serverIds.map(id => {
    const rows = overlayRows.filter(row => row.id === id && row.disabled !== true);
    assert.equal(rows.length, 1, `expected one active overlay row for ${id}`);
    return rows[0].config;
  });
  const transports = configs.map((config, i) => deployedTransport(config, entries[i]));
  const environments = transports.map(t => t.env);
  const [xenv, senv] = environments;
  const registry = requirePath(xenv.BGS_XEDIT_SESSION_REGISTRY, "xEdit registry", "isDirectory");
  assert.equal(realpathSync(senv.BGS_XEDIT_SESSION_REGISTRY), registry, "servers use different registries");
  assert.equal(realpathSync(xenv.BGS_XEDIT_STOCK_EXECUTABLE), xeditExe);
  assert.equal(realpathSync(xenv.BGS_XEDIT_CLIENT_SCRIPT), realpathSync(launcher));
  assert.equal(realpathSync(senv.BGS_SCENE_PRODUCT_ROOT), realpathSync(product));
  assert.equal(realpathSync(senv.BGS_SCENE_GODOT), godot);
  assert.equal(senv.BGS_SCENE_DEVICE_NAME, opt["device-name"]);
  assert.equal(Number(senv.BGS_SCENE_ADAPTER_INDEX), adapter);
  assert.equal(Number(xenv.BGS_XEDIT_READY_TIMEOUT_SECONDS), ready);
  requirePath(senv.BGS_SCENE_WORK_ROOT, "scene work root", "isDirectory");
  if (opt.python) assert.equal(opt.python, senv.BGS_SCENE_PYTHON, "--python must match the overlay");
  if (ownedMo2State) {
    assert.equal(realpathSync(xenv.BGS_MO2_PROFILE_STATE_DIR), ownedMo2State, "use the overlay lease directory");
    requirePath(xenv.BGS_MO2_DESKTOP_LAUNCHER, "desktop launcher", "isFile");
  }
  const ownedXedit = new Set(), ownedScenes = new Set();
  const report = { schema: "bgs-scene-release-smoke/v1", release: tree, dshVersion: version,
    overlayPatchSha256: createHash("sha256").update(patchBytes).digest("hex"),
    mcpEnvironment: Object.fromEntries(serverIds.map((id, i) => [id, {
      ...Object.fromEntries(tempKeys.map(key => [key, environments[i][key]])),
      workRoot: i === 0 ? xenv.BGS_XEDIT_MO2_WORKSPACE_ROOT : senv.BGS_SCENE_WORK_ROOT,
      declaredKeys: Object.keys(environments[i]).sort(), cwd: transports[i].cwd,
      toolCallTimeoutMs: configs[i].toolCallTimeoutMs,
    }])), starts: [], cases: [], cleanupErrors: [] };
  const clients = [];
  const call = async (client, name, parameters = {}) => {
    const timeout = configs[clients.indexOf(client)].toolCallTimeoutMs;
    if (name === "scene_start" && !parameters.session?.startsWith("sc_")) report.starts.push(parameters);
    const reply = await client.callTool({ name, arguments: parameters }, undefined, { timeout })
      .catch(error => { unsafe = true; throw error; });
    if (name === "scene_start" || name === "scene_close") {
      const body = textOf(reply);
      if (body?.ok && name === "scene_start" && !parameters.session?.startsWith("sc_") && /^sc_[a-f0-9]+$/.test(body.sessionId)) {
        ownedScenes.add(body.sessionId);
      }
      if (body?.ok && name === "scene_close") ownedScenes.delete(parameters.session);
    }
    return reply;
  };
  const pids = new Set();
  let cancelled = false, unsafe = false;
  const cancel = () => { cancelled = true; };
  process.on("SIGINT", cancel);
  process.on("SIGTERM", cancel);
  try {
    for (const [i, options] of transports.entries()) {
      const client = new Client({name: "bgs-scene-release-smoke", version: "1.0.0"});
      clients.push(client);
      assert.deepEqual(options.env, configs[i].env, `refusing ${serverIds[i]} deployment environment drift`);
      report.mcpEnvironment[serverIds[i]].parentEnv = 'dsh-subprocess.scrubbedParentEnv';
      await client.connect(new StdioClientTransport(hostTransport(options, scrubbedParentEnv)),
        { timeout: configs[i].startupTimeoutMs });
    }
    const [xedit, scene] = clients;
    const groupKey = spec => `${spec.cli}:${spec.edit ? "owned" : "read"}`;
    for (const target of new Set(selected.map(groupKey))) {
      if (cancelled) break;
      const group = selected.filter(c => groupKey(c) === target);
      const { mode, edit, mo2 } = group[0];
      const dataPath = paths[group[0].cli];
      let session, discardPatch;
      const startXedit = async () => {
        const start = textOf(await call(xedit, "xedit_start", {
          launchMode: mo2 ? "mo2" : edit ? "stock-owned-edit" : "stock-read-only", gameMode: mode, dataPath,
          ...(mo2 ? mo2Target : {}), ...(edit ? { iKnowWhatImDoing: true } : {}),
        })
          .catch(error => { unsafe = true; throw error; }));
        assert.ok(/^xs_[a-f0-9]+$/.test(start?.sessionId ?? "") && start.kicked === true, `xedit_start: ${JSON.stringify(start)}`);
        session = start.sessionId;
        ownedXedit.add(session);
        console.log(`START ${mode}: ${session}`);
        const deadline = Date.now() + (ready + 45) * 1000;
        while (true) {
          const status = unwrap(await call(xedit, "xedit_status", { session }), "xedit_status").data;
          if (status.status === "ready") {
            assert.ok(status.pid > 0, "ready session did not name its pid");
            pids.add(status.pid);
            if (mo2) assert.equal(status.launchMode, "mo2", "xEdit did not use the MO2 route");
            break;
          }
          assert.equal(status.status, "starting", `xEdit failed: ${JSON.stringify(status)}`);
          if (Date.now() >= deadline) { unsafe = true; throw new Error("xEdit readiness deadline exceeded"); }
          await sleep(1000);
        }
        const identity = unwrap(await call(xedit, "xedit_session", { session }), "xedit_session");
        assert.equal(identity.data?.consentEnabled, Boolean(edit), "unexpected edit consent");
        if (mo2) assert.ok(positive(identity.data?.loadOrderSize), "MO2 xEdit did not load its profile");
      };
      try {
        await startXedit();
        const callScene = async (parameters, tool = "scene_view") => {
          const reply = await call(scene, tool, { session, ...parameters })
            .catch(error => { unsafe = true; throw error; });
          if (textOf(reply)?.code === "worker_timeout") unsafe = true;
          const { data, sessionId: sceneId } = unwrap(reply, tool);
          if (data?.worker?.start?.pid) pids.add(data.worker.start.pid);
          try {
            if (tool === "scene_start") {
              assert.match(sceneId ?? "", /^sc_[a-f0-9]+$/, "no finite exterior session ID");
              assert.equal(data.session?.resident, false, "water smoke requires a finite exterior");
            }
            const { data: image, pin } = checkPng(reply.content?.find(row => row.type === "image"));
            return { data, image, pin };
          } finally {
            if (sceneId) unwrap(await call(scene, "scene_close", { session: sceneId }), "scene_close finite exterior");
          }
        };
        const atomic = async (command, args) => {
          const read = unwrap(await call(xedit, "xedit_call", { session, command, args }), command);
          return read.data?.result ?? read.data;
        };
        for (const spec of group) {
          if (cancelled) break;
          const t0 = Date.now();
          try {
            const rpc = async (name, args) => unwrap(await call(scene, name, args), name);
            if (spec.trialStream) {
              const facts = await trialStream(spec, session, rpc, evidence, pids);
              report.cases.push({ id: spec.id, ok: true, elapsedMs: Date.now() - t0, ...facts });
              console.log(`REVIEW ${spec.id}: ${facts.before.path} -> ${facts.after.path}`);
              continue;
            }
            if (spec.stream) {
              const { x: [startX, nextX], z, center } = spec.stream;
              const camera = x => ({ eye: [x, 0, z], look_at: [x + 800, -28, z], up: [0, 1, 0], fov: 68 });
              const opened = unwrap(await call(scene, "scene_start", {
                session, worldspace: "0000003C", grid: spec.grid, stream: true, windowSize: 5, camera: camera(startX),
              }), "scene_start stream");
              const id = opened.sessionId, pid = opened.data?.pid;
              assert.match(id ?? "", /^sc_[a-f0-9]+$/, "no streaming scene ID");
              if (positive(pid)) pids.add(pid);
              let result;
              try {
                assert.ok(positive(pid) && opened.data.session?.streaming, "not a resident stream");
                const moved = unwrap(await call(scene, "scene_camera", { session: id, camera: camera(nextX) }), "scene_camera stream");
                assert.deepEqual(moved.data?.movement?.center, center, "camera did not cross the cell boundary");
                assert.equal(moved.data?.movement?.entered?.length, 5, "no new column requested");
                const end = Date.now() + 120_000;
                while (true) {
                  const state = unwrap(await call(scene, "scene_status", { session: id }), "scene_status stream").data;
                  assert.equal(state.session?.pid, pid, "stream worker was replaced");
                  if (state.ready_cells?.some(([x, y]) => x === center[0] && y === center[1])) break;
                  assert.ok(Date.now() < end, "stream near cell did not become ready");
                  await sleep(1000);
                }
                const reply = await call(scene, "scene_capture", { session: id });
                const hot = unwrap(reply, "scene_capture stream");
                assert.equal(hot.sessionId, id, "capture came from a different scene");
                assert.ok(hot.data?.camera_cell_near_ready && positive(hot.data.camera_cell_placements), "capture has no near-cell placements");
                const { data: image, pin } = checkPng(reply.content?.find(row => row.type === "image"));
                if (opt["keep-images"]) writeFileSync(join(evidence, `${spec.id}.png`), image, { flag: "wx" });
                result = { id: spec.id, ok: true, elapsedMs: Date.now() - t0, png: pin,
                  center, nearObjects: hot.data.camera_cell_placements, workerPid: pid };
              } finally {
                const close = unwrap(await call(scene, "scene_close", { session: id }), "scene_close stream");
                assert.equal(close.data?.exitCode, 0, "stream worker did not exit cleanly");
              }
              report.cases.push(result);
              console.log(`PASS ${spec.id} ${JSON.stringify(result)}`);
              continue;
            }
            if (spec.rebind) {
              const prior = session, patch = "BgsReleaseSmokeRebindA.esp", refr = "0006014C", selector = `${spec.file}:${refr}`;
              const camera = { ...editCamera, span: 255 };
              assert.ok(!existsSync(join(dataPath, patch)), "test patch already exists in Data");
              const result = await atomic("cell.references", { file: spec.file, formId: spec.cell, limit: 2000 });
              const baseX = result.references?.find(row => canonicalId(row.formId) === refr)?.position?.x;
              assert.ok(Number.isFinite(baseX), "no initial chest placement");
              const opened = unwrap(await call(scene, "scene_start", {
                session, cell: spec.cell, preset: "interior", width: 1280, height: 720, receipt: "inline",
              }), "scene_start rebind");
              const id = opened.sessionId, pid = opened.data?.worker?.start?.pid;
              assert.match(id ?? "", /^sc_[a-f0-9]+$/, "no resident rebind scene ID");
              if (positive(pid)) pids.add(pid);
              let verified;
              try {
                assert.ok(positive(pid), "no resident worker PID");
                unwrap(await call(scene, "scene_camera", { session: id, camera }), "scene_camera rebind");
                await atomic("files.create", { fileName: patch, initialMasters: [spec.file] });
                await atomic("records.copy_into", { source: { file: spec.file, formId: refr }, target: { file: patch },
                  mode: "override", deepCopy: true, copyRecordBody: true });
                await atomic("elements.set_value", { file: patch, formId: refr, path: "DATA\\Position\\X", value: String(baseX + 100) });
                const moved = unwrap(await call(scene, "scene_apply_records", { session: id, records: [selector] }), "scene_apply_records A").data;
                assert.ok(Math.abs(moved.updates?.[0]?.placement?.[3] - baseX - 100) < 0.001, "resident did not apply A's X+100");
                const capture = async () => {
                  const reply = await call(scene, "scene_capture", { session: id });
                  const body = unwrap(reply, "scene_capture rebind");
                  assert.equal(body.sessionId, id, "capture came from another resident scene");
                  const { data: image, pin } = checkPng(reply.content?.find(row => row.type === "image"));
                  return { data: body.data, image, pin };
                };
                const before = await capture();
                unwrap(await call(xedit, "xedit_stop", { session: prior }), "xedit_stop A");
                session = undefined;
                const disconnected = unwrap(await call(scene, "scene_status", { session: id }), "scene_status disconnected").data;
                assert.equal(disconnected.pid, pid, "resident lost its original worker PID");
                assert.equal(disconnected.xedit?.status, "disconnected", "scene still reports the closed xEdit connection active");
                await startXedit();
                assert.notEqual(session, prior, "replacement reused the closed xEdit session ID");
                const rebound = unwrap(await call(scene, "scene_apply_records", { session: id, xeditSession: session }), "scene_apply_records B").data;
                assert.equal(rebound.reboundFrom, prior, "rebind did not name the prior session");
                assert.equal(rebound.xedit?.session, session, "resident did not bind to B");
                assert.ok(rebound.refreshedRecords?.includes(selector), "did not automatically refresh A's tracked REFR");
                assert.ok(Math.abs(rebound.updates?.[0]?.placement?.[3] - baseX) < 0.001, "rebind did not restore B's original X");
                const after = await capture();
                checkEditFrames(before, after, camera);
                const connected = unwrap(await call(scene, "scene_status", { session: id }), "scene_status rebound").data;
                assert.equal(connected.pid, pid, "rebind launched a replacement Godot worker");
                assert.ok(!existsSync(join(dataPath, patch)), "memory-only patch was saved");
                if (opt["keep-images"]) for (const [phase, frame] of [["before", before], ["after", after]]) {
                  writeFileSync(join(evidence, `${spec.id}-${phase}.png`), frame.image, { flag: "wx" });
                }
                verified = { id: spec.id, ok: true, elapsedMs: Date.now() - t0, workerPid: pid, previous: prior, replacement: session,
                  refreshed: selector, before: before.pin, after: after.pin, saved: false };
              } finally {
                const close = unwrap(await call(scene, "scene_close", { session: id }), "scene_close rebind");
                assert.equal(close.data?.cleanup?.removed, true, "resident rebind work was not removed");
              }
              report.cases.push(verified);
              console.log(`PASS ${spec.id} ${JSON.stringify(verified)}`);
              continue;
            }
            if (spec.light) {
              const file = "FallonsBasementOverhaul.esp";
              const patch = `BgsReleaseSmokeLight_${session.slice(3)}.esp`;
              const patchPaths = [join(dataPath, patch), join(mo2Target.moRoot, "overwrite", patch)];
              const noDiskPatch = () => assert.ok(patchPaths.every(p => !existsSync(p)), "the light test patch exists on disk");
              noDiskPatch();
              const found = unwrap(await call(xedit, "xedit_find_records_by_pattern", { session, file,
                parentFormId: spec.cell, signatures: ["REFR"], baseEditorIdRegex: "^clf_CoatRack$", limit: 10 }),
              "find FO4 light REFR").data;
              // Two placements share this base. Pin the trial's authored object ID,
              // not its order-dependent light slot (the middle three digits).
              const target = (found.matches ?? []).filter(row => /^FE[0-9A-F]{3}0A8$/.test(canonicalId(row.formId)));
              assert.equal(target.length, 1, "expected one light REFR with the trial's object ID 0A8");
              const formId = canonicalId(target[0].formId);
              const roster = await atomic("cell.references", { file: spec.file, formId: spec.cell, limit: 2000 });
              const original = roster.references?.find(row => canonicalId(row.formId) === formId);
              assert.ok(Number.isFinite(original?.position?.z), "no original Z in the winning CELL roster");
              const newZ = original.position.z + 32;
              const camera = { eye: [1357, -319, 121], look_at: [1452, -381, 111], up: [0, 0, 1], span: 190 };
              const startArgs = trialStart(spec.id, session);
              const startup = rpc("scene_start", startArgs);
              // Observe the actual cold start while it is outstanding. A second
              // start with the xs_ id here would mask an untraceable first call.
              const responses = await Promise.allSettled([startup, rpc("scene_status", {})]);
              for (const r of responses) if (r.status === "rejected") throw r.reason;
              const [first, listed] = responses.map(r => r.value);
              const observed = listed.data.sessions.find(s => s.sessionId === first.sessionId);
              const opened = await readyStart(first, rpc);
              const id = opened.sessionId, pid = opened.data?.worker?.start?.pid;
              assert.match(id ?? "", /^sc_[a-f0-9]+$/, "no resident scene for the light edit");
              if (positive(pid)) pids.add(pid);
              let verified;
              try {
                assert.ok(positive(pid), "missing resident worker PID");
                assert.equal(opened.data?.zeroConfig?.session, session, "scene not bound to the selected xEdit session");
                assert.equal(observed?.status, "starting", "in-flight scene missing from scene_status");
                assert.equal(observed.xedit?.session, session);
                assert.equal(observed.cell, spec.cell);
                assert.ok(observed.phase && Number.isFinite(observed.elapsedSeconds));
                const initial = await rpc("scene_start", { session: id });
                assert.equal(initial.sessionId, id);
                assert.equal(initial.data.worker?.start?.pid, pid, "initial receipt changed the worker");
                assert.equal(initial.data.zeroConfig?.session, session);
                assert.equal(initial.data.cell?.asset_source, `mo2:${mo2Target.moRoot}:${mo2Target.moProfile}`);
                assert.deepEqual(initial.data.cell, opened.data.cell, "the original cell receipt was lost");
                assert.deepEqual(initial.data.png, opened.data.png, "the original image was replaced");
                const firstImage = checkPng({ mimeType: "image/png", data: readFileSync(initial.data.png.path).toString("base64") });
                assert.equal(firstImage.pin.sha256, initial.data.png.sha256);
                unwrap(await call(scene, "scene_camera", { session: id, camera }), "frame the coat rack");
                const capture = async () => {
                  const reply = await call(scene, "scene_capture", { session: id });
                  const body = unwrap(reply, "capture FO4 light edit");
                  assert.equal(body.sessionId, id, "capture came from another scene");
                  const { data: image, pin } = checkPng(reply.content?.find(row => row.type === "image"));
                  return { data: body.data, image, pin };
                };
                const before = await capture();
                await atomic("files.create", { fileName: patch, initialMasters: [spec.file, file] });
                discardPatch = { file: patch, noDiskPatch };
                await atomic("records.copy_into", { source: { file, formId }, target: { file: patch },
                  mode: "override", deepCopy: true, copyRecordBody: true });
                await atomic("elements.set_value", { file: patch, formId, path: "DATA\\Position\\Z", value: String(newZ) });
                const diff = unwrap(await call(xedit, "xedit_diff_against_master", { session, file: patch, formId }),
                  "diff the light override").data;
                assert.ok(diff.isOverride && !diff.truncated && diff.diffCount === 1 &&
                  Math.abs(Number(diff.diffs[0]?.new) - Number(diff.diffs[0]?.old) - 32) < 0.001, "light override was not one Z+32 change");
                const applied = unwrap(await call(scene, "scene_apply_records", { session: id, records: [`${patch}:${formId}`] }),
                  "apply light REFR in the resident scene").data;
                const after = await capture();
                checkEditFrames(before, after, camera);
                const revisions = checkLightApply(formId, newZ, applied, before.data, after.data);
                const state = unwrap(await call(scene, "scene_status", { session: id }), "status after light edit").data;
                assert.equal(state.pid, pid, "light edit replaced the renderer");
                noDiskPatch();
                for (const [phase, frame] of [["before", before], ["after", after]]) {
                  writeFileSync(join(evidence, `${spec.id}-${phase}.png`), frame.image, { flag: "wx" });
                }
                verified = { id: spec.id, ok: true, elapsedMs: Date.now() - t0, formId, workerPid: pid, patch,
                  beforeZ: original.position.z, afterZ: newZ, before: before.pin, after: after.pin, ...revisions, saved: false,
                  observedStartup: observed, delayed: first.data.status === "starting", firstPng: firstImage.pin,
                  assetSource: initial.data.cell.asset_source, receiptRecovered: true, visualReviewRequired: true };
              } finally {
                const close = unwrap(await call(scene, "scene_close", { session: id }), "close FO4 light edit scene");
                assert.equal(close.data?.cleanup?.removed, true, "resident light scene work was not removed");
              }
              report.cases.push(verified);
              console.log(`PASS ${spec.id} ${JSON.stringify(verified)}`);
              continue;
            }
            if (spec.mo2) {
              console.log(`START SCENE ${spec.id}`);
              const reply = await call(scene, "scene_start", {
                session, cell: spec.cell, preset: "interior", width: 1280, height: 720, receipt: "inline",
              }).catch(error => { unsafe = true; throw error; });
              if (textOf(reply)?.code === "worker_timeout") unsafe = true;
              const opened = unwrap(reply, "scene_start");
              const sceneId = opened.sessionId;
              assert.match(sceneId ?? "", /^sc_[a-f0-9]+$/, "no resident scene ID");
              const pid = opened.data?.worker?.start?.pid;
              if (positive(pid)) pids.add(pid);
              let verified;
              try {
                assert.ok(positive(pid), "no resident worker PID");
                assert.equal(opened.data?.zeroConfig?.session, session, "scene did not use the selected xEdit session");
                const facts = checkReceipt(spec, opened.data);
                const { data: image, pin } = checkPng(reply.content?.find(row => row.type === "image"));
                if (opt["keep-images"]) writeFileSync(join(evidence, `${spec.id}.png`), image, { flag: "wx" });
                verified = { id: spec.id, ok: true, elapsedMs: Date.now() - t0, png: pin, ...facts,
                  mo2Profile: mo2Target.moProfile, launchMode: "mo2", sceneId, workerPid: pid };
              } finally {
                try {
                  const close = unwrap(await call(scene, "scene_close", { session: sceneId }), "scene_close");
                  assert.equal(close.data?.cleanup?.removed, true, "resident scene work was not removed");
                } catch (error) { unsafe = true; throw error; }
              }
              report.cases.push(verified);
              console.log(`PASS ${spec.id} ${JSON.stringify(verified)}`);
              continue;
            }
            if (spec.edit) {
              const diffRecord = async parameters => unwrap(await call(xedit, "xedit_diff_against_master",
                { session, ...parameters }), "xedit_diff_against_master").data;
              console.log(`EDIT ${spec.id} (memory only)`);
              const { before, after, edit } = await editCellInMemory(spec, atomic, callScene, diffRecord, dataPath);
              checkReceipt(spec, before.data);
              const facts = checkReceipt(spec, after.data);
              if (opt["keep-images"]) for (const [phase, capture] of [["before", before], ["after", after]]) {
                writeFileSync(join(evidence, `${spec.id}-${phase}.png`), capture.image, { flag: "wx" });
              }
              report.cases.push({ id: spec.id, ok: true, elapsedMs: Date.now() - t0, before: before.pin, after: after.pin, edit, ...facts });
              console.log(`PASS ${spec.id} ${JSON.stringify(edit)}`);
              continue;
            }
            if (spec.cell) {
              const result = await atomic("cell.references", { file: spec.file, formId: spec.cell, limit: 1, includeLightRadius: true });
              assert.ok(result?.references?.length > 0, "stock-read-only cell.references did not return rows");
            }
            console.log(`VIEW ${spec.id}`);
            // Finite scene_start forwards explicit exterior cameras; scene_view uses its automatic overview.
            const { data, image, pin } = await callScene(spec.cell ? { cell: spec.cell } :
              { worldspace: spec.worldspace ?? "0000003C", grid: spec.grid, ...(spec.camera ? { camera: spec.camera } : {}) },
              spec.water ? "scene_start" : "scene_view");
            const facts = checkReceipt(spec, data);
            // The water case has a separate visual acceptance step; always retain its frame.
            if (opt["keep-images"] || spec.water) writeFileSync(join(evidence, `${spec.id}.png`), image, { flag: "wx" });
            report.cases.push({ id: spec.id, ok: true, elapsedMs: Date.now() - t0, png: pin, ...facts });
            console.log(`PASS ${spec.id} ${JSON.stringify(facts)}`);
          } catch (error) {
            report.cases.push({ id: spec.id, ok: false, elapsedMs: Date.now() - t0, error: error.message });
            console.error(`FAIL ${spec.id}: ${error.message}`);
            if (unsafe) break;
          }
        }
      } catch (error) {
        for (const spec of group) if (!report.cases.some(c => c.id === spec.id)) report.cases.push({ id: spec.id, ok: false, error: error.message });
        console.error(`FAIL ${mode}: ${error.message}`);
      } finally {
        // Registry and work roots are shared with DSH. Never close a scene just
        // because status lists it: only our own successful starts confer ownership.
        for (const id of [...ownedScenes]) {
          try {
            unwrap(await call(scene, "scene_close", { session: id }), "scene_close");
            report.cleanupErrors.push(`needed fallback close for ${id}`);
          } catch (error) { unsafe = true; report.cleanupErrors.push(error.message); }
        }
        if (ownedXedit.has(session)) {
          try {
            const stop = await call(xedit, "xedit_stop", { session, ...(discardPatch ? { discard: true } : {}) });
            const body = textOf(stop);
            if (discardPatch) {
              const closed = unwrap(stop, "discard the new FO4 light test patch");
              assert.deepEqual(closed.data?.discardedFiles ?? closed.discardedFiles, [discardPatch.file], "discard did not name only the test patch");
              discardPatch.noDiskPatch();
              report.discardedFiles = [discardPatch.file];
            } else if (body?.code !== "unknown_session" && body?.code !== "session_required") unwrap(stop, "xedit_stop");
          } catch (error) { unsafe = true; report.cleanupErrors.push(error.message); }
        }
      }
      if (unsafe) break;
    }
  } catch (error) {
    report.error = error.message;
  } finally {
    process.off("SIGINT", cancel); process.off("SIGTERM", cancel);
    for (const client of clients.reverse()) {
      try { await client.close(); } catch (error) { unsafe = true; report.cleanupErrors.push(error.message); }
    }
    const residual = [...pids].filter(alive);
    if (residual.length) { unsafe = true; report.cleanupErrors.push(`recorded PIDs still alive: ${residual.join(", ")}`); }
    const records = [...ownedXedit].filter(id => existsSync(join(registry, `${id}.json`)));
    if (records.length) { unsafe = true; report.cleanupErrors.push(`our xEdit records remain: ${records.join(", ")}`); }
    if (!unsafe && ownedMo2State && ownedXedit.size) {
      try {
        const leases = readdirSync(ownedMo2State).filter(token => !leasesBefore.has(token));
        assert.equal(leases.length, 1, "cannot identify a single new MO2 profile lease");
        const [token] = leases;
        assert.match(token, /^[a-f0-9]{32}$/, "invalid MO2 lease identifier");
        const lease = join(ownedMo2State, token);
        assert.equal(realpathSync(lease), lease, "refused a redirected MO2 lease directory");
        const request = JSON.parse(readFileSync(join(lease, "request.json"), "utf8"));
        assert.equal(request.root.toLowerCase(), mo2Target.moRoot.toLowerCase(), "wrong MO2 lease root");
        assert.equal(request.profile, mo2Target.moProfile, "wrong MO2 lease profile");
        assert.equal(request.action, "Ensure", "not a cold profile launch");
        const ready = JSON.parse(readFileSync(join(lease, "ready.json"), "utf8"));
        assert.ok(ready.ok && !ready.reused && ready.leaseToken === token && ready.profile === mo2Target.moProfile &&
          positive(ready.pid) && ready.slotHolder === `mo2-mcp-${token.slice(0, 20)}`, "cannot confirm ownership of the new MO2 launch");
        const done = join(lease, "done.json");
        const closed = existsSync(done) ? JSON.parse(readFileSync(done, "utf8")) :
          JSON.parse((await promisify(execFile)("pwsh", ["-NoProfile", "-NonInteractive", "-File",
            join(tree, "tools", "mo2-vfs-launcher", "mo2-profile-launch.ps1"), "-Action", "Abort", "-Token", token],
          { env: { ...scrubbedParentEnv(), ...xenv }, windowsHide: true, timeout: 35_000 })).stdout);
        assert.ok(closed.ok && closed.slotReleased && ["restored", "unchanged"].includes(closed.restoration),
          `MO2 close/restore not confirmed: ${JSON.stringify(closed)}`);
        report.mo2Closeout = { profile: request.profile, pid: ready.pid, restoration: closed.restoration, slotReleased: true };
      } catch (error) { unsafe = true; report.cleanupErrors.push(error.message); }
    }
    if (!unsafe) {
      try {
        if (profileGuard) await promisify(execFile)(senv.BGS_SCENE_PYTHON, ["-B", profileGuard, "check", work], { windowsHide: true, timeout: 90_000 });
        assert.ok(lstatSync(work).isDirectory(), "refused cleanup of a non-directory scratch root");
        assert.equal(dirname(realpathSync(work)), realpathSync(evidence), "refused cleanup outside this run");
        console.log(`Removing this run's scratch only: ${work}`);
        rmSync(work, { recursive: true, maxRetries: 3, retryDelay: 200 });
      } catch (error) { report.cleanupErrors.push(error.message); }
    }
    report.scratchRetained = existsSync(work) ? work : null;
    report.ok = !cancelled && !report.error && !report.cleanupErrors.length && !report.scratchRetained && report.cases.length === selected.length && report.cases.every(c => c.ok);
    const reportFile = join(evidence, "report.json");
    writeFileSync(reportFile, JSON.stringify(report, null, 2) + "\n", { flag: "wx" });
    console.log(`${report.ok ? "PASS" : "FAIL"} ${report.cases.filter(c => c.ok).length}/${selected.length}: ${reportFile}`);
  }
  return report.ok ? 0 : 1;
}

if (process.argv[1] && pathToFileURL(resolve(process.argv[1])).href === import.meta.url) {
  run(process.argv.slice(2)).then(code => { process.exitCode = code; }, error => { console.error(error.message); process.exitCode = 2; });
}
