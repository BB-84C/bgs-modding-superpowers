// Opt-in Windows integration: generate the PUBLIC bundle, then use its exact MCP rows.
// Neither a pre-existing registry nor an installed profile may supply their wiring.
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { join, resolve } from 'node:path';
import { test } from 'node:test';
import { setTimeout as pause } from 'node:timers/promises';
import { fileURLToPath } from 'node:url';
import { hostRuntime } from './runtime.mjs';

const deployment = process.env.BGS_DSH_TEST_DEPLOYMENT;
const scratch = process.env.BGS_SCENE_TEST_ROOT;
const dsh = process.env.DSH_INSTALL_DIR || process.env.BGS_DSH_PACKAGE_JSON;
const generator = fileURLToPath(new URL('./prepare.mjs', import.meta.url));

test('public bundle connects a real read-only Skyrim session to scene_start', {
  skip: process.platform !== 'win32' || !deployment || !scratch || !dsh
    ? 'requires Windows, BGS_SCENE_TEST_ROOT, DSH_INSTALL_DIR or BGS_DSH_PACKAGE_JSON, and BGS_DSH_TEST_DEPLOYMENT' : false,
}, async t => {
  const { version, scrubbedParentEnv, check } = hostRuntime();
  t.diagnostic(`Target DSH: ${version}`);
  const input = JSON.parse(readFileSync(deployment, 'utf8').replace(/^\uFEFF/, ''));
  assert.equal(input.allowedStockRoots?.length, 1, 'provide exactly one approved Skyrim SE root');
  const dataPath = join(input.allowedStockRoots[0], 'Data');
  assert.ok(existsSync(join(dataPath, 'Skyrim.esm')));
  const workspaceRoot = mkdtempSync(join(resolve(scratch), 'public-session-'));
  t.diagnostic(`Owned test workspace (inspect then remove): ${workspaceRoot}`);
  const parent = join(workspaceRoot, '.dsh', 'artifacts');
  mkdirSync(parent, { recursive: true });
  const config = join(workspaceRoot, 'deployment.json');
  writeFileSync(config, JSON.stringify({ ...input, workspaceRoot, runtimeRoot: join(workspaceRoot, '.dsh', 'runtime') }), { flag: 'wx' });
  const output = join(parent, 'bundle');
  const run = spawnSync(process.execPath, [generator, config, output], { windowsHide: true, stdio: 'inherit', timeout: 30_000 });
  assert.equal(run.status, 0);
  const manifest = JSON.parse(readFileSync(join(output, 'local-bundle', 'package.json'), 'utf8'));
  assert.equal(check(manifest), undefined, 'the target DSH rejected the generated bundle');
  const patch = JSON.parse(readFileSync(join(output, 'local-bundle', 'cordis.patch.yml'), 'utf8'));
  const parentEnv = scrubbedParentEnv();
  assert.ok(!parentEnv.BGS_XEDIT_SESSION_REGISTRY, 'unset inherited session registry before running this test');
  const connect = async name => {
    const row = patch[0].insert.find(r => r.config.serverName === name);
    assert.equal(row.disabled, true);
    const { command, args, cwd, env, startupTimeoutMs, toolCallTimeoutMs } = row.config;
    const require = createRequire(args[0]);
    const { Client } = require('@modelcontextprotocol/sdk/client/index.js');
    const { StdioClientTransport } = require('@modelcontextprotocol/sdk/client/stdio.js');
    const client = new Client({ name: 'public-bundle-smoke', version: '1' });
    t.after(() => client.close());
    await client.connect(new StdioClientTransport({ command, args, cwd, env: { ...parentEnv, ...env }, stderr: 'inherit' }), { timeout: startupTimeoutMs });
    return async (name, parameters, expectedFailure = false) => {
      const reply = await client.callTool({ name, arguments: parameters }, undefined, { timeout: toolCallTimeoutMs });
      const body = JSON.parse(reply.content.find(p => p.type === 'text').text);
      if (!expectedFailure) assert.equal(body.ok, true, `${name}: ${JSON.stringify(body).slice(0, 900)}`);
      return body;
    };
  };
  const xedit = await connect('bgs-xedit');
  const scene = await connect('bgs-scene');
  const { sessionId: xs } = await xedit('xedit_start', { launchMode: 'stock-read-only', gameMode: 'SkyrimSE', dataPath });
  assert.match(xs, /^xs_/);
  try {
    const deadline = Date.now() + 920_000;
    while (true) {
      const { data } = await xedit('xedit_status', { session: xs });
      if (data.status === 'ready') break;
      assert.ok(data.status === 'starting' && Date.now() < deadline, JSON.stringify(data).slice(0, 900));
      await pause(1000);
    }
    const { data } = await xedit('xedit_session', { session: xs });
    assert.equal(data.consentEnabled, false);
    assert.match(data.gameMode, /^Skyrim(?:SE)?$/); // SSE daemon reports the Skyrim game family.
    // Missing selector is validated only after checking the registered session and live daemon PID.
    const probe = await scene('scene_start', { session: xs }, true);
    t.diagnostic(`${xs}: contract ${data.contractVersion}, scene_start: ${probe.code} ${probe.summary}`);
    assert.equal(probe.code, 'invalid_request');
    assert.match(probe.summary, /record.*cell.*worldspace/);
    if (process.env.BGS_DSH_TEST_RENDER === '1') {
      let first = await scene('scene_start', { session: xs, cell: '000133C6', preset: 'interior', out: parent, receipt: 'inline' });
      const sc = first.sessionId;
      assert.match(sc, /^sc_/);
      try {
        const end = Date.now() + 1_400_000;
        while (first.data.status === 'starting') {
          assert.ok(Date.now() < end, 'scene readiness timeout');
          await pause(2000);
          first = await scene('scene_start', { session: sc });
        }
        assert.equal(first.data.zeroConfig.session, xs);
        assert.equal(first.data.cell.formId, '000133C6');
        assert.deepEqual(first.data.png.size, [1280, 720]);
        assert.ok(readFileSync(first.data.png.path).subarray(0, 8).equals(Buffer.from('89504e470d0a1a0a', 'hex')));
        t.diagnostic(`${sc}: ${first.data.png.path} ${first.data.png.sha256}`);
      } finally {
        const closed = await scene('scene_close', { session: sc });
        assert.equal(closed.data.cleanup.removed, true);
      }
    }
  } finally {
    const stopped = await xedit('xedit_stop', { session: xs });
    assert.equal(stopped.data.status, 'not_started');
  }
});
