"""Small xEdit wire fixtures: a clothed NPC is not a model-less marker."""
import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import bgs_scene_worker as W


def actor(form='00013485'):
    return dict(signature='ACHR', formId=form, base=dict(file='Skyrim.esm', formId='00013478',
                signature='NPC_', modelLogical='', editorId='InnActor'),
                position=dict(x=10, y=20, z=30, present=True), scale=1.25,
                rotation=dict(x=0, y=0, z=90, unit='degrees'))


class ActorWire:
    def __init__(self, female=True):
        self.female = female
        self.values = {
            ('00013478','RNAM'):'BretonRace [RACE:00013741]',
            ('00013478','ACBS\\Flags'):'Female, Unique' if female else 'Unique',
            ('00013478','DOFT'):'Farm [OTFT:0009D5DF]',
            ('00013478','NAM6'):'1.0', ('00013478','NAM7'):'50',
            ('00013741','WNAM'):'Skin [ARMO:00000D64]',
            ('00013741','DATA\\Female Height'):'0.95', ('00013741','DATA\\Male Height'):'1.0',
        }
        self.lists = {('0009D5DF','INAM'):['Farm [ARMO:0003452E]'],
            ('0003452E','Armature'):['Torso [ARMA:0003452C]'],
            ('00000D64','Armature'):['Skin [ARMA:00000D67]', 'Hands [ARMA:00000D6C]', 'Other [ARMA:00123456]']}
        for form,slot,stem in [('0003452C',32,'Clothes\\Farm\\Robe'),('00000D67',32,'Actors\\Torso'),
                              ('00000D6C',33,'Actors\\Hands'),('00123456',33,'Other')]:
            self.values[(form,'RNAM')] = 'Default [RACE:00000019]'
            self.values[(form,'BODT\\First Person Flags')] = f'{slot} - Part'
            self.values[(form,'Biped Model\\Female\\MOD3')] = stem+'F_1.nif'
            self.values[(form,'Biped Model\\Male\\MOD2')] = stem+'M_1.nif'
            self.lists[(form,'Additional Races')] = ['Race [RACE:00013741]'] if form!='00123456' else []

    def call(self, op, args):
        f=args['formId']; key=f,args.get('path','')
        if op=='cell.references':
            return {'ok':True,'result':{'cell':{'exterior':False},'references':[actor(),dict(actor('00013486'),initiallyDisabled=True)]}}
        if op=='records.winning_override':
            return {'ok':True,'result':{'locator':{'file':args['file'],'formId':f},'object':{'formId':f,'editorId':'Actor'}}}
        if op=='elements.get' and key in self.values:
            return {'ok':True,'result':{'object':{'value':self.values[key]}}}
        if op=='elements.children' and key in self.lists:
            return {'ok':True,'result':{'children':[{'object':{'value':v}} for v in self.lists[key]]}}
        return {'ok':False,'error':{'code':'element_not_found'}}


class ActorTests(unittest.TestCase):
    def test_gender_coverage_and_placement(self):
        for female,sex in [(True,'f'),(False,'m')]:
            wire=ActorWire(female)
            rows,receipt=W.interior_actors(wire,[{'fileName':'Skyrim.esm','loadOrderFileId':'00'}],
                                         'skyrim-ng',wire.call('cell.references',{'formId':'000133C6'})['result']['references'])
            models,instances,*_=W.build_cell_scene(rows)
            self.assertEqual(len(instances),3)
            self.assertEqual(len({i['refr'] for i in instances}),3)
            self.assertIn('meshes/actors/character/facegendata/facegeom/skyrim.esm/00013478.nif',models)
            self.assertIn('meshes/clothes/farm/robe'+sex+'_1.nif',models)
            self.assertIn('meshes/actors/hands'+sex+'_1.nif',models)
            # Skyrim actors face +Y at zero; positive heading is clockwise, so 90 faces +X.
            self.assertTrue(all(i['translation']==[10,20,30] and abs(i['angles'][2]+math.pi/2)<1e-6 for i in instances))
            self.assertTrue(all(i['matrix'][1] > 0 and abs(i['matrix'][5]) < 1e-6 for i in instances))
            self.assertTrue(all(abs(i['scale']-1.25*(.95 if female else 1.0))<1e-6 for i in instances))
            self.assertEqual(receipt[0]['mode'],'actor_bind_pose_approx')

    def test_other_games_and_disabled_actors_add_nothing(self):
        for game in ('fallout4','starfield'):
            self.assertEqual(W.interior_actors(None,[],game,[actor()]),([],[]))
        self.assertEqual(W.interior_actors(None,[],'skyrim-ng',[dict(actor(),deleted=True)]),([],[]))
