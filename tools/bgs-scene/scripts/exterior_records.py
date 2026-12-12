"""Live exterior edits. Only the selected winning REFRs are re-exported.

The renderer owns the last applied version of each full load-order ID. Its
ordinary near cells may come from stale prefetched packages; a late mount is
never a reason to replace explicit edits or un-delete a record.
"""
import math
import re
import shutil
from contextlib import nullcontext

import bgs_scene_worker as W


MAX_RECORDS = 16


def _selectors(records):
    if not isinstance(records, list) or not 1 <= len(records) <= MAX_RECORDS:
        raise ValueError(f'Expected 1..{MAX_RECORDS} FILE:FORMID records')
    result = {}
    for key in records:
        match = re.fullmatch(r'([^:/\\\x00-\x1f]+\.(?:esm|esp|esl)):(?:0x)?([0-9a-f]{1,8})', key, re.I) if isinstance(key, str) else None
        if not match:
            raise ValueError('Expected FILE:FORMID for every record')
        form = match[2].upper().zfill(8)
        if form in result:
            raise ValueError('Duplicate load-order FormID: '+form)
        result[form] = match[1]
    return result


def _cell_roster(pipe, cell):
    rows = {}
    offset = 0
    while True:
        result = W._xedit_call(pipe, 'cell.references', dict(file=cell['file'], formId=cell['formId'],
            winning=True, offset=offset, limit=1000, maxRefs=100000), 'updated exterior CELL')
        page = result.get('references')
        if not isinstance(page, list) or result.get('collectionTruncated') or (not page and result.get('hasMore')):
            raise ValueError('Cannot apply from an incomplete cell roster')
        rows.update((str(r['formId']).upper().zfill(8),r) for r in page)
        if not result.get('hasMore'):
            return rows
        offset += len(page)
        if offset >= 100000:
            raise ValueError('Updated cell roster exceeded the native limit')


def read_edits(pipe, args, records):
    import exterior_job_build as B
    unit = 100 if args.game == 'starfield' else 4096
    updates, rosters = [], {}
    for form, file in _selectors(records).items():
        requested = dict(file=file, formId=form)
        winner = W._xedit_call(pipe, 'records.winning_override', requested, 'stream REFR')
        loc, obj = winner['locator'], winner['object']
        if obj.get('signature') != 'REFR' or str(loc['formId']).upper() != form:
            raise ValueError('Only winning placed REFRs can be updated')
        readback = W._xedit_call(pipe, 'records.get', dict(file=loc['file'], formId=form, includeParents=True), 'REFR ancestry')
        parents = readback.get('relations', {}).get('parents', [])
        owners = {p['object']['signature']:p['locator'] for p in reversed(parents)}
        world = str(owners.get('WRLD', {}).get('formId', '')).upper()
        if 'CELL' not in owners or not world or world.zfill(8) != str(args.worldspace).upper().zfill(8):
            raise ValueError(f'{form} is not in the active exterior worldspace')
        cell = owners['CELL']
        edit = {'instance_id':W._resident_instance_id(form, full=True), 'source_file':loc['file'],
                'form_id':form, 'parent_cell':cell['formId']}
        updates.append(edit)
        if obj.get('isDeleted'):
            edit['action'] = 'deleted'
            continue
        key = cell['file'],cell['formId']
        if key not in rosters:
            rosters[key] = _cell_roster(pipe, cell)
        row = rosters[key].get(form)
        if not row or row.get('signature') != 'REFR' or str(row.get('sourceFile') or row.get('file')).casefold() != loc['file'].casefold():
            raise ValueError(f'{form} does not match the live winning cell roster')
        if row.get('deleted') or row.get('initiallyDisabled'):
            edit['action'] = 'deleted' if row.get('deleted') else 'disabled'
            continue
        if not all(axis in (row.get('position') or {}) for axis in 'xyz'):
            raise ValueError(f'{form} does not have a position')
        placed = B.roster_row(row)
        x,y,z = placed['translation']
        if not all(math.isfinite(v) for v in (x,y,z)):
            raise ValueError(f'{form} has nonfinite coordinates')
        edit.update(action='upsert', cell=f'{math.floor(x/unit)},{math.floor(y/unit)}',
                    placement=placed, translation=placed['translation'])
    return updates


def _export_item(builder, area, row, starfield):
    import exterior_job_build as B
    models, instances, _, _ = W.build_cell_scene([row['placement']], full_form_ids=True, water_deferred=[])
    if len(instances) != 1:
        raise ValueError('Edited record has no supported near-object model: '+row['form_id'])
    area.mkdir()
    args = builder.args
    if starfield:
        xy = tuple(map(int, row['cell'].split(',')))
        builder.freeze_members(models)
        pin, _, carry = B.export_starfield_batch(args, area, builder.work/'assets', builder.freeze_members,
            builder.unavailable, models, instances, 'edit', xy+xy, scan=True)
        if carry:
            raise ValueError('Edited model exceeds the native asset budget')
    else:
        with builder.input_lock:
            builder.freeze(models)
            builder.extend_mirror(models)
            aliases = dict(builder.aliases)
        roster, manifest, work = area/'refr-list.txt',area/'source.json',area/'work'
        work.mkdir()
        W.write_cell_refr_list(roster, instances, aliases, 'radians')
        W.write_new_json(manifest, {'schema':W.SCHEMA_VIEW_MANIFEST,'game':args.game,
            'xedit':{'pid':args.xedit_pid,'files':[row['source_file']]},'record':row['form_id']})
        timings = dict(exporter_ms=0., exporter_calls=0, dependency_freeze_ms=0., dependency_files=0, mirror_ms=0.)
        scene = builder.export(area, work, roster, manifest, timings)
        if not scene:
            raise ValueError('Edited model was skipped by the exporter: '+row['form_id'])
        pin = B.pin(scene)
    package = W.read_json(pin['path'], cap=W.MAX_SCENE_JSON)
    if {r['instance_id'] for r in package['draws']} != {row['instance_id']}:
        raise ValueError('Edited package did not retain exactly the requested REFR')
    return pin


def apply_records(live, builder, records, seq, *, starfield):
    """Main control thread; serialize xEdit/freeze and SF mailbox access with their existing owners."""
    import xedit_pipe
    with builder.sources_lock if starfield else builder.input_lock:
        with xedit_pipe.XeditPipe(builder.args.xedit_pid) as pipe:
            edits = read_edits(pipe, builder.args, records)
    root = builder.work if starfield else builder.directory
    area = root/'record-edits'/str(seq)
    area.mkdir(parents=True)
    offered = False
    try:
        for i,row in enumerate(edits):
            if row['action']=='upsert':
                row['package'] = _export_item(builder, area/str(i), row, starfield)
                del row['placement']
        with live.lock if starfield else nullcontext():
            offered = True
            ack = live.renderer.request(op='apply-records', edits=edits)
        if ack.get('accepted') != [e['instance_id'] for e in edits] or ack.get('package_sha256') != [e['package']['sha256'] for e in edits if 'package' in e]:
            raise RuntimeError('Renderer did not acknowledge the complete ordered record update')
        offered = False
        return {k:v for k,v in ack.items() if k not in ('seq','ok')}
    finally:
        # On a transport error the renderer might still be reading: keep the
        # per-sequence package until the owning session closes, never retry.
        if not offered:
            shutil.rmtree(area)
