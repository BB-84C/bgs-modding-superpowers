from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'scripts'))
import starfield_idle_pose as sf


def sample():
    raw = bytearray(64)
    struct.pack_into('<I6H', raw, 36, 4,5,2,260,2,0,0)
    raw += bytes([0,2])
    # One signed 3-component entry. Count bytes are not padded; subsequent
    # nonempty 16-bit key arrays and translation prefixes are aligned.
    raw += bytes([1,1,0,0,0,0, 0,0, 0,0,0, 0,0,0,192])
    raw += bytes([0,0,1,1,0,0, 0, 0,0, 0,8,0, 0]) + struct.pack('<hhhH',1,0,-1,1)
    return raw


class StarfieldIdleTests(unittest.TestCase):
    def test_distinct_alignment_and_signed_channels(self):
        values = sf.tracks(sample(), 2, .03125, .00025)
        self.assertEqual(values[0], sf.IDENTITY)
        self.assertEqual(values[1][3::4], (.03125,.002,-.03125))

    def test_bad_run_and_misaligned_extent_do_not_cross_track_boundaries(self):
        for raw in (sample()[:-1],sample()+b'\0',sample()[:-2]+b'\x02\x00'):
            with self.assertRaises(ValueError):
                sf.tracks(raw, 2, .03125, .00025)

    def test_bind_fallback_for_unavailable_assets(self):
        actor = {'skeleton':sf.MALE, 'degradations':[]}
        self.assertFalse(sf.prepare([actor], lambda paths: None))
        self.assertIn('actor_idle_pose_partial',actor['degradations'])

    def test_matrix_file_filters_rigs_and_idle_bones_to_this_batch(self):
        import bgs_scene_worker as worker
        from unittest.mock import patch
        models = {'meshes/first.nif': 'a', 'meshes/second.nif': 'b'}
        rigs = {**dict.fromkeys(models, sf.MALE), 'meshes/other.nif': sf.FEMALE}
        idle = {sf.MALE: {'R Wrist': sf.IDENTITY}, sf.FEMALE: {'L Wrist': sf.IDENTITY}}
        with patch.object(Path, 'write_text', autospec=True) as saved:
            worker.write_place_matrix_file(Path('unused'), models, [], faces={}, poses={}, rigs=rigs, sf_idle=idle)
        lines = saved.call_args.args[1].splitlines()
        self.assertEqual([row for row in lines if row.startswith('rig ')],
                         ['rig a ' + sf.MALE, 'rig b ' + sf.MALE])
        self.assertEqual([row for row in lines if row.startswith('sf_idle ')],
                         ['sf_idle ' + sf.MALE + ' "R Wrist" 1 0 0 0 0 1 0 0 0 0 1 0'])
        self.assertFalse(any(row.startswith('idle') for row in lines))

    def test_omitted_axis_and_scaled_negative_component(self):
        m=sf.rotation((-8,0,0),bytes([128,0,0,192]))
        self.assertLess(m[9],0)
        self.assertAlmostEqual(m[5]*m[5]+m[9]*m[9],1.)
