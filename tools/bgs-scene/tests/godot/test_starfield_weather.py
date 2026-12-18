import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import starfield_weather as SFW


class FakePipe:
    """Daemon reply shapes only: locator+path -> element rows, nothing evaluates."""

    def __init__(self, table, hits=()):
        self.table = table
        self.hits = list(hits)
        self.calls = []

    def call(self, command, args):
        self.calls.append((command, dict(args)))
        if command == 'records.winning_override':
            return {'ok': True, 'result': {'locator': {'file': args['file'], 'formId': args['formId']}}}
        if command == 'records.apply_filter':
            return {'ok': True, 'result': {'hits': [{'locator': {'file': args['files'][0], 'formId': form}}
                                                    for form in self.hits], 'count': len(self.hits)}}
        if command == 'elements.children':
            rows = self.table.get((args['formId'], args.get('path', '')))
            if rows is None:
                return {'ok': False, 'error': {'code': 'element_not_found'}}
            return {'ok': True, 'result': {'children': [{'object': row} for row in rows], 'truncated': False}}
        return {'ok': False, 'error': {'code': 'unsupported'}}


def row(name, path, **extra):
    return {'kind': 'element', 'name': name, 'path': path, **extra}


def ref(name, path, form_id, signature, editor_id='Test'):
    return row(name, path, value=f'{editor_id} [{signature}:{form_id}]')


CLIMATE = '000000C1'
WEATHER = '00000001'
WORLDSPACE = '00000100'
LOCATION = '00000201'
PLANET_LOCATION = '00000202'
PLANET = '00000301'
ATMO = '00000401'


def daemon(nam0):
    return {
        (WORLDSPACE, ''): [row('EDID - Editor ID', '[1]', value='NewAtlantis'),
                           ref('XLCN - Location', '[5]', LOCATION, 'LCTN', 'CityNewAtlantisLocation'),
                           ref('CNAM - Climate', '[7]', CLIMATE, 'CLMT', 'ClimateUniqueNewAtlantis'),
                           ref('BNAM - Biome', '[6]', '000000B1', 'BIOM', 'ForestDeciduousLifeJemison')],
        (LOCATION, ''): [row('EDID - Editor ID', '[1]', value='CityNewAtlantisLocation'),
                         ref('PNAM - Parent Location', '[13]', PLANET_LOCATION, 'LCTN', 'SAlphaCentauri_PJemison_Surface')],
        (PLANET_LOCATION, ''): [row('EDID - Editor ID', '[1]', value='SAlphaCentauri_PJemison_Surface'),
                                row('XNAM - Star ID', '[9]', value='71456 (Alpha Centauri)'),
                                row('YNAM - Planet ID', '[10]', value='3')],
        (CLIMATE, ''): [row('EDID - Editor ID', '[1]', value='ClimateUniqueNewAtlantis'),
                        row('WLST - Weather Types', '[2]', summary='<1 weather type>')],
        (CLIMATE, '[2]'): [row('Weather Type', '[2]\\[0]', summary='NewAtlantisWeather50')],
        (CLIMATE, '[2]\\[0]'): [ref('Weather', '[2]\\[0]\\[0]', WEATHER, 'WTHR', 'NewAtlantisWeather50'),
                                row('Chance', '[2]\\[0]\\[1]', value='100'),
                                row('Global', '[2]\\[0]\\[2]', value='NULL - Null Reference [00000000]')],
        (WEATHER, ''): [row('EDID - Editor ID', '[1]', value='NewAtlantisWeather50'),
                        row('NAM0 - Weather Colors', '[10]', summary='<19 weather colors>'),
                        row('FNAM - Fog Distance', '[12]', summary='<18 fog values>'),
                        row('LNAM - Max Cloud Layers', '[3]', value='0'),
                        ref('CLDC - Cloud Type', '[6]', '00000000', 'CLDC', 'NULL'),
                        row('NAM1 - Disabled Cloud Layers', '[14]', value='0, 1, 2')],
        (WEATHER, '[10]'): [row('Sky-Upper', '[10]\\[0]', summary=' '.join([f'RGB({nam0[0]}, {nam0[1]}, {nam0[2]})'] * 8)),
                            row('Fog Near', '[10]\\[1]', summary=' '.join(['RGB(243, 214, 199)'] * 8)),
                            row('Sunlight', '[10]\\[4]', summary=' '.join(['RGB(214, 214, 213)'] * 8)),
                            row('Sun', '[10]\\[5]', summary=' '.join(['RGB(254, 148, 23)'] * 8)),
                            row('Sky-Lower', '[10]\\[7]', summary=' '.join([f'RGB({nam0[0]}, {nam0[1]}, {nam0[2]})'] * 8)),
                            row('Horizon', '[10]\\[8]', summary=' '.join(['RGB(0, 0, 0)'] * 8)),
                            row('Fog Far', '[10]\\[18]', summary=' '.join(['RGB(172, 158, 152)'] * 8))],
        (WEATHER, '[12]'): [row('Day - Near', '[12]\\[0]', value='10.000000'),
                            row('Day - Far', '[12]\\[1]', value='3000.000000'),
                            row('Day - Power', '[12]\\[4]', value='0.400000'),
                            row('Day - Max', '[12]\\[6]', value='0.900000')],
        (PLANET, ''): [row('EDID - Editor ID', '[1]', value='JemisonPlanetData'),
                       row('Body', '[7]', summary='Planet')],
        (PLANET, '[7]'): [row('ANAM - Name', '[7]\\[1]', value='Jemison'),
                          row('CNAM - Body type', '[7]\\[2]', value='Planet'),
                          row('INAM - Atmosphere Data', '[7]\\[8]', summary='ATMO_Jemison [ATMO:%s]' % ATMO)],
        (PLANET, '[7]\\[8]'): [ref('Atmosphere', '[7]\\[8]\\[0]', ATMO, 'ATMO', 'ATMO_Jemison'),
                               row('Avg Density Frac.', '[7]\\[8]\\[1]', value='0.250000'),
                               row('Rayleight Scattering Coefficient', '[7]\\[8]\\[2]', value='0.002500'),
                               row('Mie Scattering Coefficient', '[7]\\[8]\\[3]', value='0.001000')],
    }


class StarfieldWeatherTests(unittest.TestCase):
    def collect(self, nam0, hits=()):
        return SFW.collect(FakePipe(daemon(nam0), hits), 'Data', 'Starfield.esm', WORLDSPACE)

    def test_selection_is_the_highest_positive_unconditional_chance(self):
        choices = [('00000009', 100, True), ('00000008', 25, None), ('00000004', 60, None), ('00000006', 60, None)]
        self.assertEqual(SFW.select_weather(choices), ('00000004', 60))
        self.assertEqual(SFW.select_weather(choices[:1]), (None, 0))
        self.assertEqual(SFW.select_weather([]), (None, 0))

    def test_colour_keeps_the_authored_day_sample(self):
        self.assertEqual(SFW.rgb('RGB(27, 57, 75) RGB(28, 82, 121) RGB(37, 46, 63) RGB(10, 33, 33)'), [28, 82, 121])
        self.assertEqual(SFW.rgb('RGB(0, 0, 0)'), [0, 0, 0])
        self.assertIsNone(SFW.rgb('RGB(256, 0, 0)'))

    def test_atmosphere_coefficients_are_a_ratio_and_turbidity_ramps_with_density(self):
        reference = SFW.atmosphere_parameters(0.0025, 0.001, 0.25, haze=[172, 158, 152])
        self.assertEqual(reference['neutral_fields'], [])
        self.assertAlmostEqual(reference['godot']['rayleigh_coefficient'], 2.0)
        self.assertAlmostEqual(reference['godot']['mie_coefficient'], 0.005)
        self.assertAlmostEqual(reference['godot']['turbidity'], 10.0)
        self.assertEqual(reference['godot']['mie_color'], [round(172 / 255.0, 6), round(158 / 255.0, 6), round(152 / 255.0, 6)])
        thin = SFW.atmosphere_parameters(0.001, 0.0005, 0.05)
        self.assertAlmostEqual(thin['godot']['rayleigh_coefficient'], 0.8)
        self.assertAlmostEqual(thin['godot']['turbidity'], 3.6)
        absent = SFW.atmosphere_parameters()
        self.assertEqual(absent['neutral_fields'], ['rayleigh', 'mie', 'density'])
        self.assertAlmostEqual(absent['godot']['turbidity'], 10.0)

    def test_worldspace_resolves_its_planet_through_the_location_chain(self):
        pipe = FakePipe(daemon([17, 18, 20]), hits=[PLANET])
        world_rows = SFW._fields(pipe, {'file': 'Starfield.esm', 'formId': WORLDSPACE})
        self.assertEqual(SFW._worldspace_planet(pipe, 'Starfield.esm', world_rows), PLANET)
        authored = SFW._planet_atmosphere(pipe, 'Starfield.esm', PLANET)
        self.assertEqual(authored['form_id'], ATMO)
        self.assertAlmostEqual(authored['density'], 0.25)
        self.assertAlmostEqual(authored['rayleigh'], 0.0025)
        self.assertAlmostEqual(authored['mie'], 0.001)

    def test_a_planet_that_does_not_match_its_own_name_is_not_invented(self):
        pipe = FakePipe(daemon([17, 18, 20]), hits=['00000399'])
        world_rows = SFW._fields(pipe, {'file': 'Starfield.esm', 'formId': WORLDSPACE})
        self.assertIsNone(SFW._worldspace_planet(pipe, 'Starfield.esm', world_rows))

    def test_authored_atmosphere_drives_the_physical_sky_and_fog_is_scaled(self):
        doc = self.collect([17, 18, 20], hits=[PLANET])
        self.assertEqual(doc['availability'], 'authored')
        self.assertEqual(doc['atmosphere']['source'], 'authored: ATMO_Jemison [ATMO:%s]' % ATMO)
        self.assertEqual(doc['atmosphere']['neutral_fields'], [])
        self.assertAlmostEqual(doc['atmosphere']['godot']['turbidity'], 10.0)
        self.assertEqual(doc['fog']['preview_factor'], 0.5)
        self.assertIn('preview factor 0.50', doc['degraded']['fog'])

    def test_missing_atmosphere_degrades_to_neutral_and_says_so(self):
        doc = self.collect([17, 18, 20])
        self.assertEqual(doc['atmosphere']['neutral_fields'], ['rayleigh', 'mie', 'density'])
        self.assertIn('neutral', doc['atmosphere']['source'])
        self.assertIn('neutral fields', doc['degraded']['atmosphere'])

    def test_authored_haze_and_sun_colours_survive(self):
        doc = self.collect([17, 18, 20])
        self.assertEqual(doc['color']['Fog Near'], [243, 214, 199])
        self.assertEqual(doc['color']['Fog Far'], [172, 158, 152])
        self.assertEqual(doc['color']['Sun'], [254, 148, 23])
        self.assertEqual(doc['color']['Sunlight'], [214, 214, 213])
        self.assertEqual(doc['fog']['Day - Near'], 10.0)
        self.assertEqual(doc['fog']['Day - Far'], 3000.0)
        self.assertEqual(doc['fog']['begin_floor'], 0.0)
        self.assertEqual(doc['fog']['units'], 'metres')

    def test_no_cloud_layer_is_claimed_when_the_record_disables_them_all(self):
        doc = self.collect([17, 18, 20])
        self.assertEqual(doc['clouds'], [])
        self.assertIn('no usable cloud layer', doc['degraded']['clouds'])

    def test_authored_sky_colours_stay_unreferenced_and_the_receipt_says_why(self):
        doc = self.collect([17, 18, 20])
        self.assertNotIn('Sky-Upper', doc['color'])
        self.assertEqual(doc['authored_color']['Sky-Upper'], [17, 18, 20])
        self.assertIn('PhysicalSkyMaterial', doc['degraded']['sky_colors'])
        self.assertIn('exposure', doc['degraded']['sky_colors'])


if __name__ == '__main__':
    unittest.main()
