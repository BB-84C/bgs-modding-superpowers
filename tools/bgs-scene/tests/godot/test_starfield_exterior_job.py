import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import bgs_scene_worker as worker
import starfield_exterior_view as sf


class StarfieldExteriorJobTests(unittest.TestCase):
    def test_qualified_wrld_keeps_file_and_normalizes_form(self):
        self.assertEqual(worker.worldspace_selector('Starfield.esm:0x17910e'),
                         ('Starfield.esm', '0017910E'))
        self.assertEqual(worker.worldspace_selector('3c'), (None, '0000003C'))
        with self.assertRaises(worker.WorkerError):
            worker.worldspace_selector('Starfield.esm:not-a-form')

    def test_surface_indices_retain_discrete_ids_and_alpha(self):
        # Two palette slots; the other two codes are base-only and out of table.
        raw, unresolved = sf.surface_texels([100, 200], [0, (2048 << 3) | 1, 1, (1024 << 3) | 7],
                                            {100: 1, 200: 0})
        self.assertEqual(list(raw), [1, 1, 0, 255, 1, 0, 128, 255,
                                     1, 1, 0, 255, 1, 1, 0, 255])
        self.assertEqual(unresolved, 1)


if __name__ == '__main__':
    unittest.main()
