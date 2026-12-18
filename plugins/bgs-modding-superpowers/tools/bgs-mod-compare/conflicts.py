"""Rank observed multi-provider assets and preview one managed priority change."""
from collections import Counter
import hashlib
from pathlib import Path

import numpy as np

from managed import _mutate


def visible(frame):
    counts = Counter()
    for label, pixels in enumerate(np.bincount(frame['ids'].ravel())):
        if label and pixels:
            for path in set(frame['draws'][label][1]):
                counts[path] += int(pixels)
    ranked = []
    for path, pixels in counts.items():
        providers = frame['providers'].get(path, [])
        if len(providers) < 2:
            continue
        first, second = providers[:2]
        previewable = (first['kind'] == second['kind'] == 'loose' and
                       first['mod'] != second['mod'] and
                       all(p['mod'] and p['mod'] != '<game data>' for p in (first,second)))
        ranked.append(dict(path=path, pixels=pixels, winner=first, losers=providers[1:],
                           previewable=previewable, runner_up=second['mod'],
                           sha256=frame['assets'][path]['sha256']))
    return sorted(ranked, key=lambda row: (-row['pixels'],row['path']))


def choose(rows, requested):
    key = requested.replace('\\','/').lower().removeprefix('data/')
    row = next((r for r in rows if r['path'] == key), None)
    if not row:
        raise ValueError('Target is not visible or not a conflict: ' + requested)
    if not row['previewable']:
        raise ValueError('Left-pane mod order alone cannot promote an archive, base Data or same-mod provider')
    return row


def verify_move(before, after, promoted, winner):
    # On disk top wins; use the effective mod list, not the line number of a
    # comment. Require the smallest possible move across the winning provider.
    expected = [line for line in before if line and not line.startswith('#')]
    candidate = '+' + promoted
    anchor = '+' + winner
    if expected.count(candidate) != 1 or expected.count(anchor) != 1:
        raise RuntimeError('Unknown or disabled mod in priority request')
    expected.remove(candidate)
    expected.insert(expected.index(anchor), candidate)
    if [line for line in after if line and not line.startswith('#')] != expected:
        raise RuntimeError('Unexpected clone mod order change; refusing to attribute the result')


async def preview(mo, folder, current, target, shot):
    conflict = choose(visible(current), target)
    winner, second = conflict['winner']['mod'], conflict['runner_up']
    modlist = folder/'modlist.txt'
    def order():
        return modlist.read_text(encoding='utf-8-sig').splitlines()
    before = order()
    mods = (await mo('mo2_modlist',profile=folder.name))['mods']
    priorities = {row['name']:row['priority'] for row in mods if row['enabled'] and not row.get('is_separator')}
    if second not in priorities or winner not in priorities or priorities[second] >= priorities[winner]:
        raise RuntimeError('No consistent MO2 left-pane order for this pair')
    # Removing the lower-priority entry shifts the anchor down by one. Taking
    # the anchor's original priority puts the second immediately above it.
    await _mutate(mo, 'mo2_send_mod_to', modlist, profile=folder.name, name=second,
                  target_mode='raw_priority', target_priority=priorities[winner])
    verify_move(before, order(), second, winner)
    resolved = await mo('mo2_assets_resolve', profile=folder.name, include_archives=True,
                        virtual_paths=[conflict['path']])
    [row] = resolved['sources']
    if (row['logical'] != conflict['path'] or (row.get('winner') or {}).get('mod') != second or
            row['winner'].get('kind') != 'loose'):
        raise RuntimeError('MO2 did not confirm the second provider; not rendering an unrelated change')
    changed = await shot(folder, False)
    verify_move(before, order(), second, winner)
    if changed['assets'].get(conflict['path'],{}).get('mod') != second:
        raise RuntimeError('Rendered source did not use the second provider')
    # Re-read the resolver-confirmed loose bytes, not a filename supplied by
    # the caller. A stale export cache must not pass on the winner name alone.
    with Path(row['winner']['path']).open('rb') as source:
        expected = hashlib.file_digest(source, 'sha256').hexdigest()
    if changed['assets'][conflict['path']]['sha256'] != expected:
        raise RuntimeError('Rendered asset does not match the verified second provider bytes')
    if [f['fileName'] for f in current['files']] != [f['fileName'] for f in changed['files']]:
        raise RuntimeError('Plugin load order changed during left-pane comparison')
    return changed,conflict
