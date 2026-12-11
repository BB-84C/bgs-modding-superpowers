import test from 'node:test';
import assert from 'node:assert/strict';
import { canonicalizeRows, withoutTemporarySkillPrefix } from './prepare-canonical-overlay.mjs';

const plugin = '@deepseek-ai/dsh-mcp-client';
const row = (id, serverName) => ({ id, name: plugin, disabled: false, config: {
  serverName, args: ['same-entry'], env: { keeps: 'all environment keys' }, reconnect: { enabled: false },
} });
const patch = () => [
  { id: 'bgs-xedit-mcp', disabled: true },
  row('bgs-kb-mcp', 'bgs-kb'),
  { id: 'bgs-mo2-mcp', disabled: true },
  { id: 'bgs-product-skills', config: { providerName: 'bgs-modding-superpowers' } },
  { insert: [row('bgs-xedit-mcp-r2', 'bgs-xedit2'), row('bgs-mo2-mcp-r2', 'bgs-mo22'), row('bgs-scene-mcp', 'bgs-scene')] },
];

test('renames r2 registrations but preserves transport, arguments, and explicit scene insertion', () => {
  const before = patch(), after = canonicalizeRows(before);
  assert.deepEqual(after[0], row('bgs-xedit-mcp', 'bgs-xedit'));
  assert.deepEqual(after[2], row('bgs-mo2-mcp', 'bgs-mo2'));
  assert.deepEqual(after[1], before[1]);
  assert.deepEqual(after[3], before[3]);
  assert.deepEqual(after[4], { insert: [before[4].insert[2]] });
  assert.match(before[4].insert[0].id, /-r2$/);
});

test('refuses an overlay with unexpectedly changed registration structure', () => {
  const wrong = patch(); wrong[0].config = { requireReview: true };
  assert.throws(() => canonicalizeRows(wrong), /Unexpected placeholder/);
  const duplicate = patch(); duplicate[4].insert[2] = duplicate[4].insert[1];
  assert.throws(() => canonicalizeRows(duplicate), /Scene must remain/);
});

test('strips known temporary name guidance, rejects an unrecognized rewrite', () => {
  const initial = 'DSH normally exposes `mcp__bgs-xedit__xedit_status`. Some running Hosts temporarily expose `mcp__bgs-xedit2__*` instead: use the prefix present in your tool list, with the same argument names. The normal prefix returns after a Host restart and the canonical registration is restored; do not restart the shared Host just to rename tools.';
  assert.equal(withoutTemporarySkillPrefix(initial), 'DSH exposes `mcp__bgs-xedit__xedit_status`.');
  assert.throws(() => withoutTemporarySkillPrefix('Use `mcp__bgs-mo22__*` temporarily.'), /Unrecognized temporary prefix/);
});
