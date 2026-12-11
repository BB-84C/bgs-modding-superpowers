import assert from "node:assert/strict";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { join, isAbsolute } from "node:path";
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
