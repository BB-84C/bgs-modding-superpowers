"""CPU-only tests. Optional --fixture/--input/--oracle-root check real raw input.

No native executable or graphics device is started. No implicit temporary paths.
"""
import argparse
import copy
import hashlib
import struct
from pathlib import Path
import unittest
from unittest import mock

import classic_cli_acceptance as classic


class MetadataTests(unittest.TestCase):
    def test_complete_vector_and_scalar(self):
        raw=struct.pack('<I2f',9,.25,1.5)
        fields=[{'name':'count','offset':0,'length':4,'kind':'I'},
                {'name':'uv','offset':4,'length':8,'kind':'f[2]'}]
        metadata={'fields':[{'source_offset':0,'width':4,'value':9},
                            {'source_offset':4,'width':8,'value':[.25,1.5]}]}
        self.assertEqual(classic.verify_metadata_fields(metadata,raw,fields),2)
        bits=copy.deepcopy(metadata);bits['fields'][1]['raw_bits']=list(struct.unpack_from('<2I',raw,4))
        self.assertEqual(classic.verify_metadata_fields(bits,raw,fields),2)
        bits['fields'][1]['raw_bits'][0]^=1
        with self.assertRaisesRegex(AssertionError,'float bits'):
            classic.verify_metadata_fields(bits,raw,fields)
        split={'fields':[metadata['fields'][0],{'source_offset':4,'width':4,'value':.25},
                         {'source_offset':8,'width':4,'value':1.5}]}
        self.assertEqual(classic.verify_metadata_fields(split,raw,fields),2)
        for broken in ({'fields':split['fields'][:-1]},
                       {'fields':[metadata['fields'][0],{'source_offset':4,'width':8,'value':[.25,2]}]},
                       {'fields':[{'source_offset':1,'width':4,'value':9},metadata['fields'][1]]}):
            with self.assertRaisesRegex(AssertionError,'accurate complete source field'):
                classic.verify_metadata_fields(broken,raw,fields)

    def test_combined_wire_string_records(self):
        raw=struct.pack('<II',1,2)+b'a\0'
        fields=[{'name':'count','offset':0,'length':4,'kind':'I'},
                {'name':'texture[0].length','offset':4,'length':4,'kind':'I'},
                {'name':'texture[0]','offset':8,'length':2,'kind':'string-bytes'}]
        metadata={'fields':[{'source_offset':0,'width':4,'value':1},
                            {'source_offset':4,'width':6,'value':'a'}]}
        self.assertEqual(classic.verify_metadata_fields(metadata,raw,fields),3)
        for width,value in ((5,'a'),(6,'b')):
            wrong=copy.deepcopy(metadata);wrong['fields'][1].update(width=width,value=value)
            with self.assertRaises(AssertionError):classic.verify_metadata_fields(wrong,raw,fields)

    def test_local_trs_order(self):
        raw=struct.pack('<3f9ff',3,4,5,0,-1,0,1,0,0,0,0,1,2)
        block={'fields':[{'name':'translation','offset':0,'length':12,'kind':'f[3]'},
                         {'name':'rotation','offset':12,'length':36,'kind':'f[9]'},
                         {'name':'scale','offset':48,'length':4,'kind':'f'}]}
        matrix=classic.local_matrix(raw,block)
        self.assertEqual(classic.shared.matvec(matrix,[1,0,0]),[3,6,5,1])

    def test_source_front_uses_authored_normals(self):
        data={'positions':[[0,0,0],[1,0,0],[0,0,1]],'indices':[0,1,2],
              'normals':[[0,-1,0]]*3,'world':[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}
        proof=classic.source_front(data,{'yaw_degrees':0,'pitch_degrees':0},7)
        self.assertEqual(proof['front_triangle_ids'],['7:0'])
        self.assertEqual(proof['normal_count'],3)
        data['indices']=[0,2,1]
        with self.assertRaisesRegex(AssertionError,'authored normal'):
            classic.source_front(data,{'yaw_degrees':0,'pitch_degrees':0},7)

    def test_three_games_capabilities_and_planned_sf(self):
        data={'commands':['inspect','render-asset'],'games':['fallout4','skyrim-se-classic','skyrim-ng'],
              'planned_games':['starfield'],'providers':['frozen-root'],'graphics_device_created':False}
        classic.shared.capability_assertions(data)
        for games in (['fallout4'],['fallout4','skyrim-se-classic'],['fallout4','skyrim-se-classic','starfield'],
                      ['fallout4','skyrim-se-classic','skyrim-ng','skyrim-ng']):
            wrong=dict(data,games=games)
            with self.assertRaises(AssertionError):classic.shared.capability_assertions(wrong)
        for planned in ([],['skyrim-ng','starfield'],['starfield','starfield']):
            with self.assertRaises(AssertionError):classic.shared.capability_assertions(dict(data,planned_games=planned))

    def test_ng_qualification_view_keeps_own_identity(self):
        qualified={'origin':{'input_line':'NG','game_version':'declared-game','CK_version':'declared-ck'},
                   'nif':{'identity':{'sha256':'own-nif'}},
                   'material':{'shape':{'index':4},'shader_index':7,'texture_set':9,
                               'texture_slots':['Textures\\Synthetic\\Ng.dds']},
                   'diffuse':{'identity':{'sha256':'own-dds'},'last_mip':[2,2]}}
        fields={'footer':[{'name':'roots','value':[3]}]}
        before=copy.deepcopy(qualified)
        view=classic.qualification_view('skyrim-ng',qualified,fields)
        self.assertEqual(view['nif_sha256'],'own-nif');self.assertEqual(view['dds_sha256'],'own-dds')
        self.assertEqual(view['linkage'],{'node':3,'shape':4,'shader':7,'texture_set':9,
                                        'path':'textures/synthetic/ng.dds'})
        self.assertEqual(view['texture']['last_mip'],[2,2]);self.assertEqual(qualified,before)
        for broken in ({'schema':'classic-fixture-qualification/v1','nif_sha256':'own-nif','dds_sha256':'classic-dds'},
                       dict(qualified,origin={'input_line':'classic'})):
            with self.assertRaises((AssertionError,KeyError)):
                classic.qualification_view('skyrim-ng',broken,fields)
        with self.assertRaises(AssertionError):
            classic.qualification_view('skyrim-ng',qualified,{'footer':[{'name':'roots','value':[0,3]}]})

    def test_oracle_game_is_explicit_not_header_detection(self):
        qualified={'schema':'classic-fixture-qualification/v1','nif_sha256':'nif','dds_sha256':'classic'}
        self.assertIs(classic.qualification_view('skyrim-se-classic',qualified,{}),qualified)
        for game in ('skyrim-le','starfield','fallout4',''):
            with self.assertRaises(ValueError):classic.qualification_view(game,qualified,{})

    def test_ng_source_manifest_requires_explicit_hash_reference(self):
        origin={'input_line':'NG'}
        policy={'origin':origin,'manifest':{'path':'pinned-source-manifest.json',
                                           'sha256':hashlib.sha256(b'{"files":["source"]}').hexdigest()}}
        with mock.patch.object(classic,'read_json',return_value=policy), \
             mock.patch.object(Path,'read_bytes',return_value=b'{"files":["source"]}') as raw:
            self.assertEqual(classic.source_manifest(Path('oracle'),'skyrim-ng',origin),{'files':['source']})
            raw.assert_called_once()
            policy['manifest']['sha256']='wrong'
            with self.assertRaisesRegex(AssertionError,'source manifest SHA'):
                classic.source_manifest(Path('oracle'),'skyrim-ng',origin)
        with mock.patch.object(classic,'read_json',return_value={'origin':origin}):
            with self.assertRaises(KeyError):classic.source_manifest(Path('oracle'),'skyrim-ng',origin)

    def test_ng_source_policy_cannot_borrow_classic_origin(self):
        policy={'origin':{'input_line':'classic'},'manifest':{'path':'source.json','sha256':'unused'}}
        with mock.patch.object(classic,'read_json',return_value=policy),mock.patch.object(Path,'read_bytes') as raw:
            with self.assertRaisesRegex(AssertionError,'origin mismatch'):
                classic.source_manifest(Path('oracle'),'skyrim-ng',{'input_line':'NG'})
            raw.assert_not_called()

    def test_oracle_rejects_unsupported_game_before_path_access(self):
        fixture=mock.Mock()
        with self.assertRaises(ValueError):classic.ClassicOracle(fixture,'meshes/test.nif',fixture,game='skyrim-le')
        fixture.resolve.assert_not_called()

    def test_ng_asset_check_does_not_accept_classic_game_marker(self):
        oracle=object.__new__(classic.ClassicOracle);oracle.game='skyrim-ng'
        with mock.patch.object(oracle,'values',return_value=(b'',[],[],[],[],[])):
            with self.assertRaises(AssertionError):
                oracle.check_asset({'game':'skyrim-se-classic','unsupported_features':[]},Path('owned-fixture'))

    def test_classic_schema_does_not_accept_ng_qualification(self):
        with self.assertRaises((AssertionError,KeyError)):
            classic.qualification_view('skyrim-se-classic',{'origin':{'input_line':'NG'}},{})

    def test_ng_schema_requires_its_own_diffuse_identity(self):
        qualified={'origin':{'input_line':'NG'},'nif':{'identity':{'sha256':'nif'}},
                   'material':{'shape':{'index':1},'shader_index':2,'texture_set':3,'texture_slots':['textures/owned.dds']},
                   'diffuse':{'last_mip':[2,2]}}
        with self.assertRaises(KeyError):
            classic.qualification_view('skyrim-ng',qualified,{'footer':[{'name':'roots','value':[0]}]})

    def test_classic_source_manifest_default_remains_unchanged(self):
        expected={'files':['pinned-classic-source']}
        with mock.patch.object(classic,'read_json',return_value=expected) as read:
            self.assertIs(classic.source_manifest(Path('oracle'),'skyrim-se-classic'),expected)
            read.assert_called_once_with(Path('oracle/source-ref/source-manifest.json'))


def main():
    p=argparse.ArgumentParser();p.add_argument('--fixture',type=Path);p.add_argument('--input');p.add_argument('--oracle-root',type=Path)
    p.add_argument('--game',default='skyrim-se-classic',choices=['skyrim-se-classic','skyrim-ng'])
    p.add_argument('--capabilities-only',action='store_true');a=p.parse_args()
    suite=unittest.TestSuite([MetadataTests('test_three_games_capabilities_and_planned_sf')]) if a.capabilities_only else unittest.defaultTestLoader.loadTestsFromTestCase(MetadataTests)
    result=unittest.TextTestRunner(verbosity=2).run(suite)
    if not result.wasSuccessful():return 1
    if a.fixture or a.input or a.oracle_root:
        assert a.fixture and a.input and a.oracle_root
        oracle=classic.ClassicOracle(a.fixture,a.input,a.oracle_root,game=a.game)
        raw,positions,uvs,indices,normals,world=oracle.values(a.fixture)
        assert positions==[v['position'] for v in oracle.geometry['vertices']]
        assert uvs==[v['uv'] for v in oracle.geometry['vertices']] and indices==oracle.geometry['indices']
        proof=classic.source_front({'positions':positions,'indices':indices,'normals':normals,'world':world},
                                   {'yaw_degrees':35,'pitch_degrees':25},oracle.shape['index'])
        assert proof['triangle_count']==oracle.geometry['triangle_count']
        import json
        print(json.dumps({'cpu_raw_oracle':'passed','vertices':len(positions),'triangles':len(indices)//3,
                          'source_front':proof,'native_execution':False,'graphics_device_created':False}))
    return 0


if __name__=='__main__':raise SystemExit(main())
