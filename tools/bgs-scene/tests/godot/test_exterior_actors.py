"""Exterior actor roster, ownership and leveled selection, without a live game."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import exterior_job_build as B
import bgs_scene_worker as W
from tes5_actor_preview import ActorGraph
from test_tes5_actor_preview import ActorWire, actor


class GuardWire(ActorWire):
    def call(self, op, args):
        if op == 'files.list':
            return {'ok': True, 'result': {'files': [{'fileName': 'Skyrim.esm', 'loadOrderFileId': '00'}]}}
        if op == 'cell.references':
            ref = actor()
            ref['position'].update(x=4300, y=-20)
            return {'ok': True, 'result': {'references': [ref, dict(ref, initiallyDisabled=True),
                dict(ref, formId='00013486', xesp={'formId':'00000012', 'oppositeOfParent':False})]}}
        if op == 'elements.children' and args['path'] == 'Leveled List Entries':
            choices = ['Armour [ARMO:0003452E]', 'Other [LVLI:000100AA]']
            if args['formId'] == '000100AA':
                choices = ['Hands [ARMO:00000D6C]']
            return {'ok':True,'result':{'children':[{'object':{'summary':v}} for v in choices]}}
        return super().call(op, args)


class ExteriorActors(unittest.TestCase):
    def test_placement_cell_keeps_one_actor_and_honors_parent(self):
        wire = GuardWire()
        wire.values['00000012', 'Record Header\\Record Flags'] = 'Persistent, Initially Disabled'
        actors = []
        rows = B.roster_from_pipe(wire,'Skyrim.esm','0000003C',(1,-1),(1,-1),actor_refs=actors)
        self.assertFalse(rows)
        import exterior_actors as A
        parts, receipts = A.resolve(wire,'skyrim-ng',actors)
        self.assertEqual([a['achr'] for a in receipts], ['00013485'])
        self.assertEqual(len(parts), 3)
        self.assertTrue(all(p['translation']==[4300,-20,30] for p in parts))
        self.assertTrue(all(p['instance_id'].startswith('actor-00013485-') for p in parts))
        self.assertGreater(W.build_cell_scene(parts)[1][0]['matrix'][1], 0)

    def test_leveled_outfit_expands_use_all_but_does_not_stack_random_variants(self):
        wire = GuardWire()
        wire.lists['0009D5DF','INAM'] = ['Uniform [LVLI:000100AB]']
        wire.values['000100AB','LVLF'] = 'Use All'
        graph = ActorGraph(wire, lambda form: 'Skyrim.esm')
        self.assertEqual(graph.outfit_armors('0009D5DF'), ['0003452E','00000D6C'])
        del wire.values['000100AB','LVLF']
        self.assertEqual(ActorGraph(wire, lambda form: 'Skyrim.esm').outfit_armors('0009D5DF'), ['0003452E'])

    def test_template_selects_one_concrete_face_but_preserves_placed_npc_identity(self):
        wire = ActorWire()
        wire.values['00013478', 'ACBS\\Template Flags'] = 'Traits, Stats'
        wire.values['00013478', 'TPLT'] = 'Template [NPC_:00032101]'
        wire.values['00032101', 'ACBS\\Template Flags'] = 'Traits'
        wire.values['00032101', 'TPLT'] = 'Guards [LVLN:00032102]'
        wire.lists['00032102','Leveled List Entries'] = ['Nord [NPC_:00032103]', 'Nord2 [NPC_:00032104]']
        wire.values['00032103', 'RNAM'] = 'Breton [RACE:00013741]'
        wire.values['00032103', 'ACBS\\Flags'] = 'Unique'
        info = {}
        parts = ActorGraph(wire, lambda form: 'Skyrim.esm').parts(actor(), info)
        self.assertEqual((info['npc'], info['preview_traits'], info['sex']), ('00013478','00032103','Male'))
        self.assertTrue(parts[0]['model'].endswith('/00032103.nif'))
        self.assertTrue(any(p['part']=='outfit' for p in parts))
        wire.values['00032101', 'TPLT'] = 'Loop [NPC_:00013478]'
        with self.assertRaisesRegex(ValueError, 'actor_template_cycle'):
            ActorGraph(wire, lambda form: 'Skyrim.esm').parts(actor(), {})

    def test_lod_parent_only_applies_when_declared(self):
        import exterior_actors as A
        class Wire:
            def call(self, op, args):
                self.assertion = (op,args)
                return {'ok':True, 'result':{'children': [
                    {'object': {'name':'WNAM - World','value':'Commonwealth [WRLD:0000003C]'}},
                    {'object': {'name':'PNAM - Flags','value':self.flags}}]}}
        wire = Wire()
        for flags, name in [('Use Map Data', 'diamondcity'), ('Use LOD Data, Use Map Data', 'commonwealth')]:
            wire.flags = flags
            self.assertEqual(A.lod_parent(wire, 'Fallout4.esm', '00000F94', 'diamondcity'), name)
            self.assertEqual(wire.assertion[1]['formId'], '00000F94')

    def test_package_has_independent_matrices_and_only_counts_admitted_parts(self):
        import exterior_actors as A
        wire = GuardWire()
        rows, actors = A.resolve(wire, 'skyrim-ng', [actor()])
        args = SimpleNamespace(game='skyrim-ng', exporter=None, worldspace='0000003C')
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            def emit(exe, argv, timeout):
                if argv == ['--help']:
                    return {'ok':True, 'data':{'tes5_idle_v1':True}}
                self.assertNotIn('--refr-list', argv)
                inputs = Path(argv[argv.index('--place-matrix-file')+1]).read_text().splitlines()
                identifiers = [line.split()[1] for line in inputs if line.startswith('place ')]
                self.assertEqual(identifiers, [p['instance_id'] for p in actors[0]['parts']])
                out = Path(argv[argv.index('--out')+1])
                out.mkdir()
                (out/'scene.json').write_text(json.dumps({'draws':[{'instance_id':identifiers[1]}]}))
                return {'ok':True, 'data':{}}
            with patch.object(W, '_exporter_payload', side_effect=emit):
                pins = A.export(args, root, rows, actors, lambda _paths: root)
            self.assertEqual(len(pins), 1)
            self.assertEqual([p['exported'] for p in actors[0]['parts']], [False,True,False])
            self.assertEqual(actors[0]['degraded'], 'actor_parts_not_exported')

    def test_stream_mounts_actor_package_only_when_its_cell_is_visible(self):
        from exterior_stream import CellCache, LiveWindow
        def export(cell):
            return {'packages': ['objects','actors'] if cell==(1,-1) else ['objects']}
        renderer = Mock()
        renderer.request.return_value = {}
        with CellCache(export) as cache:
            live = LiveWindow(renderer, cache, 1)
            for x in [1,2,1]:
                eye = [x*4096+100, 100, 20]
                live.camera({'id':str(x),'camera':{'eye':eye,'look_at':eye}})
                self.assertTrue(cache.wait_for((x,-1), 5))
                live.sync(force=True)
            start, away, back = [call.kwargs for call in renderer.request.call_args_list]
            self.assertEqual(start['mount']['1,-1']['packages'], ['objects','actors'])
            self.assertEqual(away['drop'], ['1,-1'])
            self.assertEqual(away['mount'], {'2,-1':{'packages':['objects']}})
            self.assertEqual(back['mount'], start['mount'])
            self.assertEqual(live.transitions[-1]['cache_hits'], [(1,-1)])

    def test_explicit_camera_uses_authored_height_without_vhgt(self):
        pose = dict(eye=[2400,-1450,-4400], look_at=[2400,-1460,-4200], up=[0,1,0], fov=65)
        land = {'cells': [{'grid': [0,1], 'height': {}}]}
        self.assertEqual(W.worldspace_camera(land,(0,1),(0,1),[],pose)['eye'], pose['eye'])
