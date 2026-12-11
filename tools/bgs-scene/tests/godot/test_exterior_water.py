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

    def test_lod_border_around_block_has_no_duplicate_or_near_cell(self):
        near = {(x,y) for x in range(4,7) for y in range(-12,-9)}
        spill = water.border_cells((4,-12),(6,-10))
        self.assertFalse(near & spill)
        self.assertEqual(len(spill), 16)
        self.assertIn((7,-12),spill)
        self.assertNotIn((8,-12),spill)


if __name__ == '__main__':
    unittest.main()
