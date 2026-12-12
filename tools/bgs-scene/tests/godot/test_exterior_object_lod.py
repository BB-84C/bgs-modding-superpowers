import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
from exterior_object_lod import inclusive_bounds, local_plan, object_key
from exterior_job_build import overview_cameras, overview_render_bounds


class ExteriorObjectLodTests(unittest.TestCase):
    def test_finite_excludes_only_fully_covered_near_tiles(self):
        rect = [-8*4096, 12*4096, -8*4096, 12*4096]
        near = [0, 0, 4, 4]
        finite = local_plan([rect], near, (4,))[4]
        moving = local_plan([rect], near, (4,), moving=True)[4]
        self.assertNotIn((0, 0), finite)
        self.assertIn((0, 0), moving)
        self.assertIn((4, 0), finite)  # tile overlaps a strip; GPU clips by cell, not whole tile
        self.assertEqual(inclusive_bounds(rect), [-8, -8, 11, 11])

    def test_cambridge_plan_stays_bounded_and_fetches_downtown(self):
        ground = [-49152, 0, -32768, 16384]
        distant = [-131072, 65536, -131072, 65536]
        plan = local_plan([ground, distant], [-8, -3, -6, -1])
        self.assertEqual({k:len(v) for k,v in plan.items()}, {4:9,16:6})
        self.assertIn((0,-16), plan[16])
        self.assertEqual(object_key('commonwealth',16,0,-16),
                         'meshes/terrain/commonwealth/objects/commonwealth.16.0.-16.bto')

    def test_overview_centers_rendered_bounds_not_authored_map(self):
        rendered = overview_render_bounds([{'level':32,'coords':[(-64,-32),(0,0)]}], {(15,8)})
        self.assertEqual(rendered,[-64,-32,31,31])
        cam = overview_cameras(rendered,(15,8),(15,8))[-1]['camera']
        self.assertEqual(cam['look_at'],[-65536.0,0.,0.])
        self.assertGreaterEqual(cam['span'],64*4096)
        self.assertGreaterEqual(cam['span']*1280/720,96*4096)


if __name__ == '__main__':
    unittest.main()
