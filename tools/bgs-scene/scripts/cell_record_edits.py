"""Refresh selected winning interior REFRs in an existing Godot session."""
from pathlib import Path
import shutil
from types import SimpleNamespace

import bgs_scene_worker as W
from exterior_records import read_edits
import xedit_pipe


def source(args, cell, root, cache, rows):
    # A room may use legacy short instance IDs. Never infer a base-room ID for
    # a newly-created REFR with the same low 24 bits in a different plugin.
    return dict(cell={k:cell[k] for k in ('file','formId')}, root=str(root),
                exporter=str(args.exporter), cdb=str(args.cdb or ''), game=args.game,
                archive=str(args.bgs_archive or ''), archives=[str(p) for p in args.asset_archive or ()],
                profile=args.asset_source, cache=str(cache),
                originals={r['refr']:dict(id=W._resident_instance_id(r['refr']),base=r['base'],model=r['model'])
                           for r in rows if r.get('model')})


def export_one(ctx, area, entry):
    """The frozen mirror is session-private. Never overwrite a linked hit."""
    root = Path(ctx['root'])
    models, instances, _, _ = W.build_cell_scene([entry['placement']],full_form_ids=True)
    W.require(len(instances)==1, 'edit_model', 'The selected reference has no renderable NIF')
    # The logical member is ultimately written to a line-based manifest.
    # Apply the same path policy as the native dependency scan.
    W.require(set(models) == W._missing_assets({'data':{'missing_assets':list(models)}},[]),
              'edit_model','Unsafe model path in the winning record')
    index = None
    def freeze(paths):
        nonlocal index
        missing = [p for p in paths if not (root/p).is_file()]
        if not missing:
            return
        if ctx['archives']:
            if index is None:
                import scene_asset_freeze
                index = scene_asset_freeze.ArchiveIndex(ctx['archive'], ctx['archives'])
            index.ensure(root,missing)
        elif ctx['profile']:
            W.materialize_mo2_paths(ctx['profile'],missing,root,cache_dir=Path(ctx['cache'])/'dependency-index')
    freeze(models)
    area.mkdir()
    manifest, matrix = area/'source.json', area/'place.txt'
    W.write_new_json(manifest,dict(schema=W.SCHEMA_VIEW_MANIFEST,game=ctx['game'],cell=ctx['cell'],record=entry['form_id']))
    W.write_place_matrix_file(matrix,models,instances)
    argv=['export-scene-package','--game',ctx['game'],'--root',str(root),'--work-root',str(area),
          '--dataset-id','resident-edit','--revision','1','--source-manifest',str(manifest),
          '--place-matrix-file',str(matrix),'--json']
    if ctx['cdb']:
        argv.extend(['--cdb',ctx['cdb']])
    # Reuse the cell exporter's scan and alias-aware convergence, without
    # placing a new cache entry for each ephemeral transform or plugin.
    exporter = Path(ctx['exporter'])
    scans = 0
    def scan():
        nonlocal scans
        scans += 1
        report = area/f'scan-{scans}.json'
        reply = W._exporter_payload(exporter,argv+['--collect-missing',str(report)],timeout=60)
        return W._checked_missing_report(reply,W.read_json(report) if report.is_file() else None)
    if b'--collect-missing' in exporter.read_bytes():
        W.materialize_until_complete(scan,root,freeze,attempts=12)
    W._run_exporter(exporter,argv+['--out',str(area/'package')])
    scene = area/'package/scene.json'
    doc = W.read_json(scene,cap=W.MAX_SCENE_JSON)
    W.require({d['instance_id'] for d in doc['draws']}=={entry['instance_id']},
              'edit_model','Single-record export did not draw the requested REFR')
    return W.pin(scene)


def unchanged_model(row, ctx, original_ids, overlays):
    original = ctx['originals'].get(row['form_id'])
    return bool(row['action']=='upsert' and original and original['id'] in original_ids
                and row['form_id'] not in overlays and original['base']==row['placement']['base']
                and W._logical_nif(original['model'])==W._logical_nif(row['placement']['model']))


def apply(args, layout, control):
    ctx = control.get('room_source')
    W.require(ctx and args.xedit_pid, 'edit_source','Expected a live xEdit interior CELL')
    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        rows = read_edits(pipe, SimpleNamespace(game=ctx['game'],cell=ctx['cell']), args.record)
    revision = control['state_revision']
    original_ids = set(control.get('instances',()))
    overlays = control.get('record_overlays',{})
    # Absolute placement-only work remains free of asset or shader churn.
    if all(unchanged_model(row,ctx,original_ids,overlays) for row in rows):
        moves = {ctx['originals'][row['form_id']]['id']:W.package_placement_matrix(
                     row['translation'],row['placement']['angles'],row['placement']['scale']) for row in rows}
        response = W.exchange(control,layout,'state.apply',dict(expected_state_revision=revision,
                            compact=True,placements=moves),args.timeout)
        return dict(ok=True,status='applied',pid=control['pid'],sequence=response['sequence'],
                    state_revision=response['state_revision'],updates=[dict(instance_id=instance,
                        record=dict(file=row['source_file'],formId=row['form_id']), action='placement',
                        placement=moves[instance]) for instance,row in zip(moves,rows)])
    area = layout['session_dir']/'record-edits'/str(control['next_sequence'])
    area.mkdir(parents=True)
    offered = False
    try:
        edits, updates = [], []
        for i,row in enumerate(rows):
            form = row['form_id']
            original = ctx['originals'].get(form)
            edit = dict(id=row['instance_id'],action=row['action'],original=original['id'] if original else '')
            update = dict(instance_id=row['instance_id'],record=dict(file=row['source_file'],formId=form),action=row['action'])
            if row['action']=='upsert':
                edit['package'] = export_one(ctx,area/str(i),row)
                update.update(base=row['placement']['base'],model=row['placement']['model'],translation=row['translation'],
                              sha256=edit['package']['sha256'])
            edits.append(edit)
            updates.append(update)
        offered = True
        response = W.exchange(control,layout,'state.apply',dict(expected_state_revision=revision,compact=True,records=edits),args.timeout)
        ack = response['result']['records']
        W.require([a['id'] for a in ack]==[e['id'] for e in edits] and
                  all((a['draws']>0 if e['action']=='upsert' else a['draws']==0) for a,e in zip(ack,edits)) and
                  [a['sha256'] for a in ack]==[e.get('package',{}).get('sha256','') for e in edits],
                  'edit_ack','The renderer did not adopt the exact edit package set')
        offered = False
        for update, receipt in zip(updates,ack):
            update['draws'] = receipt['draws']
            overlays[update['record']['formId']] = update
        control['record_overlays'] = overlays
        W.save_control(layout,control)
        return dict(ok=True,status='applied',sequence=response['sequence'],state_revision=response['state_revision'],
                    pid=control['pid'], updates=updates,live_records=response['result'].get('live_records'))
    finally:
        if not offered:
            shutil.rmtree(area)
