import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
from exterior_weather import choose, rgb, text, texture_key


class WeatherTests(unittest.TestCase):
    def test_preview_selects_highest_static_weight_without_treating_globals_as_constant(self):
        choices=[('00000009', 100, True), ('00000008', 25, False), ('00000004', 60, False), ('00000006', 60, False)]
        self.assertEqual(choose(choices), '00000004')
        self.assertIsNone(choose(choices[:1]))

    def test_color_takes_the_authored_day_sample(self):
        self.assertEqual(rgb('RGB(27, 57, 75) RGB(28, 82, 121) RGB(37, 46, 63) RGB(10, 33, 33)'), [28,82,121])
        self.assertEqual(rgb('RGB(0, 0, 0)'), [0,0,0])
        self.assertIsNone(rgb('RGB(256,0,0)'))

    def test_struct_summary_is_read_like_a_plain_value(self):
        self.assertEqual(text({"name":"Sky-Upper","summary":"RGB(1, 2, 3)"}),"RGB(1, 2, 3)")
        self.assertEqual(text({"name":"Day - Near","value":"1200.000000"}),"1200.000000")
        self.assertIsNone(text({}))

    def test_texture_paths_are_confined_to_the_virtual_texture_tree(self):
        self.assertEqual(texture_key(r'Sky\\PaleClouds.dds'), 'textures/sky/paleclouds.dds')
        self.assertIsNone(texture_key(r'..\\Sky\\PaleClouds.dds'))
        self.assertIsNone(texture_key(str(Path(__file__).resolve().with_name('PaleClouds.dds'))))


if __name__ == '__main__':
    unittest.main()
