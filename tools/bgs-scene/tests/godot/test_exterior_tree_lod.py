import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
from exterior_tree_lod import read_list, read_block, tile_coordinates


class TreeLodTests(unittest.TestCase):
    def setUp(self):
        self.types = read_list(struct.pack('<II6fI',1,7,400,1000,.25,.125,.75,.5,0))
        self.block = struct.pack('<III5fIII',1,7,1,16390,-49000,17,5,1.5,0x8102,55,99)

    def test_stock_records_keep_absolute_coordinates_and_scale(self):
        self.assertEqual(read_block(self.block,self.types,4,-12), [[16390,-49000,17,7,1.5,0x8102]])
        self.assertEqual(self.types[7][:2],(400,1000))

    def test_truncation_unknown_species_and_misplaced_tile_fail_closed(self):
        for data,types,x,y in [(self.block[:-1],self.types,4,-12),(self.block+b'!',self.types,4,-12),
                               (self.block,{},4,-12),(self.block,self.types,-4,-12)]:
            with self.assertRaises(ValueError):
                read_block(data,types,x,y)

    def test_stock_split_species_group_and_border_fraction(self):
        tail=self.block[4:]
        raw=struct.pack('<I',2)+tail+struct.pack('<II5fIII',7,1,16383.8,-49000,20,1,1,0x8103,0,0)
        rows=read_block(raw,self.types,4,-12)
        self.assertEqual([r[5] for r in rows],[0x8102,0x8103])
        self.assertAlmostEqual(rows[1][0],16383.8,places=2)

    def test_signed_inclusive_cells_are_aligned_to_native_four_cell_tiles(self):
        self.assertEqual(tile_coordinates([-5,-1,0,1]),[(-8,-4),(-8,0),(-4,-4),(-4,0),(0,-4),(0,0)])


if __name__ == '__main__':
    unittest.main()
