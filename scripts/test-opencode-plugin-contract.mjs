import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { pathToFileURL } from 'node:url';

const root = path.resolve(import.meta.dirname, '..');
const entryPath = path.join(root, '.opencode', 'plugins', 'bgs-modding-superpowers.js');
const pluginDirectory = path.join(root, '.opencode', 'plugins');
const helperPath = path.join(root, '.opencode', 'bgs-modding-superpowers-helpers.mjs');
const installPath = path.join(root, '.opencode', 'INSTALL.md');
const readmePath = path.join(root, 'README.md');
const materializerPath = path.join(root, 'scripts', 'build-portable-plugin.ps1');
const integrationPath = path.join(root, 'scripts', 'test-opencode-shared-server.mjs');

const entry = fs.readFileSync(entryPath, 'utf8');
const helper = fs.readFileSync(helperPath, 'utf8');
const guidance = `${fs.readFileSync(installPath, 'utf8')}\n${fs.readFileSync(readmePath, 'utf8')}`;
const materializer = fs.readFileSync(materializerPath, 'utf8');
const integration = fs.readFileSync(integrationPath, 'utf8');

assert.match(entry, /^import BgsModdingSuperpowersPlugin from '\.\.\/bgs-modding-superpowers-helpers\.mjs';/m);
assert.match(entry, /^export default BgsModdingSuperpowersPlugin;$/m);
assert.doesNotMatch(entry, /^export\s+(?:async\s+)?(?:function|const|let|class)\s+/m);
assert.deepEqual(
  fs.readdirSync(pluginDirectory, { withFileTypes: true })
    .filter((entry) => entry.isFile())
    .map((entry) => entry.name),
  ['bgs-modding-superpowers.js'],
);
assert.match(helper, /export function resolveMcpEntry/);
assert.match(helper, /export async function BgsModdingSuperpowersPlugin/);
assert.match(materializer, /Copy-FileOnly -From "\.opencode\/bgs-modding-superpowers-helpers\.mjs" -To "\.opencode\/bgs-modding-superpowers-helpers\.mjs"/);
assert.match(integration, /RUN_OPENCODE_SHARED_SERVER_TEST/);
assert.doesNotMatch(integration, /4096/);
assert.match(integration, /finally/);
assert.match(integration, /projectWorktreeReturnedThroughServerQuery/);
assert.match(integration, /mcpNamesFoundThroughProjectScopedConfigQuery/);
assert.match(integration, /ownedProcessTreePidCountBeforeTeardown/);
assert.match(integration, /taskkill\.exe/);

assert.doesNotMatch(guidance, /file:\.\//);
assert.doesNotMatch(guidance, /file:\/(?!\/)/);
assert.doesNotMatch(guidance, /["']~\//);
assert.match(guidance, /"\.\/\.opencode\/vendor\/node_modules\/bgs-modding-superpowers"/);
assert.match(guidance, /file:\/\/\//);

// Exercise both entrypoints users install. A missing dist must not be reported
// as registered; when present the hook must preserve a caller's explicit row.
for (const base of [root, path.join(root, 'plugins/bgs-modding-superpowers')]) {
  const { default: plugin } = await import(pathToFileURL(path.join(base, '.opencode/plugins/bgs-modding-superpowers.js')));
  const sceneDirectory = base === root && !fs.existsSync(path.join(root, 'tools/bgs-scene-mcp/node_modules'))
    ? path.join(root, 'plugins/bgs-modding-superpowers') : base;
  const scene = path.join(sceneDirectory, 'tools/bgs-scene-mcp/dist/index.js');
  const config = {};
  await (await plugin()).config(config);
  assert.equal(config.mcp.bgs_scene?.command?.[1], scene, `${base}: scene must resolve to its own server entry`);
  const explicit = { type: 'local', command: ['node', 'custom-scene.js'], enabled: false };
  const pinned = { mcp: { bgs_scene: explicit } };
  await (await plugin()).config(pinned);
  assert.equal(pinned.mcp.bgs_scene, explicit);
  const mcp = JSON.parse(fs.readFileSync(path.join(base, '.mcp.json'), 'utf8')).mcpServers;
  assert.match(mcp.bgs_scene.args[0], /\/tools\/bgs-scene-mcp\/dist\/index\.js$/);
}

console.log('PASS OpenCode plugin entry exports only a default factory');
console.log('PASS OpenCode installation examples use stable project-relative or canonical file URLs');
