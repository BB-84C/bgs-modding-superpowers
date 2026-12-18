"""Pure water policy: no game or subprocess required."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import exterior_water as water


class WaterTests(unittest.TestCase):
    def test_authored_zero_negative_and_default_sentinel(self):
        for text, bits, expected in [('0', '00000000', 0), ('-250', 'C37A0000', -250),
                                     ('3.40282347E38', '7F7FFFFF', 450)]:
            height, source = water.effective_height('Has Water, Hand Changed',
                dict(valueDetails=dict(bitsHex=bits, roundTripText=text)), 450.)
            self.assertEqual(height, expected)
            self.assertEqual(source, 'WRLD.DNAM' if expected == 450 else 'CELL.XCLW')

    def test_no_flooding_dry_or_unknown_cells(self):
        self.assertEqual(water.effective_height('Hand Changed', {}, 450), (None, 'dry'))
        self.assertEqual(water.effective_height(None, {}, 450), (None, 'flags_unavailable'))
        self.assertEqual(water.effective_height('Has Water', {'valueDetails':{'bitsHex':'FF7FFFFF'}}, 450), (None, 'height_unavailable'))
        self.assertEqual(water.effective_height('Has Water', {}, 450), (450, 'WRLD.DNAM'))

    def test_far_water_obeys_lod_flag_and_height_without_touching_near(self):
        wet = {'has': True, 'height': {'value': 5520, 'state': 'explicit'}, 'lodHeight': {'value': 450}}
        self.assertEqual(water._plane_height(wet), (5520, 'CELL.XCLW'))
        self.assertEqual(water._plane_height(wet, lod=True), (450, 'WRLD.NAM4'))
        self.assertEqual(water._plane_height(wet, lod=True, prefer_world_lod=False), (5520, 'CELL.XCLW'))
        self.assertEqual(water._plane_height({**wet,'noLodWater':True}, lod=True), (None, 'no_lod_water'))
        self.assertEqual(water._plane_height({**wet,'lodHeight':{'value':0}}, lod=True), (0, 'WRLD.NAM4'))

    def test_authored_material_preserves_game_specific_alpha_and_zero(self):
        def fields(**rows):
            return [dict(name=name.replace('_',' '), value=value, summary=value) for name, value in rows.items()]
        colors = fields(Shallow_Color='RGB(45, 62, 62)', Deep_Color='RGB(46, 61, 57)', Reflection_Color='RGB(0, 0, 0)')
        fo4 = water.watr_material('fallout4', colors + fields(Shallow_Alpha='0', Deep_Alpha='1', Depth_Amount='3007'), [], [])
        self.assertEqual(fo4['shallow_rgb'], [45, 62, 62])
        self.assertEqual(fo4['shallow_alpha'], 0)
        self.assertEqual(fo4['deep_alpha'], 1)
        self.assertEqual(fo4['depth_bu'], 3007)
        tes5 = water.watr_material('skyrim-se-classic', colors, [], [dict(name='ANAM - Opacity', value='75')])
        self.assertEqual(tes5['shallow_alpha'], .75)
        self.assertEqual(tes5['deep_alpha'], .75)
        self.assertEqual(tes5['reflection_rgb'], [0, 0, 0])

    def test_starfield_paired_heights_use_100m_cells_and_keep_zero(self):
        cells=[(-1,0), (2,-1)]
        heights=[{'value': '0'}, {'value': '20.000000'}]
        self.assertEqual(water.starfield_planes(cells, heights, (-1,0,-1,0), 'world'),
            [dict(bounds_bu=[-100,0,0,100], height_bu=0, scope='near', material='world',
                  source='WRLD.Water Height Data')])
        with self.assertRaisesRegex(ValueError, 'count mismatch'):
            water.starfield_planes(cells, heights[:1], (-1,0,-1,0), 'world')
        with self.assertRaisesRegex(ValueError, 'Duplicate'):
            water.starfield_planes(cells[:1]*2, heights, (-1,0,-1,0), 'world')

    def test_ocean_uses_biome_water_and_world_default_only_without_sparse_overrides(self):
        from unittest.mock import patch
        wrld = {'file': 'Update.esm', 'formId': '0027CF9E'}
        biome = {'file': 'Starfield.esm', 'formId': '00120C76'}
        default = {'valueDetails': {'bitsHex': '436C0000'}}
        world = [{'name':'BNAM - Biome', 'value':'OceanLifeVoliiAlpha [BIOM:00120C76]'}]
        rows = [{'name':'SNAM - Filter String', 'value':'Ocean'}]
        flags = [{'name':'MNAM - Has Water','value':'True'},
                 {'name':'INAM - Water','value':'WaterOceanDark [WATR:000560D0]'}]
        with patch.object(water, '_record_fields', side_effect=lambda p,l: world if l==wrld else rows), \
                patch.object(water, '_winner', side_effect=lambda p,l:l), \
                patch.object(water, '_element', return_value=default), \
                patch.object(water, '_paged_fields', side_effect=lambda p,l,k: flags if k=='Water Data' else []):
            def project():
                return water.starfield_water_sources(None,wrld['file'],wrld['formId'],(-5,-5,5,5),[],lambda f:biome['file'])[0]
            ocean = project()
            self.assertEqual(len(ocean['planes']),1)
            self.assertEqual(ocean['planes'][0]['height_bu'],236)
            self.assertEqual(ocean['ocean']['water']['formId'],'000560D0')
            self.assertLess(ocean['planes'][0]['bounds_bu'][0], -500)
            with patch.object(water, '_starfield_water_locations', return_value=[(0,0)]), \
                    patch.object(water, '_paged_fields', return_value=[{'value':'17.0'}]):
                sparse = project()
                self.assertNotIn('ocean',sparse)
                self.assertEqual([r['height_bu'] for r in sparse['planes']], [17.])
            cell = water.starfield_water_sources(None,wrld['file'],wrld['formId'],(0,0,0,0),[],
                                                lambda f: biome['file'],include_planes=False)[0]
            self.assertEqual(cell['planes'], [])
            flags[0]['value']='False'
            self.assertEqual(project()['planes'],[])
            flags[0]['value']='True'
            rows[0]['value']='Savanna'
            self.assertEqual(project()['planes'],[])

    def test_starfield_water_reads_named_children_not_swapped_summary(self):
        from unittest.mock import patch
        routes = {
            'Water Height Data\\XCLW': [{'path': '[18]\\[0]\\[1]', 'summary': '(X: 0, Y: -1)'}],
            '[18]\\[0]\\[1]': [{'name': 'Cell Y', 'value': '0'}, {'name': 'Cell X', 'value': '-1'}],
        }
        with patch.object(water, '_paged_fields', side_effect=lambda _pipe,_loc,path: routes[path]):
            self.assertEqual(water._starfield_water_locations(None,{}), [(-1,0)])

    def test_lod_border_around_block_has_no_duplicate_or_near_cell(self):
        near = {(x,y) for x in range(4,7) for y in range(-12,-9)}
        spill = water.border_cells((4,-12),(6,-10))
        self.assertFalse(near & spill)
        self.assertEqual(len(spill), 16)
        self.assertIn((7,-12),spill)
        self.assertNotIn((8,-12),spill)


if __name__ == '__main__':
    unittest.main()
