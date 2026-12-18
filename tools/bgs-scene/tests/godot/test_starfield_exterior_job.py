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

    def test_large_refs_use_coverage_buckets_not_anchor_grid(self):
        def row(path, summary='', name='', value=''):
            return {'locator': {'path': path}, 'object': {'summary': summary, 'name': name, 'value': value}}
        refs = {
            'Large References': [row('near', 'X: 1, Y: 2'), row('far', 'X: 2, Y: 2')],
            'near\\References': [row('a', '[REFR:00000011]'), row('b', '[REFR:00000022]'), row('c', '[REFR:00000022]')],
            'b': [row('', name='X', value='2'), row('', name='Y', value='2')],
        }
        pipe = Mock()
        def request(command, args):
            if command == 'world.large_references':
                return {'ok': False, 'error': {'code': 'unknown_command'}}
            if command == 'records.winning_override':
                return {'ok': True, 'result': {'locator': {'file': 'Master.esm', 'formId': '00000001'}}}
            return {'ok': True, 'result': {'children': refs[args['path']], 'truncated': False}}
        pipe.call.side_effect = request
        existing = [{'refr': '00000011'}]
        add = {'refr': '00000022', 'model': 'mesh'}
        with patch.object(builder, 'roster_from_pipe', return_value=[add, {'refr': '00000033'}]) as roster:
            added, stats = builder.starfield_large_refs(pipe, 'Master.esm', '00000001', (1,2,1,2), existing)
        self.assertEqual(added, [add])
        self.assertEqual(stats['added'], 1)
        roster.assert_called_once_with(pipe, 'Master.esm', '00000001', (2,2), (2,2))

    def test_large_refs_daemon_pages_and_filters_winners(self):
        def entry(ref, disabled=False):
            return dict(coverage=[1,2], source=[1,3], carrierFile='Master.esm',
                        ref=dict(formId=ref,file='Master.esm'),
                        winner=dict(file='Patch.esm',formId=ref,deleted=False,initiallyDisabled=disabled))
        pages = [[entry('FE001ABC'),entry('FD000123',True)], [entry('FE001ABC'),dict(ref={'formId': None})]]
        def request(command,args):
            self.assertEqual(command, 'world.large_references')
            self.assertEqual(args['grid'], [1,2,1,2])
            page = pages[args['offset']//2]
            return {'ok':True,'result':{'rows':page,'returned':2,'hasMore':args['offset']==0}}
        pipe=Mock(); pipe.call.side_effect=request
        row={'refr':'FE001ABC','model':'valid.nif'}
        with patch.object(builder,'roster_from_pipe',return_value=[row,{'refr':'FD000123','model':'other'}]) as roster:
            added, receipt = builder.starfield_large_refs(pipe,'Master.esm','00000001',(1,2,1,2),[])
        self.assertEqual(added,[row]); self.assertEqual(receipt['provider'],'world.large_references')
        self.assertEqual(pipe.call.call_count,2)
        roster.assert_called_once_with(pipe,'Master.esm','00000001',(1,3),(1,3))

    def test_large_refs_does_not_mask_daemon_errors(self):
        pipe=Mock(); pipe.call.return_value={'ok':False,'error':{'code':'invalid_target'}}
        with self.assertRaisesRegex(ValueError,'invalid_target'):
            builder.starfield_large_refs(pipe,'Master.esm','00000001',(1,2,1,2),[])
        pipe.call.assert_called_once()

    def test_surface_indices_retain_discrete_ids_and_alpha(self):
        # Two palette slots; the other two codes are base-only and out of table.
        raw, unresolved = sf.surface_texels([100, 200], [0, (2048 << 3) | 1, 1, (1024 << 3) | 7],
                                            {100: 1, 200: 0})
        self.assertEqual(list(raw), [1, 1, 0, 255, 1, 0, 128, 255,
                                     1, 1, 0, 255, 1, 1, 0, 255])
        self.assertEqual(unresolved, 1)

    def test_btd_quadrant_index_and_five_independent_alphas(self):
        ids = list(range(100, 107))
        rows = [[6, 5, 4, 3, 2, 0, 1, 0], [4, 3, 2, 1, 0, 0, 0, 0]]
        self.assertEqual(sf.btd_quadrant_layers(ids, rows[0]), (106, (101, 102, 103, 104, 105)))
        self.assertEqual(sf.btd_quadrant_layers(ids, rows[1]), (106, (103, 104, 105, 106, None)))
        slots = {value: i for i, value in enumerate(ids)}
        # 0x043f: raw groups (7,7,0,2,0). The top authored layer is the
        # first raw group, so full weight picks 101, not nonexistent page 7.
        word = 0x043f
        self.assertEqual(sf.btd_layer_weights(word, sf.btd_quadrant_layers(ids, rows[0]), slots),
                         (bytes([0, 255, 0, 0, 0, 0, 0, 0]), 0))
        self.assertEqual(sf.btd_layer_weights(word, sf.btd_quadrant_layers(ids, rows[1]), slots),
                         (bytes([0, 0, 0, 255, 0, 0, 0, 0]), 0))
        weights, missing = sf.btd_layer_weights(3 | (5 << 3) | (2 << 6),
                                                sf.btd_quadrant_layers(ids, rows[0]), slots)
        self.assertEqual(sum(weights), 255)
        self.assertEqual([i for i, w in enumerate(weights) if w], [1, 2, 3, 6])
        self.assertEqual(missing, 0)
        weights, missing = sf.btd_layer_weights(1 << 12, sf.btd_quadrant_layers(ids, rows[1]), slots)
        self.assertEqual((weights[6], sum(weights), missing), (255, 255, 1))

    def test_spatial_batches_own_every_placement_once(self):
        def instance(ref, x, y):
            return {'refr': ref, 'logical': ref, 'translation': [x, y, 12.0]}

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
        export = {'ok': True, 'data': {'counts': {'instances': 1}, 'unsupported_features': [
            {'logical_nif': 'meshes/b.nif', 'feature': 'material_semantics_degraded:two_layer->layer0:block 4'}]}}
        with patch.object(Path, 'write_text', autospec=True) as write_text, patch.object(Path, 'exists', return_value=False), \
                patch.object(Path, 'read_bytes', return_value=b''), patch.object(Path, 'rename'), \
                patch.object(builder, 'pin', return_value={'bytes': 1}), \
                patch.object(worker, 'write_place_matrix_file') as write, \
                patch.object(worker, '_exporter_payload', return_value=export) as native:
            package, info, spill = builder.export_starfield_batch(args, Path('output'), Path('root'),
                                                           freeze, set(), models, batch, 'part',
                                                           (0, 0, 0, 0))
        self.assertEqual(write.call_args.args[1:], ({'meshes/b.nif': 'b'}, batch))
        argv = native.call_args.args[1]
        self.assertEqual(argv[argv.index('--max-scene-instances') + 1], '4096')
        self.assertEqual(info['counts'], {'instances': 1})
        self.assertEqual(info['models'], 1)
        self.assertEqual(info['materialDegradations'], {'two_layer->layer0': 1})
        self.assertTrue(any(call.args[0].name == 'part-features.json' for call in write_text.call_args_list))
        self.assertEqual(package, {'bytes': 1})
        self.assertEqual(spill, [])
        freeze.assert_not_called()

    def test_byte_plan_counts_shared_sources_and_keeps_models_together(self):
        def place(ref, model):
            return {'refr': ref, 'logical': model, 'translation': [0, 0, 0]}
        rows = [place('1', 'a'), place('2', 'b'), place('3', 'a'), place('4', 'c'), place('5', 'large')]
        sources = {'a': {'a.nif', 'shared.dds'}, 'b': {'b.nif', 'shared.dds'}, 'c': {'c.nif'}, 'large': {'large.nif'}}
        sizes = {'a.nif': 7, 'b.nif': 7, 'c.nif': 9, 'shared.dds': 21, 'large.nif': 80}
        batches, estimates = builder.plan_starfield_byte_batches(rows, sources, sizes, cdb_bytes=5, byte_limit=40)
        self.assertEqual([[r['refr'] for r in b] for b in batches], [['1', '3', '2'], ['4'], ['5']])
        self.assertEqual(estimates, [40, 14, 85])

    def test_global_scanner_uses_one_row_per_model(self):
        rows = [{'refr': '1', 'logical': 'meshes/a.nif'},
                {'refr': '2', 'logical': 'meshes/b.nif'},
                {'refr': '3', 'logical': 'meshes/a.nif'},
                {'refr': '4', 'logical': 'meshes/c.nif'}]
        groups = builder.starfield_scan_rows(rows, limit=2)
        self.assertEqual([[item['refr'] for item in group] for group in groups], [['1', '2'], ['4']])

    def test_package_is_removed_only_after_exact_ack(self):
        import tempfile
        from exterior_stream_control import PackageDelivery
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            folder = root / 'package-001'
            folder.mkdir()
            manifest = folder / 'scene.json'
            manifest.write_bytes(b'package')
            channel = PackageDelivery(root, root, 1)
            pin = {'path': str(manifest), 'sha256': 'a' * 64}
            with patch.object(channel, 'request', return_value={'mounted': 'package-001', 'sha256': 'bad'}):
                with self.assertRaisesRegex(ValueError, 'acknowledge exact package'):
                    channel.mount(pin)
            self.assertTrue(manifest.is_file())
            def accept(**msg):
                self.assertTrue(manifest.is_file())
                self.assertEqual(msg, {'op': 'update', 'mount': {'package-001': {'packages': [pin]}}})
                return {'mounted': 'package-001', 'sha256': pin['sha256'], 'placements': 2}
            with patch.object(channel, 'request', side_effect=accept):
                self.assertEqual(channel.mount(pin)['packageBytes'], len(b'package'))
            self.assertFalse(folder.exists())

    def test_serial_package_handoff_completes_before_next_export(self):
        events = []
        rows = [[{'refr': 'a'}, {'refr': 'b'}], [{'refr': 'c'}]]
        def export(batch, label):
            events.append(('export', label))
            return {'path': label}, {'part': label}, batch[1:]
        def mount(pin):
            events.append(('ack-and-release', pin['path']))
        pins, parts = builder.export_starfield_chains(rows, export, workers=3, consumer=mount)
        self.assertEqual(pins, [])
        labels = ['package-001', 'package-001-spill-001', 'package-002']
        self.assertEqual([p['part'] for p in parts], labels)
        self.assertEqual(events, [(step, label) for label in labels for step in ('export', 'ack-and-release')])

    def test_parallel_batch_output_order_matches_sequential_with_spills(self):
        from threading import Barrier
        batches = [[{'refr': 'a'}, {'refr': 'b'}], [{'refr': 'c'}]]
        barrier = Barrier(2, timeout=5)

        def export(batch, label):
            refs = [i['refr'] for i in batch]
            if refs in (['a', 'b'], ['c']):
                barrier.wait()
            return refs[0], {'label': label}, batch[1:]

        pins, parts = builder.export_starfield_chains(batches, export, workers=2)
        self.assertEqual(pins, ['a', 'b', 'c'])
        self.assertEqual(len({p['label'] for p in parts}), 3)

    def test_manifest_overflow_receipt_requires_the_complete_size(self):
        self.assertIsNone(builder.manifest_overflow({'ok': False, 'error': {
            'code': 'resource_limit', 'context': {'name': 'output_bytes', 'limit': 1, 'required': 2}}}))
        self.assertEqual(builder.manifest_overflow({'ok': False, 'error': {
            'code': 'resource_limit', 'context': {'name': 'manifest_bytes', 'limit': 10, 'required': 40}}}),
            {'required': 40, 'limit': 10})
        with self.assertRaises(worker.WorkerError):
            builder.manifest_overflow({'ok': False, 'error': {
                'code': 'resource_limit', 'context': {'name': 'manifest_bytes', 'limit': 10}}})

    def test_manifest_split_keeps_each_model_in_one_part(self):
        rows = [{'refr': 'r%02d' % i, 'logical': 'meshes/m%d.nif' % (i % 6), 'translation': [0, 0, 0]}
                for i in range(1, 13)]
        parts = builder.split_manifest_batch(rows, {'required': 40, 'limit': 10})
        self.assertGreaterEqual(len(parts), 2)
        self.assertEqual(sorted(row['refr'] for part in parts for row in part),
                         sorted(row['refr'] for row in rows))
        for logical in {row['logical'] for row in rows}:
            homes = [index for index, part in enumerate(parts) if any(row['logical'] == logical for row in part)]
            self.assertEqual(len(homes), 1, 'model %s was split across packages' % logical)
        for part in parts:
            self.assertLessEqual(len(part), builder.STARFIELD_PACKAGE_PLACEMENTS)
        with self.assertRaises(worker.WorkerError):
            builder.split_manifest_batch(rows[:1], {'required': 40, 'limit': 10})

    def test_chains_resplit_a_package_that_overran_its_manifest_budget(self):
        rows = [{'refr': 'r%02d' % i, 'logical': 'meshes/m%d.nif' % (i % 3), 'translation': [0, 0, 0]}
                for i in range(1, 13)]
        seen = []

        def export(batch, label):
            seen.append((label, len(batch)))
            if len(batch) > 1:
                raise builder.ManifestOverflow(batch, {'required': 30, 'limit': 10})
            return {'path': label}, {'part': label, 'placements': len(batch)}, []

        pins, parts = builder.export_starfield_chains([rows], export, workers=1)
        self.assertGreater(len(pins), 1)
        self.assertEqual(len(pins), len(parts))
        self.assertEqual(sum(part['placements'] for part in parts), len(rows))
        self.assertEqual(len({part['part'] for part in parts}), len(parts), 'published package labels must stay unique')
        self.assertGreaterEqual(len(seen), len(parts), 'the over-budget attempt is retried, not dropped')

    def test_grouped_extraction_only_reads_winning_archive_members(self):
        import json
        import tempfile
        from subprocess import CompletedProcess

        index = builder.FREEZE.ArchiveIndex('archive-cli', [])
        index.found = {'a/file.nif': 'early', 'a/next.nif': 'early', 'b/a.nif': 'late'}
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            requests = []

            def extract(argv):
                pattern = argv[argv.index('--filter') + 1]
                paths = pattern[1:-1].split(',') if pattern.startswith('{') else [pattern]
                requests.append((argv[3], paths))
                for path in paths:
                    (root / path).parent.mkdir(parents=True, exist_ok=True)
                    (root / path).write_bytes(b'data')
                return CompletedProcess(argv, 0, json.dumps({'ok': True, 'data': {'paths': paths}}), '')

            with patch.object(builder.FREEZE, '_run', side_effect=extract):
                index.ensure_grouped(root, list(index.found) + ['a/file.nif'], workers=1)
        self.assertEqual(requests, [('early', ['a/file.nif', 'a/next.nif']), ('late', ['b/a.nif'])])

    def test_input_budget_spills_whole_models_using_exporter_receipt(self):
        batch = [{'refr': 'refr-a', 'logical': 'meshes/a.nif'},
                 {'refr': 'refr-b', 'logical': 'meshes/b.nif'},
                 {'refr': 'refr-c', 'logical': 'meshes/a.nif'},
                 {'refr': 'refr-d', 'logical': 'meshes/c.nif'}]
        ledger = ['meshes/a.nif:resource_limit:Scene distinct actual input byte budget exceeded',
                  'meshes/c.nif:resource_limit:Texture decode budget exceeded']
        budget = {'name': 'unique_input_bytes', 'limit': 731, 'observed': 719}
        owned, carry, skips = builder.route_starfield_spill(batch, ledger, budget)
        self.assertEqual([r['refr'] for r in owned], ['refr-b', 'refr-d'])
        self.assertEqual([r['refr'] for r in carry], ['refr-a', 'refr-c'])
        self.assertEqual(skips, ledger[1:])
        with self.assertRaises(worker.WorkerError):
            builder.route_starfield_spill(batch, ledger, None)
        with self.assertRaises(worker.WorkerError):
            builder.route_starfield_spill(batch, ledger, {**budget, 'observed': 732})

    def test_placement_partition_does_not_split_model_at_cell_boundary(self):
        rows = [{'refr': '1', 'logical': 'a', 'translation': [-50, 0, 0]},
                {'refr': '2', 'logical': 'b', 'translation': [0, 0, 0]},
                {'refr': '3', 'logical': 'a', 'translation': [150, 0, 0]}]
        parts = builder.partition_starfield_placements(rows, 2)
        self.assertEqual([[p['refr'] for p in part] for part in parts], [['1', '3'], ['2']])
        with self.assertRaisesRegex(ValueError, 'one package'):
            builder.partition_starfield_placements(rows, 1)

    def test_btd_ring_has_no_cracks_or_overlap(self):
        import collections
        import struct
        n = 13
        # Irregular and one-sample strips around the seam are included.
        blob, near, ring = sf.adaptive_btd_mesh([float(i) for i in range(n*n)], n, n,
                                               (3, 5, 9, 11), origin=(0, 0), step=1)
        count, triangles = struct.unpack_from('<II', blob)
        xyz = list(struct.iter_unpack('<3f', blob[8:8+count*12]))
        faces = list(struct.iter_unpack('<3I', blob[8+count*20:]))
        self.assertEqual((near, near+ring), (72, triangles))
        edges = collections.Counter(tuple(sorted((a, b))) for tri in faces for a, b in zip(tri, tri[1:]+tri[:1]))
        area = 0
        for i, j, k in faces:
            a, b, c = xyz[i], xyz[j], xyz[k]
            twice = (b[0]-a[0])*(c[2]-a[2])-(c[0]-a[0])*(b[2]-a[2])
            self.assertLess(twice, 0)
            area -= twice / 2
        self.assertEqual(area, (n-1)**2)
        for (i,j), uses in edges.items():
            if uses == 1:
                a,b=xyz[i],xyz[j]
                self.assertTrue(a[0]==b[0] and a[0] in (0,n-1) or a[2]==b[2] and a[2] in (0,1-n))
            else:
                self.assertEqual(uses,2)

    def test_parent_tiles_and_horizon_are_stitched_without_crossing_the_near_grid(self):
        import collections, struct
        n = 48
        near = (8, 8, 24, 24)
        calls = set()
        def sample(level, x, y):
            calls.add(level)
            self.assertEqual((x % (1<<level), y % (1<<level)), (0,0))
            return float(level)
        bands = []
        blob, count, outside = sf.adaptive_btd_mesh([0.]*(n*n),n,n,near,origin=(0,0),step=1,
            parent=sample, band_width=4, horizon=64, bands=bands)
        self.assertEqual(calls, {1,2,3})
        self.assertEqual(count, 16*16*2)
        self.assertEqual(sum(b['triangles'] for b in bands),outside)
        vertices, triangles = struct.unpack_from('<II',blob)
        xyz = list(struct.iter_unpack('<3f',blob[8:8+12*vertices]))
        faces = list(struct.iter_unpack('<3I',blob[8+20*vertices:]))
        edges = collections.Counter()
        area = 0
        for i,face in enumerate(faces):
            a,b,c = [xyz[j] for j in face]
            twice = (b[2]-a[2])*(c[0]-a[0])-(b[0]-a[0])*(c[2]-a[2])
            self.assertGreater(twice,0)
            area += twice/2
            if i>=count:
                self.assertFalse(8<(a[0]+b[0]+c[0])/3<24 and 8<-(a[2]+b[2]+c[2])/3<24)
            edges.update(tuple(sorted(pair)) for pair in zip(face,face[1:]+face[:1]))
        self.assertEqual(area, (n-1+128)**2)
        for (i,j),uses in edges.items():
            a,b=xyz[i],xyz[j]
            outer = (a[0]==b[0] and a[0] in (-64,n-1+64)) or (a[2]==b[2] and -a[2] in (-64,n-1+64))
            self.assertEqual(uses,1 if outer else 2, (a,b,uses))

    def test_apron_cannot_repeat_an_interior_field_in_colour_or_height(self):
        import struct
        import starfield_exterior_terrain as terrain
        n = 129
        def outside(field):
            h = [40.]*(n*n)
            paint = bytearray([255,0,0,0]*(n*n))
            if field:
                for y in range(8,n-8):
                    for x in range(9,22):
                        h[y*n+x] = 140.
                        paint[4*(y*n+x):4*(y*n+x)+4] = bytes([0,255,0,0])
            raw, _, _ = sf.adaptive_btd_mesh(h,n,n,(48,48,72,72),origin=(0,0),step=1,horizon=512)
            count = struct.unpack_from('<I',raw)[0]
            pts = list(struct.iter_unpack('<3f',raw[8:8+12*count]))
            self.assertEqual(next(z for x,z,y in pts if x==16 and y==-16),140. if field else 40.)
            return [(x,z,y) for x,z,y in pts if x<0 or -y<0 or x>=n or -y>=n],paint
        a,p0 = outside(False)
        b,p1 = outside(True)
        self.assertTrue(a)
        self.assertEqual(a,b)
        for plane in (p0,p1):
            self.assertEqual(terrain.perimeter_weights([plane],n,n),[[1.,0.,0.,0.]])

    def test_only_water_is_deferred_in_starfield_opaque_pass(self):
        def row(ref, model, sig):
            return dict(refr=ref, model=model, base=ref, base_signature=sig,
                        translation=[0,0,0], angles=[0,0,0], scale=1)
        rows=[row('1','Water/Water50m.nif','ACTI'), row('2','Docks/Other.nif','WATR'),
              row('3','Docks/Pump.nif','ACTI')]
        deferred=[]
        _, instances, _, _ = worker.build_cell_scene(rows, water_deferred=deferred)
        self.assertEqual([p['logical'] for p in instances], ['meshes/docks/pump.nif'])
        self.assertEqual([r['refr'] for r in deferred], ['1','2'])
        self.assertEqual(len(worker.build_cell_scene(rows)[1]), 3)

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
