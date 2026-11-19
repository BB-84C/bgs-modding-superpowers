import assert from 'node:assert/strict';
import { mkdirSync, readFileSync, readdirSync, realpathSync, statSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const win = path.win32;
const mapping = { xedit: 'bgs-xedit', mo2: 'bgs-mo2', bgs_kb: 'bgs-kb' };
const fields = ['productRoot', 'workspaceRoot', 'nodeExe', 'mo2Root', 'mo2Profile', 'xeditExe', 'xeditDataPath', 'gameMode'];
const parseJson = file => JSON.parse(readFileSync(file, 'utf8').replace(/^\ufeff/, ''));
const json = value => JSON.stringify(value, null, 2) + '\n';

function localPath(value, field) {
  assert(typeof value === 'string' && /^[A-Za-z]:[\\/]/.test(value) && !/[\x00-\x1f<>:"|?*]/.test(value.slice(2)), `${field}: use a fully qualified local Windows path`);
  assert(!value.slice(3).split(/[\\/]/).some(part => /[. ]$/.test(part)), `${field}: dot segments and trailing dots or spaces are not permitted`);
  const result = win.normalize(value).replace(/[\\/]+$/, '');
  assert(result.length > 2, `${field}: drive root is not allowed`);
  return result;
}

function checkedInstance(input) {
  assert(input && typeof input === 'object' && !Array.isArray(input), 'expected one local JSON object');
  assert.deepEqual(Object.keys(input).sort(), [...fields].sort(), 'missing or unknown instance fields');
  const out = Object.fromEntries(fields.map(field => [field, (field === 'mo2Profile' || field === 'gameMode') ? input[field] : localPath(input[field], field)]));
  assert(typeof out.mo2Profile === 'string' && out.mo2Profile === out.mo2Profile.trim() && !/^[.]+$|[\\/:<>"|?*\x00-\x1f]|[.]$/.test(out.mo2Profile) && out.mo2Profile.length > 0, 'mo2Profile: use one exact profile-directory name');
  assert(typeof out.gameMode === 'string' && /^[A-Za-z][A-Za-z0-9]+$/.test(out.gameMode), 'gameMode: use the exact xEdit game mode code');
  assert(win.basename(out.nodeExe).toLowerCase() === 'node.exe', 'nodeExe must identify node.exe, not a shell or wrapper');
  assert(/\.exe$/i.test(out.xeditExe), 'xeditExe must identify an executable');
  return out;
}

export function readPortableProduct(root) {
  const manifest = parseJson(win.join(root, '.mcp.json')).mcpServers;
  assert.deepEqual(Object.keys(manifest ?? {}).sort(), Object.keys(mapping).sort(), 'portable MCP manifest changed; review Scope coverage');
  const entries = {};
  for (const [server, spec] of Object.entries(manifest)) {
    assert.deepEqual(Object.keys(spec).sort(), ['args', 'command'], `unexpected launch fields for ${server}; review parity`);
    assert(spec.command === 'node' && Array.isArray(spec.args) && spec.args.length === 1, `unexpected entry for ${server}`);
    const rel = spec.args[0];
    assert(typeof rel === 'string' && /^\.\/tools\/[a-z0-9-]+\/dist\/index\.js$/.test(rel), `non-portable entry for ${server}`);
    entries[server] = win.join(root, rel);
    assert(statSync(entries[server]).isFile(), `missing ${server} entry`);
    // Resolve mandatory dependencies from the shipped entry without importing or launching it.
    const resolve = createRequire(entries[server]).resolve;
    const dep = resolve('@modelcontextprotocol/sdk/server/index.js');
    const expected = win.join(win.dirname(win.dirname(entries[server])), 'node_modules') + '\\';
    assert(dep.toLowerCase().startsWith(expected.toLowerCase()), `${server}: missing vendored MCP SDK`);
  }
  const skillsRoot = win.join(root, 'skills');
  const skills = readdirSync(skillsRoot, { withFileTypes: true }).filter(item => item.isDirectory()).map(item => {
    const text = readFileSync(win.join(skillsRoot, item.name, 'SKILL.md'), 'utf8');
    // The upstream product contract uses a single unquoted literal name matching each directory.
    const front = /^---\r?\n([\s\S]*?)\r?\n---(?:\r?\n|$)/.exec(text);
    const names = [...(front?.[1] ?? '').matchAll(/^name:[ \t]*([a-z0-9-]+)[ \t]*\r?$/gm)];
    assert(names.length === 1 && names[0][1] === item.name, `unsupported skill identity: ${item.name}`);
    return item.name;
  }).sort();
  assert(skills.includes('using-bgs-modding-superpowers') && skills.includes('xedit-automation'), 'portable skill inventory missing expected entrypoints');
  const client = win.join(root, 'tools', 'mo2-vfs-launcher', 'xedit-client.ps1');
  assert(statSync(client).isFile(), 'missing portable xEdit client');
  const core = win.join(root, 'knowledge', 'bgs-kb', 'packs', 'core');
  assert(statSync(win.join(core, 'manifest.json')).isFile() && statSync(win.join(core, 'kb.sqlite')).size > 0, 'missing bundled core KB');
  return { entries, skillsRoot, skills, client };
}

export function plan(input, outputDir) {
  const c = checkedInstance(input);
  const output = localPath(outputDir, 'output directory');
  const artifacts = win.join(c.workspaceRoot, '.dsh', 'artifacts');
  assert(output.toLowerCase().startsWith(artifacts.toLowerCase() + '\\') &&
    !output.toLowerCase().split('\\').includes('.opencode'), 'output must be a new directory below workspaceRoot/.dsh/artifacts');
  const product = readPortableProduct(c.productRoot);
  const runtime = win.join(output, 'runtime');
  const bind = { BGS_MO2_ROOT: c.mo2Root, BGS_MO2_PROFILE: c.mo2Profile };
  const xedit = { ...bind, BGS_XEDIT_CLIENT_SCRIPT: product.client, BGS_XEDIT_LAUNCHER_PATH: c.xeditExe,
    BGS_XEDIT_GAME_MODE: c.gameMode, BGS_XEDIT_DATA_PATH: c.xeditDataPath, BGS_XEDIT_READY_TIMEOUT_SECONDS: '900',
    BGS_XEDIT_MO2_NATIVE: '1' };
  const extra = {
    xedit,
    mo2: { ...bind, BGS_MO2_PERMISSION_CEILING: 'read-only', PYTHONDONTWRITEBYTECODE: '1', PYTHONUTF8: '1' },
    bgs_kb: { HOME: win.join(runtime, 'kb-home'), USERPROFILE: win.join(runtime, 'kb-home'), BGS_KB_USER_PACKS: '' },
  };
  const rows = Object.entries(product.entries).map(([server, file]) => {
    const name = mapping[server];
    const scratch = win.join(runtime, name);
    return { id: `${name}-mcp`, name: '@deepseek-ai/dsh-mcp-client', disabled: true, config: {
      transport: 'stdio', serverName: name, command: c.nodeExe, args: [file], cwd: c.workspaceRoot,
      env: { ...extra[server], TEMP: scratch, TMP: scratch, TMPDIR: scratch },
      startupTimeoutMs: 60_000, toolCallTimeoutMs: 240_000, reconnect: { enabled: false },
    } };
  });
  rows.push({ id: 'bgs-product-skills', name: '@deepseek-ai/dsh-skill-filesystem', disabled: true, config: {
    providerName: 'bgs-modding-superpowers', includeDefaultRoots: false, customSkillDirs: [product.skillsRoot], watch: false,
  } });
  const rule = (kind, name) => ({ kind, name, workspaces: [c.workspaceRoot] });
  const scope = { rules: [...Object.values(mapping).map(name => rule('mcp', name)), ...product.skills.map(name => rule('skill', name))] };
  return { patch: [{ insert: rows }], scope, runtime, output, c };
}

export function checkRuntimePaths({ c }) {
  assert(statSync(c.workspaceRoot).isDirectory(), 'workspace root is not a directory');
  assert(statSync(c.nodeExe).isFile(), 'Node executable missing');
  assert(statSync(win.join(c.mo2Root, 'ModOrganizer.exe')).isFile(), 'MO2 executable missing');
  assert(statSync(win.join(c.mo2Root, 'profiles', c.mo2Profile, 'plugins.txt')).isFile(), 'selected MO2 profile does not provide plugins.txt');
  assert(statSync(c.xeditExe).isFile(), 'selected xEdit executable missing');
  assert(statSync(c.xeditDataPath).isDirectory(), 'selected xEdit Data path is not a directory');
}

const manifest = { name: '@local/bgs-modding-superpowers-dsh', version: '0.1.2',
  description: 'Local, default-disabled BGS configuration for DeepSeek Harness', files: ['cordis.patch.yml'],
  engines: { dsh: '>=0.2.2-rc.2 <0.3.0' }, dsh: { bundle: { patch: './cordis.patch.yml' } } };

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const argv = process.argv.slice(2);
  assert(argv.length === 2 && argv[0] !== '--help', 'Usage: node prepare.mjs <private-instance.json> <absolute-output-directory>');
  assert(process.platform === 'win32', 'The BGS runtime adapter currently requires Windows');
  const prepared = plan(parseJson(path.resolve(argv[0])), argv[1]);
  checkRuntimePaths(prepared);
  const { output, runtime } = prepared;
  const parent = win.dirname(output);
  assert(realpathSync(parent).toLowerCase() === parent.toLowerCase(), 'output parent must exist and must not use a junction or symlink');
  // Non-recursive creation refuses to adopt or overwrite existing output.
  mkdirSync(output);
  const bundle = win.join(output, 'local-bundle');
  mkdirSync(bundle);
  mkdirSync(runtime);
  for (const dir of [...Object.values(mapping), 'kb-home']) mkdirSync(win.join(runtime, dir));
  writeFileSync(win.join(bundle, 'package.json'), json(manifest), { flag: 'wx' });
  writeFileSync(win.join(bundle, 'cordis.patch.yml'), json(prepared.patch), { flag: 'wx' });
  writeFileSync(win.join(output, 'scope-candidates.json'), json(prepared.scope), { flag: 'wx' });
  console.log(`Prepared ${prepared.patch[0].insert.length} disabled rows and ${prepared.scope.rules.length} Scope rule candidates. No install or launch.`);
}
