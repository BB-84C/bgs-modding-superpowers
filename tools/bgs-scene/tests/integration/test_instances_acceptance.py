"""CPU-only instance math/provenance/argv and raw candidate qualification."""
import argparse
import copy
import io
import json
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest import mock

import instances_acceptance as inst


def model(block=4):
    return {'positions':[[-1,0,-1],[1,0,-1],[-1,0,1]],'uvs':[[0,0],[1,0],[0,1]],'indices':[0,1,2],
            'normals':[[0,-1,0]]*3,'world':inst.sf.IDENTITY[:],'block_index':block,
            'material':{'uv_scale':[1,1],'uv_offset':[0,0],'wrap_u':True,'wrap_v':True,'alpha':1,'alpha_blend':False,
                        'alpha_test':False,'two_sided':False,'z_write':True,'z_test':True,'root_template':'unit',
                        'diffuse_logical':'textures/control.dds'}}


def fake_source():
    root=Path(__file__).resolve().parent/'cpu-model-not-created'
    nif={'logical_path':'meshes/control.nif','physical_path':str(root/'meshes/control.nif'),'sha256':'nif','size':1}
    tex={'logical_path':'textures/control.dds','physical_path':str(root/'textures/control.dds'),'sha256':'tex','size':1}
    models=[model(4),model(6)];models[1]['world'][3]=.1
    surfaces=[]
    for value in models:
        surface=dict(value,vertex_count=3,triangle_count=1,world_matrix=value['world'],diffuse={'source':tex})
        surface['material']=dict(value['material'],source=nif);surfaces.append(surface)
    return SimpleNamespace(models=models,asset={'surfaces':surfaces},a=SimpleNamespace(input='meshes/control.nif'),sources=lambda root:[nif,tex])


def payload(source,placements):
    models=inst.expanded(source.models,placements);files=source.sources(None);surfaces=[]
    for item in models:
        original=source.asset['surfaces'][item['source_surface_index']]
        surfaces.append(dict(copy.deepcopy(original),world_matrix=item['world']))
    preview={'scope':inst.SCOPE,'coordinate_authority':inst.AUTHORITY,'same_asset_repeated':True,
             'matrix_convention':'row-major storage, column vectors; world=placement*source_world; T*Rz*Ry*Rx*S',
             'source_surface_count':len(source.models),'instance_count':len(placements),'surface_count':len(models),
             'placements':[{'instance_index':i,'id':p['id'],'placement_matrix':inst.matrix(p)} for i,p in enumerate(placements)],
             'surface_sources':[{'instance_index':m['instance_index'],'source_surface_index':m['source_surface_index'],
                                 'surface_index':i,'instance_id':m['instance_id'],'world_matrix':m['world'],
                                 'source_world':source.models[m['source_surface_index']]['world']} for i,m in enumerate(models)]}
    return {'instance_preview':preview,'asset':{'surface_count':len(models),'surfaces':surfaces,'required_files':files,'nif':files[0],
        'vertex_count':sum(len(m['positions']) for m in models),'triangle_count':sum(len(m['indices'])//3 for m in models),
        'world_bounds':dict(inst.bounds(models),valid=True),
        'metadata':{'scope':inst.SCOPE,'coordinate_authority':inst.AUTHORITY,'same_asset_repeated':True,'source_metadata':{}}}}


class InstanceTests(unittest.TestCase):
    def test_degrees_scale_and_source_composition_known_point(self):
        placed=inst.placement('id',(3,4,5),(0,0,90),2)
        source=inst.sf.IDENTITY[:];source[3]=1
        combined=inst.mul(inst.matrix(placed),source)
        inst.close(inst.shared.matvec(combined,[1,0,0])[:3],[3,8,5])
        self.assertNotEqual(inst.shared.matvec(inst.mul(source,inst.matrix(placed)),[1,0,0])[:3],[3,8,5])
        inst.close(inst.shared.matvec(inst.matrix(inst.placement('x',r=(90,0,0))),[0,1,0])[:3],[0,0,1])

    def test_two_ids_four_surfaces_and_source_indices_not_blocks(self):
        source=fake_source();placements=[inst.placement('Left/源'),inst.placement('left',(3,0,0))]
        value=payload(source,placements);models=inst.verify_instance_data(value,source,placements,Path(__file__).parent)
        self.assertEqual([m['block_index'] for m in models],[4,6,4,6])
        self.assertEqual([m['instance_id'] for m in models],['Left/源','Left/源','left','left'])
        wrong=copy.deepcopy(value);wrong['instance_preview']['surface_sources'][2]['source_surface_index']=4
        with self.assertRaises(AssertionError):inst.verify_instance_data(wrong,source,placements,Path(__file__).parent)
        wrong=copy.deepcopy(value);wrong['instance_preview']['placements'][1]['id']='Left/源'
        with self.assertRaises(AssertionError):inst.verify_instance_data(wrong,source,placements,Path(__file__).parent)

    def test_output_source_world_cannot_replace_raw_truth(self):
        source=fake_source();placements=[inst.placement('id',(1,2,3),(0,0,90),2)]
        value=payload(source,placements);wrong=copy.deepcopy(value)
        wrong['instance_preview']['surface_sources'][0]['source_world'][3]+=9
        with self.assertRaises(AssertionError):inst.verify_instance_data(wrong,source,placements,Path(__file__).parent)

    def test_arrays_material_and_composed_world_all_checked(self):
        source=fake_source();placements=[inst.placement('id',(1,0,0))]
        value=payload(source,placements)
        for key,changed in [('positions',[[0,0,0]]*3),('uvs',[[.5,.5]]*3),('indices',[0,2,1]),('world_matrix',inst.sf.IDENTITY[:])]:
            wrong=copy.deepcopy(value);wrong['asset']['surfaces'][0][key]=changed
            with self.subTest(key=key),self.assertRaises(AssertionError):inst.verify_instance_data(wrong,source,placements,Path(__file__).parent)
        wrong=copy.deepcopy(value);wrong['asset']['surfaces'][0]['material']['uv_scale']=[2,2]
        with self.assertRaises(AssertionError):inst.verify_instance_data(wrong,source,placements,Path(__file__).parent)

    def test_identity_stays_explicit_and_reorder_keeps_identity(self):
        source=fake_source();identity=[inst.placement('Explicit/用户')]
        value=payload(source,identity);inst.verify_instance_data(value,source,identity,Path(__file__).parent)
        self.assertEqual(value['instance_preview']['placements'][0]['id'],'Explicit/用户')
        placements=[inst.placement('A'),inst.placement('B',(3,0,0))]
        reverse=list(reversed(placements));rows=inst.expanded(source.models,reverse)
        self.assertEqual([r['instance_id'] for r in rows],['B','B','A','A'])
        self.assertEqual([r['instance_index'] for r in rows],[0,0,1,1])

    def test_actual_argument_builder_group_width_and_camera_uniqueness(self):
        root=Path(__file__).resolve().parent/'argv-only-not-created'
        camera={'target':[0,0,0],'vertical_span':10,'yaw_degrees':35,'pitch_degrees':25}
        for game in inst.GAMES:
            a=SimpleNamespace(game=game,fixture=root,input='meshes/control.nif',cdb=root/'external.cdb',geometry_block=7,mesh_slot=0)
            values=inst.arguments(a,render=True,out=root/'output',camera=camera,placements=[inst.placement('A'),inst.placement('B')])
            at=1;flags=[];ids=[]
            while at<len(values):
                flag=values[at];flags.append(flag)
                if flag=='--instance':ids.append(values[at+1]);self.assertEqual(len(values[at+1:at+9]),8);at+=9
                else:at+=2
            unique=[f for f in flags if f!='--instance'];self.assertEqual(len(unique),len(set(unique)));self.assertEqual(ids,['A','B'])
            requests=inst.negative_requests(a,root,[inst.placement('A')],root/'raw')
            self.assertEqual(len(requests),48 if game=='starfield' else 43)
            limit=next(argv for name,argv,_ in requests if name=='n-limit');self.assertEqual(limit.count('--instance'),65)
            self.assertTrue(all('unopened' in str(argv) for name,argv,_ in requests if name.startswith(('n-','dup-'))))

    def test_path_preflight_and_unowned_write_fail_without_side_effect(self):
        work=Path(__file__).resolve().parent
        with mock.patch.object(Path,'mkdir',side_effect=AssertionError('no mkdir')):
            with self.assertRaises(ValueError):inst.output_preflight(work/('x'*220))
        with mock.patch.object(Path,'write_bytes',side_effect=AssertionError('no write')):
            with self.assertRaises(AssertionError):inst.checked_write(work,work.parent/'outside',b'not written')

    def test_independent_projection_and_finite_overlap_discrimination(self):
        models=[model()];plan=inst.layout(models);camera=inst.fitted_camera(inst.expanded(models,plan['base']))
        winners,hits,boxes,boundary=inst.sample_grid(inst.expanded(models,plan['base']),camera)
        inst.assert_disjoint(boxes);self.assertEqual({v['instance_id'] for v in winners.values()},{inst.LEFT,inst.RIGHT})
        overlap=inst.overlap_plan(models,plan,camera,inst.LEGACY_COLORS)
        self.assertGreater(len(overlap['samples']),10)
        self.assertEqual([p['id'] for p in overlap['placements']],[inst.LEFT,inst.RIGHT])
        for row in overlap['samples']:
            self.assertLess(row['near']['depth'],row['far']['depth']);self.assertLess(row['near']['draw'],row['far']['draw'])
            self.assertNotEqual(row['near_rgb'],row['far_rgb'])
        altered=inst.expanded(models,plan['translation']);_,_,newboxes,_=inst.sample_grid(altered,camera)
        self.assertEqual(boxes[inst.LEFT],newboxes[inst.LEFT]);self.assertNotEqual(boxes[inst.RIGHT],newboxes[inst.RIGHT])

    def test_unchanged_left_pixels_rejects_cross_instance_mutation(self):
        before=bytes([32,32,32,255])*128*128;after=bytearray(before)
        inst.unchanged_left(before,after,[10,10,40,40],128,128)
        after[(20*128+20)*4]=99
        with self.assertRaises(AssertionError):inst.unchanged_left(before,after,[10,10,40,40],128,128)

    def test_per_surface_backface_is_legal_without_dropping_source_draw(self):
        back=model(6);back['world']=inst.matrix(inst.placement('rotation',r=(0,0,180)))
        camera={'projection':'orthographic','target':[0,0,0],'vertical_span':4,'yaw_degrees':0,'pitch_degrees':0}
        proof=inst.source_front(back,camera)
        self.assertEqual(proof['front'],[]);self.assertEqual(proof['back'],[0])
        self.assertGreater(min(proof['cosines']),0)
        both=inst.expanded([model(4),back],[inst.placement('A')])
        self.assertEqual(len(both),2)
        winners,_,_,_=inst.sample_grid(both,camera)
        self.assertTrue(winners);self.assertTrue(all(row['source_surface_index']==0 for row in winners.values()))

    def test_depth_checker_rejects_far_surface_color_not_only_metadata(self):
        models=[model()];plan=inst.layout(models);camera=inst.fitted_camera(inst.expanded(models,plan['base']))
        overlap=inst.overlap_plan(models,plan,camera,inst.LEGACY_COLORS)
        winners,hits,_,boundary=inst.sample_grid(inst.expanded(models,overlap['placements']),camera)
        raw=bytearray(bytes([0,0,0,255])*1280*720)
        for (x,y),row in winners.items():
            uv=[value%1 for value in row['uv']];rgb=inst.LEGACY_COLORS[(2 if uv[1]>=.5 else 0)+(1 if uv[0]>=.5 else 0)]
            raw[(y*1280+x)*4:(y*1280+x)*4+3]=bytes(rgb)
        inst.score_pixels(raw,winners,hits,boundary,inst.LEGACY_COLORS)
        first=overlap['samples'][0];x,y=first['key'];raw[(y*1280+x)*4:(y*1280+x)*4+3]=bytes(first['far_rgb'])
        with self.assertRaises(AssertionError):inst.score_pixels(raw,winners,hits,boundary,inst.LEGACY_COLORS)


def counterfactuals():
    records=[]
    original_matrix=inst.matrix
    replacements={'matrix':lambda p:[original_matrix(p)[4*c+r] for r in range(4) for c in range(4)],
                  'verify_instance_data':lambda value,source,placements,root:inst.expanded(source.models,placements),
                  'unchanged_left':lambda *args:1000,'score_pixels':lambda *args:{'counts':{},'samples':[]}}
    for name,test in [('matrix','test_degrees_scale_and_source_composition_known_point'),
                      ('verify_instance_data','test_two_ids_four_surfaces_and_source_indices_not_blocks'),
                      ('unchanged_left','test_unchanged_left_pixels_rejects_cross_instance_mutation'),
                      ('score_pixels','test_depth_checker_rejects_far_surface_color_not_only_metadata')]:
        fake=replacements[name]
        stream=io.StringIO()
        with mock.patch.object(inst,name,fake):result=unittest.TextTestRunner(stream=stream).run(unittest.TestSuite([InstanceTests(test)]))
        assert result.failures and not result.errors and not result.wasSuccessful()
        records.append({'mutation':name,'expected_assertion_failure':True,'transcript':stream.getvalue()})
    return records


def raw_cases(path):
    results={}
    for item in inst.read(path):
        a=SimpleNamespace(**item['args'])
        for key in ('fixture','oracle_root','qualification','mesh_reader','material_oracle','cdb'):
            if getattr(a,key,None) is not None:setattr(a,key,Path(getattr(a,key)).resolve(strict=True))
        originals=[p for p in a.fixture.rglob('*') if p.is_file()]
        if a.cdb is not None:originals.append(a.cdb)
        protected_before={str(p):inst.inspection.digest(p) for p in originals}
        frame=inst.read(item['frame']);assert inst.inspection.digest(Path(item['frame']))==item['frame_sha256']
        source=inst.SourceOracle(a,frame['asset']);plan=inst.layout(source.models)
        camera=inst.fitted_camera(inst.expanded(source.models,plan['base']));palette=inst.sf.CHECKER_RGB if a.game=='starfield' else inst.LEGACY_COLORS
        cases={}
        for name in ('base','translation','rotation','scale','reorder','delete'):
            placements=plan[name];winners,hits,boxes,boundary=inst.sample_grid(inst.expanded(source.models,placements),camera)
            if name!='delete':inst.assert_disjoint(boxes)
            counts={}
            for row in winners.values():
                if inst.color(row,palette) is not None:counts[row['instance_id']]=counts.get(row['instance_id'],0)+1
            assert set(counts)=={p['id'] for p in placements} and all(n>30 for n in counts.values()), (a.game,name,counts)
            cases[name]={'source_visible_color_candidates':counts,'boxes':boxes}
        overlap=inst.overlap_plan(source.models,plan,camera,palette)
        protected_after={str(p):inst.inspection.digest(p) for p in originals};assert protected_before==protected_after
        results[a.game]={'source_surfaces':len(source.models),'camera':camera,'cases':cases,
                         'overlap_discriminating_candidates':len(overlap['samples']),'overlap_fraction':overlap['fraction'],
                         'native_execution':False,'old_frame_json_is_raw_checked_CPU_input_only':True,
                         'protected_before':protected_before,'protected_after':protected_after}
    return results


def main():
    p=argparse.ArgumentParser();p.add_argument('--counterfactuals',action='store_true');p.add_argument('--raw-config',type=Path);a=p.parse_args()
    result=unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(InstanceTests))
    if not result.wasSuccessful():return 1
    evidence={'unit_tests':result.testsRun,'native_execution':False}
    if a.raw_config:evidence['raw']=raw_cases(a.raw_config)
    if a.counterfactuals:evidence['counterfactuals']=counterfactuals()
    print(json.dumps(evidence,ensure_ascii=False));return 0


if __name__=='__main__':raise SystemExit(main())
