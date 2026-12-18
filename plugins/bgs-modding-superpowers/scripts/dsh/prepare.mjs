import assert from 'node:assert/strict';
import { mkdirSync, readFileSync, readdirSync, realpathSync, statSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const win = path.win32;
const servers = { xedit: 'bgs-xedit', mo2: 'bgs-mo2', bgs_kb: 'bgs-kb', bgs_scene: 'bgs-scene' };
const fields = ['productRoot', 'workspaceRoot', 'nodeExe', 'runtimeRoot'];
const optionalFields = ['stockExecutable', 'allowedStockRoots', 'pythonExe', 'sceneGodot', 'sceneAdapterIndex', 'sceneDeviceName'];
const parseJson = file => JSON.parse(readFileSync(file, 'utf8').replace(/^\ufeff/, ''));
const json = value => JSON.stringify(value, null, 2) + '\n';
const samePath = (a, b) => a.toLowerCase() === b.toLowerCase();
const inside = (child, parent) => child.toLowerCase().startsWith(parent.toLowerCase() + '\\');

function localPath(value, field) {
  assert(typeof value === 'string' && /^[A-Za-z]:[\\/]/.test(value) && !/[\x00-\x1f<>:"|?*]/.test(value.slice(2)), `${field}: use a fully qualified local Windows path`);
  assert(!value.slice(3).split(/[\\/]/).some(part => /[. ]$/.test(part)), `${field}: dot segments and trailing dots or spaces are not permitted`);
  const result = win.normalize(value).replace(/[\\/]+$/, '');
  assert(result.length > 2 && !result.toLowerCase().split('\\').includes('.opencode'), `${field}: drive root and .opencode are not allowed`);
  return result;
}

function checkedDir(value) {
  assert(statSync(value).isDirectory() && samePath(realpathSync(value), value), `${value}: use an existing directory with no junction or symlink aliases`);
}

function ensureRuntimeDir(value) {
  checkedDir(win.dirname(value));
  try { mkdirSync(value); } catch (error) { if (error.code !== 'EEXIST') throw error; }
  checkedDir(value);
}

function readProduct(root) {
  checkedDir(root);
  const manifest = parseJson(win.join(root, '.mcp.json')).mcpServers;
  assert.deepEqual(Object.keys(manifest ?? {}).sort(), Object.keys(servers).sort(), 'product MCP manifest changed; review Scope coverage');
  const entries = {};
  for (const [server, spec] of Object.entries(manifest)) {
    assert.deepEqual(Object.keys(spec).sort(), ['args', 'command'], `unexpected launch fields for ${server}; review parity`);
    assert(spec.command === 'node' && Array.isArray(spec.args) && spec.args.length === 1, `unexpected entry for ${server}`);
    // Repo-root Claude manifest refers to its packaged subtree. The same relative
    // path under the chosen product root is the already built canonical entry.
    const rel = /^\.(\/tools\/[a-z0-9-]+\/dist\/index\.js)$|^\$\{CLAUDE_PLUGIN_ROOT\}\/plugins\/bgs-modding-superpowers(\/tools\/[a-z0-9-]+\/dist\/index\.js)$/.exec(spec.args[0]);
    assert(rel, `unsupported product entry path for ${server}; use a source checkout or relative-path portable build`);
    const entry = win.join(root, rel[1] ?? rel[2]);
    assert(statSync(entry).isFile(), `missing built ${server} entry`);
    try {
      createRequire(entry).resolve('@modelcontextprotocol/sdk/server/index.js');
    } catch (error) {
      if (error.code !== 'MODULE_NOT_FOUND') throw error;
      throw new Error(`Missing MCP SDK for ${server} in ${root}. Run scripts/install-mcp-runtime-deps.ps1 -Root <productRoot> from the source checkout, then scripts/verify-plugin-bundle.ps1 -Root <productRoot>. For an incomplete portable tree, regenerate it from the same revision.`, { cause: error });
    }
    entries[server] = entry;
  }
  assert.equal(new Set(Object.values(entries).map(file => file.toLowerCase())).size, Object.keys(servers).length, 'MCP entries must be distinct');
  const skillsRoot = win.join(root, 'skills');
  const skills = readdirSync(skillsRoot, { withFileTypes: true }).filter(item => item.isDirectory()).map(item => {
    const text = readFileSync(win.join(skillsRoot, item.name, 'SKILL.md'), 'utf8');
    // Source and portable skill names are single unquoted literals matching their directories.
    const front = /^---\r?\n([\s\S]*?)\r?\n---(?:\r?\n|$)/.exec(text);
    const names = [...(front?.[1] ?? '').matchAll(/^name:[ \t]*([a-z0-9-]+)[ \t]*\r?$/gm)];
    assert(names.length === 1 && names[0][1] === item.name, `unsupported skill identity: ${item.name}`);
    return item.name;
  }).sort();
  assert(skills.includes('using-bgs-modding-superpowers') && skills.includes('xedit-automation'), 'missing product skill entrypoints');
  const client = win.join(root, 'tools', 'mo2-vfs-launcher', 'xedit-client.ps1');
  assert(statSync(client).isFile(), 'missing shared xEdit client');
  const core = win.join(root, 'knowledge', 'bgs-kb', 'packs', 'core');
  assert(statSync(win.join(core, 'manifest.json')).isFile() && statSync(win.join(core, 'kb.sqlite')).size > 0, 'missing bundled core KB');
  const pythonRoots = [
    ['mo2-mcp-sidecar', 'mo2_mcp_sidecar'],
    ['mo2-assets-engine', 'mo2_assets_engine'],
  ].map(([tool, module]) => {
    const source = win.join(root, 'tools', tool, 'src');
    checkedDir(source);
    assert(statSync(win.join(source, module, '__init__.py')).isFile(), `missing shipped ${module} module`);
    assert(!source.includes(win.delimiter), 'Python source roots must not contain semicolons');
    return source;
  });
  return { entries, skillsRoot, skills, client, pythonRoots };
}

export function plan(input, outputDir) {
  assert(input && typeof input === 'object' && !Array.isArray(input), 'expected a local deployment object');
  const supplied = Object.keys(input).filter(key => !optionalFields.includes(key));
  assert.deepEqual(supplied.sort(), [...fields].sort(), 'missing or unknown deployment fields (instance selection is not bundle config)');
  const c = Object.fromEntries(fields.map(field => [field, localPath(input[field], field)]));
  const pythonExe = input.pythonExe == null ? '' : localPath(input.pythonExe, 'pythonExe');
  if (pythonExe) {
    assert(/\.exe$/i.test(pythonExe) && statSync(pythonExe).isFile(), 'pythonExe: use an existing local Python 3.11+ interpreter executable');
  }
  const stockExe = input.stockExecutable == null ? '' : localPath(input.stockExecutable, 'stockExecutable');
  const sceneGodot = input.sceneGodot == null ? '' : localPath(input.sceneGodot, 'sceneGodot');
  if (sceneGodot) assert(/\.exe$/i.test(sceneGodot) && statSync(sceneGodot).isFile(), 'sceneGodot: use an existing local Godot executable');
  const sceneAdapterIndex = input.sceneAdapterIndex == null ? '' : String(input.sceneAdapterIndex);
  assert(sceneAdapterIndex === '' || /^\d+$/.test(sceneAdapterIndex), 'sceneAdapterIndex: use a non-negative integer');
  const sceneDeviceName = input.sceneDeviceName == null ? '' : String(input.sceneDeviceName).trim();
  assert(sceneDeviceName === '' || sceneDeviceName.length <= 200, 'sceneDeviceName: use the exact qualified adapter name');
  const rootValues = input.allowedStockRoots ?? [];
  assert(Array.isArray(rootValues), 'allowedStockRoots must be an array of physical game roots');
  const stockRoots = rootValues.map(value => localPath(value, 'allowedStockRoots element'));
  assert(Boolean(stockExe) === Boolean(stockRoots.length), 'set both stockExecutable and allowedStockRoots, or neither');
  assert.equal(new Set(stockRoots.map(value => value.toLowerCase())).size, stockRoots.length, 'allowedStockRoots must not contain duplicates');
  const output = localPath(outputDir, 'output directory');
  const dsh = win.join(c.workspaceRoot, '.dsh');
  const runtime = c.runtimeRoot;
  assert(inside(output, win.join(dsh, 'artifacts')), 'output must be a new directory below workspaceRoot/.dsh/artifacts');
  assert(inside(runtime, dsh), 'runtimeRoot must be below workspaceRoot/.dsh');
  const runtimeParts = win.relative(dsh, runtime).toLowerCase().split('\\');
  assert(!runtimeParts.some(part => ['artifacts', 'releases'].includes(part)) &&
    !samePath(runtime, c.productRoot) && !inside(runtime, c.productRoot),
    'runtimeRoot must be a stable runtime directory outside the product, artifacts and releases');
  // Scene resolves xs_ IDs through the same registry that xEdit publishes to.
  // Per-server TEMP directories must remain isolated, and are not the registry.
  const registry = win.join(runtime, 'xedit-sessions');
  const exportRoot = win.join(runtime, servers.xedit, 'exports');
  assert(!samePath(output, runtime) && !inside(runtime, output) && !inside(output, runtime), 'bundle staging and runtime directories must be independent');
  if (stockExe) {
    assert(!stockExe.toLowerCase().split('\\').includes('artifacts'), 'stockExecutable must be a stable installed tool, not a staged artifact');
    assert(/\.exe$/i.test(stockExe) && statSync(stockExe).isFile() && samePath(realpathSync(stockExe), stockExe), 'stockExecutable must be an existing local executable, not an alias');
    for (const stockRoot of stockRoots) {
      checkedDir(stockRoot);
      checkedDir(win.join(stockRoot, 'Data'));
    }
  }
  checkedDir(c.workspaceRoot);
  assert(win.basename(c.nodeExe).toLowerCase() === 'node.exe' && statSync(c.nodeExe).isFile(), 'nodeExe: use an existing node.exe');
  const product = readProduct(c.productRoot);
  const extra = {
    // The xEdit server enforces per-call target selection even when DSH merges
    // ambient server defaults. Direct stock reads require an explicit host policy.
    xedit: { BGS_XEDIT_REQUIRE_EXPLICIT_TARGET: '1', BGS_XEDIT_ACCESS_MODE: '',
      BGS_XEDIT_STOCK_EXECUTABLE: stockExe, BGS_XEDIT_ALLOWED_STOCK_ROOTS: JSON.stringify(stockRoots),
      BGS_XEDIT_STOCK_STATE_DIR: stockExe ? win.join(runtime, servers.xedit) : '',
      BGS_XEDIT_SESSION_REGISTRY: registry, BGS_XEDIT_EXPORT_ROOT: exportRoot,
      BGS_XEDIT_CLIENT_SCRIPT: product.client, BGS_XEDIT_READY_TIMEOUT_SECONDS: '900' },
    mo2: { BGS_MO2_ROOT: '', BGS_MO2_PROFILE: '', BGS_MO2_PERMISSION_CEILING: 'read-only',
      BGS_MO2_SIDECAR_PYTHON_EXE: pythonExe, PYTHONPATH: product.pythonRoots.join(win.delimiter),
      PYTHONHOME: '', PYTHONNOUSERSITE: '1', PYTHONSAFEPATH: '1', PYTHONDONTWRITEBYTECODE: '1', PYTHONUTF8: '1' },
    bgs_kb: {},
    bgs_scene: {
      BGS_XEDIT_SESSION_REGISTRY: registry, BGS_XEDIT_EXPORT_ROOT: exportRoot,
      BGS_SCENE_PRODUCT_ROOT: win.join(c.productRoot, 'tools', 'bgs-scene'),
      BGS_SCENE_GODOT: sceneGodot,
      BGS_SCENE_WORK_ROOT: win.join(runtime, servers.bgs_scene),
      BGS_SCENE_PYTHON: pythonExe,
      BGS_SCENE_ADAPTER_INDEX: sceneAdapterIndex,
      BGS_SCENE_DEVICE_NAME: sceneDeviceName,
    },
  };
  const rows = Object.entries(product.entries).map(([server, entry]) => {
    const serverName = servers[server];
    const scratch = win.join(runtime, serverName);
    return { id: `${serverName}-mcp`, name: '@deepseek-ai/dsh-mcp-client', disabled: true, config: {
      transport: 'stdio', serverName, command: c.nodeExe, args: [entry], cwd: c.workspaceRoot,
      env: { ...extra[server], TEMP: scratch, TMP: scratch, TMPDIR: scratch },
      startupTimeoutMs: 60_000, toolCallTimeoutMs: server === 'bgs_scene' ? 1_400_000 : 240_000, reconnect: { enabled: false },
    } };
  });
  rows.push({ id: 'bgs-product-skills', name: '@deepseek-ai/dsh-skill-filesystem', disabled: true, config: {
    providerName: 'bgs-modding-superpowers', includeDefaultRoots: false, customSkillDirs: [product.skillsRoot], watch: false,
  } });
  const rule = (kind, name) => ({ kind, name, workspaces: [c.workspaceRoot] });
  const scope = { rules: [...Object.values(servers).map(name => rule('mcp', name)), ...product.skills.map(name => rule('skill', name))] };
  return { patch: [{ insert: rows }], scope, runtime, output };
}

const manifest = { name: '@local/bgs-modding-superpowers-dsh', version: '0.1.7',
  description: 'Local, default-disabled BGS configuration for DeepSeek Harness', files: ['cordis.patch.yml'],
  engines: { dsh: '>=0.2.2-rc.2 <0.3.0-0 || >=0.3.0-rc.3 <0.4.0-0' }, dsh: { bundle: { patch: './cordis.patch.yml' } } };

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const argv = process.argv.slice(2);
  assert(argv.length === 2, 'Usage: node prepare.mjs <deployment.json> <absolute-output-directory>');
  assert(process.platform === 'win32', 'The BGS runtime adapter currently requires Windows');
  const { output, runtime, patch, scope } = plan(parseJson(path.resolve(argv[0])), argv[1]);
  checkedDir(win.dirname(output));
  mkdirSync(output); // Non-recursive: never adopt or overwrite old staging output.
  ensureRuntimeDir(runtime);
  for (const name of Object.values(servers)) ensureRuntimeDir(win.join(runtime, name));
  ensureRuntimeDir(win.join(runtime, 'xedit-sessions'));
  ensureRuntimeDir(win.join(runtime, servers.xedit, 'exports'));
  const bundle = win.join(output, 'local-bundle');
  mkdirSync(bundle);
  writeFileSync(win.join(bundle, 'package.json'), json(manifest), { flag: 'wx' });
  writeFileSync(win.join(bundle, 'cordis.patch.yml'), json(patch), { flag: 'wx' });
  writeFileSync(win.join(output, 'scope-candidates.json'), json(scope), { flag: 'wx' });
  console.log(`Prepared ${patch[0].insert.length} disabled rows and ${scope.rules.length} Scope rule candidates. No install or launch.`);
}
