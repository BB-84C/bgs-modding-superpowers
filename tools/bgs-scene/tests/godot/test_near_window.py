import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
from bgs_scene_worker import near_window_for_camera

CELL = 4096.0


def eye(x_cell, y_cell, height=1500.0):
    return [x_cell * CELL + 1234.0, height, -y_cell * CELL - 987.0]


class NearWindowTests(unittest.TestCase):
    def test_camera_on_the_window_edge_grows_until_it_has_a_one_cell_margin(self):
        grown = near_window_for_camera([-8, -3], [-6, -1], eye(-6, -3))
        self.assertEqual(grown['camera_cell'], [-6, -3])
        self.assertEqual(grown['applied'], [[-8, -4], [-5, -1]])

    def test_window_already_containing_the_camera_margin_is_untouched(self):
        self.assertIsNone(near_window_for_camera([-8, -4], [-5, 0], eye(-6, -3)))

    def test_camera_more_than_one_cell_outside_stays_exactly_as_requested(self):
        self.assertIsNone(near_window_for_camera([-8, -3], [-6, -1], eye(-2, -3)))

    def test_growth_that_would_exceed_five_cells_is_refused(self):
        self.assertIsNone(near_window_for_camera([-4, -4], [0, 0], eye(-4, -4)))

    def test_absent_or_malformed_eye_never_moves_the_window(self):
        for value in (None, [], [1, 2], ['a', 0, 0], [float('nan'), 0, 0]):
            self.assertIsNone(near_window_for_camera([-8, -3], [-6, -1], value))


if __name__ == '__main__':
    unittest.main()
