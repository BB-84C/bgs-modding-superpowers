"""A LAND edit must consume the live winner without exporting unrelated objects."""
import json
from pathlib import Path
import sys
import tempfile
import threading
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import bgs_scene_worker as W
import exterior_records as E
import exterior_stream as S
import exterior_job_build as B


class LandRefresh(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.builder = object.__new__(S.StockBuilder)
        self.builder.worker, self.builder.classic = W, B
        self.builder.root = self.builder.directory = self.root
        self.builder.grass = False
        self.builder.input_lock = threading.Lock()
        self.builder.args = SimpleNamespace(file='Fallout4.esm', worldspace='0000003C', game='fallout4',
                                            asset_source=None, xedit_pid=234)
        self.builder.page_rows = {'00022DFD': {'status':'resolved', 'page':'road'}}
        self.builder.export = Mock(side_effect=AssertionError('no native REFR export for LAND'))
        self.receipt = dict(grid=[3,3], cell='0000DBC1', land='0000F4C0', sourceFile='Patch.esp',
                            previousSourceFile='Fallout4.esm')
        self.land = dict(grid=[3,3], cell=dict(formId='0000DBC1'), locator=dict(file='Patch.esp', formId='0000F4C0'),
                         height=dict(offset=110., rows=[[0]*33 for _ in range(33)]),
                         layers=[dict(kind='base', quadrant=q, layerIndex=q, texture=dict(formId='01000001',
                                 canonicalFormId='00022DFD')) for q in range(4)], alpha=[])
        self.doc = dict(worldspace={'file':'Fallout4.esm','formId':'0000003C'}, cells=[self.land])
        self.pipe = Mock()
        self.pipe.call.return_value = dict(ok=True,result=self.doc)
        p = patch('xedit_pipe.XeditPipe')
        p.start().return_value.__enter__.return_value = self.pipe
        self.addCleanup(p.stop)
        self.old = dict(land={'path':'original'}, terrain_pages={'path':'base'}, packages=[{'path':'mesh'}],
                        land_id='0000F4C0',cell_id='0000DBC1',placements=17)
        self.neighbor = dict(land={'path':'neighbor'},packages=[])
        self.cache = SimpleNamespace(ready={(3,3):self.old,(4,3):self.neighbor},cv=threading.Condition())
        self.renderer = Mock()
        self.renderer.request.side_effect = self.ack
        self.live = SimpleNamespace(cache=self.cache, mounted={(3,3),(4,3)},renderer=self.renderer)

    def ack(self, *, op, terrain):
        self.assertEqual(op, 'apply-land')
        self.assertEqual(list(terrain), ['3,3'])
        row = terrain['3,3']
        self.assertNotIn('packages',row)
        self.assertIs(self.cache.ready[(3,3)], self.old)
        doc = json.loads(Path(row['land']['path']).read_bytes())
        self.assertEqual(doc['cells'][0]['layers'][0]['texture']['formId'],'00022DFD')
        self.assertEqual(W.land_heights(doc)[(3,3)][16][16],880)
        self.assertIn('00022DFD',json.loads(Path(row['terrain_pages']['path']).read_bytes())['pages'])
        return dict(ok=True,seq=2,pid=43,land=dict(applied=['3,3'],regrounded=1),
                    land_pins={'3,3':[row['land']['sha256'],row['terrain_pages']['sha256']]})

    def apply(self, **kwargs):
        return E.apply_records(self.live,self.builder,kwargs.pop('records',None),1,
                               starfield=False,allow_land=True,**kwargs)

    def test_affected_drives_one_winning_read_and_retains_the_pin_for_reentry(self):
        second = dict(self.receipt,previousSourceFile='Patch.esp')
        response = self.apply(affected=[self.receipt,second])
        self.assertEqual(response['pid'],43)
        self.pipe.call.assert_called_once()
        command, args = self.pipe.call.call_args.args
        self.assertEqual(command,'terrain.land_layers')
        self.assertEqual(args['gridMin'],args['gridMax'])
        self.assertTrue(args['includeHeight'] and args['winning'] and args['includeGrass'])
        fresh = self.cache.ready[(3,3)]
        self.assertTrue(Path(fresh['land']['path']).is_file())
        self.assertIs(fresh['packages'],self.old['packages'])
        self.assertIs(self.cache.ready[(4,3)],self.neighbor)
        self.builder.export.assert_not_called()

    def test_resident_land_selector_is_also_accepted(self):
        self.assertEqual(self.apply(records=['Patch.esp:F4C0'])['land']['applied'],['3,3'])

    def test_refuses_changed_identity_and_unmounted_cells_before_publication(self):
        for bad in [[],[dict(self.receipt, grid=[4,3])],[dict(self.receipt,cell='0000FFFF')],
                    [dict(self.receipt,land='0000F4C1')],[dict(self.receipt,sourceFile='Stale.esp')],
                    [dict(self.receipt,grid=[3,True])],[dict(self.receipt,grid=[7,7])],
                    [dict(self.receipt,sourceFile='../outside.esp')]]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                self.apply(affected=bad)
        self.doc['worldspace']['formId']='00000050'
        with self.assertRaises(ValueError):
            self.apply(affected=[self.receipt])
        self.renderer.request.assert_not_called()
        self.assertIs(self.cache.ready[(3,3)],self.old)

    def test_second_write_replaces_only_the_previous_revision(self):
        self.apply(affected=[self.receipt])
        self.old = self.cache.ready[(3,3)]
        old_land = Path(self.old['land']['path'])
        result = E.apply_records(self.live,self.builder,None,2,starfield=False,allow_land=True,
                                 affected=[self.receipt])
        self.assertEqual(result['pid'],43)
        self.assertFalse(old_land.exists())
        self.assertTrue(Path(self.cache.ready[(3,3)]['land']['path']).is_file())
        self.assertIs(self.cache.ready[(4,3)],self.neighbor)

    def test_missing_revision_and_untrusted_payloads_do_not_destroy_original(self):
        with self.assertRaises(ValueError):
            self.apply(affected=[dict(self.receipt,heights=[])])
        self.land['height']['rows'].pop()
        with self.assertRaisesRegex(ValueError,'Incomplete LAND'):
            self.apply(affected=[self.receipt])
        self.renderer.request.assert_not_called()
        self.assertFalse((self.root/'land-edits'/'1').exists())
        self.assertIs(self.cache.ready[(3,3)],self.old)

    def test_wrong_ack_never_changes_the_reentry_cache(self):
        self.renderer.request.side_effect = None
        self.renderer.request.return_value = dict(pid=43,land_pins={'3,3':['stale','stale']})
        with self.assertRaisesRegex(RuntimeError,'acknowledge'):
            self.apply(affected=[self.receipt])
        self.assertIs(self.cache.ready[(3,3)],self.old)

    def test_read_only_btd_and_mixed_batches_never_publish(self):
        with self.assertRaises(ValueError):
            E.apply_records(self.live,self.builder,None,1,starfield=False,affected=[self.receipt])
        with self.assertRaises(ValueError):
            E.apply_records(self.live,self.builder,None,1,starfield=True,allow_land=True,affected=[self.receipt])
        with self.assertRaises(ValueError):
            self.apply(records=['Patch.esp:11111111'],affected=[self.receipt])
        self.renderer.request.assert_not_called()


if __name__ == '__main__':
    unittest.main()
