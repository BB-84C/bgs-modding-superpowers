import sys
import unittest
from pathlib import Path
from unittest.mock import patch
from types import SimpleNamespace

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'scripts'))
import exterior_records as edits
import cell_record_edits as room


class CellRecordEdits(unittest.TestCase):
    def setUp(self):
        self.cell={'file':'Skyrim.esm','formId':'000133C6'}
        self.row={'formId':'05000800', 'signature':'REFR','sourceFile':'Patch.esp',
                  'base':{'modelLogical':'meshes/chair.nif','formId':'000A4ABB'},
                  'position':{'x': -412.86,'y':357.34,'z':0},'rotation':{'x':0,'y':0,'z':30},'scale':1.}
        self.rows=[self.row]
        self.request=['Patch.esp:05000800']
        self.args=SimpleNamespace(game='skyrim-ng',cell=self.cell)

    def call(self,cmd,args):
        if cmd=='records.winning_override':
            return dict(ok=True,result=dict(locator=args,object={'signature':'REFR'}))
        if cmd=='records.get':
            return dict(ok=True,result=dict(relations={'parents':[{'object':{'signature':'CELL'},'locator':self.cell}]}))
        assert cmd=='cell.references'
        return dict(ok=True,result={'references':self.rows})

    def test_same_id_switches_model_then_deletes_without_an_asset(self):
        for nif in ['meshes/chair.nif','meshes/box.nif']:
            self.row['base']['modelLogical']=nif
            row,=edits.read_edits(self,self.args,self.request)
            self.assertEqual((row['action'],row['instance_id'],row['placement']['model']),('upsert','refr-05000800',nif))
            self.assertAlmostEqual(row['placement']['angles'][2],0.5235987756)
        self.row.pop('base')
        for key,state in [('initiallyDisabled','disabled'),('deleted','deleted')]:
            self.row[key]=True
            self.assertEqual(edits.read_edits(self,self.args,self.request)[0]['action'],state)

    def test_new_full_id_does_not_hide_a_legacy_instance_with_the_same_local_id(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            control={'state_revision':0,'next_sequence':1,'pid':42,
                     'room_source':{'game':'skyrim-ng','cell':self.cell,
                                    'originals':{'00000800':{'id':'refr-000800'}}}}
            args=SimpleNamespace(xedit_pid=777,record=self.request,timeout=1)
            p=Path(tmp)
            with patch.object(room.xedit_pipe,'XeditPipe') as wire, \
                 patch.object(room,'export_one',return_value={'sha256':'abc'}) as export, \
                 patch.object(room.W,'exchange') as exchange, \
                 patch.object(room.W,'save_control'):
                wire.return_value.__enter__.return_value=self
                exchange.return_value=dict(sequence=1,state_revision=1,result={'records':[
                    dict(id='refr-05000800',draws=1,sha256='abc')]})
                r=room.apply(args,dict(session_dir=p),control)
                self.assertEqual(exchange.call_args.args[3]['records'][0]['original'],'')
                self.assertEqual(r['updates'][0]['base'],'000A4ABB')
                self.assertEqual(export.call_count,1)
                self.assertFalse((p/'record-edits/1').exists())
                self.row['deleted']=True
                exchange.return_value['result']['records'][0].update(draws=0,sha256='')
                self.assertEqual(room.apply(args,dict(session_dir=p),control)['updates'][0]['draws'],0)
                self.assertEqual(export.call_count,1)

    def test_placement_shortcut_refuses_modified_deleted_or_nonresident_models(self):
        row,=edits.read_edits(self,self.args,self.request)
        ctx=dict(originals={'05000800':dict(id='refr-000800',model='meshes/chair.nif',base='000A4ABB')})
        self.assertTrue(room.unchanged_model(row,ctx,{'refr-000800'},{}))
        self.assertFalse(room.unchanged_model(row,ctx,set(),{}))
        self.assertFalse(room.unchanged_model(row,ctx,{'refr-000800'},{'05000800':{}}))
        self.assertFalse(room.unchanged_model(dict(row,action='deleted'),ctx,{'refr-000800'},{}))
        row['placement']['base']='000A0DB5'
        self.assertFalse(room.unchanged_model(row,ctx,{'refr-000800'},{}))

    def test_export_failure_precedes_publication_and_does_not_mutate_known_state(self):
        import tempfile
        import copy
        with tempfile.TemporaryDirectory() as tmp:
            ctx=dict(game='skyrim-ng',cell=self.cell,originals={})
            ctrl=dict(room_source=ctx,pid=12,state_revision=8,next_sequence=9,
                      record_overlays={'05000800':{'action':'upsert','draws':10}})
            before=copy.deepcopy(ctrl)
            args=SimpleNamespace(record=self.request,xedit_pid=7,timeout=1)
            with patch.object(room.xedit_pipe,'XeditPipe') as wire, \
                 patch.object(room,'export_one',side_effect=ValueError('bad model')), \
                 patch.object(room.W,'exchange') as exchange:
                wire.return_value.__enter__.return_value=self
                with self.assertRaisesRegex(ValueError,'bad model'):
                    room.apply(args,dict(session_dir=Path(tmp)),ctrl)
                exchange.assert_not_called()
                self.assertEqual(ctrl,before)
                self.assertFalse((Path(tmp)/'record-edits/9').exists())

    def test_package_ack_mismatch_is_not_a_successful_swap(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            ctx=dict(game='skyrim-ng',cell=self.cell,originals={})
            ctrl=dict(room_source=ctx,pid=12,state_revision=8,next_sequence=9)
            args=SimpleNamespace(record=self.request,xedit_pid=7,timeout=1)
            with patch.object(room.xedit_pipe,'XeditPipe') as wire, \
                 patch.object(room,'export_one',return_value={'sha256':'expected'}), \
                 patch.object(room.W,'exchange') as exchange, patch.object(room.W,'save_control') as save:
                wire.return_value.__enter__.return_value=self
                exchange.return_value=dict(result={'records':[dict(id='refr-05000800',draws=1,sha256='wrong')]})
                with self.assertRaisesRegex(ValueError,'did not adopt'):
                    room.apply(args,dict(session_dir=Path(tmp)),ctrl)
                self.assertNotIn('record_overlays',ctrl)
                save.assert_not_called()
                self.assertTrue((Path(tmp)/'record-edits/9').is_dir())

    def test_missing_or_wrong_cell_never_means_deleted(self):
        self.rows=[]
        with self.assertRaisesRegex(ValueError,'roster'):
            edits.read_edits(self,self.args,self.request)
        self.args.cell=dict(self.cell,formId='00001000')
        with self.assertRaisesRegex(ValueError,'active interior'):
            edits.read_edits(self,self.args,self.request)
