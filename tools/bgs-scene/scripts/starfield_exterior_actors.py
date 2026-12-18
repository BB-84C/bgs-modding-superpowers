"""Starfield ACHR parts are separate from static REFRs and their cache keys."""
from pathlib import Path


def in_grid(references, grid):
    result = {}
    x0,y0,x1,y1 = grid
    for ref in references:
        if (ref.get('signature')!='ACHR' or ref.get('deleted') or ref.get('initiallyDisabled')
                or (ref.get('base') or {}).get('signature')!='NPC_'):
            continue
        pos = ref.get('position') or {}
        try:
            x,y,z = (float(pos[k]) for k in 'xyz')
        except (KeyError,ValueError,TypeError):
            continue
        if 100*x0<=x<100*(x1+1) and 100*y0<=y<100*(y1+1) and abs(z)<=5000:
            result[ref['formId'].upper()] = ref
    return list(result.values())


def resolve(pipe, references, grid, owner):
    selected = in_grid(references,grid)
    if not selected:
        return [], []
    import starfield_actor_preview
    return starfield_actor_preview.expand(pipe,owner,selected)


def export(args, area, root, freeze, unavailable, grid, actors, offset, consumer=None):
    rows, roster = actors
    if not rows:
        return [], []
    import bgs_scene_worker as W
    import exterior_job_build as B
    import starfield_actor_preview as preview
    import starfield_idle_pose as idle
    models, instances, _, _ = W.build_cell_scene(rows,full_form_ids=True)
    rigs = preview.rig_map(roster)
    freeze([*models,*sorted(set(rigs.values()))])
    def source(paths):
        freeze(paths)
        return root
    poses = idle.prepare(roster,source) if b'starfield_idle_v1' in args.exporter.read_bytes() else {}
    admitted = set()
    def produce(batch,label):
        label = 'package-%03d%s' % (offset+int(label.split('-')[1]), label[11:])
        pin, info, carry = B.export_starfield_batch(args,area,root,freeze,unavailable,models,batch,label,grid,
                                                    rigs=rigs,sf_idle=poses)
        admitted.update(d['instance_id'] for d in W.read_json(Path(pin['path']))['draws'])
        info['actor_package'] = True
        return pin, info, carry
    # Preserve the producer's publication/ACK protocol. Never swallow a
    # renderer rejection: only optional actor preparation may degrade.
    result = B.export_starfield_chains(B.partition_starfield_placements(instances),produce,
                                       workers=1,consumer=consumer)
    for actor in roster:
        for part in actor['parts']:
            part['exported'] = part['instance_id'] in admitted
    return result
