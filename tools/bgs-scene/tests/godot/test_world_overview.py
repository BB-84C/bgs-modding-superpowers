import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import exterior_job_build as builder

class OverviewTests(unittest.TestCase):
    def test_coarsest_tiles_cover_authored_map_even_away_from_camera(self):
        plans = builder.plan_overview((-5,-8),(-1,-4),(-33,-36,28,25))
        self.assertEqual(list(plans), [4,8,16,32])
        self.assertIn((-64,-64),plans[32])
        self.assertIn((0,0),plans[32])
        self.assertNotIn((32,32),plans[32])
        for x in range(-33,29):
            for y in range(-36,26):
                self.assertIn((x//32*32,y//32*32),plans[32])

    def test_uncompressed_xrgb_is_opaque_but_authored_alpha_is_preserved(self):
        import struct
        import zlib
        raw = bytearray(132)
        raw[:4] = b'DDS '
        struct.pack_into('<II',raw,12,1,1)
        struct.pack_into('<IIIII',raw,88,32,0xFF0000,0xFF00,0xFF,0)
        raw[128:] = bytes((186,176,168,0))

        def pixel(data):
            png = builder.W._png_from_uncompressed_dds(data)
            offset = png.index(b'IDAT')
            count = struct.unpack_from('>I', png, offset-4)[0]
            return tuple(zlib.decompress(png[offset+4:offset+4+count]))

        self.assertEqual(pixel(raw), (0,168,176,186,255))
        struct.pack_into('<I',raw,104,0xFF000000)
        raw[131] = 23
        self.assertEqual(pixel(raw), (0,168,176,186,23))

    def test_coverage_reports_a_hole_not_an_intentional_map_margin(self):
        report = builder.overview_coverage((0,0,8,0), [dict(level=8,coords=[(0,0)])], set())
        self.assertEqual(report, {'covered_cells':8,'total_cells':9,'missing_cells':[[8,0]],'owners': {'LOD8':8}})

if __name__=='__main__': unittest.main()
