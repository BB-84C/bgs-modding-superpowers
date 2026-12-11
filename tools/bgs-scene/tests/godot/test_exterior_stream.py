"""CPU contract tests for spatial streaming; no assets, process, or GPU."""
import sys
import threading
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import MagicMock, Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
from exterior_stream import CellCache, StockBuilder, camera_cell, window


class WindowTests(unittest.TestCase):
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

    def test_mo2_freeze_never_reads_stock_for_missing_virtual_asset(self):
        path = Mock()
        path.is_file.return_value = False
        builder = object.__new__(StockBuilder)
        builder.root = MagicMock()
        builder.root.__truediv__.return_value = path
        builder.args = SimpleNamespace(asset_source='mo2:fixture:Profile')
        builder.classic = Mock()
        builder.worker = Mock()
        builder.asset_cache = Mock()
        builder.unavailable = set()
        self.assertEqual(builder.freeze(['textures/sea.dds']), ([], ['textures/sea.dds']))
        self.assertEqual(builder.freeze(['textures/sea.dds']), ([], []))
        builder.worker.materialize_mo2_paths.assert_called_once_with(
            'mo2:fixture:Profile', ['textures/sea.dds'], builder.root, cache_dir=builder.asset_cache)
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
