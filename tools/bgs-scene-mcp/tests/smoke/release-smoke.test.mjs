import assert from "node:assert/strict";
import { test } from "node:test";
import { deflateSync } from "node:zlib";
import * as smoke from "../../scripts/release-smoke.mjs";
const { checkPng, checkReceipt } = smoke;

test("release transport preserves the entire deployment row and rejects wrong entrypoints", () => {
  const base = process.cwd();
  const env = { TEMP: base, TMP: base, TMPDIR: base, BGS_SCENE_WORK_ROOT: base,
    BGS_XEDIT_SESSION_REGISTRY: base, BGS_SCENE_VIEW_CACHE: "on", EMPTY: "", CUSTOM: "exact" };
  const config = { transport: "stdio", command: process.execPath, args: [process.execPath], cwd: base,
    env, startupTimeoutMs: 60000, toolCallTimeoutMs: 600000 };
  const options = smoke.deployedTransport(config, process.execPath);
  assert.deepEqual(options.env, env);
  assert.equal(options.env.TEMP, options.env.BGS_SCENE_WORK_ROOT);
  assert.equal(options.cwd, base);
  const host = smoke.hostTransport(options, () => ({ Path: 'retained', EMPTY: 'parent', TEMP: 'parent' }));
  assert.deepEqual(host.env, { Path: 'retained', ...env });
  assert.deepEqual(options.env, env, 'host variables must not enter the deployment receipt');
  assert.equal(host.command, config.command);
  assert.deepEqual(options.args, config.args);
  assert.throws(() => smoke.deployedTransport(config, base), /entrypoint/);
  assert.throws(() => smoke.deployedTransport({ ...config, env: { ...env, tmp: "different" } }, process.execPath), /ambiguous/);
});

test("repeat trial starts literally, then move the captured rig by one native cell", () => {
  const session = "xs_fixture";
  assert.deepEqual(smoke.trialStart("starfield-eleos-stream", session), { session,
    worldspace: "Starfield.esm:0017910E", grid: [0, 0, 0, 0], stream: true, windowSize: 1, width: 320, height: 180 });
  assert.deepEqual(smoke.trialStart("tes5-ng-default-stream", session), {
    session, worldspace: "0000003C", grid: [4, -12, 6, -10], stream: true });
  assert.deepEqual(smoke.trialStart("fo4-mo2-esl-edit", session), { session, cell: "00001E53", width: 1280, height: 720 });
  const camera = { eye: [22528,-92,43008], look_at: [23328,-120,43008], up: [0,1,0], fov: 68 };
  assert.deepEqual(smoke.crossCamera(camera, 4096), { ...camera, eye: [26624,-92,43008], look_at: [27424,-120,43008] });
  assert.equal(smoke.crossCamera(camera, 100).eye[0], 22628);
});

test("a delayed start is polled by its own id and recovers its original receipt without relaunching", async () => {
  const sessionId = "sc_abcd";
  const first = { sessionId, data: { status: "starting", phase: "roster", elapsedSeconds: 12 } };
  const calls = [];
  const rpc = async (name, args) => {
    calls.push([name, args]);
    return name === "scene_status" ? { sessionId, data: { session: { status: "ready" } } } :
      { sessionId, data: { cell: { asset_source: "mo2:fixture:profile" }, worker: { start: { pid: 123 } } } };
  };
  const result = await smoke.readyStart(first, rpc);
  assert.equal(result.data.cell.asset_source, "mo2:fixture:profile");
  assert.deepEqual(calls, [["scene_status", { session: sessionId }], ["scene_start", { session: sessionId }]]);
  await assert.rejects(smoke.readyStart(first, async () => ({ sessionId: "sc_abce", data: { status: "ready" } })), /session/);
  await assert.rejects(smoke.readyStart(first, async () => ({ sessionId, data: { status: "failed" } })), /failed/);
});

function chunk(name, data) {
  const header = Buffer.alloc(8);
  header.writeUInt32BE(data.length);
  header.write(name, 4);
  return Buffer.concat([header, data, Buffer.alloc(4)]);
}
function frame(rows) {
  const header = Buffer.alloc(13);
  header.writeUInt32BE(1280, 0);
  header.writeUInt32BE(720, 4);
  header[8] = 8;
  header[9] = 6;
  return Buffer.concat([Buffer.from("89504e470d0a1a0a", "hex"), chunk("IHDR", header),
    chunk("IDAT", deflateSync(rows)), chunk("IEND", Buffer.alloc(0))]);
}
const image = data => ({ mimeType: "image/png", data: data.toString("base64") });

test("requires an inline 720p PNG with complete scanlines, not just an image block", () => {
  const rgba = frame(Buffer.alloc((1280 * 4 + 1) * 720));
  assert.equal(checkPng(image(rgba)).pin.width, 1280);
  assert.throws(() => checkPng(image(rgba.subarray(0, rgba.length - 2))), /truncated|complete IEND/);
  assert.throws(() => checkPng(image(frame(Buffer.alloc(4)))), /image data length/);
});

test("an owned-edit comparison requires the same camera and different inline frames", () => {
  const camera = { eye: [-738, -778, 165], look_at: [-655, -711, 30], up: [0, 0, 1], span: 200 };
  const before = { data: { camera }, pin: { sha256: "first" } };
  const after = { data: { camera: { ...camera } }, pin: { sha256: "second" } };
  assert.doesNotThrow(() => smoke.checkEditFrames(before, after, camera));
  assert.throws(() => smoke.checkEditFrames(before, before, camera), /identical frames/);
  assert.throws(() => smoke.checkEditFrames(before, { ...after, data: { camera: { ...camera, span: 199 } } }, camera), /camera drift/);
});

test("light REFR smoke attests the exact FE record, transform, and scene revision", () => {
  const id = "FE0F50A8", before = { state_revision: 2 }, after = { state_revision: 3 };
  const update = { record: { formId: id }, placement: [1, 0, 0, 1452, 0, 1, 0, -381, 0, 0, 1, 96] };
  const applied = { state_revision: 3, updates: [update] };
  assert.equal(smoke.checkLightApply(id, 96, applied, before, after).afterRevision, 3);
  assert.throws(() => smoke.checkLightApply("010F50A8", 96, applied, before, after), /light FormID/);
  assert.throws(() => smoke.checkLightApply(id, 128, applied, before, after), /moved Z/);
  assert.throws(() => smoke.checkLightApply(id, 96, applied, before, before), /revision/);
});

test("does not pass an unlit or wrong interior even if the MCP reports success", () => {
  const spec = { mode: "Fallout4", file: "Fallout4.esm", cell: "00001E44" };
  const cell = { file: spec.file, formId: spec.cell, rows: 316, lights: 14, rosterSource: "cell.references", cell_lighting: "package" };
  const data = { game: "fallout4", cell, camera: { eye: [0, 0, 1] } };
  assert.equal(checkReceipt(spec, data).lights, 14);
  assert.throws(() => checkReceipt(spec, { ...data, cell: { ...cell, lights: 0 } }), /cell.lights/);
  assert.throws(() => checkReceipt(spec, { ...data, cell: { ...cell, rosterSource: "script" } }), /native read-only/);
});

test("Starfield interior requires automatic CDB and nonempty geometry coverage", () => {
  const spec = { mode: "Starfield", file: "Starfield.esm", cell: "00000025" };
  const data = { game: "starfield", camera: { eye: [0, 0, 1] }, cdb: { source: "auto" },
    diagnostic: { covered: 27 },
    cell: { formId: spec.cell, file: spec.file, rosterSource: "cell.references", rows: 800, instances: 767 } };
  assert.equal(checkReceipt(spec, data).covered, 27);
  assert.throws(() => checkReceipt(spec, { ...data, cdb: { source: "explicit" } }), /automatic CDB/);
  assert.throws(() => checkReceipt(spec, { ...data, diagnostic: { covered: 0 } }), /zero geometry coverage/);
});

test("fails a single-band ring, wrong grid, or cold export with no object draws", () => {
  const spec = { mode: "SkyrimSE", file: "Skyrim.esm", grid: [4, -12, 6, -10] };
  const ring = { textures: 18, triangles_inside: 0, triangles_drawn: 31903, levels: [{ level: 4, triangles_drawn: 100 }, { level: 16, triangles_drawn: 100 }] };
  const data = { game: "skyrim-se-classic", worldspace: { file: spec.file, formId: "0000003C", grid: { min: [4, -12], max: [6, -10] } },
    camera: { eye: [0, 0, 1], source: "grid-centre-overview" }, land: { cells: 9, layers: 50 }, pages: { resolved: 10 },
    roster: { instances: 10 }, package: { instances: 10 }, objects: { instances: 10 }, terrain: { ring } };
  assert.equal(checkReceipt(spec, data).ringTextures, 18);
  const waterSpec = { ...spec, water: true, camera: { eye: [0, 0, 1] } };
  assert.throws(() => checkReceipt(waterSpec, data), /water planes/);
  const wet = { ...data, terrain: { ...data.terrain, water_planes: { ok: true, near: 9, lod: 16, heights_bu: [-250] } } };
  assert.equal(checkReceipt(waterSpec, wet).waterPlanes.near, 9);
  assert.throws(() => checkReceipt(waterSpec, { ...wet, terrain: { ...wet.terrain,
    water_planes: { ok: true, near: 0, lod: 16 } } }), /water planes/);
  assert.throws(() => checkReceipt(spec, { ...data, camera: { ...data.camera,
    occluder: { after_fraction: 0.21, within_limit: false } } }), /occlusion exceeds 20%/);
  assert.throws(() => checkReceipt(spec, { ...data, terrain: { ring: { ...ring, levels: ring.levels.slice(0, 1) } } }), /LOD16/);
  assert.throws(() => checkReceipt(spec, { ...data, objects: { instances: 0 } }), /no placed objects/);
  assert.throws(() => checkReceipt({ ...spec, grid: [6, 6, 8, 8] }, data), /wrong exterior grid/);
});
