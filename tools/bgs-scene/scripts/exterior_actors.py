"""Static authored ACHR preview shared by finite and streaming native exteriors."""
from pathlib import Path
import re
import shutil
import time

import bgs_scene_worker as W
from tes5_actor_preview import ActorGraph, mark_exported


def resolve(pipe, game, references):
    if not references or game not in ('skyrim-ng', 'skyrim-se-classic', 'fallout4'):
        return [], []
    files = W._xedit_call(pipe, 'files.list', {}, 'exterior actor files')['files']
    owner = lambda form: W._file_for_form_id(files, form, game)
    graph = ActorGraph(pipe, owner)
    active = {}
    for ref in references:
        if ref.get('deleted') or ref.get('initiallyDisabled'):
            continue
        # Adjacent cells can both report the same persistent reference. Keep
        # its anchor grid, never one copy per source group.
        parent = ref.get('xesp') or {}
        if parent.get('formId'):
            try:
                flags = graph.element(parent['formId'], 'Record Header\\Record Flags') or ''
                disabled = 'Initially Disabled' in flags.split(', ')
                if disabled != bool(parent.get('oppositeOfParent')):
                    continue
            except (ValueError, W.WorkerError):
                continue
        active[ref['formId']] = ref
    if game == 'skyrim-se-classic':
        import tes5_actor_preview
        return tes5_actor_preview.expand(pipe, owner, active.values())
    return W.interior_actors(pipe, files, game, active.values())


def lod_parent(pipe, file, worldspace, default):
    """A child world can share its parent's BTRs but not its LAND or actors."""
    reply = pipe.call('elements.children', {'file': file, 'formId': worldspace, 'path': 'WNAM', 'limit': 8})
    fields = {r['object']['name'].split(' - ')[0]: r['object'].get('value', '')
              for r in (reply.get('result') or {}).get('children', [])}
    if 'Use LOD Data' in fields.get('PNAM', '').split(', '):
        name = fields.get('WNAM', '').split(' ', 1)[0].lower()
        if re.fullmatch(r'[a-z0-9_-]+', name):
            return name
    return default


def freeze_aliases(index, root, paths, freeze):
    # FaceGeom can embed Data/Textures or omit the shipped diffuse suffix.
    # Never replace a member already in use by another cell.
    import os
    aliases = {}
    for path in paths:
        if not (root/path).is_file():
            member = next((p for p in index._member_aliases(path) if p in index.found), None)
            if member and member != path:
                aliases[path] = member
    if aliases:
        freeze(set(aliases.values()))
    for path, member in aliases.items():
        if (root/member).is_file() and not (root/path).exists():
            (root/path).parent.mkdir(parents=True, exist_ok=True)
            os.link(root/member, root/path)


def export(args, out, rows, actors, freeze, *, cancelled=None):
    """Keep actor geometry separate: never change a static package or its cache.

    Use the same placement matrices, appearance rows and convergence policy as
    the interior. `freeze` owns stock vs MO2 resolution and returns the root.
    A missing optional actor cannot discard the static contents of a cell.
    """
    if not rows:
        return []
    import exterior_job_build as build
    import subprocess
    models, instances, _, _ = W.build_cell_scene(rows, full_form_ids=True)
    if not instances:
        return []
    faces = {p['model']: a['appearance'] for a in actors if a.get('appearance')
             for p in a['parts'] if p['part'] == 'facegen'}
    poses = {}
    if faces or args.game.startswith('skyrim'):
        supports = W._exporter_payload(args.exporter, ['--help'], timeout=15).get('data') or {}
        if supports.get('fo4_idle_v1' if args.game=='fallout4' else 'tes5_idle_v1'):
            import fo4_idle_pose
            poses = fo4_idle_pose.prepare(actors, freeze, game=args.game)
        if faces and not supports.get('fo4_facegen_v1'):
            faces.clear()
            for actor in actors:
                actor['appearance_degraded'] = 'exporter_no_fo4_facegen_v1'
    root = freeze(models)
    pins, draws = [], []
    for i, batch in enumerate(build.partition_classic_placements(instances)):
        work = Path(out) / f'actors-{i:02}'
        work.mkdir()
        placement = work/'actor-matrices.txt'
        subset = {item['logical']: models[item['logical']] for item in batch}
        W.write_place_matrix_file(placement, subset, batch, faces=faces, poses=poses)
        source = work/'source.json'
        W.write_new_json(source, dict(game=args.game, worldspace=args.worldspace, actors=actors))
        argv = ['export-scene-package', '--game', args.game, '--root', str(root),
                '--work-root', str(work), '--dataset-id', 'exterior-actors', '--revision', '1',
                '--source-manifest', str(source), '--place-matrix-file', str(placement),
                '--max-scene-models', '512', '--max-scene-instances', '4096', '--max-scene-draws', '8192', '--json']
        selected = None

        def emit():
            nonlocal selected
            if cancelled and cancelled.is_set():
                raise RuntimeError('session closed')
            candidate = work/('retry' if selected == work/'package' else 'package')
            if candidate.exists():
                shutil.rmtree(candidate)
            result = W._exporter_payload(args.exporter, [*argv, '--out', str(candidate)], timeout=90)
            if result.get('ok'):
                selected = candidate
            return result

        try:
            payload, skipped, _ = W.materialize_until_complete(
                emit, root, freeze, attempts=24, deadline=time.monotonic()+240)
        except (W.WorkerError, subprocess.TimeoutExpired) as exc:
            # Record the optional package failure rather than losing an entire
            # populated cell to unsupported or missing actor content.
            for actor in actors:
                if any(p['model'] in subset for p in actor['parts']):
                    actor['degraded'] = str(exc)[:256]
            continue
        if poses:
            fo4_idle_pose.mark_partial(actors, (payload.get('data') or {}).get('accepted_approximations', []))
        if skipped:
            for actor in actors:
                for part in actor['parts']:
                    reason = next((line for line in skipped if part['model'] in line), None)
                    if reason:
                        part['skip'] = reason[:256]
        if selected:
            scene = selected/'scene.json'
            draws.extend(W.read_json(scene)['draws'])
            pins.append(build.pin(scene))
            stale = work/('package' if selected == work/'retry' else 'retry')
            if stale.exists():
                shutil.rmtree(stale)
    mark_exported(actors, {'draws': draws})
    return pins
