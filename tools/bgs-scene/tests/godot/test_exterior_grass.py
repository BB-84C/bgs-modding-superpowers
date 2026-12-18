import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
from exterior_grass import scatter


def example(no_grass=False):
    base = {'kind':'base','quadrant':0,'layerIndex':0,'texture':{'canonicalFormId':'00000001'}}
    overlay = {'kind':'alpha','quadrant':0,'layerIndex':1,'texture':{'canonicalFormId':'00000002'}}
    grass = {'density':100,'minSlope':0,'maxSlope':15,'positionRange':20,'heightRange':0.2,
             'colorRange':0.2,'fitToSlope':True,'uniformScaling':False,
             'modelLogical':'meshes/landscape/grass/real.nif'}
    return {'worldspace':{'file':'Skyrim.esm','formId':'0000003C'},'grass':{
        'ltex':{'00000001':{'grassFormIds':[] if no_grass else ['00000003']},'00000002':{'grassFormIds':[]}},
        'gras':{'00000003':grass}},'cells':[dict(grid=[0,0],height=dict(offset=10,rows=[[0]*33 for _ in range(33)]),
            layers=[base,overlay],alpha=[dict(layerIndex=1,entries=[dict(position=y*17+x,opacity=1) for y in range(17) for x in range(9,17)])])]}


class GrassTests(unittest.TestCase):
    def test_no_authored_grass_is_exactly_empty(self):
        self.assertEqual(scatter(example(True),{}),{})

    def test_repeatable_source_layers_and_true_height(self):
        d=example(); a=scatter(d,{})
        self.assertEqual(a,scatter(d,{}))
        self.assertIn('00000003',a)
        self.assertGreater(len(a['00000003']),100)
        self.assertTrue(all(p[0] < 1160 and p[1] < 2048 and p[2]==80.0 for p in a['00000003']))

    def test_stock_spacing_densifies_the_same_weighted_patch(self):
        doc=example()
        doc['grass']['gras']['00000003']['density']=16
        sparse=scatter(doc,{},spacing=64)
        dense=scatter(doc,{},spacing=20)
        self.assertGreater(len(dense['00000003']),5*len(sparse['00000003']))
        self.assertEqual(dense,scatter(doc,{},spacing=20))
        self.assertEqual(len(scatter(example(),{},spacing=20)['00000003']),2700)

    def test_native_vtxt_hex_matches_expanded_entries(self):
        doc=example()
        expected=scatter(doc,{})
        alpha=doc['cells'][0]['alpha'][0]
        entries=alpha.pop('entries')
        alpha.update(entryBytes=8,hex=b''.join(struct.pack('<H2xf',r['position'],r['opacity']) for r in entries).hex())
        self.assertEqual(scatter(doc,{}),expected)

    def test_slope_water_mask_and_cap(self):
        d=example(); self.assertEqual(scatter(d,{(0,0):500}),{})
        d['cells'][0]['height']['rows']=[[0]+[127]*32 for _ in range(33)]
        self.assertEqual(scatter(d,{}),{})
        d=example();self.assertLessEqual(sum(len(x) for x in scatter(d,{},cap=33).values()),33)


if __name__ == '__main__':
    unittest.main()
