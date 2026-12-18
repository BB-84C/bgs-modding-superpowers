#!/usr/bin/env node
// Check the exact Git index or the supplied commit/tree, never ignored local files.
import { execFileSync } from 'node:child_process';
import { dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { parseArgs } from 'node:util';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const knownTestIds = /^(?:xedit-client-(?:a{32}|b{32})|xs_(?:0000000[1-4]|0f0f0f0f|a11ce777|a{7}1|abcd1234|abcde123|b{7}2|c{7}3|dead0001)|sc_(?:0000000[1-4b-e]|00a1b2c3|deadbeef|ffffffff)|sv_(?:01234567)(?:89abcdef)?)$/i;
const fixtures = /(?:^|\/)(?:tests?|fixtures?|__tests__)(?:\/|$)|\.test\.[cm]?[jt]s$/;
// Generic documentation roots and system folders already used by the project.
// Do not exempt a whole file: a new private path on the same line must still fail.
const examples = /^(?:x|fo4|games?|path|work|tools|downloads|mods?|modding|modorganizer2?\*?|mo2(?:-skyrim|-fo4)?|mylaunchreceipts|windows|program files(?: \(x86\))?|shots|profiles|projects|my-kb-roots|packs|loot|bgs|in|out|pkg|cache|fixture|skyrim|sf|xedit|data|targetmo2|bundled|stock|export|owned|stage|fake|test|mod organizer 2)$/i;
const testExamples = /^(?:[abty]|product|indowsystem32|already|author(?:ed)?|base|bgs(?:-scene-synthetic| tools)|cdb\.json|definitely-not-a-real-path-xyz123|different|dir|evil|explicit|fallout ?4|folder|foreign|frozen-root|godot\.exe|log|mo2-[ab]|mo2-test(?:-\$\{rootcounter\})?|nonexistent(?:-drive-xyz)?|other(?:mo2)?|outside|plain\.zip|probe|session|skse\.exe|some(?: custom base)?|starfield(?: 自用)?|startup\.json|steam|terminal-(?:completed|stopped|retention-\{index\})\.cmd|user(?:-[ab])?|world\.btr|x\.(?:7z|exe)|模组|fixture [\w ]+\)?|(?:old|new|one|direct)(?: (?:game|mo2|profile|tool))?|(?:tool|data)(?: dir)?|(?:tools|folder|profiles|dir) with spaces?|game files|stock game|skyrim special edition)$/i;
const session = /\b(?:ses_[a-z\d_-]{16,}|(?:xs|sc|sv)_[\da-f]{8,32}|(?:mo2-mcp-|xedit-client-)[a-f\d]{20,})\b/gi;
const drive = /(?<![a-z\d_])([a-z]):[\\/]+([^\\/`"'<>:\n\r,;|]{0,120})/gi;
const home = /(?:\b[a-z]:[\\/]+(?:users|documents and settings)[\\/]+|(?:^|[\s`"'(])\/(?:home|Users)\/)(?!<|\{|\$|%|(?:u|user|example|test|public|default)(?:[\\/]|$))[^\\/\s`"'<>]+/i;
const secret = /-----BEGIN (?:RSA |EC |OPENSSH |ENCRYPTED )?PRIVATE KEY-----|\b(?:gh[pousr]_[\w]{30,}|github_pat_[\w]{50,}|sk-(?:proj-|or-v1-)?[\w-]{28,}|(?:AKIA|ASIA)[\dA-Z]{16}|npm_[\da-zA-Z]{32,})/;
const privateBuild = /(?:^|\/)(?:\.opencode\/artifacts|\.dsh\/(?:artifacts|bgs-runtime)|scene-build\.json|\.env(?:\.local)?|id_(?:rsa|ed25519))(?:\/|$)/i;
const gameBinary = /\.(?:ba2|bsa|esm|esl|esp|dds|nif|hkx|bgsm|bgem|cdb|bto|btd|btr|btt|pex|fuz|xwm|pfx|pdb)$/i;

export function problems(file, line) {
  const result = new Set();
  const test = fixtures.test(file);
  if (home.test(line)) result.add('user home');
  if (/\b(?:user_?name|user_?profile)\s*["']?\s*[:=]\s*["']?(?:administrator|[a-z\d._-]+\\[a-z\d._-]+)\b/i.test(line)
      || /\buser_?name["']?\s*[:=]\s*["'](?!<|\$|%|(?:user|example|test|dummy|username)["'])[\w.-]{2,}["']/i.test(line)) result.add('host username');
  if (secret.test(line)) result.add('possible secret');
  for (const [id] of line.matchAll(session)) {
    if (!test || !knownTestIds.test(id)) result.add('private session');
  }
  for (const [,letter,component] of line.matchAll(drive)) {
    const name = component.trim();
    if (!name) {
      if (!test) result.add('bare drive path');
      continue;
    }
    if (/^(?:\$|%|[.]{2,}|[)}\]])/.test(name)) continue;
    if (/^(?:users|documents and settings)$/i.test(name)) continue; // checked by home above
    if (test && (testExamples.test(name) || examples.test(name))) continue;
    if (/^[cde]$/i.test(letter) && examples.test(name)) continue;
    result.add('absolute drive path');
  }
  return [...result];
}

const git = (...args) => execFileSync('git', args, { cwd: root, windowsHide: true, maxBuffer: 32 * 1024 * 1024 }).toString('utf8');
export function check(ref) {
  const tree = ref ? git('rev-parse', '--verify', '--end-of-options', `${ref}^{tree}`).trim() : git('write-tree').trim();
  const files = git('ls-tree', '-rz', '--full-tree', tree).split('\0').filter(Boolean);
  const issues = [];
  for (const entry of files) {
    const file = entry.slice(entry.indexOf('\t') + 1);
    if (privateBuild.test(file) || gameBinary.test(file)) issues.push(`${file}:1: private/generated or game payload name`);
    if (file.endsWith('/packs/core/kb.sqlite')) {
      // git grep -I skips the SQLite copy: catch stale personal paths there too.
      const db = git('cat-file', 'blob', `${tree}:${file}`);
      if (home.test(db) || /\b[a-z]:[\\/]+(?:starfield mods|fallout 4 mods|my clip|\.dsh|re[\\/])/i.test(db)
          || db.match(session)) issues.push(`${file}:1: rebuild the bundled KB from sanitized records`);
    }
  }
  // Scan even generated JS. Vendored libraries belong to their own upstream,
  // not our authored content; private/build filenames above are still checked.
  const query = '([a-z]:[/\\]|/(home|users)/|ses_|[xs][csv]_|mo2-mcp-|xedit-client-|user_?(name|profile)|private key|gh[pousr]_|github_pat_|sk-|AKIA|ASIA|npm_)';
  let matches;
  try {
    matches = git('-c', 'core.quotePath=false', 'grep', '--no-color', '-n', '-I', '-i', '-E', '-e', query, tree, '--', ':!**/node_modules/**');
  } catch (error) {
    if (error.status !== 1) throw error;
    matches = '';
  }
  for (const row of matches.split('\n')) {
    if (!row) continue;
    const match = /^([a-f\d]+):(.+?):(\d+):(.*)$/.exec(row.replace(/\r$/, ''));
    if (!match) throw new Error('Unrecognized git grep record');
    const [, , file, n, line] = match;
    for (const reason of problems(file, line)) issues.push(`${file}:${n}: ${reason}`);
  }
  console.log(`Public hygiene: ${tree}, ${files.length} tracked paths, ${issues.length} findings`);
  for (const reason of issues) console.error(reason); // never echo the matched value
  return !issues.length;
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const { values } = parseArgs({ options: { ref: { type: 'string' } } });
  if (!check(values.ref)) process.exitCode = 1;
}
