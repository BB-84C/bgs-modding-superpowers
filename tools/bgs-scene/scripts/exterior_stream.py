"""Resident native exterior: export cells in the background and mount a moving LAND window."""
import json
import math
import os
import queue
from pathlib import Path
import shutil
import subprocess
import sys
import threading
import time
from concurrent.futures import CancelledError

CELL_BU = 4096


def camera_cell(eye, cell_units=CELL_BU):
    return math.floor(eye[0] / cell_units), math.floor(-eye[2] / cell_units)


def window(center, size):
    if type(size) is not int or size < 1 or size > 9 or size % 2 == 0:
        raise ValueError('near-window size must be odd and in 1..9')
    x, y = center
    radius = size // 2
    return {(i, j) for i in range(x-radius, x+radius+1) for j in range(y-radius, y+radius+1)}


def starfield_frontier(center, size, step):
    """Only the entering edge of the projected window, not a second full window."""
    dx, dy = step
    if not (dx or dy):
        return []
    x, y = center
    if size == 1:
        return [(x + i*dx, y + i*dy) for i in (1, 2)]
    front = window((x+dx, y+dy), size) - window(center, size)
    return sorted(front, key=lambda cell: starfield_priority(cell, center, step))


def starfield_next_step(eye, look):
    """Which grid line does this ray meet first? Includes turns inside a cell."""
    crossing = []
    for p, v in ((eye[0], look[0]-eye[0]), (-eye[2], eye[2]-look[2])):
        edge = (math.floor(p/100) + int(v > 0))*100
        crossing.append(((edge-p)/v if v else math.inf, int(v>0)-int(v<0)))
    first = min(t for t,_ in crossing)
    return tuple(sign if t == first else 0 for t,sign in crossing)


def starfield_lookahead(center, size, step, bootstrap):
    # A complete next strip is more useful than speculative work up to four
    # cells away. Mount it hidden; only the normal window promotion shows it.
    return starfield_frontier(center, size, step)


def starfield_priority(cell, center, step, bootstrap=False):
    dx, dy = cell[0]-center[0], cell[1]-center[1]
    if not (dx or dy):
        return (0,)
    # Warm the route itself before rear corners, including on startup.
    if step != (0, 0):
        if (dx,dy) == step:
            return (1, 1)
        if (dx,dy) == (2*step[0],2*step[1]):
            return (1, 2)
    # Prefer the forward half at equal distance, with stable turn behaviour.
    return (3, dx*dx + dy*dy, -(dx*step[0]+dy*step[1]), abs(dy), cell)


class CellCache:
    """Two-way scheduling; bounded worlds evict outside their near/prefetch set."""
    def __init__(self, exporter, *, workers=1, cancel=None, allowed=None, directional=False):
        self.directional = directional
        self.step = (0, 0)
        self.bootstrap = False
        if workers not in (1, 2):
            raise ValueError('near export concurrency must be 1 or 2')
        self.exporter = exporter
        self.cancel = cancel
        self.allowed = allowed
        self.cv = threading.Condition()
        self.desired = set()
        self.prefetch = []
        self.ready = {}
        self.failed = {}
        self.history = []
        self.pending = set()
        self.cancellations = {}  # only resident Starfield work has a per-export handle
        self.peak_parallel = 0
        self.center = (0, 0)
        self.stopping = False
        self.workers = [threading.Thread(target=self._produce, name=f'exterior-cell-export-{i}', daemon=False)
                        for i in range(workers)]
        for worker in self.workers:
            worker.start()

    def move(self, center, size, direction=None):
        desired = window(center, size)
        with self.cv:
            if not self.desired or self.center != center:
                self.bootstrap = not self.desired
            if direction is None and center != self.center and self.desired:
                direction = tuple(b-a for a,b in zip(self.center, center))
            if direction is not None:
                step = tuple(int(v>0)-int(v<0) for v in direction)
                self.step = step
                if self.directional:
                    self.prefetch = starfield_lookahead(center, size, step, self.bootstrap)
                else:
                    self.prefetch = [(center[0]+step[0]*i, center[1]+step[1]*i) for i in (1,2)] if any(step) else []
            elif center != self.center:
                self.prefetch = []
            if self.allowed is not None:
                desired = {cell for cell in desired if self.allowed(cell)}
                self.prefetch = [cell for cell in self.prefetch if self.allowed(cell)]
                wanted = desired | set(self.prefetch)
                for table in (self.ready, self.failed):
                    for cell in table.keys() - wanted:
                        del table[cell]
            entered, left = desired - self.desired, self.desired - desired
            hits = entered & self.ready.keys()
            self.center, self.desired = center, desired
            result = dict(center=center, entered=sorted(entered), left=sorted(left), cache_hits=sorted(hits),
                          prefetch=list(self.prefetch))
            if self.directional:
                wanted = desired | set(self.prefetch)
                ranked = sorted(wanted - self.ready.keys() - self.failed.keys(), key=self._priority)
                # The centre and, once velocity is known, the next centre may
                # preempt speculative work. Do not churn other useful neighbours.
                urgent = {center, (center[0]+self.step[0], center[1]+self.step[1])}
                keep = set(ranked[:len(self.workers)]) & urgent
                candidates = (self.pending & wanted) - keep
                available = len(self.workers) - len(keep)
                cancel = (self.pending - wanted) | set(sorted(candidates, key=self._priority)[available:])
                for cell in cancel:
                    self.cancellations[cell].set()
                result.update(cancelled=sorted(cancel), pending_at_request=sorted(self.pending),
                              ahead=ranked[:len(self.workers)], direction=self.step)
            self.cv.notify_all()
            return result

    def _priority(self, cell):
        return starfield_priority(cell, self.center, self.step, self.bootstrap)

    def _eligible(self):
        return (self.desired | set(self.prefetch)) - self.pending - self.ready.keys() - self.failed.keys()

    def _produce(self):
        while True:
            with self.cv:
                self.cv.wait_for(lambda: self.stopping or self._eligible())
                if self.stopping:
                    return
                x, y = self.center
                priority = {cell: i for i, cell in enumerate([self.center, *self.prefetch])}
                if self.directional:
                    cell = min(self._eligible(), key=self._priority)
                    cancel = self.cancellations[cell] = threading.Event()
                else:
                    cell = min(self._eligible(), key=lambda p: (priority.get(p, 3), abs(p[0]-x)+abs(p[1]-y), abs(p[1]-y), p))
                self.pending.add(cell)
                self.peak_parallel = max(self.peak_parallel, len(self.pending))
            started = time.perf_counter()
            cancelled = False
            try:
                data = self.exporter(cell, cancel=cancel) if self.directional else self.exporter(cell)
                error = None
            except CancelledError:
                data, error, cancelled = None, None, True
            except (Exception, SystemExit) as exc:
                data, error = None, str(exc)
            with self.cv:
                wanted = self.allowed is None or cell in self.desired or cell in self.prefetch
                if wanted and error is None and data is not None:
                    self.ready[cell] = data
                elif wanted and error is not None:
                    self.failed[cell] = error
                if error is not None and not self.stopping:
                    print(f'stream cell {cell} could not build: {error}', file=sys.stderr, flush=True)
                self.history.append(dict(cell=cell, export_ms=(time.perf_counter()-started)*1000, error=error,
                                         stages=(data or {}).get('timings', {}),
                                         **({'cancelled':True} if cancelled else {})))
                self.cancellations.pop(cell, None)
                self.pending.remove(cell)
                self.cv.notify_all()

    def wait_for(self, cell, timeout):
        with self.cv:
            self.cv.wait_for(lambda: cell in self.ready or cell in self.failed, timeout)
            return cell in self.ready

    def snapshot(self):
        with self.cv:
            return dict(ready={k: self.ready[k] for k in self.desired & self.ready.keys()},
                        failed={k: self.failed[k] for k in self.desired & self.failed.keys()},
                        pending=sorted(self.pending), history=list(self.history), desired=set(self.desired),
                        peak_parallel=self.peak_parallel)

    def __enter__(self):
        return self

    def __exit__(self, *_):
        with self.cv:
            self.stopping = True
            if self.cancel is not None:
                self.cancel.set()
            for event in self.cancellations.values():
                event.set()
            self.cv.notify_all()
        for worker in self.workers:
            worker.join()


class StockBuilder:
    """Reuse native roster, LTEX resolver and exporter; no plugin parser or game writes."""
    def __init__(self, args, directory):
        import exterior_job_build as classic
        import bgs_scene_worker as worker
        self.classic, self.worker = classic, worker
        self.args, self.directory = args, directory
        self.root, self.mirror = directory/'assets', directory/'mirror'
        self.root.mkdir()
        inputs = classic.GAMES[args.game]
        from exterior_grass import archive_names
        self.grass = bool(getattr(args,'grass',False))
        self.grass_supported = None
        archive_paths = [args.data_dir/n for n in (archive_names(args.game,inputs) if self.grass else [*inputs['meshes'],*inputs['textures']])
                         if (args.data_dir/n).is_file()]
        archive_paths.extend(args.data_dir/n for n in inputs.get('animations', ()) if (args.data_dir/n).is_file())
        self.index = None
        if not args.asset_source:
            self.index = classic.FREEZE.ArchiveIndex(args.bgs_archive, archive_paths)
            self.index.prefill()
        self.profile_assets = (worker.ExteriorProfileAssets(args.asset_source, self.root, args.bgs_archive)
                               if args.asset_source else None)
        self.page_rows = {}
        self.input_lock = threading.Lock()  # xEdit and freeze mutation; native reads run outside
        self.aliases = {}
        self.cancel = threading.Event()
        help_reply = worker._exporter_payload(args.exporter, ['--help'], timeout=15)
        self.can_scan = args.game in (help_reply.get('data') or {}).get('collect_missing_games', [])

    def lod(self, grid_min, grid_max):
        self.args.grid_min, self.args.grid_max = grid_min, grid_max
        bands, previous = [], [0., 1., 0., 1.]
        for level in (4, 16):
            manifest = self.classic.build_lod_level(self.args, self.directory, self.root, self.index, level, 1,
                materialize=self.freeze if self.args.asset_source else None)
            rectangle = manifest['world_rect']
            if bands and not self.classic.rect_contains(rectangle, previous):
                raise ValueError('fixed LOD bands do not cover each other')
            bands.append(dict(level=level, footprint=previous, world_rect=rectangle,
                              tiles=manifest['tiles'], textures=manifest['textures']))
            previous = rectangle
        return dict(levels=bands)

    def object_lod(self, bands, lo, hi):
        import exterior_object_lod as BTO
        rects = [b['world_rect'] for b in bands['levels']]
        plan = BTO.local_plan(rects,[*lo,*hi],tuple(b['level'] for b in bands['levels']),moving=True)
        return BTO.build(self.args,self.directory,self.root,self.index,plan,BTO.inclusive_bounds(rects[-1]),
                         local=True,materialize=self.freeze if self.args.asset_source else None)

    def tree_lod(self, bands, lo, hi):
        import exterior_tree_lod as trees
        from exterior_object_lod import inclusive_bounds
        return trees.build(self.args,self.directory,self.root,inclusive_bounds(bands['levels'][-1]['world_rect']),
                           [*lo,*hi],self.freeze)

    def weather(self):
        """One authored sky/fog packet per worldspace; cell transitions reuse it verbatim."""
        import exterior_weather
        import xedit_pipe
        out = self.directory/'weather'
        out.mkdir(exist_ok=True)
        with xedit_pipe.XeditPipe(self.args.xedit_pid) as pipe:
            document = exterior_weather.collect(pipe, self.args.game, self.args.file, self.args.worldspace)
        return exterior_weather.build(out, self.root, document, self.freeze)

    def freeze(self, paths):
        if not self.args.asset_source:
            return self.classic.freeze_paths(self.args, self.index, self.root, sorted(paths))
        return self.profile_assets.freeze(paths)

    def extend_mirror(self, paths):
        for path in paths:
            source = self.root/path
            if not source.is_file():
                continue
            alias = path.replace(' ', '_')
            for logical in {path, alias}:
                target = self.mirror/logical
                if not target.exists():
                    target.parent.mkdir(parents=True, exist_ok=True)
                    os.link(source, target)
                elif not os.path.samefile(source, target):
                    raise ValueError(f'asset alias collision: {logical}')
            if alias != path:
                self.aliases[path] = alias

    def export(self, part, work, roster, manifest, timings):
        W = self.worker
        argv = ['export-scene-package', '--game', self.args.game, '--root', str(self.mirror),
                '--work-root', str(work), '--dataset-id', 'stream-cell', '--revision', '1',
                '--source-manifest', str(manifest), '--refr-list', str(roster), '--max-scene-models',
                '512', '--max-scene-instances', '4096', '--max-scene-draws', '8192', '--json']
        package = work/'package'
        stop = time.monotonic()+360
        n = 0
        unavailable = set()

        def timed(extra):
            started = time.perf_counter()
            timings['exporter_calls'] += 1
            try:
                if self.cancel.is_set():
                    raise RuntimeError('session closed')
                with subprocess.Popen([str(self.args.exporter), *argv, *extra], stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE, encoding='utf-8', errors='replace',
                                      creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0)) as child:
                    while True:
                        try:
                            stdout, stderr = child.communicate(timeout=.25)
                            break
                        except subprocess.TimeoutExpired:
                            if self.cancel.is_set() or time.monotonic() >= stop:
                                child.kill()
                                child.communicate()
                                raise RuntimeError('cell exporter cancelled or timed out')
                    try:
                        data = json.loads(stdout.strip().splitlines()[-1])
                    except (ValueError, IndexError):
                        data = {}
                    return dict(data, _returncode=child.returncode, _stderr=stderr[-800:])
            finally:
                timings['exporter_ms'] += (time.perf_counter()-started)*1000

        def freeze_dependencies(paths):
            with self.input_lock:
                started = time.perf_counter()
                created, blocked = self.freeze([p for p in paths if p not in unavailable])
                timings['dependency_freeze_ms'] += (time.perf_counter()-started)*1000
                timings['dependency_files'] += len(created)
                unavailable.update(blocked)
                started = time.perf_counter()
                self.extend_mirror(paths)
                timings['mirror_ms'] += (time.perf_counter()-started)*1000

        def scan():
            nonlocal n
            n += 1
            report = work/f'missing-{n}.json'
            payload = timed(['--collect-missing', str(report)])
            return W._checked_missing_report(payload, W.read_json(report) if report.is_file() else None)

        def emit():
            if package.exists():
                shutil.rmtree(package)
            return timed(['--out', str(package)])

        if self.can_scan:
            W.materialize_until_complete(scan, self.mirror, freeze_dependencies, attempts=4, deadline=stop)
            reply = emit()
        else:
            # Old binaries cannot do a scan. Preserve only the last successful candidate.
            def retained_emit():
                candidate = work/'candidate'
                if candidate.exists():
                    shutil.rmtree(candidate)
                reply = timed(['--out', str(candidate)])
                if reply.get('ok'):
                    if package.exists():
                        shutil.rmtree(package)
                    candidate.rename(package)
                return reply
            reply, _, _ = W.materialize_until_complete(retained_emit, self.mirror, freeze_dependencies,
                                                        attempts=24, deadline=stop)
        if reply.get('ok') is not True:
            if 'Every model in the roster was skipped' in str(reply.get('error')):
                return None, []
            raise ValueError(f'cell export failed: {reply.get("error")}')
        ledger = list((reply.get('data') or {}).get('skipped')
                      or ((reply.get('error') or {}).get('context') or {}).get('skipped') or [])
        return package/'scene.json', ledger

    def land_table(self, pipe, doc):
        """Resolve both initial and edited LAND against canonical, winning LTEX links under input_lock."""
        import terrain_pages

        def extract(logical):
            found = self.root/logical
            if not found.is_file():
                self.freeze([logical])
            return str(found) if found.is_file() else None

        terrain_pages.canonicalize_land_textures(doc)
        wanted = terrain_pages.collect_ltex_ids(doc)
        if any(k not in self.page_rows for k in wanted):
            result = terrain_pages.resolve_pages(caller=self.worker._xedit_call, pipe=pipe,
                file_name=self.args.file, document=doc, extract=extract, assets_root=self.root)
            self.page_rows.update(result['pages'])
        return dict(schema='bgs-scene-terrain-pages/v1', pages={k:self.page_rows[k] for k in wanted})

    def pin_land(self, out, doc, table):
        land, pages = out/'land.json', out/'pages.json'
        self.worker.write_new_json(land, doc)
        self.worker.write_new_json(pages, table)
        self.worker.fill_unresolved_pages(pages)
        row = doc['cells'][0]
        return dict(land=self.classic.pin(land), terrain_pages=self.classic.pin(pages),
                    cell_id=row.get('cell', {}).get('formId'), land_id=row.get('locator', {}).get('formId'))

    def cell(self, cell):
        B, W, a = self.classic, self.worker, self.args
        out = self.directory/'cells'/f'{cell[0]},{cell[1]}'
        out.mkdir(parents=True)
        stamp = time.perf_counter
        timings = dict(exporter_ms=0.0, exporter_calls=0, dependency_freeze_ms=0.0,
                       dependency_files=0, mirror_ms=0.0, seed_freeze_ms=0.0, seed_files=0)
        water = None
        with self.input_lock, B.xedit_pipe.XeditPipe(a.xedit_pid) as pipe:
            started = stamp()
            query = dict(file=a.file, formId=a.worldspace, gridMin=list(cell), gridMax=list(cell), maxCells=1, includeHeight=True)
            # MO2 also needs winning LAND rows (includeWater) and canonical LTEX
            # links (includeGrass), independently of grass and water rendering.
            if self.grass or a.asset_source:
                if self.grass_supported is None:
                    self.grass_supported = (W._xedit_call(pipe,'system.capabilities',{},'LAND capabilities').get('supports') or {})
                if self.grass_supported.get('terrainGrassMetadata'):
                    query['includeGrass'] = True
                if self.grass_supported.get('cellWaterMetadata'):
                    query['includeWater'] = True
            doc = W._xedit_call(pipe,'terrain.land_layers',query,'stream LAND')
            if len(doc.get('cells', [])) != 1 or tuple(doc['cells'][0]['grid']) != cell:
                raise ValueError(f'no LAND for {cell}')
            if self.grass and doc.get('grass') is not None:
                import exterior_water
                water = exterior_water.collect_water(pipe,doc,cell,cell,False,a.game)
            timings['land_ms'] = (stamp()-started)*1000
            started = stamp()
            import exterior_actors
            actor_refs = []
            rows = B.roster_from_pipe(pipe, a.file, a.worldspace, cell, cell, actor_refs=actor_refs)
            actor_rows, actors = exterior_actors.resolve(pipe, a.game, actor_refs)
            timings['roster_ms'] = (stamp()-started)*1000
            started = stamp()
            table = self.land_table(pipe, doc)
        terrain = self.pin_land(out, doc, table)
        timings['land_pages_ms'] = (stamp()-started)*1000
        models, instances, _, _ = W.build_cell_scene(rows, full_form_ids=True)
        pins, count = [], 0
        if instances:
            with self.input_lock:
                started = stamp()
                created, _ = self.freeze(models)
                timings['seed_freeze_ms'] = (stamp()-started)*1000
                timings['seed_files'] = len(created)
                timings['seed_models'] = len(models)
                started = stamp()
                self.extend_mirror(models)
                aliases = dict(self.aliases)
                timings['mirror_ms'] += (stamp()-started)*1000
            # A streaming cell exports one package per batch. A package whose input-byte budget ran
            # out dropped whole models (`resource_limit:Scene distinct actual input byte budget
            # exceeded`), so those models get their own follow-up package instead of vanishing from
            # the live cell.
            pending = [(offset, batch)
                       for offset, batch in enumerate(B.partition_classic_placements(instances))]
            spill_round = 0
            while pending:
                offset, batch = pending.pop(0)
                part = out/f'part-{offset:02}'
                work = part/'work'
                work.mkdir(parents=True)
                roster, manifest = part/'refr-list.txt', part/'source.json'
                W.write_cell_refr_list(roster, batch, aliases, 'radians')
                W.write_new_json(manifest, dict(schema=W.SCHEMA_VIEW_MANIFEST, game=a.game,
                    view=dict(root=str(self.root), session_id=out.name, camera={'frame':'exterior'}, asset_source=''),
                    xedit=dict(pid=a.xedit_pid, files=[a.file], identity={'formId': a.worldspace}), records=[],
                    cell=dict(file=a.file, formId=a.worldspace, gridMin=list(cell), gridMax=list(cell), rows=len(rows))))
                scene, ledger = self.export(part, work, roster, manifest, timings)
                if scene is None:
                    continue
                pins.append(B.pin(scene))
                count += W.read_json(scene)['counts']['instances']
                keep, carry, _ = B.split_input_byte_spill(batch, ledger)
                if not carry:
                    continue
                spill_round += 1
                if spill_round > 8 or not keep:
                    raise ValueError('input-byte spill did not converge for cell %r (%d models)'
                                     % (cell, len(carry)))
                pending.append((1000 + spill_round, carry))
        grass = None
        if self.grass:
            import exterior_grass
            def freeze_grass(paths):
                with self.input_lock:
                    self.freeze(paths)
                    self.extend_mirror(paths)
            def export_grass(models):
                part = out/'grass-models'; work = part/'work'
                work.mkdir(parents=True)
                roster, manifest = part/'refr-list.txt', part/'source.json'
                with self.input_lock:
                    aliases = dict(self.aliases)
                W.write_cell_refr_list(roster,[dict(refr=key,logical=model,translation=[0.,0.,0.],angles=[0.,0.,0.],scale=1.)
                                              for key,model in models],aliases,'radians')
                W.write_new_json(manifest,dict(schema=W.SCHEMA_VIEW_MANIFEST,game=a.game,
                    view=dict(root=str(self.root),session_id=out.name,camera={'frame':'exterior'},asset_source=''),
                    xedit=dict(pid=a.xedit_pid,files=[a.file],identity={'formId':a.worldspace}),records=[]))
                try:
                    scene, _ = self.export(part,work,roster,manifest,timings)
                    return B.pin(scene) if scene else {'export_error':'native exporter skipped all grass models'}
                except (W.WorkerError,ValueError) as error:
                    return {'export_error':str(error)[:600]}
            grass = exterior_grass.build(a,out,doc,water,freeze_grass,export_grass)
        def freeze_actors(paths):
            with self.input_lock:
                self.freeze(paths)
                if not self.args.asset_source:
                    exterior_actors.freeze_aliases(self.index, self.root, paths, self.freeze)
            return self.root

        actor_pins = exterior_actors.export(a, out, actor_rows, actors, freeze_actors, cancelled=self.cancel)
        pins.extend(actor_pins)
        parts = sum(p.get('exported', False) for actor in actors for p in actor['parts'])
        timings['actor_parts'] = parts
        return dict(**terrain, packages=pins,
                    placements=count+parts, actors=actors, timings=timings,
                    **({'grass':grass} if grass else {}))


class Renderer:
    def __init__(self, args, layout, lod, product, *, terrain=None, water_planes=None,
                 object_lod=None, tree_lod=None, weather=None, window_size=None):
        import bgs_scene_worker as W
        self.W, self.layout, self.seq = W, layout, 0
        self.root = layout['session_dir']
        self.control = self.root/'control'
        self.output = self.root/'frames'
        self.control.mkdir(parents=True)
        self.output.mkdir()
        job = dict(schema='bgs-scene-exterior-view/v1', stream_control=str(self.control),
                   resolution=dict(width=args.width, height=args.height), output=str(self.output),
                   device_name=args.device_name, lod_ring=lod, frames_per_pose=3, ground_objects=True)
        if terrain is not None:
            job["terrain"] = terrain
            if object_lod and window_size:
                job['near_window_size'] = window_size
        if water_planes is not None:
            job["water_planes"] = water_planes
        if object_lod:
            job['object_lod'] = object_lod
        if tree_lod:
            job['tree_lod'] = tree_lod
        if weather:
            job['weather'] = weather
        lighting = W.exterior_lighting(args, dict(job, lighting=getattr(args,'exterior_light_config',{})))
        if lighting:
            job['lighting'] = lighting
        config = W.write_new_json(layout['staged_config'], job)
        W.stage_project(product, layout['stage'], W.EXTERIOR_CLOSURE)
        W.prepare_profile(layout)
        argv = W.exterior_job_argv(args.godot, layout['stage'], args.adapter_index, layout['log'],
                                  layout['staged_config'], config, lighting)
        self.gpu = W.gpu_preflight(layout, args, job, streaming=True)
        self.process = W.spawn_worker(argv, self.root, W.child_environment(layout), layout['stdout'], layout['stderr'])
        try:
            W.hide_process_windows(self.process.pid)
            ready = self._await(self.control/'ready.json', 90)
            self.ready = ready
            if ready['pid'] != self.process.pid or ready['adapter'] != args.device_name:
                raise RuntimeError('stream renderer readiness identity mismatch')
        except BaseException:
            try:
                self.close()
            finally:
                self._report_renderer_tail()
            raise

    def _report_renderer_tail(self):
        # On timeout, the controller error alone doesn't contain the renderer's cause.
        for key in ('stderr', 'log'):
            try:
                with Path(self.layout[key]).open('rb') as handle:
                    size = handle.seek(0, os.SEEK_END)
                    handle.seek(max(0, size - 6144))
                    lines = handle.read().decode('utf-8', 'replace').splitlines()
                lines = [line for line in lines if line.strip()][-36:]
                if lines:
                    print('Godot startup diagnostics:', *lines, sep='\n', file=sys.stderr, flush=True)
                    return
            except OSError:
                continue

    def _await(self, path, timeout=45):
        deadline = time.monotonic()+timeout
        while time.monotonic() < deadline:
            if path.is_file():
                return self.W.read_json(path)
            if self.process.poll() is not None:
                reason = f'Godot exited {self.process.returncode}: {self.W._last_lines(self.layout["log"])}'
                self.W.check_gpu_readback(self.layout, self.gpu, reason)
                raise RuntimeError(reason)
            time.sleep(.025)
        raise RuntimeError(f'Godot did not publish {path.name}')

    def request(self, **msg):
        self.seq += 1
        started = time.perf_counter()
        self.W.write_atomic_json(self.control/f'request-{self.seq}.json', dict(seq=self.seq, **msg))
        out = self._await(self.control/f'{self.seq}.json')
        if not out.get('ok') or out.get('seq') != self.seq:
            if msg.get('op') == 'frame' and out.get('seq') == self.seq:
                self.W.check_gpu_readback(self.layout, self.gpu, out)
            raise RuntimeError(f'Godot rejected message: {out}')
        out['roundtrip_ms'] = (time.perf_counter()-started)*1000
        return out

    def close(self):
        if self.process.poll() is None:
            try:
                self.request(op='close')
                self.process.wait(timeout=15)
            except Exception:
                self.process.kill()
                self.process.wait(timeout=10)
        return self.process.returncode


class LiveWindow:
    def __init__(self, renderer, cache, size):
        self.renderer, self.cache, self.size = renderer, cache, size
        self.mounted = set()
        self.previous = None
        self.began = time.perf_counter()
        self.transitions = []
        self.pose = None

    def camera(self, pose):
        self.pose = pose
        center = camera_cell(pose['camera']['eye'])
        if self.previous is None:
            eye, look = pose['camera']['eye'], pose['camera']['look_at']
            direction = (look[0]-eye[0], eye[2]-look[2])
        else:
            direction = None
        movement = self.cache.move(center, self.size, direction=direction)
        if self.previous != center:
            token = dict(frame=pose['id'], **movement, requested_at_ms=(time.perf_counter()-self.began)*1000)
            self.transitions.append(token)
        self.previous = center
        return movement

    def sync(self, op='update', *, force=False):
        center = self.previous
        state = self.cache.snapshot()
        visible = set(state['ready'])
        if not force and visible == self.mounted:
            return None, state
        key = lambda c: f'{c[0]},{c[1]}'
        reply = self.renderer.request(op=op, pose=self.pose, center=list(center), size=self.size,
            drop=[key(c) for c in sorted(self.mounted-visible)],
            mount={key(c):state['ready'][c] for c in sorted(visible-self.mounted)})
        self.mounted = visible
        return reply, state

    def frame(self, pose, ready_timeout=0):
        from world_capture_contract import sha256_file
        started = time.perf_counter()
        changed = self.previous != camera_cell(pose['camera']['eye'])
        self.camera(pose)
        center = self.previous
        if ready_timeout:
            self.cache.wait_for(center, ready_timeout)
        frame, state = self.sync('frame', force=True)
        visible = self.mounted
        key = lambda c: f'{c[0]},{c[1]}'
        if sha256_file(Path(frame['frame']['path'])) != frame['frame']['sha256']:
            raise RuntimeError('captured PNG changed after renderer reply')
        frame.update(near_pending=sorted(state['desired']-visible), camera_cell_near_ready=center in visible,
                     failed={key(c):err for c,err in state['failed'].items()},
                     camera_cell=center, camera_cell_placements=state['ready'].get(center,{}).get('placements',0),
                     pose_wall_ms=(time.perf_counter()-started)*1000)
        if changed:
            self.transitions[-1]['frame_near_ready'] = center in visible
        return frame


class TerrainAhead:
    """One predicted, in-memory mesh. Only the controller publishes an accepted centre."""
    def __init__(self, build, executor):
        self.build, self.executor = build, executor
        self.future = self.cell = None

    def prepare(self, cell):
        if cell != self.cell:
            if self.future is not None:
                self.future.cancel()
            self.future = self.executor.submit(self.build, cell)
            self.cell = cell
        return self.future

    def select(self, center, step, contains, *, initial=False):
        ready = self.cell == center and self.future is not None and self.future.done()
        current = None if initial else self.prepare(center)
        ahead = (center[0]+step[0], center[1]+step[1])
        if step != (0,0) and contains(ahead):
            # Do not cancel a current build whose result is needed by the camera.
            self.future = None
            self.cell = None
            self.prepare(ahead)
        return current, ready


class _CellPipe:
    """Let an issued read finish, but do not queue more reads for an obsolete cell."""
    def __init__(self, pipe, cancel):
        self.pipe, self.cancel = pipe, cancel

    def call(self, *args, **kwargs):
        if self.cancel.is_set():
            raise CancelledError()
        result = self.pipe.call(*args, **kwargs)
        if self.cancel.is_set():
            raise CancelledError()
        return result


class StarfieldWindow:
    """The same renderer mailbox as LAND streaming, with moving BTD and cell roots."""
    def __init__(self, args, work, renderer, size, bounds, freeze, unavailable):
        self.args, self.work, self.renderer, self.size = args, work, renderer, size
        self.bounds, self.freeze, self.unavailable = bounds, freeze, unavailable
        self.mounted = {}
        self.previous = None
        self.pose = None
        self.exports = []
        self.pending = []
        self.aborted = False
        self.lock = threading.RLock()
        self.sources_lock = threading.Lock()
        self.roots = set()
        self.wanted = set()
        self.generation = {}
        self.source_rows = {}  # bounded, per-daemon source rosters; never a second asset cache
        self.resident_ids = {}  # cell -> published static REFR ids; renderer confirms actual draws
        self.coverage = {}  # per-session immutable RNAM pages, including empty buckets

    def _coverage_for(self, pipe, cell):
        import exterior_job_build as B
        # Fetch the current square as one rectangular query. Adjacent cells,
        # including RNAM-only wilderness, share its result even across turns.
        if cell not in self.coverage:
            r = min(2, self.size // 2)
            x0, x1, y0, y1 = self.bounds
            x,y = cell
            rect = max(x0,x-r), max(y0,y-r), min(x1-1,x+r), min(y1-1,y+r)
            buckets = B.starfield_coverage(pipe, self.args.file, self.args.worldspace, rect, inline=True)
            for coord in window(cell,2*r+1):
                if self.contains(coord):
                    self.coverage[coord] = buckets.get(coord, {})
        bucket = self.coverage[cell]
        return {cell:bucket} if bucket else {}

    def static_roster(self, pipe, cell, rows):
        """One anchor set plus only the winning RNAM references covering this cell."""
        import exterior_job_build as B
        local = {row['refr']: row for row in rows
                 if abs(row['translation'][2]) <= 5000 and
                 tuple(math.floor(v/100) for v in row['translation'][:2]) == cell}
        def source(coord):
            if coord == cell:
                return rows
            if coord not in self.source_rows:
                fetched = B.roster_from_pipe(pipe, self.args.file, self.args.worldspace, coord, coord)
                if len(self.source_rows) >= 12:
                    self.source_rows.pop(next(iter(self.source_rows)))
                self.source_rows[coord] = fetched
            return self.source_rows[coord]
        inline = getattr(self.args, 'inline_rnam', False)
        hit = cell in self.coverage
        additions, report = B.starfield_large_refs(pipe, self.args.file, self.args.worldspace,
                                                  cell+cell, local.values(), source_roster=source,
                                                  inline=inline, coverage=self._coverage_for(pipe,cell)
                                                  if inline and self.size > 1 else None)
        report.update(inline=inline, coverage_cache_hit=hit)
        for row in additions:
            if abs(row['translation'][2]) <= 5000:
                local.setdefault(row['refr'], row)
        return list(local.values()), report

    @staticmethod
    def key(cell):
        return '%d,%d' % cell

    def contains(self, cell):
        x0,x1,y0,y1=self.bounds
        return x0 <= cell[0] < x1 and y0 <= cell[1] < y1

    def freeze_members(self, paths):
        with self.sources_lock:
            self.freeze(paths)

    def request(self, *, op, drop=(), mount=None, visible=None):
        fields = {} if visible is None else {'visible_cells':[self.key(c) for c in sorted(visible)]}
        return self.renderer.request(op=op, pose=self.pose, center=list(self.previous), size=self.size,
                                     drop=[self.key(c) for c in drop], mount=mount or {}, **fields)

    def produce(self, cell, *, cancel):
        try:
            return self._produce_cell(cell, cancel)
        except CancelledError:
            # No hand-off is in flight: only a private native child or a
            # checkpoint between completed requests can raise CancelledError.
            with self.lock:
                if cell in self.roots:
                    self.request(op='update', drop=[cell])
                    self.roots.remove(cell)
                    self.resident_ids.pop(cell, None)
            raise

    def _produce_cell(self, cell, cancel):
        from types import SimpleNamespace
        import bgs_scene_worker as W
        import exterior_job_build as B
        import xedit_pipe
        def checkpoint():
            if cancel.is_set():
                raise CancelledError()
        freeze_s = 0.0
        renderer_us = dict(decode=0, upload=0, mount=0, total=0, reused_textures=0)
        def freeze(paths):
            nonlocal freeze_s
            before = time.monotonic()
            with self.sources_lock:
                checkpoint()
                self.freeze(paths)
            freeze_s += time.monotonic() - before
        args = SimpleNamespace(**vars(self.args), cell_cancel=cancel)
        with self.lock:
            if cell not in self.wanted:
                return None
            token = self.generation.get(cell, 0)
        started = time.monotonic()
        x, y = cell
        with self.sources_lock:
            checkpoint()
            with xedit_pipe.XeditPipe(self.args.xedit_pid) as raw_pipe:
                pipe = _CellPipe(raw_pipe, cancel)
                import starfield_exterior_actors as A
                actor_refs = []
                rows = B.roster_from_pipe(pipe, self.args.file, self.args.worldspace, cell, cell,
                                          actor_refs=actor_refs, actor_cell_units=100)
                checkpoint()
                actors = A.resolve(pipe, actor_refs, (x,y,x,y), self.args.water_file_for_id)
                checkpoint()
                rows, large_refs = self.static_roster(pipe, cell, rows)
                from exterior_water import starfield_water_sources, starfield_water_meshes
                extra = [row for row in self.args.water_persistent if
                         (math.floor(row['translation'][0]/100),math.floor(row['translation'][1]/100))==cell]
                water_rows = list({row['refr']:row for row in (*rows,*extra)}.values())
                water,water_refs=starfield_water_sources(pipe,self.args.file,self.args.worldspace,(*cell,*cell),water_rows,
                                                        self.args.water_file_for_id,include_planes=False)
        models, instances, _, _ = W.build_cell_scene(rows, full_form_ids=True, water_deferred=[])
        roster_s = time.monotonic() - started
        requested = {row['refr'].lower() for row in instances}
        reused = set()
        with self.lock:
            if cell not in self.wanted or self.generation.get(cell, 0) != token:
                return None
            sources = {ref:self.key(source) for source, ids in self.resident_ids.items()
                       for ref in ids & requested if source != cell}
            if sources:
                ack = self.request(op='update', mount={self.key(cell):{
                    'packages':[], 'hidden':True, 'reuse_references':sources}})
                reused = set(ack.get('reused_references', []))
                if not reused.issubset(sources):
                    self.aborted = True
                    raise RuntimeError('unexpected resident reference acknowledgement')
                self.roots.add(cell)
        if reused:
            instances = [r for r in instances if r['refr'].lower() not in reused]
            models = {r['logical']:models[r['logical']] for r in instances}
        freeze(models)
        batches = B.partition_starfield_placements(instances)
        area = self.work / ('cell-%s-%s' % cell)
        area.mkdir()
        def export(batch, label):
            checkpoint()
            return B.export_starfield_batch(args, area, self.work/'assets', freeze,
                self.unavailable, models, batch, label, (x,y,x,y), scan=True)
        def mount(pin):
            path = Path(pin['path']).resolve(strict=True)
            if path.parent.parent != area or path.name != 'scene.json':
                raise ValueError('package is outside its owned cell')
            with self.lock:
                checkpoint()
                if cell in self.wanted and self.generation.get(cell, 0) == token:
                    ack = self.request(op='update', mount={self.key(cell): {'packages':[pin], 'hidden':True}})
                    if ack.get('mounted_sha256') != pin['sha256']:
                        raise RuntimeError('renderer did not confirm the package SHA')
                    for k in renderer_us:
                        renderer_us[k] += ack['package_us'][k]
                    self.roots.add(cell)
                else:
                    # This export finished after a direction change; it was never offered to Godot.
                    shutil.rmtree(path.parent)
                    return {'released': True, 'obsolete':True}
            shutil.rmtree(path.parent)
            return {'sha256':pin['sha256'], 'released':True}
        try:
            starfield_water_meshes(water,water_refs,freeze,
                                  args.exporter.with_name('bgs-scene.exe'),self.work/'assets')
            water_pin = W.write_new_json(area/'water.json',water) if water['meshes'] else None
            with self.lock:
                if water_pin and cell in self.wanted and self.generation.get(cell,0)==token:
                    self.request(op='update',mount={self.key(cell):{'packages':[], 'hidden':True,'water_planes':water_pin}})
                    self.roots.add(cell)
                    Path(water_pin['path']).unlink()
            _, parts = B.export_starfield_chains(batches, export, workers=1, consumer=mount)
            checkpoint()
            _, people = A.export(args, area, self.work/'assets', freeze, self.unavailable,
                                 (x,y,x,y), actors, len(batches), consumer=mount)
            parts.extend(people)
            with self.lock:
                if cell not in self.wanted or self.generation.get(cell, 0) != token:
                    return None
                if not parts:
                    self.request(op='update', mount={self.key(cell):{'packages':[], 'hidden':True}})
                    self.roots.add(cell)
                if any(q['handoff'].get('obsolete') for q in parts):
                    return None
                self.resident_ids[cell] = requested
            stats = {'cell':list(cell),'eligible':len(requested)+len(actors[0]),
                'reused_references':len(reused),
                'large_references':large_refs,
                'actor_ids':[a['achr'] for a in actors[1] if any(p.get('exported') for p in a['parts'])],
                'actor_placements':sum((p.get('counts') or {}).get('instances',0) for p in people),
                'actor_handoffs':[p['handoff'] for p in people],
                'placements':len(reused)+sum((q.get('counts') or {}).get('instances',0) for q in parts),
                'packages':len(parts),'water':water['water_projected_approx'],'export_s':round(sum(q['elapsed_s'] for q in parts),3),
                'ready_s':round(time.monotonic()-started,3)}
            timings = {k:stats[k] for k in ('eligible', 'placements', 'packages', 'export_s', 'ready_s', 'reused_references')}
            # export_s includes discovery + materialization. native_s only counts
            # native final export, not freeze_s or the optional discovery scans.
            timings.update(roster_s=round(roster_s, 3), freeze_s=round(freeze_s, 3),
                           native_s=round(sum(q.get('native_export_s', 0) for q in parts), 3),
                           reused_textures=renderer_us['reused_textures'],
                           **{k+'_s':round(renderer_us[k]/1_000_000, 4) for k in ('decode','upload','mount','total')})
            return {**stats, 'timings':timings}
        except CancelledError:
            raise
        except BaseException:
            self.aborted = True
            raise
        finally:
            # Never delete from underneath an unacknowledged renderer read.
            if not self.aborted:
                shutil.rmtree(area)

    def sync(self, *, force=False):
        with self.lock:
            if self.aborted:
                raise RuntimeError('Starfield package producer failed; closing renderer')
            state = self.cache.snapshot()
            visible = set(state['ready'])
            drop = self.roots - self.wanted
            if force or drop or visible != self.mounted.keys():
                reply = self.request(op='update',drop=sorted(drop),visible=visible)
                self.roots.difference_update(drop)
                for cell in drop:
                    self.resident_ids.pop(cell, None)
                self.mounted = state['ready']
            else:
                reply = None
            self.pending = sorted(state['desired']-visible)
            return reply, state

    def shift(self, pose):
        started = time.monotonic()
        center = camera_cell(pose['camera']['eye'], 100)
        with self.lock:
            previous = self.previous
            eye, look = pose['camera']['eye'], pose['camera']['look_at']
            direction = starfield_next_step(eye, look)
            prior_step = self.cache.step
            self.pose,self.previous=pose,center
            move=self.cache.move(center,self.size,direction=direction)
            state=self.cache.snapshot()
            wanted=state['desired']|set(move['prefetch'])
            for cell in self.wanted - wanted:
                self.generation[cell] = self.generation.get(cell, 0) + 1
            self.wanted=wanted
            ready_at_request=center in state['ready']
            next_mesh, mesh_hit = (None, False)
            if center != previous:
                next_mesh, mesh_hit = self.rings.select(center, self.cache.step, self.contains,
                                                       initial=previous is None)
            elif direction != prior_step and any(direction):
                ahead = tuple(a+b for a,b in zip(center, direction))
                if self.contains(ahead):
                    self.rings.prepare(ahead)
            reply,_=self.sync(force=True)
        if center not in self.mounted:
            if not self.cache.wait_for(center, 460):
                raise RuntimeError('Starfield camera cell did not become ready: %s' % self.cache.snapshot()['failed'])
            reply,_=self.sync(force=True)
        if next_mesh is not None:
            import bgs_scene_worker as W
            started_mesh = time.monotonic()
            data, spec = next_mesh.result()
            target = self.work/'btd'/'moving.bin'
            with target.open('xb') as stream:
                stream.write(data)
            pin = W.pin(target)
            with self.lock:
                ack = self.renderer.request(op='update', pose=pose, center=list(center), size=self.size,
                                            mount={}, drop=[], btd_update={'mesh':pin, **spec})
            if ack.get('btd_sha256') != pin['sha256'] or ack.get('btd_center') != list(center):
                self.aborted = True
                raise RuntimeError('BTD centre or mesh acknowledgement mismatch')
            target.unlink()
            move.update(terrain_prefetched=mesh_hit, terrain_swap_s=round(time.monotonic()-started_mesh,3),
                        terrain_sha256=pin['sha256'], terrain_center=list(center), terrain_near=spec['near'])
        move.update(entered=[self.mounted[c] for c in move['entered'] if c in self.mounted],
                    ready_cells=sorted(self.mounted),pending=self.pending, center_prefetched=ready_at_request,
                    center_stats=self.mounted.get(center),
                    foreground_s=round(time.monotonic()-started,3),pid=self.renderer.process.pid)
        return reply,move

    def frame(self, pose):
        self.sync()
        with self.lock:
            reply = self.renderer.request(op='frame', pose=pose, center=list(self.previous), size=self.size,
                                          drop=[], mount={}, fast_png=True)
        from hashlib import sha256
        from godot_session import guarded
        from scene_png import encode_fast_png
        pin = reply['frame']
        source = self.renderer.output / (pose['id'] + '.rgba8')
        width, height = int(pin['width']), int(pin['height'])
        size = width * height * 4
        if (Path(pin['path']) != source or pin.get('format') != 'rgba8' or not (0 < width <= 8192 and 0 < height <= 8192)
                or pin.get('bytes') != size or guarded(source, 'file').stat().st_size != size):
            raise RuntimeError('invalid viewport RGBA8 artifact')
        with source.open('rb') as stream:
            raw = stream.read(size + 1)
        raw_sha = sha256(raw).hexdigest()
        if len(raw) != size or raw_sha != pin['sha256']:
            raise RuntimeError('captured RGBA bytes differ from the renderer pin')
        started = time.perf_counter_ns()
        png = encode_fast_png(raw, width, height)
        encode_us = (time.perf_counter_ns() - started) // 1000
        dest = source.with_suffix('.png')
        pending = dest.with_suffix('.pending')
        with pending.open('xb') as stream:
            stream.write(png)
        pending.rename(dest)
        source.unlink()
        pin.update(format='png', path=str(dest), bytes=len(png), sha256=sha256(png).hexdigest(),
                   raw_sha256=raw_sha, encode_us=encode_us, png_codec='zlib-1')
        reply.update(camera_cell=self.previous,camera_cell_near_ready=self.previous in self.mounted,
                     camera_cell_placements=self.mounted.get(self.previous,{}).get('placements',0),
                     actor_cells={self.key(c):row['actor_ids'] for c,row in self.mounted.items() if row.get('actor_ids')},
                     near_pending=self.pending,failed={},pid=self.renderer.process.pid)
        return reply


def run_starfield(W, args, job, poses, size, layout):
    import exterior_job_build as B
    import xedit_pipe
    work = layout['session_dir']
    (work/'assets').mkdir()
    staging=work/'btd'
    staging.mkdir()
    args.file = args.file or 'Starfield.esm'
    args.cdb = None
    args.frozen_members = getattr(args,'frozen_members',None)
    composite_names = [] if getattr(args, 'object_lod', False) else None
    freeze, unavailable, reuse = B.starfield_frozen_assets(args, work/'assets', atomic_members=True,
                                                          composite_names=composite_names)
    diagnostic = args.exporter.with_name('bgs-scene.exe')
    cell = camera_cell(poses[0]['camera']['eye'], B.SF.BTD.BTD_CELL_UNITS)
    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        files = B.SF.call(pipe,'files.list',{}).get('files',[])
        resident = {}
        capabilities = B.SF.call(pipe, 'system.capabilities', {})
        args.inline_rnam = capabilities.get('supports', {}).get('worldLargeReferencePlacements') is True
        terrain, terrain_stats = B.SF.build(pipe,args.file,args.worldspace,lambda f: W._file_for_form_id(files,f),
                                args.terrain,diagnostic,work/'assets',staging,(*cell,*cell),
                                lambda paths: freeze(paths,required=True), resident=resident)
        terrain['center'] = list(cell)
    grid = terrain['grid']
    # In camera-cell units; the last seam sample is inside the authored extent.
    bounds = (int(grid['originX']/100), int(grid['originX']/100)+grid['width']//128,
              int(grid['originY']/100), int(grid['originY']/100)+grid['height']//128)
    from exterior_water import starfield_water_sources, starfield_persistent_water
    args.water_file_for_id=lambda f: W._file_for_form_id(files,f)
    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        args.water_persistent=starfield_persistent_water(pipe,args.file,args.worldspace,B.roster_row)
        world_water,_=starfield_water_sources(pipe,args.file,args.worldspace,
                (bounds[0],bounds[2],bounds[1]-1,bounds[3]-1),[],args.water_file_for_id)
        # Weather belongs to the resident WRLD, not the moving CELL window.
        import starfield_weather
        weather = starfield_weather.build(staging, starfield_weather.preview(pipe, args))
    water_pin=W.write_new_json(work/'water-planes.json',world_water) if world_water['planes'] else None
    composite_pin = None
    if composite_names is not None:
        import starfield_object_lod
        radius = size // 2
        near = (cell[0]-radius, cell[1]-radius, cell[0]+radius, cell[1]+radius)
        composite_pin = starfield_object_lod.build(work/'assets', staging, terrain_stats['logical'], near,
                                                    composite_names, freeze, diagnostic, stream=True)
    renderer = Renderer(args,layout,{},args.product_root,terrain=terrain,water_planes=water_pin,
                        object_lod=composite_pin,weather=weather,window_size=size)
    renderer.object_lod = dict(requested=getattr(args, 'object_lod', None), enabled=bool(composite_pin),
                               **renderer.ready.get('object_lod',{}))
    result = dict(schema='bgs-scene-exterior-stream-result/v1',window_size=size,pid=renderer.process.pid,
                  session_id=args.session_id,frames=[],transitions=[],exports=[],weather=renderer.ready.get('weather',{}))
    try:
        live = StarfieldWindow(args, work, renderer, size, bounds, freeze, unavailable)
        from concurrent.futures import ThreadPoolExecutor
        with ThreadPoolExecutor(max_workers=1) as mesh_pool, \
                CellCache(live.produce, workers=2, allowed=live.contains, directional=True) as cache:
            live.rings = TerrainAhead(resident['centered'], mesh_pool)
            live.cache=cache
            _, movement=live.shift(poses[0])
            result['transitions'].append(movement)
            serve(W,live,poses[0],result,[a*100 for a in bounds],starfield=True)
            result['exports']=cache.snapshot()['history']
    finally:
        result['worker_exit_code']=renderer.close()
    result['ok']=result['worker_exit_code']==0
    W.write_new_json(work/'stream-receipt.json',result)
    return result


def _stream_layout(W, args):
    # DSH sets TEMP to the parent of work_root. Native exporters reject any
    # work tree underneath TEMP. Use a sibling of the cell directories before
    # either game starts asset discovery, including Starfield prefetch workers.
    layout = W.new_session_layout(args.work_root, args.session_id)
    layout['session_dir'].mkdir(parents=True)
    scratch = layout['temp']
    scratch.mkdir()
    for key in ('TEMP', 'TMP', 'TMPDIR'):
        os.environ[key] = str(scratch)
    return layout


def run(args):
    import bgs_scene_worker as W
    job = W.read_json(args.config)
    if not isinstance(job, dict) or job.get('schema') != 'bgs-scene-exterior-stream/v1':
        raise ValueError('invalid stream schema')
    args.exterior_light_config = job.get('lighting', {})
    size = job.get('window_size', 5)
    poses = job['poses']
    W.validate_exterior_poses({'poses': poses})
    if args.game == 'starfield':
        if not args.interactive or args.asset_source:
            raise ValueError('Starfield stream requires an interactive stock session')
        file,args.worldspace = W.worldspace_selector(args.worldspace)
        args.file = file or args.file or 'Starfield.esm'
        layout = _stream_layout(W, args)
        return run_starfield(W,args,job,poses,size,layout)
    centers = [camera_cell(pose['camera']['eye']) for pose in poses]
    coverage = set().union(*(window(center, size) for center in centers))
    if args.interactive:
        x0,y0,x1,y1 = job['grid']
        if not (x0 <= x1 < x0+32 and y0 <= y1 < y0+32):
            raise ValueError('interactive LOD coverage grid must be ordered and at most 32x32')
        coverage |= window((x0,y0), size) | window((x1,y1), size)
    lo = (min(c[0] for c in coverage), min(c[1] for c in coverage))
    hi = (max(c[0] for c in coverage), max(c[1] for c in coverage))
    file, args.worldspace = W.worldspace_selector(args.worldspace)
    if file and args.file and file.casefold() != args.file.casefold():
        raise ValueError('conflicting worldspace plugin selectors')
    args.file = file or args.file or ('Fallout4.esm' if args.game == 'fallout4' else 'Skyrim.esm')
    if args.asset_source and not args.asset_source.startswith('mo2:'):
        raise ValueError('stream asset source must be an MO2 profile')
    if args.worldspace_name is None:
        import xedit_pipe
        with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
            value = W._xedit_call(pipe, 'records.get', dict(file=args.file, formId=args.worldspace), 'stream worldspace')
            import exterior_actors
            stem = str((value.get('object') or {}).get('editorId', '')).lower()
            args.worldspace_name = exterior_actors.lod_parent(pipe, args.file, args.worldspace, stem)
    if not args.worldspace_name or not all(c.isascii() and (c.isalnum() or c in '_-') for c in args.worldspace_name):
        raise ValueError('worldspace has no safe BTR asset stem')
    layout = _stream_layout(W, args)
    builder = StockBuilder(args, layout['session_dir'])
    lod = builder.lod(lo, hi)
    requested = getattr(args,'object_lod',None)
    objects = builder.object_lod(lod,lo,hi) if requested is True else None
    tree = builder.tree_lod(lod,lo,hi) if requested is True else None
    try:
        weather = builder.weather()
    except (ValueError, KeyError, RuntimeError) as error:
        weather = None
        print('weather unavailable: %s' % str(error)[:200], flush=True, file=sys.stderr)
    renderer = Renderer(args, layout, lod, args.product_root, object_lod=objects, tree_lod=tree, weather=weather)
    renderer.object_lod = {"requested":requested,"enabled":bool(objects),**renderer.ready.get('object_lod',{})}
    renderer.weather = renderer.ready.get('weather',{})
    result = dict(schema='bgs-scene-exterior-stream-result/v1', window_size=size, pid=renderer.process.pid,
                  session_id=args.session_id, scan=builder.can_scan, frames=[], transitions=[], exports=[],
                  weather=renderer.weather)
    try:
        with CellCache(builder.cell, workers=2, cancel=builder.cancel) as cache:
            live = LiveWindow(renderer, cache, size)
            if args.interactive:
                serve(W, live, poses[0], result, lod['levels'][0]['world_rect'], builder=builder)
            else:
                for i, pose in enumerate(poses):
                    delay = 0 if i == 0 and job.get('capture_cold_start') else float(job.get('wait_for_camera_cell_s', 0.0))
                    result['frames'].append(live.frame(pose, delay))
                    print('stream frame', pose['id'], result['frames'][-1]['camera_cell_near_ready'], flush=True)
                    W.write_atomic_json(layout['session_dir']/'stream-progress.json', result)
                if job.get('verify_return'):
                    result['return_probe'] = live.frame(dict(poses[0], id='return-cache-proof'))
            result['transitions'] = live.transitions
        report = cache.snapshot()
        result.update(exports=report['history'], peak_parallel=report['peak_parallel'])
    finally:
        result['worker_exit_code'] = renderer.close()
    result['ok'] = result['worker_exit_code'] == 0
    W.write_new_json(layout['session_dir']/'stream-receipt.json', result)
    return result


def serve(W, live, initial, result, bounds, *, starfield=False, builder=None):
    def publish(**row):
        print(json.dumps(row, ensure_ascii=True, allow_nan=False), flush=True)

    if not starfield:
        live.camera(initial)
        live.sync(force=True)
    publish(ok=True, ready=True, pid=result['pid'], size=live.size, coverage=bounds,
            object_lod=live.renderer.object_lod, weather=result.get('weather', {}),
            **({'movement':result['transitions'][0]} if starfield else {
                'tree_lod': live.renderer.ready.get('tree_lod', {})}))
    x0,x1,y0,y1 = bounds
    requests = queue.Queue()

    def read_requests():
        try:
            for line in sys.stdin:
                requests.put(line)
        finally:
            requests.put(None)

    threading.Thread(target=read_requests, daemon=True, name='exterior-stream-control').start()
    while True:
        try:
            line = requests.get(timeout=.2)
        except queue.Empty:
            if not starfield:
                live.sync()
            else:
                live.sync()
            continue
        if line is None:
            return
        seq = None
        try:
            msg = json.loads(line)
            seq = msg['seq']
            if msg['op'] == 'close':
                publish(ok=True, seq=seq, closing=True)
                return
            if msg['op'] == 'camera':
                pose = dict(id=f'pose-{seq}', camera=msg['camera'])
                if not starfield:
                    pose['ground_offset_bu'] = 180
                W.validate_exterior_poses({'poses':[pose]})
                x, _, z = pose['camera']['eye']
                if not (x0 <= x < x1 and y0 <= -z < y1):
                    raise ValueError("camera outside this session's fixed LOD coverage")
                if starfield:
                    camera, movement = live.shift(pose)
                else:
                    movement = live.camera(pose)
                    camera, _ = live.sync(force=True)
                publish(ok=True, seq=seq, movement=movement, camera=camera['camera'], ground=camera['ground'])
            elif msg['op'] == 'apply-records':
                from exterior_records import apply_records
                if type(seq) is not int or seq < 1:
                    raise ValueError('Invalid update sequence')
                ack = apply_records(live, live if starfield else builder, msg.get('records'), seq,
                                    starfield=starfield, affected=msg.get('affected'),
                                    allow_land=msg.get('allow_land') is True)
                publish(ok=True, seq=seq, **ack)
            elif msg['op'] == 'capture':
                frame = live.frame(dict(live.pose, id=f'shot-{seq}'))
                frame['pid'] = result['pid']
                publish(ok=True, seq=seq, **{k: v for k,v in frame.items() if k not in ('ok','seq')})
            elif msg['op'] == 'status':
                if starfield:
                    _, state = live.sync()
                    with live.cache.cv:
                        prefetched=sorted(set(live.cache.prefetch)&live.cache.ready.keys())
                    publish(ok=True, seq=seq, center=live.previous, ready_cells=sorted(live.mounted),
                            pending_cells=live.pending, prefetched_cells=prefetched,
                            peak_parallel=state['peak_parallel'], exports=state['history'][-16:], pid=result['pid'])
                else:
                    state = live.cache.snapshot()
                    publish(ok=True, seq=seq, center=live.previous, ready_cells=sorted(state['ready']),
                            pending_cells=state['pending'], peak_parallel=state['peak_parallel'])
            else:
                raise ValueError('unsupported exterior stream request')
        except (KeyError, ValueError, RuntimeError, OSError, W.WorkerError) as error:
            diagnostic = ({'code': error.code, 'detail': error.detail}
                          if isinstance(error, W.WorkerError) and error.detail is not None else {})
            publish(ok=False, seq=seq, error=str(error), **diagnostic)
            if starfield and live.aborted:
                raise
