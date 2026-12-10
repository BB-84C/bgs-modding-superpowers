"""CPU-only NG mip intervention tests; no native process, device or temp files."""
import argparse
import copy
import json
import math
from pathlib import Path
import struct
import unittest

import ng_cli_acceptance as ng


def synthetic_chain():
    header=bytearray(128);header[:4]=b'DDS '
    for at,value in {4:124,8:0xa1007,12:1024,16:1024,20:524288,24:1,28:10,
                     76:32,80:4,108:0x401008}.items():struct.pack_into('<I',header,at,value)
    header[84:88]=b'DXT1';parts=[];w=h=1024
    for level in range(10):
        parts.append(struct.pack('<HHI',0x07e0,0,0)*(max(1,(w+3)//4)*max(1,(h+3)//4)))
        w=max(1,w//2);h=max(1,h//2)
    return bytes(header)+b''.join(parts)


def triangle(lod=2):
    # Camera yaw=pitch=0 sees the -Y-facing authored index cross.
    data={'positions':[[-32,0,-32],[32,0,-32],[-32,0,32]],'uvs':[[0,0],[1,0],[0,1]],
          'indices':[0,1,2],'world':[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]}
    camera={'projection':'orthographic','target':[0,0,0],'yaw_degrees':0,'pitch_degrees':0,
            'vertical_span':64*128/1024*2**lod}
    return data,camera


class MipTests(unittest.TestCase):
    def test_header_derives_all_ranges_and_oracle_crosscheck(self):
        raw=synthetic_chain();levels=ng.checked_bc1_layout(raw)
        self.assertEqual(len(raw),699184);self.assertEqual(len(levels),10)
        self.assertEqual(levels[-1],{'level':9,'offset':699176,'bytes':8,'width':2,'height':2})
        oracle={'mip_levels':[dict(m,compressed_sha256=ng.sha(raw[m['offset']:m['offset']+m['bytes']])) for m in levels]}
        self.assertEqual(ng.checked_bc1_layout(raw,oracle),levels)
        oracle['mip_levels'][3]['offset']+=8
        with self.assertRaises(AssertionError):ng.checked_bc1_layout(raw,oracle)

    def test_edit_exactly_middle_levels_not_header_or_outer_levels(self):
        original=synthetic_chain();changed,proof=ng.middle_mip_control(original)
        self.assertEqual(len(changed),len(original));self.assertEqual(changed[:128],original[:128])
        for m in ng.checked_bc1_layout(original):
            at,size=m['offset'],m['bytes'];observed=changed[at:at+size]
            self.assertEqual(observed,ng.MAGENTA_BLOCK*(size//8) if 1<=m['level']<=5 else original[at:at+size])
        self.assertEqual(proof['changed_levels'],[1,2,3,4,5])
        self.assertGreater(proof['changed_byte_count'],0)

    def test_length_and_format_are_rejected(self):
        raw=synthetic_chain()
        for bad in (raw[:127],raw[:-1],raw+b'\0',raw[:84]+b'DXT5'+raw[88:],raw[:4]+b'\0'*4+raw[8:]):
            with self.subTest(length=len(bad)),self.assertRaises(AssertionError):ng.checked_bc1_layout(bad)

    def test_mip0_only_is_not_a_middle_mip_intervention(self):
        raw=synthetic_chain();bad=bytearray(raw);bad[128:136]=ng.MAGENTA_BLOCK
        with self.assertRaises(AssertionError):ng.verify_middle_edit(raw,bytes(bad))

    def test_wrong_constant_blocks_rejected(self):
        raw=synthetic_chain();changed,_=ng.middle_mip_control(raw);bad=bytearray(changed)
        bad[524416:524424]=struct.pack('<HHI',0x07e0,0,0)
        with self.assertRaises(AssertionError):ng.verify_middle_edit(raw,bytes(bad))

    def test_gradients_use_screen_uv_shader_transform_and_world(self):
        data,camera=triangle(2.5)
        rows=ng.projected_triangles(data,camera,128,128,(1024,1024),[1,1],[0,0])
        self.assertEqual(len(rows),1);self.assertAlmostEqual(rows[0]['lod'],2.5)
        scaled=ng.projected_triangles(data,camera,128,128,(1024,1024),[2,2],[.2,.3])
        self.assertAlmostEqual(scaled[0]['lod'],3.5)
        moved=copy.deepcopy(data);moved['world'][0]=moved['world'][5]=moved['world'][10]=2
        self.assertAlmostEqual(ng.projected_triangles(moved,camera,128,128,(1024,1024),[1,1],[0,0])[0]['lod'],1.5)

    def test_select_only_interior_minifying_middle_mips(self):
        data,camera=triangle(2.5)
        samples,proof=ng.lod_samples(data,camera,128,128,(1024,1024),[1,1],[0,0])
        self.assertGreater(len(samples),30)
        self.assertTrue(all(1<=math.floor(s['lod_interval'][0])<=math.ceil(s['lod_interval'][1])<=5 for s in samples))
        self.assertTrue(all(s['edge_distance_pixels']>=3 for s in samples))
        for lod in (-1,0,5.5,7):
            data,camera=triangle(lod)
            with self.assertRaisesRegex(AssertionError,'enough middle-mip samples'):
                ng.lod_samples(data,camera,128,128,(1024,1024),[1,1],[0,0])

    def test_backfaces_and_degenerate_triangles_not_selected(self):
        data,camera=triangle();data['indices']=[0,2,1]
        self.assertEqual(ng.projected_triangles(data,camera,128,128,(1024,1024),[1,1],[0,0]),[])
        data['indices']=[0,0,1]
        self.assertEqual(ng.projected_triangles(data,camera,128,128,(1024,1024),[1,1],[0,0]),[])

    def test_occluded_triangles_do_not_supply_color_samples(self):
        data,camera=triangle(2.5)
        # Front surface is nearer the -Y eye and has a different UV gradient.
        data['positions'] += [[x,-1,z] for x,_,z in data['positions']]
        data['uvs'] += [[2*u,2*v] for u,v in data['uvs']]
        data['indices'] += [3,4,5]
        samples,_=ng.lod_samples(data,camera,128,128,(1024,1024),[1,1],[0,0])
        self.assertTrue(all(s['triangle']==1 for s in samples))
        self.assertTrue(all(math.isclose(s['lod'],3.5) for s in samples))

    def test_mip_boundary_uncertainty_is_excluded(self):
        for lod in (1.1,4.9):
            data,camera=triangle(lod)
            with self.assertRaisesRegex(AssertionError,'enough middle-mip samples'):
                ng.lod_samples(data,camera,128,128,(1024,1024),[1,1],[0,0])

    def test_call_counts_require_actual_success_failure_and_closed_jobs(self):
        good={'exit_code':0,'lifecycle_identity_complete':True,'job_active_process_zero_observed':True,
              'final_accounting':{'active_processes':0}}
        records=[copy.deepcopy(good) for _ in range(38)]
        for r in records[9:]:r['exit_code']=2
        self.assertEqual(ng.call_counts(records,9,29),{'total':38,'positive':9,'negative':29})
        with self.assertRaises(AssertionError):ng.call_counts(records[:-1],9,29)
        records[-1]['exit_code']=0
        with self.assertRaises(AssertionError):ng.call_counts(records,9,29)
        records[-1]['exit_code']=2;records[-1]['lifecycle_identity_complete']=False
        with self.assertRaises(AssertionError):ng.call_counts(records,9,29)

    def test_actual_rgb_not_hash_difference_is_the_proof(self):
        samples=[{'x':i,'y':0} for i in range(40)];original=bytes([0,0,0,255])*40
        changed=bytes([255,0,255,255])*40
        self.assertEqual(ng.verify_magenta(samples,original,changed,40)['changed_samples'],40)
        for bad in (original,bytes([0,255,0,255])*40,bytes([255,0,254,255])*40):
            with self.assertRaises(AssertionError):ng.verify_magenta(samples,original,bad,40)
        with self.assertRaises(AssertionError):ng.verify_magenta(samples,changed,changed,40)

    def test_same_geometry_rejects_pos_uv_indices_world_or_material_changes(self):
        data,_=triangle();surface=dict(data,block_index=1,world_matrix=data['world'],
            material={'uv_scale':[1,1],'uv_offset':[0,0],'wrap_u':True,'wrap_v':True,'two_sided':False,
                      'alpha':1,'alpha_blend':False,'alpha_test':False,'z_write':True,'z_test':True})
        meta={'asset':{'nif':{'sha256':'source'},'surfaces':[surface]},'native_sidecars':[
            {'block_index':1,'vertices':{'sha256':'v'},'indices':{'sha256':'i'}}]}
        ng.same_geometry(meta,copy.deepcopy(meta))
        for key in ('positions','uvs','indices','world_matrix','material'):
            bad=copy.deepcopy(meta);bad['asset']['surfaces'][0][key]=None
            with self.subTest(key=key),self.assertRaises(AssertionError):ng.same_geometry(meta,bad)
        bad=copy.deepcopy(meta);bad['native_sidecars'][0]['vertices']['sha256']='changed'
        with self.assertRaises(AssertionError):ng.same_geometry(meta,bad)
        for field,value in [('uv_scale',[2,1]),('wrap_u',False),('two_sided',True)]:
            bad=copy.deepcopy(meta);bad['asset']['surfaces'][0]['material'][field]=value
            with self.subTest(field=field),self.assertRaises(AssertionError):ng.same_geometry(meta,bad)


def main():
    p=argparse.ArgumentParser();p.add_argument('--fixture',type=Path);p.add_argument('--input');p.add_argument('--oracle-root',type=Path)
    a=p.parse_args();result=unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(MipTests))
    if not result.wasSuccessful():return 1
    if a.fixture or a.input or a.oracle_root:
        assert a.fixture and a.input and a.oracle_root
        print(json.dumps(dict(ng.cpu_raw_check(a.fixture,a.input,a.oracle_root),unit_tests=result.testsRun),ensure_ascii=False))
    else:print(json.dumps({'unit_tests':result.testsRun,'native_execution':False}))
    return 0


if __name__=='__main__':raise SystemExit(main())
