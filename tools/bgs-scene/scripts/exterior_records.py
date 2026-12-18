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
        active_cell = getattr(args, 'cell', None)
        if active_cell:
            parent = owners.get('CELL', {})
            if world or str(parent.get('formId', '')).upper() != active_cell['formId']:
                raise ValueError(f'{form} is not in the active interior CELL')
            # Ask the original CELL for its winning roster, not the patch parent.
            cell = active_cell
        else:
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
        scene, _ = builder.export(area, work, roster, manifest, timings)
        if not scene:
            raise ValueError('Edited model was skipped by the exporter: '+row['form_id'])
        pin = B.pin(scene)
    package = W.read_json(pin['path'], cap=W.MAX_SCENE_JSON)
    if {r['instance_id'] for r in package['draws']} != {row['instance_id']}:
        raise ValueError('Edited package did not retain exactly the requested REFR')
    return pin


def _land_targets(live, records, affected):
    """Match locator hints to already mounted LANDs. Never accept mesh data or file paths."""
    with live.cache.cv:
        mounted = {c:live.cache.ready[c] for c in live.mounted if live.cache.ready[c].get('land_id')}
    if affected is None:
        by_form = {row['land_id'].upper():c for c,row in mounted.items()}
        requested = _selectors(records)
        if not requested.keys() & by_form.keys():
            return {}
        if requested.keys() - by_form.keys():
            raise ValueError('Apply mounted LANDs separately from REFRs')
        affected = [dict(grid=list(by_form[f]), land=f, sourceFile=file,
                         cell=mounted[by_form[f]]['cell_id']) for f,file in requested.items()]
    elif records is not None:
        raise ValueError('Use either affected or records, not both')
    if not isinstance(affected, list) or not 1 <= len(affected) <= MAX_RECORDS:
        raise ValueError('Expected 1..16 affected LAND locators')
    targets = {}
    for hint in affected:
        if not isinstance(hint,dict) or hint.keys() - {'grid','land','cell','sourceFile','previousSourceFile'}:
            raise ValueError('Expected terrain write affected[] entries, not raw terrain data')
        grid = hint.get('grid')
        if not isinstance(grid,list) or len(grid)!=2 or not all(type(v) is int and -32768<=v<=32767 for v in grid):
            raise ValueError('Expected integer LAND grid')
        c = tuple(grid)
        row = mounted.get(c)
        land, cell, source = (hint.get(k) for k in ('land','cell','sourceFile'))
        if not row or not all(isinstance(v,str) for v in (land,cell,source)) or not source \
                or land.upper() != row['land_id'].upper() or cell.upper() != row['cell_id'].upper():
            raise ValueError(f'LAND/CELL is not mounted at {c}')
        _selectors([source+':'+land])
        expected = land.upper(),cell.upper(),source.casefold()
        if c in targets and targets[c] != expected:
            raise ValueError('Conflicting LAND revisions for the same grid')
        targets[c] = expected
    return targets


def _apply_land(live, builder, targets, seq):
    """Refresh LAND only. Keep the old pins until Godot acknowledges the new pair for every cell."""
    import xedit_pipe
    args = builder.args
    area = builder.directory/'land-edits'/str(seq)
    area.mkdir(parents=True)
    offered = False
    updates = {}
    try:
        with builder.input_lock, xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
            for c, expected in targets.items():
                query = dict(file=args.file,formId=args.worldspace,gridMin=list(c),gridMax=list(c),
                             includeHeight=True,includeGrass=True,winning=True,maxCells=1)
                doc = W._xedit_call(pipe,'terrain.land_layers',query,'edited LAND')
                cells = doc.get('cells') or []
                if len(cells)!=1 or doc.get('truncated') or tuple(cells[0].get('grid',[]))!=c or \
                        str(doc.get('worldspace',{}).get('formId','')).upper()!=args.worldspace.upper().zfill(8):
                    raise ValueError(f'No winning LAND in the active worldspace at {c}')
                row = cells[0]
                loc = row.get('locator') or {}
                current = (str(loc.get('formId','')).upper(),str(row.get('cell',{}).get('formId','')).upper(),
                           str(loc.get('file','')).casefold())
                if current != expected:
                    raise ValueError(f'Stale LAND winner at {c}')
                rows = (row.get('height') or {}).get('rows')
                if not isinstance(rows,list) or len(rows)!=33 or any(not isinstance(r,list) or len(r)!=33 for r in rows):
                    raise ValueError(f'Incomplete LAND height grid at {c}')
                out = area/f'{c[0]},{c[1]}'
                out.mkdir()
                updates[c] = builder.pin_land(out, doc, builder.land_table(pipe, doc))
        terrain = {f'{x},{y}':v for (x,y),v in updates.items()}
        pins = {k:[v['land']['sha256'],v['terrain_pages']['sha256']] for k,v in terrain.items()}
        offered = True
        ack = live.renderer.request(op='apply-land', terrain=terrain)
        if ack.get('land_pins') != pins or set(ack.get('land',{}).get('applied',[])) != terrain.keys():
            raise RuntimeError('Renderer did not acknowledge the complete LAND update')
        # Publish only the two terrain pins to the re-entry cache. No REFR/actor
        # package is re-exported or dropped, including hidden prefetched cells.
        with live.cache.cv:
            for c, update in updates.items():
                old = live.cache.ready[c]
                live.cache.ready[c] = {**old, **update, 'land_revision':seq}
                if 'land_revision' in old:
                    stale = builder.directory/'land-edits'/str(old['land_revision'])/f'{c[0]},{c[1]}'
                    shutil.rmtree(stale,ignore_errors=True)
        return {k:v for k,v in ack.items() if k not in ('seq','ok')}
    finally:
        if not offered:
            shutil.rmtree(area,ignore_errors=True)


def apply_records(live, builder, records, seq, *, starfield, affected=None, allow_land=False):
    """Main control thread; serialize xEdit/freeze and SF mailbox access with their existing owners."""
    import xedit_pipe
    if allow_land and not starfield and not builder.args.asset_source:
        targets = _land_targets(live, records, affected)
        if targets:
            return _apply_land(live, builder, targets, seq)
    elif affected is not None:
        raise ValueError('LAND updates require a classic Stock owned-edit session')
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
