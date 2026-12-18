"""Same-camera frame differences. Counts are intersections, not causal estimates."""
import json
from pathlib import Path
import re
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'bgs-scene' / 'scripts'))
from xedit_form_ids import file_slots, owner_slot


def references(files, rows):
    slots = file_slots(files)

    def stable(form):
        slot = owner_slot(form, slots)
        if slot not in slots:
            raise ValueError(f'No owner for runtime FormID {form}')
        return slots[slot].casefold() + ':' + form[len(slot):]

    result = {}
    for row in rows:
        if row.get('signature', 'REFR') != 'REFR':
            continue
        form = row['formId'].upper().removeprefix('0X').zfill(8)
        base = row.get('base') or {}
        base_form = base.get('formId')
        entry = {'form': form, 'source': row.get('sourceFile'),
                 'base': stable(base_form.upper().zfill(8)) if base_form and int(base_form,16) else None,
                 'model': base.get('modelLogical') or base.get('model'),
                 'position': row.get('position'), 'rotation': row.get('rotation'),
                 'scale': row.get('scale', 1), 'deleted': bool(row.get('deleted')),
                 'disabled': bool(row.get('initiallyDisabled'))}
        key = stable(form)
        if result.setdefault(key, entry) != entry:
            raise ValueError(f'Conflicting winning rows for {key}')
    return result


def decode_ids(first, check, count):
    """A second draw flips each channel's high bit. Untagged scenery fails this check."""
    if first.shape != check.shape or first.ndim != 3 or first.shape[2] != 3:
        raise ValueError('draw map resolution mismatch')
    parts = (first.astype(np.int32) - 59) // 3
    other = (check.astype(np.int32) - 59) // 3
    labels = parts[:,:,0] + (parts[:,:,1] << 6) + (parts[:,:,2] << 12)
    paired = np.all((parts >= 0) & (parts < 64) & ((parts ^ other) == 32), axis=-1)
    return np.where(paired & (labels <= count), labels, 0)


def read_frame(folder, refs, assets):
    def rgb(name):
        with Image.open(folder / name) as image:
            return np.asarray(image.convert('RGB'))
    pixels = rgb('colour.png')
    rows = json.loads((folder / 'draws.json').read_text(encoding='utf-8'))
    ids = decode_ids(rgb('ids.png'), rgb('check.png'), len(rows))
    if ids.shape != pixels.shape[:2]:
        raise ValueError('colour and draw resolution mismatch')
    by_form = {}
    for key, record in refs.items():
        form = record['form']
        for alias in {form, form[-6:]}:
            by_form[alias] = None if alias in by_form else key
    draws = {}
    for index, (instance, paths) in enumerate(rows, start=1):
        match = re.fullmatch(r'refr-([0-9a-f]{6}|[0-9a-f]{8})', instance, flags=re.I)
        key = by_form.get(match[1].upper()) if match else None
        logical = []
        for path, digest in paths:
            path = path.replace('\\', '/').lower()
            if path in assets and assets[path].get('sha256') != digest:
                raise ValueError(f'Different source bytes for {path}')
            assets.setdefault(path, {'sha256': digest})
            logical.append(path)
        draws[index] = key, logical
    return {'pixels': pixels, 'ids': ids, 'refs': refs, 'draws': draws, 'assets': assets}


def _delta(a, b):
    if a is None or a.get('deleted'):
        return 'added' if b is not None and not b.get('deleted') else None
    if b is None or b.get('deleted'):
        return 'removed'
    if a.get('disabled') != b.get('disabled'):
        return 'disabled' if b.get('disabled') else 'enabled'
    if any(a.get(key) != b.get(key) for key in ('position', 'rotation', 'scale')):
        return 'moved'
    if a.get('base') != b.get('base') or a.get('model') != b.get('model'):
        return 'replaced'
    return None


def compare(off, on, mod, threshold=8):
    a, b = off['pixels'], on['pixels']
    if a.shape != b.shape:
        raise ValueError('resolution mismatch between captures')
    if not 0 <= threshold < 255:
        raise ValueError('threshold must be 0..254')
    change = np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=-1)
    mask = change > threshold
    # Pixel groups disjointly partition the changed screen. A moved object's
    # before/after silhouettes can overlap, as can a model and its materials.
    pairs, counts = np.unique(np.stack([off['ids'][mask], on['ids'][mask]], axis=1),
                              axis=0, return_counts=True)
    records, assets = {}, {}
    for key in off['refs'].keys() | on['refs'].keys():
        before, after = off['refs'].get(key), on['refs'].get(key)
        kind = _delta(before, after)
        if kind:
            records[key] = dict(record=key, change=kind, before=before, after=after, pixels=0)
    for path, after in on['assets'].items():
        before = off['assets'].get(path)
        if after.get('mod') != mod or before == after:
            continue
        if before and before.get('sha256') and before['sha256'] == after.get('sha256'):
            continue
        assets[path] = dict(path=path, before=before, after=after, pixels=0)
    attributed = 0
    for (left, right), n in zip(pairs, counts):
        old, old_paths = off['draws'].get(left, (None, []))
        new, new_paths = on['draws'].get(right, (None, []))
        hit_refs = {old, new} & records.keys()
        hit_assets = (set(old_paths) | set(new_paths)) & assets.keys()
        if hit_refs or hit_assets:
            attributed += int(n)
        for key in hit_refs:
            records[key]['pixels'] += int(n)
        for path in hit_assets:
            assets[path]['pixels'] += int(n)
    rank = lambda rows, key: sorted(rows.values(), key=lambda r: (-r['pixels'], r[key]))
    peak = np.where(mask, change, 0)
    heat = np.stack([np.minimum(peak * 5, 255), np.clip((peak-51)*2, 0, 255),
                     np.clip((peak-179)*3, 0, 255)], axis=2).astype('uint8')
    changed = int(mask.sum())
    report = dict(mod=mod, threshold=threshold, changed_pixels=changed, total_pixels=mask.size,
                  attributed_pixels=attributed, unattributed_pixels=changed-attributed,
                  draw_pixels=[int(np.count_nonzero(side['ids'])) for side in (off,on)],
                  records=rank(records, 'record'), assets=rank(assets, 'path'))
    return report, heat
