"""Source projection tests for the Starfield indoor light sidecar."""
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import cell_lights as lights


class RoomLightProjection(unittest.TestCase):
    def test_effective_and_gravity_not_fade(self):
        refs = {'cell': {'exterior': False}, 'cellLighting': {'effective': {
            'ambient': [.12, .2, .24], 'directionalColor': [.4, .5, .6],
            'directionalFade': 9.8, 'fogColorNear': [.22, .25, .3], 'fogFar': 10}}}
        result = lights.collect_starfield_preview(refs, lambda *_: [])['room']
        self.assertEqual(result['ambient'], [.12, .2, .24])
        self.assertNotEqual(result['directional']['fade'], 9.8)
        self.assertEqual(result['fog']['color'], [.22, .25, .3])
        self.assertEqual(result['source'], 'cellLighting.effective')

    def test_missing_template_does_not_invent_probes(self):
        result = lights.collect_starfield_preview({'cell': {'exterior': False}}, lambda *_: [])
        self.assertNotIn('room', result)
        self.assertNotIn('probes', result)

    def test_room_return_is_flux_over_illuminated_area_not_a_sky_gain(self):
        lamp = {'energy': 1.0, 'radius': 2, 'color': [1, 0, 0]}
        red = lights.starfield_room_return([lamp])
        self.assertEqual(red, lights.starfield_room_return([lamp, lamp]))
        self.assertEqual(red[1:], [0, 0])
        self.assertGreater(red[0], 0)
        self.assertAlmostEqual(lights.starfield_room_return([{**lamp, 'radius': 4}])[0], red[0] / 4)
        self.assertAlmostEqual(lights.starfield_room_return([{**lamp, 'energy': 0.5}])[0], red[0] / 2)
        self.assertEqual(lights.starfield_room_return([]), [0, 0, 0])

    def test_no_exterior_or_malformed_fields(self):
        for cell, rgb in [({'exterior': True}, [1, 0, 0]), ({'exterior': False}, [True, 1, 1]),
                          ({'exterior': False}, [1, 0, float('nan')])]:
            result = lights.collect_starfield_preview({'cell':cell,
                'cellLighting':{'effective':{'ambient':rgb}}}, lambda *_: [])
            self.assertNotIn('room', result)
