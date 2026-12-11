"""Resident native exterior: export cells in the background and mount a moving LAND window."""
import math
from pathlib import Path
import threading
import time

CELL_BU = 4096


def camera_cell(eye):
    return math.floor(eye[0] / CELL_BU), math.floor(-eye[2] / CELL_BU)


def window(center, size):
    if type(size) is not int or size < 1 or size > 9 or size % 2 == 0:
        raise ValueError('near-window size must be odd and in 1..9')
    x, y = center
    radius = size // 2
    return {(i, j) for i in range(x-radius, x+radius+1) for j in range(y-radius, y+radius+1)}


class CellCache:
    """One producer per session; immutable products may be mounted again without export."""
    def __init__(self, exporter):
        self.exporter = exporter
        self.cv = threading.Condition()
        self.desired = set()
        self.ready = {}
        self.failed = {}
        self.history = []
        self.pending = None
        self.center = (0, 0)
        self.stopping = False
        self.worker = threading.Thread(target=self._produce, name='exterior-cell-export', daemon=False)
        self.worker.start()

    def move(self, center, size):
        desired = window(center, size)
        with self.cv:
            entered, left = desired - self.desired, self.desired - desired
            hits = entered & self.ready.keys()
            self.center, self.desired = center, desired
            self.cv.notify_all()
            return dict(center=center, entered=sorted(entered), left=sorted(left), cache_hits=sorted(hits))

    def _produce(self):
        while True:
            with self.cv:
                missing = self.desired - self.ready.keys() - self.failed.keys()
                while not self.stopping and not missing:
                    self.cv.wait()
                    missing = self.desired - self.ready.keys() - self.failed.keys()
                if self.stopping:
                    return
                x, y = self.center
                cell = min(missing, key=lambda p: (abs(p[0]-x)+abs(p[1]-y), abs(p[1]-y), p))
                self.pending = cell
            started = time.perf_counter()
            try:
                data, error = self.exporter(cell), None
            except (Exception, SystemExit) as exc:
                data, error = None, str(exc)
            with self.cv:
                if error is None:
                    self.ready[cell] = data
                else:
                    self.failed[cell] = error
                self.history.append(dict(cell=cell, export_ms=(time.perf_counter()-started)*1000, error=error,
                                         stages=(data or {}).get('timings', {})))
                self.pending = None
                self.cv.notify_all()

    def wait_for(self, cell, timeout):
        with self.cv:
            self.cv.wait_for(lambda: cell in self.ready or cell in self.failed, timeout)
            return cell in self.ready

    def snapshot(self):
        with self.cv:
            return dict(ready={k: self.ready[k] for k in self.desired & self.ready.keys()},
                        failed={k: self.failed[k] for k in self.desired & self.failed.keys()},
                        pending=self.pending, history=list(self.history), desired=set(self.desired))

    def __enter__(self):
        return self

    def __exit__(self, *_):
        with self.cv:
            self.stopping = True
            self.cv.notify_all()
        self.worker.join()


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
        archive_paths = [args.data_dir/n for n in [*inputs['meshes'], *inputs['textures']]]
        self.index = classic.FREEZE.ArchiveIndex(args.bgs_archive, archive_paths)
        self.index.prefill()
        classic.FREEZE_INDEX = self.index
        self.page_rows = {}

    def lod(self, grid_min, grid_max):
        self.args.grid_min, self.args.grid_max = grid_min, grid_max
        bands, previous = [], [0., 1., 0., 1.]
        for level in (4, 16):
            manifest = self.classic.build_lod_level(self.args, self.directory, self.root, self.index, level, 1)
            rectangle = manifest['world_rect']
            if bands and not self.classic.rect_contains(rectangle, previous):
                raise ValueError('fixed LOD bands do not cover each other')
            bands.append(dict(level=level, footprint=previous, world_rect=rectangle,
                              tiles=manifest['tiles'], textures=manifest['textures']))
            previous = rectangle
        return dict(levels=bands)

    def cell(self, cell):
        import terrain_pages
        B, W, a = self.classic, self.worker, self.args
        out = self.directory/'cells'/f'{cell[0]},{cell[1]}'
        out.mkdir(parents=True)
        stamp = time.perf_counter
        timings = dict(exporter_ms=0.0, exporter_calls=0, dependency_freeze_ms=0.0,
                       dependency_files=0, mirror_ms=0.0, seed_freeze_ms=0.0, seed_files=0)
        with B.xedit_pipe.XeditPipe(a.xedit_pid) as pipe:
            started = stamp()
            doc = W._xedit_call(pipe, 'terrain.land_layers', dict(file=a.file, formId=a.worldspace,
                       gridMin=list(cell), gridMax=list(cell), maxCells=1, includeHeight=True), 'stream LAND')
            if len(doc.get('cells', [])) != 1 or tuple(doc['cells'][0]['grid']) != cell:
                raise ValueError(f'no LAND for {cell}')
            timings['land_ms'] = (stamp()-started)*1000
            started = stamp()
            rows = B.roster_from_pipe(pipe, a.file, a.worldspace, cell, cell)
            timings['roster_ms'] = (stamp()-started)*1000
            started = stamp()

            def extract(logical):
                found = self.root/logical
                if not found.is_file():
                    B.freeze_paths(a, self.index, self.root, [logical])
                return str(found) if found.is_file() else None

            wanted = terrain_pages.collect_ltex_ids(doc)
            if any(k not in self.page_rows for k in wanted):
                # The native path resolves LTEX via live xEdit; memoize across neighboring cells.
                result = terrain_pages.resolve_pages(caller=W._xedit_call, pipe=pipe, file_name=a.file,
                    document=doc, extract=extract, assets_root=self.root)
                self.page_rows.update(result['pages'])
            table = dict(schema='bgs-scene-terrain-pages/v1', pages={k:self.page_rows[k] for k in wanted})
        land, pages = out/'land.json', out/'pages.json'
        W.write_new_json(land, doc)
        W.write_new_json(pages, table)
        W.fill_unresolved_pages(pages)
        timings['land_pages_ms'] = (stamp()-started)*1000
        models, instances, _, _ = W.build_cell_scene(rows, full_form_ids=True)
        pins, count = [], 0
        if instances:
            started = stamp()
            created, _ = B.freeze_paths(a, self.index, self.root, sorted(models))
            timings['seed_freeze_ms'] = (stamp()-started)*1000
            timings['seed_files'] = len(created)
            timings['seed_models'] = len(models)
            started = stamp()
            aliases = W.cell_asset_mirror(self.root, self.mirror)
            timings['mirror_ms'] += (stamp()-started)*1000
            for offset, batch in enumerate(B.partition_classic_placements(instances)):
                part = out/f'part-{offset:02}'
                work = part/'work'
                work.mkdir(parents=True)
                roster, manifest = part/'refr-list.txt', part/'source.json'
                W.write_cell_refr_list(roster, batch, aliases, 'radians')
                W.write_new_json(manifest, dict(schema=W.SCHEMA_VIEW_MANIFEST, game=a.game,
                    view=dict(root=str(self.root), session_id=out.name, camera={'frame':'exterior'}, asset_source=''),
                    xedit=dict(pid=a.xedit_pid, files=[a.file], identity={'formId': a.worldspace}), records=[],
                    cell=dict(file=a.file, formId=a.worldspace, gridMin=list(cell), gridMax=list(cell), rows=len(rows))))
                try:
                    scene, _ = B.export_package(a, part, work, self.root, self.mirror, roster, manifest, timings=timings)
                except SystemExit as exc:
                    if 'Every model in the roster was skipped' not in str(exc):
                        raise
                    continue
                pins.append(B.pin(scene))
                count += W.read_json(scene)['counts']['instances']
        return dict(land=B.pin(land), terrain_pages=B.pin(pages), packages=pins, placements=count, timings=timings)


class Renderer:
    def __init__(self, args, layout, lod, product):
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
        config = W.write_new_json(layout['staged_config'], job)
        W.stage_project(product, layout['stage'], W.EXTERIOR_CLOSURE)
        W.prepare_profile(layout)
        argv = W.exterior_job_argv(args.godot, layout['stage'], args.adapter_index, layout['log'],
                                  layout['staged_config'], config)
        self.process = W.spawn_worker(argv, self.root, W.child_environment(layout), layout['stdout'], layout['stderr'])
        try:
            W.hide_process_windows(self.process.pid)
            ready = self._await(self.control/'ready.json', 90)
            if ready['pid'] != self.process.pid or ready['adapter'] != args.device_name:
                raise RuntimeError('stream renderer readiness identity mismatch')
        except BaseException:
            self.close()
            raise

    def _await(self, path, timeout=45):
        deadline = time.monotonic()+timeout
        while time.monotonic() < deadline:
            if path.is_file():
                return self.W.read_json(path)
            if self.process.poll() is not None:
                raise RuntimeError(f'Godot exited {self.process.returncode}: {self.W._last_lines(self.layout["log"])}')
            time.sleep(.025)
        raise RuntimeError(f'Godot did not publish {path.name}')

    def request(self, **msg):
        self.seq += 1
        started = time.perf_counter()
        self.W.write_atomic_json(self.control/'request.json', dict(seq=self.seq, **msg))
        out = self._await(self.control/f'{self.seq}.json')
        if not out.get('ok') or out.get('seq') != self.seq:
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


def run(args):
    import bgs_scene_worker as W
    from world_capture_contract import normalize_camera, sha256_file
    job = W.read_json(args.config)
    if not isinstance(job, dict) or job.get('schema') != 'bgs-scene-exterior-stream/v1':
        raise ValueError('invalid stream schema')
    size = job.get('window_size', 5)
    poses = job['poses']
    W.validate_exterior_poses({'poses': poses})
    centers = [camera_cell(normalize_camera(pose['camera'])['eye']) for pose in poses]
    coverage = set().union(*(window(center, size) for center in centers))
    lo = (min(c[0] for c in coverage), min(c[1] for c in coverage))
    hi = (max(c[0] for c in coverage), max(c[1] for c in coverage))
    layout = W.new_session_layout(args.work_root, args.session_id)
    layout['session_dir'].mkdir(parents=True)
    builder = StockBuilder(args, layout['session_dir'])
    lod = builder.lod(lo, hi)
    renderer = Renderer(args, layout, lod, args.product_root)
    result = dict(schema='bgs-scene-exterior-stream-result/v1', window_size=size, pid=renderer.process.pid,
                  session_id=args.session_id, frames=[], transitions=[], exports=[])
    mounted = set()
    key = lambda c: f'{c[0]},{c[1]}'
    previous = None
    try:
        with CellCache(builder.cell) as cache:
            def capture(pose, center, ready_timeout):
                nonlocal previous, mounted
                started = time.perf_counter()
                movement = cache.move(center, size)
                token = None
                if previous != center:
                    token = dict(frame=pose['id'], **movement)
                    token['requested_at_ms'] = (started-began)*1000
                    result['transitions'].append(token)
                previous = center
                if ready_timeout:
                    cache.wait_for(center, ready_timeout)
                state = cache.snapshot()
                visible = set(state['ready'])
                not_ready = sorted(state['desired']-visible)
                frame = renderer.request(op='frame', pose=pose, center=list(center), size=size,
                    drop=[key(c) for c in sorted(mounted-visible)],
                    mount={key(c):state['ready'][c] for c in sorted(visible-mounted)})
                mounted = visible
                absolute = Path(frame['frame']['path'])
                if sha256_file(absolute) != frame['frame']['sha256']:
                    raise RuntimeError('captured PNG changed after renderer reply')
                frame.update(near_pending=not_ready, camera_cell_near_ready=center in visible,
                             failed={key(c):err for c,err in state['failed'].items()},
                             camera_cell=center, camera_cell_placements=state['ready'].get(center,{}).get('placements',0),
                             pose_wall_ms=(time.perf_counter()-started)*1000)
                if token is not None:
                    token['frame_near_ready'] = center in visible
                return frame

            began = time.perf_counter()
            for i, (pose, center) in enumerate(zip(poses, centers)):
                delay = 0 if i == 0 and job.get('capture_cold_start') else float(job.get('wait_for_camera_cell_s', 0.0))
                result['frames'].append(capture(pose, center, delay))
                print('stream frame', pose['id'], result['frames'][-1]['camera_cell_near_ready'], flush=True)
                W.write_atomic_json(layout['session_dir']/'stream-progress.json', result)
            if job.get('verify_return'):
                first = dict(poses[0], id='return-cache-proof')
                result['return_probe'] = capture(first, centers[0], 0)
        # Include the final in-flight cell, even if the camera left before it completed.
        result['exports'] = cache.snapshot()['history']
    finally:
        result['worker_exit_code'] = renderer.close()
    result['ok'] = result['worker_exit_code'] == 0
    W.write_new_json(layout['session_dir']/'stream-receipt.json', result)
    return result
