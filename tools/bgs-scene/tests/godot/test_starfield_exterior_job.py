import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import bgs_scene_worker as worker
import exterior_job_build as builder
import starfield_exterior_view as sf


class StarfieldExteriorJobTests(unittest.TestCase):
    def test_qualified_wrld_keeps_file_and_normalizes_form(self):
        self.assertEqual(worker.worldspace_selector('Starfield.esm:0x17910e'),
                         ('Starfield.esm', '0017910E'))
        self.assertEqual(worker.worldspace_selector('3c'), (None, '0000003C'))
        with self.assertRaises(worker.WorkerError):
            worker.worldspace_selector('Starfield.esm:not-a-form')

    def test_surface_indices_retain_discrete_ids_and_alpha(self):
        # Two palette slots; the other two codes are base-only and out of table.
        raw, unresolved = sf.surface_texels([100, 200], [0, (2048 << 3) | 1, 1, (1024 << 3) | 7],
                                            {100: 1, 200: 0})
        self.assertEqual(list(raw), [1, 1, 0, 255, 1, 0, 128, 255,
                                     1, 1, 0, 255, 1, 1, 0, 255])
        self.assertEqual(unresolved, 1)

    def test_spatial_batches_own_every_placement_once(self):
        def instance(ref, x, y):
            return {'refr': ref, 'translation': [x, y, 12.0]}

        rows = [instance('refr-00000005', 1.0, 0.0),
                instance('refr-00000002', -0.01, 0.0),
                instance('refr-00000003', 0.0, 0.0),
                instance('refr-00000001', -100.0, 0.0),
                instance('refr-00000004', 0.0, 0.0)]
        packages = builder.partition_starfield_placements(rows, 2)
        self.assertEqual([[r['refr'] for r in p] for p in packages],
                         [['refr-00000001', 'refr-00000002'],
                          ['refr-00000003', 'refr-00000004'], ['refr-00000005']])
        self.assertEqual(builder.partition_starfield_placements(reversed(rows), 2), packages)
        self.assertEqual(builder.partition_starfield_placements([], 2), [])
        with self.assertRaisesRegex(ValueError, 'Duplicate'):
            builder.partition_starfield_placements(rows + [rows[0]], 2)

    def test_under_limit_preserves_single_package_input_order(self):
        rows = [{'refr': 'refr-00000002', 'translation': [100, 0, 0]},
                {'refr': 'refr-00000001', 'translation': [-1, 0, 0]}]
        self.assertEqual(builder.partition_starfield_placements(rows, 2), [rows])

    def test_native_export_receives_only_models_used_by_its_part(self):
        args = SimpleNamespace(exporter=Path('exporter'), cdb=None, xedit_pid=99,
                               worldspace='0017910E', file='Starfield.esm')
        models = {'meshes/a.nif': 'a', 'meshes/b.nif': 'b'}
        batch = [{'refr': 'refr-00000001', 'logical': 'meshes/b.nif'}]
        freeze = Mock()
        export = {'ok': True, 'data': {'counts': {'instances': 1}}}
        with patch.object(Path, 'write_text'), patch.object(Path, 'exists', return_value=False), \
                patch.object(Path, 'read_bytes', return_value=b''), patch.object(Path, 'rename'), \
                patch.object(builder, 'pin', return_value={'bytes': 1}), \
                patch.object(worker, 'write_place_matrix_file') as write, \
                patch.object(worker, '_exporter_payload', return_value=export) as native:
            package, info = builder.export_starfield_batch(args, Path('output'), Path('root'),
                                                           freeze, set(), models, batch, 'part',
                                                           (0, 0, 0, 0))
        self.assertEqual(write.call_args.args[1:], ({'meshes/b.nif': 'b'}, batch))
        argv = native.call_args.args[1]
        self.assertEqual(argv[argv.index('--max-scene-instances') + 1], '4096')
        self.assertEqual(info['counts'], {'instances': 1})
        self.assertEqual(info['models'], 1)
        self.assertEqual(package, {'bytes': 1})
        freeze.assert_not_called()

    def test_exterior_package_forms_are_exclusive(self):
        a = {'path': '/input/a/scene.json', 'bytes': 8, 'sha256': '0' * 64}
        b = {'path': '/input/b/scene.json', 'bytes': 8, 'sha256': '1' * 64}
        self.assertEqual(worker.exterior_package_pins({'package': a}), [a])
        self.assertEqual(worker.exterior_package_pins({'packages': [a, b]}), [a, b])
        self.assertEqual(worker.exterior_package_pins({}), [])
        for bad in ({'package': a, 'packages': [b]}, {'packages': [a, a]},
                    {'packages': []}, {'packages': [None]}):
            with self.subTest(bad=bad), self.assertRaises(worker.WorkerError):
                worker.exterior_package_pins(bad)


if __name__ == '__main__':
    unittest.main()
