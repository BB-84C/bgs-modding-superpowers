"""Finite CPU checks and discriminating counterfactuals; never launch native."""
import argparse
import ast
import copy
import io
import inspect
import json
import math
from pathlib import Path
import struct
import unittest
from unittest import mock

import starfield_selected_render_acceptance as selected


def data():
    return {'positions':[[-1,0,-1],[1,0,-1],[-1,0,1]],'uvs':[[0,0],[1,0],[0,1]],
            'indices':[0,1,2],'normals':[[0,-1,0]]*3,'world':selected.IDENTITY[:]}


def camera():return {'projection':'orthographic','target':[0,0,0],'yaw_degrees':0,'pitch_degrees':0,'vertical_span':3}
def material():return {'uv_scale':[1,1],'uv_offset':[0,0],'wrap_u':True,'wrap_v':True,'two_sided':False}


def scope_asset():
    scope={'preview_expression':selected.EXPRESSION,'scene_scope':selected.SCOPE,'whole_weapon_claim':False}
    binding={'geometry_block':7,'mesh_slot':0,'static_lighting_property':True,
             'metadata':{'unselected_draws':[10,20]},'mesh_slots':[{'present':True}]*4}
    return {'game':'starfield','surface_count':1,'unsupported_features':[],'unconsumed_features':['other draws'],
            'metadata':dict(scope,binding=binding),'surfaces':[{'block_index':7,'metadata':scope.copy()}]}


def positive_render_requests():
    """Evaluate the REAL acceptance call sites and nested render argv expression.

    Only their argument expressions run, with CPU-only bound paths and camera.
    No acceptance IO/decoder/native call is executed. This deliberately follows
    the consumed call seam, so fixing an unused helper cannot make the test pass.
    """
    tree=ast.parse(inspect.getsource(selected.acceptance));function=tree.body[0]
    render=next(n for n in function.body if isinstance(n,ast.FunctionDef) and n.name=='render')
    sends=[n for n in ast.walk(render) if isinstance(n,ast.Call) and isinstance(n.func,ast.Name) and n.func.id=='call']
    assert len(sends)==1
    camera_value=dict(camera(),target=[.125,.25,-.5],vertical_span=1.75,yaw_degrees=35,pitch_degrees=25)
    base=Path(__file__).resolve().parent/'argv-only-not-created'
    env=dict(vars(selected),camera=camera_value,fixture=base/'f',checker=base/'c',uvroot=base/'u',transformed=base/'t')
    evaluate=lambda node:eval(compile(ast.Expression(node),'<actual-selected-acceptance-argv>','eval'),env)
    lock_assign=next(n for n in function.body if isinstance(n,ast.Assign) and any(isinstance(t,ast.Name) and t.id=='locks' for t in n.targets))
    env['locks']=evaluate(lock_assign.value)
    binding=lambda root:['--game','starfield','--root',root,'--input','meshes/control.nif',
                         '--cdb',base/'external.cdb','--geometry-block',7,'--mesh-slot',0]
    rows=[]
    for call in ast.walk(function):
        if not (isinstance(call,ast.Call) and isinstance(call.func,ast.Name) and call.func.id in ('render','positive') and
                call.args and isinstance(call.args[0],ast.Constant) and call.args[0].value in ('o','c','u','t','v','z')):continue
        label=call.args[0].value;root=evaluate(call.args[1]) if len(call.args)>1 else env['fixture']
        extras=evaluate(call.args[2]) if len(call.args)>2 else next((evaluate(k.value) for k in call.keywords if k.arg=='extra'),())
        env.update(args=binding,root=root,out=base/label,extra=extras)
        argv=evaluate(sends[0].args[1])
        rows.append({'label':label,'argv':list(map(str,argv))})
    assert sorted(r['label'] for r in rows)==['c','o','t','u','v','z']
    return rows,camera_value


class AcceptanceTests(unittest.TestCase):
    def test_actual_acceptance_positive_argv_unique_flags_and_camera_replacement(self):
        rows,source_camera=positive_render_requests()
        for row in rows:
            argv=row['argv'];self.assertEqual(argv[0],'render-geometry');self.assertEqual(len(argv)%2,1)
            flags=argv[1::2]
            self.assertEqual(len(flags),len(set(flags)),('duplicate actual positive render flag',row['label'],argv))
            values=dict(zip(flags,argv[2::2]))
            if row['label'] in ('c','u','t','v'):
                self.assertEqual([float(values['--target-'+axis]) for axis in 'xyz'],source_camera['target'])
                self.assertEqual(float(values['--span']),source_camera['vertical_span'])
                self.assertEqual(float(values['--yaw-deg']),70 if row['label']=='v' else source_camera['yaw_degrees'])
                self.assertEqual(float(values['--pitch-deg']),15 if row['label']=='v' else source_camera['pitch_degrees'])
            else:
                self.assertNotIn('--yaw-deg',values);self.assertNotIn('--pitch-deg',values)
    def test_raw_transform_not_transposed_and_parent_before_local(self):
        parent=selected.matrix_from_raw([3,4,5,0,-1,0,1,0,0,0,0,1,2])
        local=selected.matrix_from_raw([1,0,0,1,0,0,0,1,0,0,0,1,.5])
        world=selected.multiply(parent,local)
        self.assertEqual(selected.shared.matvec(world,[2,0,0]),[3,8,5,1])
        surface=dict(data(),vertex_count=3,triangle_count=1,world_matrix=world)
        wanted=dict(data(),world=world)
        selected.verify_numeric(surface,wanted)
        wrong=copy.deepcopy(surface);wrong['world_matrix']=[world[4*c+r] for r in range(4) for c in range(4)]
        with self.assertRaises(AssertionError):selected.verify_numeric(wrong,wanted)
        self.assertNotEqual(selected.multiply(local,parent),world)

    def test_all_uv_and_index_rows_checked_not_first_probe(self):
        surface=dict(data(),vertex_count=3,triangle_count=1,world_matrix=selected.IDENTITY[:])
        selected.verify_numeric(surface,data())
        for key,value in [('uvs',[[0,0],[1,0],[.25,1]]),('positions',[[-1,0,-1],[1,0,-1],[-1,0,2]]),('indices',[0,2,1])]:
            wrong=copy.deepcopy(surface);wrong[key]=value
            with self.subTest(key=key),self.assertRaises(AssertionError):selected.verify_numeric(wrong,data())

    def test_winding_is_authored_normal_not_renderer_label(self):
        proof=selected.source_front(data(),camera());self.assertEqual(proof['front'],[0])
        self.assertIs(proof['renderer_winding_metadata_used'],False)
        wrong=data();wrong['indices']=[0,2,1]
        with self.assertRaisesRegex(AssertionError,'packed normal'):selected.source_front(wrong,camera())

    def test_degenerate_triangles_preserved_not_deleted(self):
        sample=data();sample['indices'] += [0,0,1]
        proof=selected.source_front(sample,camera());self.assertEqual(proof['degenerate'],[1])
        self.assertEqual(proof['triangles'],2);self.assertEqual(sample['indices'],[0,1,2,0,0,1])

    def test_source_quantized_degeneracy_survives_float_projection_sliver(self):
        sample=data();sample['positions'] += [[0,0,0],[1,0,0],[2,1e-10,0]]
        sample['positions_q']=[[-1,0,-1],[1,0,-1],[-1,0,1],[0,0,0],[1,0,0],[2,0,0]]
        sample['normals'] += [[0,0,-1]]*3;sample['indices'] += [3,4,5]
        proof=selected.source_front(sample,camera());self.assertEqual(proof['degenerate'],[1])
        self.assertEqual(len(sample['indices']),6)

    def test_scope_cannot_be_upgraded_to_whole_geometry(self):
        asset=scope_asset();selected.verify_scope(asset,7,0)
        for field,value in [('whole_weapon_claim',True),('scene_scope','whole-asset'),('preview_expression','full-shader')]:
            wrong=copy.deepcopy(asset);wrong['metadata'][field]=value
            with self.subTest(field=field),self.assertRaises(AssertionError):selected.verify_scope(wrong,7,0)
        wrong=copy.deepcopy(asset);wrong['surfaces']*=2;wrong['surface_count']=2
        with self.assertRaises(AssertionError):selected.verify_scope(wrong,7,0)
        wrong=copy.deepcopy(asset);wrong['metadata']['binding']['geometry_block']=10
        with self.assertRaises(AssertionError):selected.verify_scope(wrong,7,0)

    def test_checked_roster_adds_commands_not_whole_asset_support(self):
        games=['fallout4','skyrim-se-classic','skyrim-ng']
        doc={'commands':['capabilities','help','inspect','render-asset','inspect-material','inspect-mesh','inspect-geometry','render-geometry','inspect-membership','inspect-diagnostic-scene','render-diagnostic-scene','inspect-lit-geometry','render-lit-geometry','inspect-lit-object','render-lit-object','inspect-lit-scene','render-lit-scene'],
             'games':games,'planned_games':['starfield'],'providers':['frozen-root'],'graphics_device_created':False,
             'command_game_support':{'inspect':games,'render-asset':games,**{c:['starfield'] for c in
                   ('inspect-material','inspect-mesh','inspect-geometry','render-geometry','inspect-membership','inspect-diagnostic-scene','render-diagnostic-scene','inspect-lit-geometry','render-lit-geometry','inspect-lit-object','render-lit-object','inspect-lit-scene','render-lit-scene')}},
             'selected_geometry_games':['starfield'],'selected_geometry':{'preview_expression':selected.EXPRESSION,
                 'scene_scope':selected.SCOPE,'whole_weapon_claim':False}}
        selected.inspection.roster(doc)
        for change in ({'commands':doc['commands'][:-2]},{'games':games+['starfield']},{'selected_geometry_games':[]}):
            with self.assertRaises(AssertionError):selected.inspection.roster(dict(doc,**change))
        wrong=copy.deepcopy(doc);wrong['command_game_support']['render-geometry']=games
        with self.assertRaises(AssertionError):selected.inspection.roster(wrong)

    def test_path_gate_before_mkdir_and_utf16_supplementary_count(self):
        path=Path(__file__).resolve().parent/'not-created'
        with mock.patch.object(Path,'mkdir',side_effect=AssertionError('must not create directories')):
            proof=selected.output_preflight(path);self.assertLessEqual(proof['maximum_stage_utf16_units'],239)
            with self.assertRaises(ValueError):selected.output_preflight(path/('x'*240))
        self.assertEqual(selected.output_preflight(path/'\U0001f600')['maximum_stage_utf16_units'],proof['maximum_stage_utf16_units']+3)

    def test_checker_raw_is_dx10_72_one_mip_and_all_quadrants_opaque_nonblack(self):
        raw=selected.checker_dds();self.assertEqual(len(raw),148+2048)
        self.assertEqual(raw[84:88],b'DX10');self.assertEqual(struct.unpack_from('<5I',raw,128),(72,3,0,1,0))
        colors=set()
        for c0,c1,bits in struct.iter_unpack('<HHI',raw[148:]):
            self.assertGreater(c0,c1);self.assertEqual(bits,0);colors.add(c0)
        self.assertEqual(colors,{0xf800,0x07e0,0x001f,0xffe0})

    def test_filtered_patch_colors_and_uv_counterexample(self):
        hits,outside,_=selected.samples(data(),camera(),128,128,material())
        raw=bytearray(bytes([0,0,0,255])*128*128)
        for (x,y),row in hits.items():
            u,v=[t%1 for t in row['uv']];color=selected.CHECKER_RGB[(2 if v>=.5 else 0)+(1 if u>=.5 else 0)]
            raw[(y*128+x)*4:(y*128+x)*4+3]=bytes(color)
        proof=selected.verify_checker(raw,128,hits,outside,material());self.assertGreater(proof['checked_samples'],30)
        wrong=copy.deepcopy(hits)
        for row in wrong.values():row['uv']=[row['uv'][0]+.5,row['uv'][1]]
        with self.assertRaises(AssertionError):selected.verify_checker(raw,128,wrong,outside,material())
        wrongrgb=bytearray(raw)
        for x,y in hits:wrongrgb[(y*128+x)*4:(y*128+x)*4+3]=b'\0\0\0'
        with self.assertRaisesRegex(AssertionError,'checker hole'):selected.verify_checker(wrongrgb,128,hits,outside,material())

    def test_projector_uses_world_and_camera_not_reported_bounds(self):
        before=selected.project(data(),camera(),128,128)
        shifted=data();shifted['world'][3]=.25
        after=selected.project(shifted,camera(),128,128)
        self.assertTrue(all(math.isclose(b[0]-a[0],128*.25/3) for a,b in zip(before,after)))


def counterfactuals():
    records=[]
    original_matrix=selected.matrix_from_raw
    original_camera=selected.camera_arguments
    def duplicate_camera(camera,**changes):
        values=original_camera(camera)
        for name,value in changes.items():values.extend(['--'+name+'-deg',value])
        return values
    for name,test in [('camera_arguments','test_actual_acceptance_positive_argv_unique_flags_and_camera_replacement'),
                      ('matrix_from_raw','test_raw_transform_not_transposed_and_parent_before_local'),
                      ('verify_numeric','test_all_uv_and_index_rows_checked_not_first_probe'),
                      ('source_front','test_winding_is_authored_normal_not_renderer_label'),
                      ('verify_scope','test_scope_cannot_be_upgraded_to_whole_geometry')]:
        replacement={'camera_arguments':duplicate_camera,
            'matrix_from_raw':lambda values:[original_matrix(values)[4*c+r] for r in range(4) for c in range(4)],
            'source_front':lambda *a,**k:{'front':[0],'renderer_winding_metadata_used':False}}.get(name,lambda *a,**k:True)
        stream=io.StringIO()
        with mock.patch.object(selected,name,replacement):
            result=unittest.TextTestRunner(stream=stream).run(unittest.TestSuite([AcceptanceTests(test)]))
        assert result.failures and not result.errors and not result.wasSuccessful()
        records.append({'mutation':name,'expected_failure':True,'test':test,'transcript':stream.getvalue()})
    return records


def raw_check(a):
    oracle=selected.RawOracle(a.fixture,a.input,a.cdb,a.geometry_block,a.mesh_slot,a.oracle_root,a.mesh_reader,a.material_oracle)
    source=oracle.values(a.fixture);points=[selected.shared.matvec(source['world'],p)[:3] for p in source['positions']]
    target=[(min(p[k] for p in points)+max(p[k] for p in points))/2 for k in range(3)]
    view={'projection':'orthographic','target':target,'yaw_degrees':35,'pitch_degrees':25}
    right,up,_=selected.shared.camera_basis(view)
    extent=lambda direction:max(abs(selected.shared.dot(direction,selected.shared.subtract(p,target))) for p in points)
    view['vertical_span']=max(2*extent(up),2*extent(right)/(1280/720),1e-4)*1.2
    trs=copy.deepcopy(source);angle=math.radians(13);span=view['vertical_span']
    values=[span*.07,span*.03,-span*.04,math.cos(angle),-math.sin(angle),0,math.sin(angle),math.cos(angle),0,0,0,1,.83]
    trs['world']=selected.matrix_from_raw([selected.f32(x) for x in values])
    for index in source['path'][1:]:trs['world']=selected.multiply(trs['world'],selected.matrix_from_raw(source['scene']['nodes'][index]['raw13']['values']))
    results={}
    for label,model,cam in [('original',source,view),('halfUV',copy.deepcopy(source),view),('TRS',trs,view),('camera',source,dict(view,yaw_degrees=70,pitch_degrees=15))]:
        if label=='halfUV':model['uvs']=[[struct.unpack('<e',struct.pack('<e',.5*u+.25))[0],struct.unpack('<e',struct.pack('<e',1.5*v+.125))[0]] for u,v in source['uvs']]
        hits,outside,proof=selected.samples(model,cam,1280,720,oracle.expected_material())
        count=0;colors=set()
        for row in hits.values():
            uv=[v%1 for v in row['uv']];margin=(2+row['rho'])/64
            if row['rho']<=4 and all(min(abs(z-t) for t in (0,.5,1))>margin for z in uv):
                count+=1;colors.add((int(uv[0]>=.5),int(uv[1]>=.5)))
        assert count>30 and len(colors)>=2 and len(proof['degenerate'])==5
        results[label]={'interior':len(hits),'exterior':len(outside),'color_candidates':count,'colors':len(colors),
                        'degenerate':proof['degenerate'],'source_front':len(proof['front']),'source_back':len(proof['back']),
                        'cross_normal_cosine_min':proof['cross_normal_cosine_min'],'bounds':proof['projected_bounds']}
    assert selected.shared.source_hashes(a.fixture)==oracle.initial and selected.inspection.digest(a.cdb)==oracle.material_sha
    return {'source_only_no_native':True,'camera':view,'cases':results,'helper_sources':oracle.helper_sources}


def main():
    p=argparse.ArgumentParser();p.add_argument('--counterfactuals',action='store_true')
    for name in ('fixture','cdb','oracle-root','mesh-reader','material-oracle'):p.add_argument('--'+name,type=Path)
    p.add_argument('--input');p.add_argument('--geometry-block',type=int,default=7);p.add_argument('--mesh-slot',type=int,default=0)
    a=p.parse_args();result=unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(AcceptanceTests))
    if not result.wasSuccessful():return 1
    evidence={'unit_tests':result.testsRun,'native_execution':False}
    evidence['positive_render_argv']=positive_render_requests()[0]
    if a.counterfactuals:evidence['counterfactuals']=counterfactuals()
    if a.fixture:
        assert all((a.cdb,a.oracle_root,a.mesh_reader,a.material_oracle,a.input));evidence['raw']=raw_check(a)
    print(json.dumps({k:evidence[k] for k in ('unit_tests','native_execution','positive_render_argv','raw','counterfactuals') if k in evidence},ensure_ascii=False));return 0


if __name__=='__main__':raise SystemExit(main())
