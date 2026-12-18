import assert from 'node:assert/strict';
import { test } from 'node:test';
import { problems } from '../../scripts/verify-public-hygiene.mjs';

const path = (drive, ...parts) => [drive + ':', ...parts].join('\\');

test('public guard rejects host paths, usernames, escaped literals and live session IDs', () => {
  for (const value of [
    path('F', 'private downloads', 'out'), path('D', 'RE', '.dsh'), path('J', ''),
    path('C', 'Users', 'private-name', 'file').replaceAll('\\', '\\\\'),
    '/' + 'home' + '/private-name/file', 'user' + 'name=' + 'Administrator',
    'ses_' + '9f'.repeat(15), 'xs_' + 'c1'.repeat(4), 'sc_' + '19'.repeat(8),
    'ghp_' + 'x'.repeat(36),
  ]) assert.ok(problems('docs/setup.md', value).length > 0);
  assert.ok(problems('tests/fixture.ts', path('K', 'personal-layout', 'file')).length > 0);
  assert.ok(problems('src/test.ts', 'C:/games/Example ' + path('D', 'private-dir')).length > 0);
});

test('the check permits placeholders and narrowly scoped synthetic IDs', () => {
  assert.deepEqual(problems('docs/setup.md', '<MO2_ROOT>/mods/<name>'), []);
  assert.deepEqual(problems('docs/setup.md', 'https://example.org/users/{id}/info'), []);
  assert.deepEqual(problems('tests/mock.ts', 'xs_' + 'abcd1234'), []);
  assert.ok(problems('docs/setup.md', 'xs_' + 'abcd1234').length > 0);
});
