import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join, isAbsolute } from "node:path";
import { setTimeout as delay } from "node:timers/promises";
import { fileURLToPath } from "node:url";
import { test } from "node:test";
import { Client } from "@modelcontextprotocol/sdk/client/index.js";
import { StdioClientTransport } from "@modelcontextprotocol/sdk/client/stdio.js";
import { frozenCacheKey } from "../../dist/zero-config.js";

const parent = process.env.BGS_SCENE_TEST_ROOT;
const worker = `
import json, pathlib, sys
if sys.argv[1] == 'roster':
    if '00011111' in sys.argv:
        print('fixture: asset scan refused', file=sys.stderr)
        raise SystemExit(2)
    print(json.dumps({'nifs': ['meshes/fixture.nif']}))
    raise SystemExit(0)
root = pathlib.Path(sys.argv[sys.argv.index('--work-root') + 1])
(root / 'partial-export.json').write_text('{}', encoding='utf-8')
print(json.dumps({'ok': False, 'code': 'export', 'error': 'fixture: exporter rejected the CELL'}), file=sys.stderr)
raise SystemExit(2)
`;

test("pre-registration export failure cleans only this call's work", { skip: !parent }, async () => {
  assert.ok(isAbsolute(parent), "BGS_SCENE_TEST_ROOT must name task-owned absolute scratch");
  const scratch = mkdtempSync(join(parent, "failed-view-"));
  const work = join(scratch, "work"), registry = join(scratch, "registry"), out = join(scratch, "out");
  for (const dir of [registry, out]) mkdirSync(dir);
  const output = join(out, "caller.png");
  writeFileSync(output, "caller-owned output");
  const session = { schema: "xedit-session-registry/v1", sessionId: "xs_abcd1234", daemonPid: process.pid,
    gameMode: "SkyrimSE", dataPath: join(scratch, "Data"), launchMode: "stock-read-only" };
  writeFileSync(join(registry, `${session.sessionId}.json`), JSON.stringify(session));
  const nifs = ["meshes/fixture.nif"];
  const cache = join(work, "frozen-cache", `${session.sessionId}-${frozenCacheKey("skyrim-se-classic", session, nifs)}`);
  mkdirSync(join(cache, "meshes"), { recursive: true });
  const nif = join(cache, nifs[0]);
  writeFileSync(nif, "frozen asset");
  writeFileSync(join(cache, ".complete.json"), "{}");
  const script = join(scratch, "worker.py");
  writeFileSync(script, worker);
  const env = { ...process.env, PYTHONDONTWRITEBYTECODE: "1", BGS_SCENE_WORK_ROOT: work,
    BGS_SCENE_PYTHON: process.env.BGS_SCENE_TEST_PYTHON || "python", BGS_SCENE_SCRIPT: script,
    BGS_SCENE_PRODUCT_ROOT: scratch, BGS_XEDIT_SESSION_REGISTRY: registry };
  const entry = fileURLToPath(new URL("../../dist/index.js", import.meta.url));
  const client = new Client({ name: "failed-view-fixture", version: "1.0.0" });
  try {
    await client.connect(new StdioClientTransport({ command: process.execPath, args: [entry], env, cwd: scratch }));
    const target = { session: session.sessionId, out };
    const pkg = join(scratch, "scene.json");
    writeFileSync(pkg, "{}");
    for (const [name, code, args] of [
      ["scene_start", "export", { ...target, cell: "000133C6" }],
      ["scene_view", "export", { ...target, cell: "000133C6", keepPackage: true }],
      ["scene_start", "assets", { ...target, cell: "00011111" }],
      ["scene_view", "assets", { ...target, cell: "00011111" }],
      ["scene_start", "invalid_request", { package: pkg, camera: {}, out }],
    ]) {
      const response = await client.callTool({ name, arguments: args });
      const receipt = JSON.parse(response.content.find(row => row.type === "text").text);
      assert.equal(response.isError, true);
      assert.equal(receipt.code, code);
      if (code === "export") assert.equal(receipt.exitCode, 2);
      assert.deepEqual(readdirSync(work).filter(name => /^s[cv]_/.test(name)), [], `${name} left a private work directory`);
      assert.equal(receipt.cleanup?.removed, true);
      assert.ok(existsSync(join(cache, ".complete.json")));
      assert.equal(readFileSync(nif, "utf8"), "frozen asset");
      assert.equal(readFileSync(output, "utf8"), "caller-owned output");
    }
  } finally {
    await client.close();
  }
});

test("scene_start reports the selected GPU shortage before launching Godot", { skip: !parent }, async t => {
  assert.ok(isAbsolute(parent));
  const scratch = mkdtempSync(join(parent, "gpu-preflight-"));
  t.after(() => rmSync(scratch, { recursive: true, force: true, maxRetries: 3 }));
  const product = fileURLToPath(new URL("../../../bgs-scene/", import.meta.url));
  const script = join(scratch, "probe.py"), pkg = join(scratch, "scene.json");
  writeFileSync(pkg, JSON.stringify({ dataset_id: "fixture", revision: 1, game: "fallout4",
    counts: { geometry_bytes: 10485760, texture_bytes: 524288000 } }));
  // Only the two inventories are simulated. The real worker parses its argv,
  // reads the package, constructs its estimate, and publishes the CLI error.
  writeFileSync(script, `import os, sys
sys.path.insert(0, os.path.join(os.environ['BGS_SCENE_PRODUCT_ROOT'], 'scripts'))
import bgs_scene_worker as W
import gpu_memory as gpu
def selected(layout, index, name):
    assert index == 7 and name == 'Fixture GPU'
    return dict(name=name, vendor_id=0x10de, device_id=0x2684, subsystem_id=0x1234)
gpu._selected_adapter = selected
gpu._smi = lambda query: ('0, GPU-abcd, 00000000:0F:00.0, Fixture GPU, 400, 0x268410DE, 0x1234'
    if query.startswith('--query-gpu=') else 'GPU-abcd, 22, /not/for/display/python.exe')
W.spawn_resident_worker = lambda *args: sys.exit('unexpected Godot launch')
raise SystemExit(W.main())
`);
  const env = { ...process.env, BGS_SCENE_WORK_ROOT: join(scratch, "work"), BGS_SCENE_PRODUCT_ROOT: product,
    BGS_SCENE_SCRIPT: script, BGS_SCENE_DEVICE: "hardware", BGS_SCENE_PYTHON: process.env.BGS_SCENE_TEST_PYTHON || "python",
    BGS_SCENE_GODOT: process.execPath, BGS_XEDIT_SESSION_REGISTRY: join(scratch, "registry") };
  const client = new Client({ name: "gpu-preflight-fixture", version: "1.0.0" });
  try {
    await client.connect(new StdioClientTransport({ command: process.execPath,
      args: [fileURLToPath(new URL("../../dist/index.js", import.meta.url))], env, cwd: scratch }));
    const reply = await client.callTool({ name: "scene_start", arguments: {
      package: pkg, adapterIndex: 7, deviceName: "Fixture GPU", width: 1280, height: 720, msaa: 0 } });
    const receipt = JSON.parse(reply.content.find(row => row.type === "text").text);
    assert.equal(receipt.code, "gpu_memory_unavailable", receipt.summary);
    assert.equal(receipt.detail.adapterIndex, 7);
    assert.equal(receipt.detail.freeMiB, 400);
    assert.equal(receipt.detail.requiredMiB, 809);
    assert.deepEqual(receipt.detail.processes, [{ name: "python.exe", pid: 22 }]);
    assert.equal(receipt.cleanup?.removed, true);
    assert.doesNotMatch(JSON.stringify(receipt), /not\/for\/display/);
  } finally { await client.close(); }
});

test("stream admission and live readback retain GPU errors across the controller boundary", { skip: !parent }, async t => {
  assert.ok(isAbsolute(parent));
  const scratch = mkdtempSync(join(parent, "gpu-stream-"));
  t.after(() => rmSync(scratch, { recursive: true, force: true, maxRetries: 3 }));
  const script = join(scratch, "stream.py"), registry = join(scratch, "registry");
  const session = { schema: "xedit-session-registry/v1", sessionId: "xs_00000003", gameMode: "Fallout4",
    dataPath: join(scratch, "Data"), launchMode: "stock-read-only", daemonPid: process.pid };
  mkdirSync(registry);
  writeFileSync(join(registry, `${session.sessionId}.json`), JSON.stringify(session));
  writeFileSync(script, `import json, os, sys
failure = dict(ok=False, code='gpu_memory_unavailable', error='Selected GPU cannot allocate a frame',
               detail=dict(adapterIndex=1, phase='preflight', freeMiB=8, requiredMiB=1323))
if '00000001' in sys.argv:
    print(json.dumps(failure), file=sys.stderr)
    raise SystemExit(5)
print(json.dumps(dict(ok=True, ready=True, pid=os.getpid())), flush=True)
for raw in sys.stdin:
    request = json.loads(raw)
    failure['detail'].update(phase='readback', retryable=True)
    print(json.dumps(dict(failure, seq=request['seq'])), flush=True)
`);
  const env = { ...process.env, BGS_SCENE_WORK_ROOT: join(scratch, "work"), BGS_SCENE_PRODUCT_ROOT: scratch,
    BGS_SCENE_SCRIPT: script, BGS_SCENE_PYTHON: process.env.BGS_SCENE_TEST_PYTHON || "python",
    BGS_SCENE_GODOT: process.execPath, BGS_XEDIT_SESSION_REGISTRY: registry };
  const client = new Client({ name: "gpu-stream-fixture", version: "1.0.0" });
  const call = async (name, args) => JSON.parse((await client.callTool({ name, arguments: args })).content[0].text);
  try {
    await client.connect(new StdioClientTransport({ command: process.execPath,
      args: [fileURLToPath(new URL("../../dist/index.js", import.meta.url))], env, cwd: scratch }));
    const input = { session: session.sessionId, stream: true, grid: [3, 3, 3, 3] };
    const refused = await call("scene_start", { ...input, worldspace: "00000001" });
    assert.equal(refused.code, "gpu_memory_unavailable", refused.summary);
    assert.equal(refused.detail.phase, "preflight");
    assert.equal(refused.cleanup?.removed, true);
    const ready = await call("scene_start", { ...input, worldspace: "00000002" });
    assert.equal(ready.ok, true, ready.summary);
    const capture = await call("scene_capture", { session: ready.sessionId });
    assert.equal(capture.code, "gpu_memory_unavailable", capture.summary);
    assert.equal(capture.detail.phase, "readback");
    assert.equal(capture.detail.retryable, true);
    assert.equal((await call("scene_close", { session: ready.sessionId })).ok, true);
  } finally { await client.close(); }
});

test("a slow MO2 start is visible, resumes by id, and retains the first receipt or terminal error", { skip: !parent }, async t => {
  assert.ok(isAbsolute(parent));
  const scratch = mkdtempSync(join(parent, "slow-start-"));
  t.after(() => rmSync(scratch, { recursive: true, force: true, maxRetries: 3 }));
  const work = join(scratch, "work"), registry = join(scratch, "registry");
  mkdirSync(registry);
  const xs = { schema: "xedit-session-registry/v1", sessionId: "xs_abcd1234", daemonPid: process.pid,
    gameMode: "Fallout4", dataPath: join(scratch, "Data"), launchMode: "mo2", moRoot: scratch, moProfile: "Modded" };
  writeFileSync(join(registry, `${xs.sessionId}.json`), JSON.stringify(xs));
  const cache = join(work, "frozen-cache", `mo2-${frozenCacheKey("fallout4", xs, [])}`);
  writeFileSync(join(scratch, "ModOrganizer.ini"), "[General]");
  const cli = join(scratch, "mo2_assets_engine", "cli");
  mkdirSync(cli, { recursive: true });
  writeFileSync(join(scratch, "mo2_assets_engine", "__init__.py"), "");
  writeFileSync(join(cli, "app.py"), `import json, pathlib, sys
args = sys.argv[1:]
assert '--scene-cache' in args
cache = pathlib.Path(args[args.index('--cache-dir')+1])
assert cache.with_name(cache.name+'.lock').exists()
(cache / 'resolved').touch()
pathlib.Path(args[args.index('--json-out')+1]).write_text(json.dumps({'stats': {'resolved':1}}))
`);
  const script = join(scratch, "worker.py");
  writeFileSync(script, `import json, os, pathlib, sys, time
args = sys.argv[1:]
def arg(name): return args[args.index(name)+1]
if args[0] == 'roster':
    cell = arg('--cell')
    pathlib.Path(cell+'.entered').touch()
    deadline = time.monotonic() + 6
    while not pathlib.Path(cell+'.go').exists() and time.monotonic() < deadline: time.sleep(.02)
    if cell == '00000002':
        print('roster fixture refused', file=sys.stderr)
        raise SystemExit(2)
    print(json.dumps({'nifs':['meshes/fixture.nif']}))
elif args[0] == 'view':
    cache = pathlib.Path(os.environ['BGS_SCENE_MO2_INDEX'])
    assert (cache / 'resolved').is_file() and cache.with_name(cache.name+'.lock').exists()
    out = pathlib.Path(arg('--out'))
    out.mkdir(exist_ok=True)
    png = out / 'first.png'
    png.write_bytes(b'fixture')
    print(json.dumps({'cell':{'formId':arg('--cell'), 'asset_source':arg('--asset-source')},
       'png':{'path':str(png), 'size':[1280,720]}, 'worker':{'start':{'pid':int(arg('--xedit-pid'))}}}))
else: print(json.dumps({'status':'ready' if args[0]=='status' else 'closed'}))
`);
  const env = { ...process.env, PYTHONDONTWRITEBYTECODE: "1", BGS_SCENE_WORK_ROOT: work,
    BGS_SCENE_PYTHON: process.env.BGS_SCENE_TEST_PYTHON || "python", BGS_SCENE_SCRIPT: script,
    BGS_SCENE_PRODUCT_ROOT: scratch, BGS_XEDIT_SESSION_REGISTRY: registry, BGS_SCENE_REQUEST_TIMEOUT_SECONDS: "2",
    BGS_SCENE_ASSETS_ENGINE_SRC: scratch };
  const entry = fileURLToPath(new URL("../../dist/index.js", import.meta.url));
  const client = new Client({ name: "slow-start", version: "1" });
  async function call(name, args = {}) {
    const response = await client.callTool({ name, arguments: args }, undefined, { timeout: 15000 });
    return JSON.parse(response.content.find(row => row.type === "text").text);
  }
  async function until(check) {
    const deadline = Date.now() + 12000;
    do {
      const result = await check();
      if (result) return result;
      await delay(50);
    } while (Date.now() < deadline);
    assert.fail("condition did not become true");
  }
  try {
    await client.connect(new StdioClientTransport({ command: process.execPath, args: [entry], env, cwd: scratch }));
    for (const cell of ["00001E53", "00000002"]) {
      const pending = call("scene_start", { session: xs.sessionId, cell, width: 1280, height: 720, receipt: "inline" });
      await until(() => existsSync(join(scratch, `${cell}.entered`)));
      const list = await call("scene_status");
      assert.equal(list.data.sessions.length, 1, "scene_start must register before awaiting the roster");
      const row = list.data.sessions[0];
      assert.match(row.sessionId, /^sc_[a-f0-9]+$/);
      assert.equal(row.status, "starting");
      assert.equal(row.phase, "roster");
      assert.equal(row.cell, cell);
      assert.equal(row.xedit.session, xs.sessionId);
      const byId = { session: row.sessionId };
      const opened = await pending;
      assert.equal(opened.ok, true);
      assert.equal(opened.sessionId, byId.session);
      assert.equal(opened.data.status, "starting");
      assert.ok(opened.data.elapsedSeconds > 0);
      assert.match(opened.hint, /background.*scene_status/);
      assert.equal((await call("scene_start", byId)).data.status, "starting");
      assert.equal((await call("scene_capture", byId)).code, "not_ready");
      assert.equal((await call("scene_close", byId)).code, "not_ready");
      assert.equal((await call("scene_status", byId)).data.status, "starting");
      assert.ok(existsSync(join(work, byId.session)));
      writeFileSync(join(scratch, `${cell}.go`), "");
      const status = await until(async () => {
        const r = await call("scene_status", byId);
        return r.data?.status !== "starting" && r;
      });
      const recovered = await call("scene_start", byId);
      if (cell === "00001E53") {
        assert.equal(status.data.status, "ready");
        assert.equal(recovered.data.session.status, "ready");
        assert.equal(recovered.sessionId, byId.session);
        assert.equal(recovered.data.cell.asset_source, `mo2:${scratch}:Modded`);
        assert.equal(recovered.data.zeroConfig.session, xs.sessionId);
        assert.equal(recovered.data.zeroConfig.assets.stats.resolved, 1);
        assert.ok(existsSync(join(cache, "resolved")) && !existsSync(`${cache}.lock`));
        assert.equal(readFileSync(recovered.data.png.path, "utf8"), "fixture");
        assert.equal((await call("scene_status")).data.sessions.length, 1);
        assert.equal((await call("scene_close", byId)).data.cleanup.removed, true);
      } else {
        assert.equal(status.data.status, "failed");
        assert.equal(recovered.code, "assets");
        assert.match(recovered.summary, /roster fixture refused/);
        assert.equal(recovered.cleanup.removed, true);
      }
      assert.equal(existsSync(join(work, byId.session)), false);
      assert.deepEqual((await call("scene_status")).data.sessions, []);
    }
    // No barrier now: an ordinary start still delivers the inline frame, and its
    // metadata can be recovered without trusting a subsequently changed PNG.
    const first = await client.callTool({ name: "scene_start", arguments: { session: xs.sessionId, cell: "00001E53" } });
    assert.ok(first.content.some(row => row.type === "image"));
    const { sessionId, data } = JSON.parse(first.content.find(row => row.type === "text").text);
    writeFileSync(data.png.path, "changed");
    const replay = await client.callTool({ name: "scene_start", arguments: { session: sessionId } });
    assert.deepEqual(replay.content.map(row => row.type), ["text"]);
    assert.deepEqual(JSON.parse(replay.content[0].text).data, data);
    assert.equal((await call("scene_close", { session: sessionId })).data.cleanup.removed, true);
  } finally {
    for (const cell of ["00001E53", "00000002"]) writeFileSync(join(scratch, `${cell}.go`), "");
    await client.close();
  }
});

test("Starfield cell starts share the view's CDB lease and archive inputs, but keep the worker", { skip: !parent }, async () => {
  assert.ok(isAbsolute(parent));
  const scratch = mkdtempSync(join(parent, "resident-cdb-"));
  const registry = join(scratch, "registry"), work = join(scratch, "work"), dataPath = join(scratch, "Data");
  for (const dir of [registry, dataPath]) mkdirSync(dir);
  const session = { schema: "xedit-session-registry/v1", sessionId: "xs_abcde123", daemonPid: process.pid,
    gameMode: "Starfield", dataPath, launchMode: "stock-read-only" };
  writeFileSync(join(registry, `${session.sessionId}.json`), JSON.stringify(session));
  const source = "fixture-material-archive", sha = createHash("sha256").update(source).digest("hex");
  const materials = join(dataPath, "Starfield - Materials.ba2"), patch = join(dataPath, "Starfield - MeshesPatch.ba2");
  writeFileSync(materials, source);
  writeFileSync(patch, "fixture-patch");
  const cache = join(work, "frozen-cache", `cdb-${sha}`), cdb = join(cache, "materials", "materialsbeta.cdb");
  mkdirSync(join(cache, "materials"), { recursive: true });
  writeFileSync(cdb, "fixture-cdb");
  const script = join(scratch, "worker.py");
  writeFileSync(script, `import json, pathlib, sys
args = sys.argv[1:]
if args[0] == 'view':
    cdb = pathlib.Path(args[args.index('--cdb')+1]) if '--cdb' in args else None
    locked = cdb and cdb.parent.parent.with_name(cdb.parent.parent.name+'.lock').exists()
    pathlib.Path('args.json').write_text(json.dumps([args, bool(locked)]), encoding='utf-8')
print(json.dumps({'ok':False, 'code':'export', 'error':'controlled stop before launch'}), file=sys.stderr)
raise SystemExit(2)
`);
  const env = { ...process.env, PYTHONDONTWRITEBYTECODE: "1", BGS_SCENE_WORK_ROOT: work,
    BGS_SCENE_PYTHON: process.env.BGS_SCENE_TEST_PYTHON || "python", BGS_SCENE_SCRIPT: script,
    BGS_SCENE_PRODUCT_ROOT: scratch, BGS_XEDIT_SESSION_REGISTRY: registry };
  const entry = fileURLToPath(new URL("../../dist/index.js", import.meta.url));
  const client = new Client({ name: "resident-cdb-fixture", version: "1" });
  try {
    await client.connect(new StdioClientTransport({ command: process.execPath, args: [entry], env, cwd: scratch }));
    for (const name of ["scene_view", "scene_start"]) {
      const response = await client.callTool({ name, arguments: { session: session.sessionId, cell: "00000025" } });
      const receipt = JSON.parse(response.content.find(row => row.type === "text").text);
      assert.equal(receipt.code, "export", `${name} should reach the worker with no separate roster call: ${receipt.summary}`);
      const [argv, locked] = JSON.parse(readFileSync(join(scratch, "args.json"), "utf8"));
      assert.ok(locked, "CDB must remain leased through the export");
      assert.equal(argv[argv.indexOf("--cdb") + 1], cdb);
      assert.deepEqual(argv.flatMap((v, i) => v === "--asset-archive" ? [argv[i + 1]] : []), [patch, materials]);
      assert.ok(argv.includes("--bounded-starfield-cell") && argv.includes("--bgs-archive"));
      assert.ok(!argv.includes("--root") && !argv.includes("--asset-source"));
      assert.equal(argv.includes("--keep-session"), name === "scene_start");
      assert.equal(receipt.cleanup?.removed, true);
      assert.equal(existsSync(`${cache}.lock`), false);
    }
  } finally { await client.close(); }
});
