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

    def test_coverage_reports_a_hole_not_an_intentional_map_margin(self):
        report = builder.overview_coverage((0,0,8,0), [dict(level=8,coords=[(0,0)])], set())
        self.assertEqual(report, {'covered_cells':8,'total_cells':9,'missing_cells':[[8,0]],'owners': {'LOD8':8}})

if __name__=='__main__': unittest.main()
