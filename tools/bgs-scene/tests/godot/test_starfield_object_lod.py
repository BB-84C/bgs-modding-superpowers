"""Starfield composites are world-positioned by NIF transforms, not filename tiles."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'scripts'))
import starfield_object_lod as lod


class CompositeTests(unittest.TestCase):
    def test_group_levels_per_family_not_tile_origin(self):
        prefix = 'meshes/lod/generated/composite/newatlantis/'
        names = [prefix+'tower_-3_-3_lod_3_cell0.nif',prefix+'tower_1_1_lod_2_cell0.nif',
                 prefix+'tower_1_2_lod_2_cell0.nif',prefix+'tower_2_2_lod_0_cell0.nif',
                 prefix+'../tower_1_1_lod_2_cell0.nif',prefix+'other.nif',
                 prefix.replace('newatlantis','elsewhere')+'tower_1_1_lod_2_cell0.nif']
        self.assertEqual(lod.catalog(names,'terrain/newatlantis.btd'),
                         {'tower':{3:[names[0]],2:sorted(names[1:3])}})

    def test_world_bounds_overlap_half_open_and_distance(self):
        near = (-2,-2,0,0)
        self.assertTrue(lod.overlaps([99,20,198,300],near))
        self.assertFalse(lod.overlaps([100,20,198,300],near))
        self.assertFalse(lod.overlaps([-300,20,-200,300],near))
        self.assertEqual(lod.distance([200,100,298,300],near),100.0)

    def test_serialized_geometry_transformed_once_not_offset_by_tile(self):
        s = dict(positions=[[0,0,0],[1,0,0],[0,2,0]],indices=[0,1,2],uvs=[[0,0],[1,0],[0,1]],
                 world_matrix=[1,0,0,212,0,1,0,234,0,0,1,315,0,0,0,1])
        self.assertEqual(lod.surface(s)['bounds'],[212,234,213,236])
        s['indices']=[0,1,3]
        with self.assertRaises(ValueError):lod.surface(s)


if __name__=='__main__':unittest.main()
