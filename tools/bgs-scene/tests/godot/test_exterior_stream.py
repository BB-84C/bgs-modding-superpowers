"""CPU contract tests for spatial streaming; no assets, process, or GPU."""
import sys
import threading
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
from exterior_stream import CellCache, StockBuilder, camera_cell, window


class WindowTests(unittest.TestCase):
    def test_starfield_owns_temp_before_any_cell_export(self):
        import json
        import os
        import tempfile
        from unittest.mock import patch
        import exterior_stream

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            args = SimpleNamespace(config=root/'stream.json', game='starfield', interactive=True,
                                   asset_source=None, file=None, worldspace='Starfield.esm:0017910E',
                                   work_root=root, session_id='sc_eleos')
            camera = {'eye': [50, 100, -50], 'look_at': [100, 45, -50], 'up': [0, 1, 0], 'fov': 70}
            args.config.write_text(json.dumps({'schema':'bgs-scene-exterior-stream/v1',
                                              'poses':[{'id':'initial', 'camera':camera}]}))
            def enter(_worker, _args, _job, _poses, _size, layout):
                for name in ('TEMP', 'TMP', 'TMPDIR'):
                    self.assertEqual(Path(os.environ[name]), layout['temp'])
                self.assertTrue(layout['temp'].is_dir())
                self.assertEqual(layout['temp'].parent, layout['session_dir'])
                self.assertFalse((layout['session_dir']/'cell-0-0').is_relative_to(layout['temp']))
            with patch.dict(os.environ, TEMP=tmp, TMP=tmp, TMPDIR=tmp), \
                    patch.object(exterior_stream, 'run_starfield', side_effect=enter) as start:
                exterior_stream.run(args)
                start.assert_called_once()

    def test_floor_and_godot_north_sign(self):
        self.assertEqual(camera_cell([-1, 180, 1]), (-1, -1))
        self.assertEqual(camera_cell([4096, 180, -4096]), (1, 1))
        self.assertEqual(camera_cell([100, 180, -100], 100), (1, 1))
        self.assertEqual(camera_cell([-0.01, 180, 0.01], 100), (-1, -1))

    def test_axial_shift_and_disjoint_regions(self):
        a, b = window((7, 7), 5), window((8, 7), 5)
        self.assertEqual(len(a), 25)
        self.assertEqual(b - a, {(10, y) for y in range(5, 10)})
        self.assertEqual(a - b, {(5, y) for y in range(5, 10)})
        self.assertFalse(a & window((100, 7), 5))

    def test_pending_dedup_and_reentry_without_export(self):
        entered = threading.Event()
        permit = threading.Event()
        calls = []

        def export(cell):
            calls.append(cell)
            entered.set()
            if not permit.wait(5):
                raise RuntimeError('test exporter timeout')
            return {'cell': cell}

        with CellCache(export) as cache:
            first = cache.move((7, 7), 1)
            self.assertTrue(entered.wait(5))
            self.assertFalse(cache.snapshot()['ready'])
            self.assertEqual(cache.move((7, 7), 1)['entered'], [])
            permit.set()
            self.assertTrue(cache.wait_for((7, 7), 5))
            self.assertEqual(first['entered'], [(7, 7)])
            self.assertEqual(cache.move((8, 7), 1, direction=(0, 0))['left'], [(7, 7)])
            self.assertTrue(cache.wait_for((8, 7), 5))
            self.assertEqual(cache.move((7, 7), 1)['cache_hits'], [(7, 7)])
            self.assertIn((7, 7), cache.snapshot()['ready'])
        self.assertEqual(calls, [(7, 7), (8, 7)])

    def test_prefetch_direction_and_two_job_ceiling(self):
        started = threading.Event()
        permit = threading.Event()
        lock = threading.Lock()
        calls = []

        def export(cell):
            with lock:
                calls.append(cell)
                if len(calls) == 2:
                    started.set()
            if not permit.wait(5):
                raise RuntimeError('test exporter timeout')
            return {'cell': cell}

        with CellCache(export, workers=2) as cache:
            move = cache.move((7, 7), 1, direction=(1, 0))
            self.assertEqual(move['prefetch'], [(8, 7), (9, 7)])
            self.assertTrue(started.wait(5))
            self.assertEqual(set(calls), {(7, 7), (8, 7)})
            self.assertEqual(cache.snapshot()['peak_parallel'], 2)
            permit.set()
            self.assertTrue(cache.wait_for((8, 7), 5))
            self.assertNotIn((8, 7), cache.snapshot()['ready'])
            self.assertEqual(cache.move((8, 7), 1, direction=(1, 0))['cache_hits'], [(8, 7)])

    def test_bounded_prefetch_reuses_results_without_mounting_outside_window(self):
        entered = threading.Event()
        calls = []

        def export(cell):
            calls.append(cell)
            if cell == (2, 0):
                entered.set()
            return {'cell': cell}

        with CellCache(export, workers=2, allowed=lambda c: 0 <= c[0] < 3 and c[1] == 0) as cache:
            self.assertEqual(cache.move((0, 0), 1, (1, 0))['prefetch'], [(1, 0), (2, 0)])
            self.assertTrue(entered.wait(5))
            self.assertTrue(cache.wait_for((0, 0), 5))
            self.assertTrue(cache.wait_for((1, 0), 5))
            self.assertTrue(cache.wait_for((2, 0), 5))
            self.assertEqual(set(cache.snapshot()['ready']), {(0, 0)})
            moved = cache.move((1, 0), 1)
            self.assertEqual(moved['cache_hits'], [(1, 0)])
            self.assertEqual(moved['prefetch'], [(2, 0)])
            self.assertEqual(cache.move((2, 0), 1)['cache_hits'], [(2, 0)])
            self.assertEqual(cache.move((0, 0), 1, (0, 0))['cache_hits'], [])
            self.assertTrue(cache.wait_for((0, 0), 5))
        self.assertEqual(calls.count((0, 0)), 2)
        self.assertEqual(calls.count((1, 0)), 1)
        self.assertEqual(calls.count((2, 0)), 1)

    def test_starfield_frontier_tracks_motion_and_prioritizes_next_center(self):
        from exterior_stream import starfield_frontier, starfield_priority
        center = (2, -2)
        ahead = starfield_frontier(center, 3, (1, 0))
        self.assertEqual(ahead, [(4, -2), (4, -3), (4, -1)])
        self.assertEqual(starfield_frontier(center, 3, (-1, 0))[0], (0, -2))
        self.assertEqual(starfield_frontier(center, 3, (0, 0)), [])
        diagonal = starfield_frontier(center, 3, (1, 1))
        self.assertEqual(set(diagonal), window((3, -1), 3) - window(center, 3))
        order = sorted(window(center, 3).union(ahead), key=lambda p:starfield_priority(p, center, (1,0)))
        self.assertEqual(order[:3], [center, (3,-2), (4,-2)])
        self.assertLess(order.index((3,-3)), order.index((1,-3)))

    def test_starfield_prepares_whole_next_strip_even_at_startup(self):
        from exterior_stream import starfield_lookahead, starfield_priority
        center = (-2, -2)
        near = window(center, 3)
        forward = starfield_lookahead(center, 3, (0,1), True)
        order = sorted(near | set(forward), key=lambda p:starfield_priority(p, center, (0,1), True))
        self.assertLess(order.index((-2,0)), order.index((-3,-3)))
        for step in ((1, 0), (0, -1), (-1, -1)):
            following = tuple(a+b for a, b in zip(center, step))
            want = window(following, 3) - window(center, 3)
            self.assertEqual(set(starfield_lookahead(center, 3, step, True)), want)

    def test_predicts_first_crossed_boundary_inside_current_cell(self):
        from exterior_stream import starfield_next_step
        # Same heading, different location relative to a corner.
        self.assertEqual(starfield_next_step([-149, 107, 162], [-124, 87, 119]), (0, 1))
        self.assertEqual(starfield_next_step([-109, 105, 99], [-84, 85, 56]), (1, 0))
        self.assertEqual(starfield_next_step([-2, 90, 5], [-2, 60, 5]), (0, 0))
        self.assertEqual(starfield_next_step([241, 100, -245], [182, 100, -310]), (-1, 0))

    def test_turn_preempts_old_exports_and_runs_center_before_the_frontier(self):
        from concurrent.futures import CancelledError
        started, arrived = threading.Event(), threading.Event()
        called = []
        def export(cell, *, cancel):
            called.append(cell)
            if cell == (0,0):
                return {'cell':cell}
            if cell == (0,1):
                arrived.set()
                return {'cell':cell}
            if len(called) >= 3:
                started.set()
            if not cancel.wait(2):
                raise RuntimeError('stale producer still occupying a worker')
            raise CancelledError()
        with CellCache(export, workers=2, allowed=lambda _:True, directional=True) as cache:
            cache.move((0,0), 3, (1,0))
            self.assertTrue(cache.wait_for((0,0), 1))
            self.assertTrue(started.wait(1))
            cache.move((0,1), 3, (0,1))
            self.assertTrue(arrived.wait(1))
            self.assertTrue(cache.wait_for((0,1), 1))
            self.assertEqual(called[3], (0,1))
            self.assertFalse(cache.snapshot()['failed'])
            self.assertEqual(cache.snapshot()['peak_parallel'], 2)
            self.assertTrue(any(r.get('cancelled') for r in cache.history))

    def test_close_immediately_after_crossing_reaps_private_native_work(self):
        # Real subprocess, no assets: both workers are in a long native scan
        # immediately after a successful move. EOF must not drain the old window.
        import tempfile
        import time
        import bgs_scene_worker as worker
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            def export(cell, *, cancel):
                if cell in ((0,0),(1,0)):
                    return {'cell':cell}
                code = ('from pathlib import Path; import sys,time; '
                        'Path(sys.argv[1]).write_text("started"); time.sleep(12)')
                worker._exporter_payload(sys.executable, ['-B','-c',code,str(root/str(cell))], cancel=cancel)
                self.fail('a background scan ran to completion after close')
            with CellCache(export, workers=2, allowed=lambda _:True, directional=True) as cache:
                cache.move((0,0), 3, (1,0))
                self.assertTrue(cache.wait_for((0,0), 2))
                cache.move((1,0), 3)
                self.assertTrue(cache.wait_for((1,0), 2))
                until = time.monotonic()+4
                while time.monotonic() < until and not any(root.iterdir()):
                    threading.Event().wait(.01)
                self.assertTrue(any(root.iterdir()))
                closing = time.monotonic()
            self.assertLess(time.monotonic()-closing, 3)
            self.assertFalse(any(t.is_alive() for t in cache.workers))
            self.assertTrue(any(r.get('cancelled') for r in cache.history))
            self.assertFalse(cache.failed)

    def test_inline_rnam_buckets_coverage_instead_of_source_or_entire_neighborhood(self):
        from exterior_stream import StarfieldWindow
        args = SimpleNamespace(worldspace='0001251B',file='Starfield.esm',inline_rnam=True)
        live = StarfieldWindow(args,None,None,3,(-7,7,-7,7),None,set())
        pipe = Mock()
        def entry(cell, form):
            return dict(coverage=cell, source=[2,3], ref=dict(file=args.file,formId=form),
                        winner=dict(file=args.file),reference=dict(formId=form,base=dict(modelLogical='f.nif')))
        first = entry([4,-6],'0016DC8F')
        second = entry([5,-6],'0016DC90')
        pipe.call.side_effect = [dict(ok=True,result=dict(rows=[first],returned=1,hasMore=True)),
                                 dict(ok=True,result=dict(rows=[second],returned=1,hasMore=False))]
        self.assertEqual(live.static_roster(pipe,(4,-6),[])[1]['addedRefs'], ['0016DC8F'])
        self.assertEqual(live.static_roster(pipe,(5,-6),[])[1]['addedRefs'], ['0016DC90'])
        self.assertFalse(live.static_roster(pipe,(3,-6),[])[0])
        self.assertEqual(pipe.call.call_count, 2)  # one paged query for all three cells
        self.assertEqual([c.args[1]['offset'] for c in pipe.call.call_args_list],[0,1])

    def test_starfield_rnam_keeps_remote_anchors_and_never_imports_other_neighbors(self):
        from exterior_stream import StarfieldWindow
        from unittest.mock import patch
        import exterior_job_build as build
        local = dict(refr='00000010', model='lobby.nif', translation=[105,330,4])
        floor = dict(refr='00000011', model='floor.nif', translation=[220,335,4])
        stray = dict(refr='00000012', model='stray.nif', translation=[520,335,4])
        args = SimpleNamespace(worldspace='0001251B', file='Starfield.esm')
        live = StarfieldWindow(args, None, None, 3, (-7,7,-7,7), None, set())
        def fetch(pipe, file, form, a, b, **kwargs):
            return [local, local] if a==(1,3) else [floor, stray]
        pipe = Mock()
        pipe.call.return_value = dict(ok=True, result=dict(returned=1, hasMore=False, rows=[dict(
            ref=dict(formId='00000011',file=args.file),winner=dict(file=args.file),source=[2,3],coverage=[1,3])]))
        with patch.object(build, 'roster_from_pipe', side_effect=fetch) as read:
            rows, stats = live.static_roster(pipe, (1,3), [local,local])
            self.assertEqual([r['refr'] for r in rows], ['00000010','00000011'])
            self.assertEqual(stats['addedRefs'], ['00000011'])
            self.assertEqual(pipe.call.call_args.args[1]['grid'], [1,3,1,3])
            live.static_roster(pipe, (1,3), [local])
            self.assertEqual(read.call_count, 1)

    def test_inline_rnam_does_not_fetch_seven_neighboring_rosters(self):
        from exterior_stream import StarfieldWindow
        from unittest.mock import patch
        import exterior_job_build as build
        args = SimpleNamespace(worldspace='0001251B', file='Starfield.esm', inline_rnam=True)
        live = StarfieldWindow(args, None, None, 1, (-7,7,-7,7), None, set())
        pipe = Mock()
        floor = dict(formId='0028C186', base={'modelLogical':'floor.nif'}, position={'x':205.6492})
        entry = dict(ref=dict(formId='0028C186',file=args.file), winner=dict(file=args.file),
                     source=[2,3], coverage=[1,3], reference=floor)
        pipe.call.return_value = dict(ok=True, result=dict(returned=2, hasMore=False, rows=[entry,entry]))
        with patch.object(build, 'roster_from_pipe') as read:
            rows, report = live.static_roster(pipe, (1,3), [])
            read.assert_not_called()
            self.assertTrue(pipe.call.call_args.args[1]['includeReferences'])
            self.assertEqual(rows, [build.roster_row(floor)])
            self.assertEqual(report['added'], 1)
            entry['reference'] = None
            rows, report = live.static_roster(pipe, (1,3), [])
            self.assertEqual(rows, [])
            self.assertEqual(report['unresolvedRefs'], ['0028C186'])

    def test_terrain_prefetch_uses_future_center_not_stale_direction(self):
        from concurrent.futures import ThreadPoolExecutor
        from exterior_stream import TerrainAhead
        with ThreadPoolExecutor(max_workers=1) as pool:
            rings = TerrainAhead(lambda c:c, pool)
            ready, hit = rings.select((1,3), (1,0), lambda c:True, initial=True)
            self.assertIsNone(ready)
            self.assertEqual(rings.future.result(), (2,3))
            ready, hit = rings.select((2,3), (1,0), lambda c:True)
            self.assertTrue(hit)
            self.assertEqual(ready.result(), (2,3))
            ready, hit = rings.select((2,4), (0,1), lambda c:c[1]<5)
            self.assertFalse(hit)
            self.assertEqual(ready.result(), (2,4))

    def test_mo2_freeze_never_reads_stock_for_missing_virtual_asset(self):
        import bgs_scene_worker as worker
        builder = object.__new__(StockBuilder)
        builder.root = Path('fixture')
        builder.args = SimpleNamespace(asset_source='mo2:fixture:Profile')
        builder.classic = Mock()
        resolver = Mock()
        with patch.object(sys, 'path', [str(worker.MO2_ASSETS_ENGINE), *sys.path]):
            from mo2_assets_engine.asset_resolver import AssetResolution
            resolver.resolve.return_value = [AssetResolution('textures/sea.dds', None)]
            resolver.materialize.side_effect = lambda rows, root: rows
            builder.profile_assets = worker.ExteriorProfileAssets(
                builder.args.asset_source, builder.root, None, resolver=resolver)
            # A cached miss is still missing to the caller; it is not resolved twice.
            for key in ('textures/sea.dds', 'Textures/Sea.dds'):
                self.assertEqual(builder.freeze([key]), ([], ['textures/sea.dds']))
        resolver.resolve.assert_called_once_with(['textures/sea.dds'])
        resolver.materialize.assert_called_once_with(resolver.resolve.return_value, builder.root)
        builder.classic.freeze_paths.assert_not_called()

    def test_failed_cell_is_missing_without_requeue_loop(self):
        def export(_):
            raise ValueError('missing LAND')
        with CellCache(export) as cache:
            cache.move((0, 0), 1)
            self.assertFalse(cache.wait_for((0, 0), 5))
            self.assertIn((0, 0), cache.snapshot()['failed'])
            self.assertFalse(cache.snapshot()['ready'])


if __name__ == '__main__':
    unittest.main()
