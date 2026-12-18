"""Starfield interior part sets: byte union and retry/identity controls."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import starfield_interior_parts as parts


def rows(*names):
    return [dict(logical=n, refr=f'actor-{i:08X}-00', translation=[i, 0, 0]) for i, n in enumerate(names)]


class InteriorParts(unittest.TestCase):
    def test_duplicate_assets_count_once_and_all_placements_survive(self):
        group = rows('a', 'b', 'a', 'large', 'c')
        assets = {'a': {'1', 'shared'}, 'b': {'2', 'shared'}, 'large': {'3'}, 'c': {'4'}}
        sizes = {'shared': 2, '1': 2, '2': 2, '3': 9, '4': 5}
        plan = parts.plan(group, assets, sizes, cdb_bytes=1, byte_cap=11, max_instances=4)
        self.assertEqual([[r['logical'] for r in b] for b in plan], [['a','a','b'], ['large'], ['c']])
        self.assertCountEqual([r['refr'] for b in plan for r in b], [r['refr'] for r in group])

    def test_one_oversize_model_gets_a_private_batch_and_repeats_split(self):
        group = rows('a','a','a','b','large','c')
        sizes = dict(a=1,b=1,c=1,large=20)
        plan = parts.plan(group, {k:{k} for k in sizes}, sizes, cdb_bytes=1, byte_cap=10, max_instances=2)
        self.assertTrue(all(len(b)<=2 for b in plan))
        self.assertEqual([b for b in plan if any(i['logical']=='large' for i in b)], [[group[4]]])
        self.assertCountEqual([r['refr'] for b in plan for r in b], [r['refr'] for r in group])

    def test_retry_never_publishes_the_refused_batch(self):
        group = rows('a','b','c','d','e','f')
        calls = []
        def export(i, batch, mode):
            calls.append((i,len(batch),mode))
            if len(batch)>2:
                return {'ok':False,'error':{'code':'resource_limit','context':{
                    'name':'manifest_bytes','required':21,'limit':10}}}
            return {'ok':True,'data':{'skipped':[]}}
        published = list(parts.publish([group], export))
        self.assertEqual(calls[0],(0,6,False))
        self.assertEqual([x[0] for x in published], list(range(len(published))))
        self.assertCountEqual([r['refr'] for _,batch,_,_ in published for r in batch], [r['refr'] for r in group])

    def test_astral_lounge_draw_limit_requeues_without_a_duplicate(self):
        group = rows('stage', 'desk', 'desk', 'dancer', 'dancer', 'dancer')
        def export(i, batch, mode):
            if batch == group:
                return {'ok': False, 'error': {'code': 'resource_limit', 'context': {
                    'limit': 8192, 'requested': 552, 'used': 7888},
                    'message': 'Scene aggregate draw budget exceeded'}}
            self.assertFalse(mode)
            return {'ok': True, 'data': {'skipped': []}}
        published = list(parts.publish([group], export))
        self.assertGreater(len(published), 1)
        self.assertEqual([r['refr'] for _, batch, _, _ in published for r in batch], [r['refr'] for r in group])

    def test_singleton_uses_only_one_explicit_lod_fallback(self):
        group=rows('giant')
        def export(i,batch,mode):
            if mode:return {'ok':True,'data':{'skipped':[]}}
            return {'ok':False,'error':{'code':'unsupported_feature','context':{'skipped':[
                'giant:resource_limit:Scene distinct actual input byte budget exceeded']}}}
        published=list(parts.publish([group],export))
        self.assertEqual(len(published),1)
        self.assertTrue(published[0][3]);self.assertEqual(published[0][1],group)

    def test_aggregate_uses_larger_of_consumer_and_native_even_when_each_part_fits(self):
        totals = {'payload_bytes': 0, 'working_set_estimate_bytes': 0}
        def doc(estimate):
            return {'counts': {'geometry_bytes': 100, 'texture_bytes': 300, 'payload_bytes': 400},
                    'budgets': [{'name': 'working_set_headroom_bytes', 'observed': 16},
                                {'name': 'working_set_estimate_bytes', 'observed': estimate},
                                {'name': 'unique_input_bytes', 'observed': 409}]}
        parts.account(doc(800), 16, totals)
        parts.account(doc(1300), 16, totals)
        self.assertEqual(totals['payload_bytes'], 832)
        self.assertEqual(totals['working_set_estimate_bytes'], 1244 + 1300)
        with self.assertRaisesRegex(ValueError, 'resident budget'):
            parts.account(doc(parts.MAX_WORKING), 16, totals)

    def test_model_scan_uses_one_instance_and_freezes_spaced_paths(self):
        from tempfile import TemporaryDirectory
        group = rows('a', 'a', 'b', 'c')
        calls = []
        def discover(i, entries):
            calls.append([r['logical'] for r in entries])
            return {'model_assets': {r['logical']: ['shared texture.dds'] for r in entries}}
        with TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'shared texture.dds').write_bytes(b'0123456789')
            result = parts.discover_batches(group, discover, root, cdb_bytes=0, max_instances=3, max_models=2)
            self.assertEqual(calls, [['a', 'b'], ['c']])
            self.assertEqual([len(p) for p in result], [3, 1])

    def test_partial_spill_is_not_recorded_as_a_missing_model(self):
        group = rows('a', 'b', 'b')
        def export(i, batch, mode):
            self.assertFalse(mode)
            return {'ok': True, 'data': {'skipped': ['b:' + parts.STARFIELD_INPUT_SPILL] if i == 0 else [],
                    'budgets': [{'name':'unique_input_bytes', 'observed': 9, 'limit': 10}]}}
        published = list(parts.publish([group], export))
        self.assertEqual([r[1] for r in published], [group[:1], group[1:]])
        self.assertEqual(published[0][2]['data']['skipped'], [])

    def test_empty_isolated_part_is_accounted_without_a_pin_or_index_gap(self):
        def export(i, batch, mode):
            if batch[0]['logical'] == 'bad':
                return {'ok': False, 'error': {'code': 'unsupported_feature',
                        'message': 'Every model in the roster was skipped',
                        'context': {'skipped': ['bad:unsupported_format:Only BGSM version 2 is covered']}}}
            return {'ok': True, 'data': {'skipped': []}}
        degraded = []
        published = list(parts.publish([rows('bad', 'bad'), rows('a'), rows('bad'), rows('b')],
                                       export, degraded=degraded))
        self.assertEqual([r[0] for r in published], [0, 1])
        self.assertEqual([r['instances'] for r in degraded], [2, 1])
        self.assertEqual(degraded[0]['reason'], 'unsupported_format')
        with self.assertRaisesRegex(ValueError, 'Every model'):
            list(parts.publish([rows('bad')], export, degraded=[]))
        with self.assertRaisesRegex(ValueError, 'Every model'):
            list(parts.publish([rows('bad', 'good'), rows('a')], export, degraded=[]))

    def test_no_retry_for_unrelated_error_or_duplicate_instance(self):
        with self.assertRaisesRegex(ValueError,'Duplicate'):
            parts.plan(rows('x')*2,{'x':set()},{},cdb_bytes=1)
        calls=[]
        def export(i,batch,mode):
            calls.append(i);return {'ok':False,'error':{'code':'unsafe_path'}}
        with self.assertRaisesRegex(ValueError,'unsafe_path'):
            list(parts.publish([rows('a','b')],export))
        self.assertEqual(calls,[0])
