import assert from 'node:assert/strict';
import { mkdtempSync, mkdirSync, readFileSync, realpathSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { basename, dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { test } from 'node:test';
import { plan } from './prepare.mjs';

const generator = fileURLToPath(new URL('./prepare.mjs', import.meta.url));
const productRoot = process.env.BGS_DSH_TEST_PRODUCT_ROOT || fileURLToPath(new URL('../../', import.meta.url));
const scratch = process.env.BGS_SCENE_TEST_ROOT;

test('only xEdit and scene share a registry and a separate narrow export root', {
  skip: process.platform !== 'win32' || !scratch ? 'requires Windows and an owned BGS_SCENE_TEST_ROOT' : false,
}, () => {
  const workspaceRoot = mkdtempSync(join(resolve(scratch), 'dsh-plan-'));
  try {
    const dsh = join(workspaceRoot, '.dsh');
    const artifactRoot = join(dsh, 'artifacts');
    mkdirSync(artifactRoot, { recursive: true });
    const runtimeRoot = join(dsh, 'runtime');
    const deployment = { workspaceRoot, productRoot, nodeExe: process.execPath, runtimeRoot };
    const input = join(workspaceRoot, 'deployment.json');
    const output = join(artifactRoot, 'bundle');
    writeFileSync(input, JSON.stringify(deployment));
    const run = spawnSync(process.execPath, [generator, input, output], { windowsHide: true, stdio: 'inherit', timeout: 30_000 });
    assert.equal(run.status, 0);
    const manifest = JSON.parse(readFileSync(join(output, 'local-bundle', 'package.json'), 'utf8'));
    assert.equal(manifest.engines.dsh, '>=0.2.2-rc.2 <0.3.0-0 || >=0.3.0-rc.3 <0.4.0-0');
    const patch = JSON.parse(readFileSync(join(output, 'local-bundle', 'cordis.patch.yml'), 'utf8'));
    const rows = patch[0].insert.filter(row => row.config.env?.BGS_XEDIT_EXPORT_ROOT);
    assert.deepEqual(rows.map(row => row.id).sort(), ['bgs-scene-mcp', 'bgs-xedit-mcp']);
    const root = join(runtimeRoot, 'bgs-xedit', 'exports');
    assert.ok(rows.every(row => row.disabled && row.config.env.BGS_XEDIT_EXPORT_ROOT === root));
    assert.ok(statSync(root).isDirectory());
    const readers = patch[0].insert.filter(row => row.config.env?.BGS_XEDIT_SESSION_REGISTRY);
    assert.deepEqual(readers.map(row => row.id).sort(), ['bgs-scene-mcp', 'bgs-xedit-mcp']);
    const registry = join(runtimeRoot, 'xedit-sessions');
    assert.ok(readers.every(row => row.config.env.BGS_XEDIT_SESSION_REGISTRY === registry));
    assert.ok(statSync(registry).isDirectory());
    assert.notEqual(registry, root);
    assert.notEqual(readers[0].config.env.TEMP, readers[1].config.env.TEMP);
    for (const bad of [join(artifactRoot, 'other'), join(dsh, 'releases', 'tree')]) {
      assert.throws(() => plan({ ...deployment, runtimeRoot: bad }, output), /stable runtime/);
    }
  } finally {
    const target = realpathSync(workspaceRoot);
    assert.equal(dirname(target), realpathSync(scratch));
    assert.match(basename(target), /^dsh-plan-[A-Za-z0-9_-]+$/);
    assert.equal(target, workspaceRoot, 'refuse a redirected test workspace');
    console.log(`Removing this test workspace only: ${target}`);
    rmSync(target, { recursive: true, force: true });
  }
});
