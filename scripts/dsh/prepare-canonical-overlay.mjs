#!/usr/bin/env node
// Prepare an installable candidate from one frozen r2 overlay. Does not install
// anything or edit a profile, release tree, or global skill directory.
import { cpSync, existsSync, lstatSync, mkdirSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { isAbsolute, join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';

const relocations = [
  ['bgs-xedit-mcp', 'bgs-xedit2', 'bgs-xedit'],
  ['bgs-mo2-mcp', 'bgs-mo22', 'bgs-mo2'],
];
const directIds = ['bgs-xedit-mcp', 'bgs-kb-mcp', 'bgs-mo2-mcp', 'bgs-product-skills'];
const sceneId = 'bgs-scene-mcp';
const plugin = '@deepseek-ai/dsh-mcp-client';
const obsoleteSkillTail = 'Some running Hosts temporarily expose `mcp__bgs-xedit2__*` instead: use the prefix present in your tool list, with the same argument names. The normal prefix returns after a Host restart and the canonical registration is restored; do not restart the shared Host just to rename tools.';
const insist = (condition, message) => { if (!condition) throw new Error(message); };

export function canonicalizeRows(rows) {
  insist(Array.isArray(rows) && rows.length === 5, 'Expected the five patch items of a single r2 overlay');
  const direct = rows.filter(row => !Object.hasOwn(row, 'insert'));
  const groups = rows.filter(row => Object.hasOwn(row, 'insert'));
  insist(direct.length === 4 && directIds.every(id => direct.filter(row => row.id === id).length === 1), 'Unexpected base override IDs');
  insist(groups.length === 1 && Object.keys(groups[0]).length === 1 && Array.isArray(groups[0].insert) && groups[0].insert.length === 3, 'Expected one insert group containing scene and the two r2 MCPs');
  const byId = new Map(groups[0].insert.map(row => [row.id, row]));
  const scene = byId.get(sceneId);
  insist(scene?.name === plugin && scene.config?.serverName === 'bgs-scene' && scene.disabled === false, 'Scene must remain an enabled, explicit module insert');
  const renamed = new Map(relocations.map(([id, prior, canonical]) => {
    const placeholder = direct.find(row => row.id === id);
    const row = byId.get(`${id}-r2`);
    insist(placeholder.disabled === true && Object.keys(placeholder).length === 2, `Unexpected placeholder row for ${id}`);
    insist(row?.name === plugin && row.config?.serverName === prior && row.disabled === false, `Invalid temporary row for ${id}`);
    return [id, { ...row, id, config: { ...row.config, serverName: canonical } }];
  }));
  return [...direct.map(row => renamed.get(row.id) ?? structuredClone(row)), { insert: [structuredClone(scene)] }];
}

export function withoutTemporarySkillPrefix(text) {
  const clean = text.replace(` ${obsoleteSkillTail}`, '')
    .replace('DSH normally exposes `mcp__bgs-xedit__xedit_status`', 'DSH exposes `mcp__bgs-xedit__xedit_status`');
  insist(!/mcp__bgs-(xedit2|mo22)__/.test(clean), 'Unrecognized temporary prefix in the frozen scene skill; inspect the text before publishing');
  return clean;
}

function requirePlainTree(path) {
  const stat = lstatSync(path);
  insist(!stat.isSymbolicLink() && (stat.isFile() || stat.isDirectory()), `Non-plain skill tree input: ${path}`);
  if (stat.isDirectory()) for (const entry of readdirSync(path)) requirePlainTree(join(path, entry));
}

export function prepare({ source, profileDir, stage }) {
  for (const path of [source, profileDir, stage]) insist(typeof path === 'string' && isAbsolute(path), 'Pass absolute source bundle, profile directory, and fresh staging directory paths');
  insist(lstatSync(profileDir).isDirectory() && existsSync(join(profileDir, 'package.json')), 'Profile directory does not identify an existing profile manifest');
  const srcManifest = JSON.parse(readFileSync(join(source, 'package.json'), 'utf8'));
  insist(/^@local\/bgs-dsh-native-all-[0-9a-f]+$/.test(srcManifest.name), 'Expected an exact frozen, integrated native BGS overlay');
  insist(/^\d+\.\d+\.\d+$/.test(srcManifest.version), 'Expected a stable release version');
  insist(srcManifest.dsh?.bundle?.patch === './cordis.patch.yml', 'Unexpected source overlay patch path');
  const rows = canonicalizeRows(JSON.parse(readFileSync(join(source, 'cordis.patch.yml'), 'utf8').replace(/^\uFEFF/, '')));
  const name = `${srcManifest.name}-canonical`;
  const skills = rows.find(row => row.id === 'bgs-product-skills');
  const roots = skills.config?.customSkillDirs;
  insist(Array.isArray(roots) && roots.length === 1 && isAbsolute(roots[0]) && lstatSync(roots[0]).isDirectory(), 'Expected one frozen release skill root');
  const release = resolve(roots[0], '..');
  insist(join(release, 'skills') === roots[0] && release.endsWith(`dsh-all-${srcManifest.name.split('-').at(-1)}`), 'Skills do not belong to the named frozen release');
  for (const row of [...rows.filter(row => row.id !== 'bgs-product-skills' && row.config), rows.at(-1).insert[0]]) {
    const path = row.config.args?.[0];
    insist(typeof path === 'string' && path.startsWith(join(release, 'tools') + (process.platform === 'win32' ? '\\' : '/')) && existsSync(path), `Frozen MCP entry missing or from another release: ${row.id}`);
  }
  requirePlainTree(roots[0]);
  const sceneSkill = join('using-bgs-scene', 'SKILL.md');
  const clean = withoutTemporarySkillPrefix(readFileSync(join(roots[0], sceneSkill), 'utf8'));
  skills.config.customSkillDirs = [join(profileDir, 'node_modules', ...name.split('/'), 'skills')];
  mkdirSync(stage); // never overwrite another bundle directory
  cpSync(roots[0], join(stage, 'skills'), { recursive: true, errorOnExist: true, force: false });
  writeFileSync(join(stage, 'skills', sceneSkill), clean, 'utf8');
  const manifest = {
    name, version: srcManifest.version, private: true,
    description: `Canonical DSH BGS registrations on the same frozen release as ${srcManifest.name}.`,
    ...(srcManifest.engines ? { engines: srcManifest.engines } : {}),
    files: ['cordis.patch.yml', 'skills'], dsh: { bundle: { patch: './cordis.patch.yml' } },
  };
  writeFileSync(join(stage, 'cordis.patch.yml'), JSON.stringify(rows, null, 2) + '\n', 'utf8');
  writeFileSync(join(stage, 'package.json'), JSON.stringify(manifest, null, 2) + '\n', 'utf8');
  return { name, version: manifest.version, release, overrides: directIds, inserted: [sceneId], skillRoots: skills.config.customSkillDirs };
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  try {
    if (process.argv.length !== 5) throw new Error('Usage: node prepare-canonical-overlay.mjs <source-bundle-dir> <profile-dir> <new-stage-dir>');
    const [source, profileDir, stage] = process.argv.slice(2);
    console.log(JSON.stringify(prepare({ source, profileDir, stage }), null, 2));
  } catch (error) { console.error(error.message); process.exitCode = 1; }
}
