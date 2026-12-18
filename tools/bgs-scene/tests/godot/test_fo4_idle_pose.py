"""FO4 v11 idle sample contracts. No game or SDK data in the fixtures."""
import math
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'scripts'))
import fo4_idle_pose as idle


def packed_w(sign=False):
    value = sum(2047 << (12*i) for i in range(3)) | (3 << 36) | (int(sign) << 38)
    return value.to_bytes(5, 'little')


class IdlePoseTests(unittest.TestCase):
    def test_sse_float_track_masks_do_not_shift_the_first_transform(self):
        block = bytes([0x45, 4, 0, 0, 3, 3, 3, 3]) + struct.pack('<f', 7.5)
        self.assertEqual(idle.first_block(block, 1, mask_bytes=8)[0][11], 7.5)
        with self.assertRaises(ValueError):
            idle.first_block(block, 1, mask_bytes=2)

    def test_signed_omitted_component_and_identity_track(self):
        self.assertEqual(idle.unpack_rotation(packed_w(True)), (0., 0., 0., -1.))
        self.assertEqual(idle.first_block(bytes([0x45,0,0,0]),1), [idle.IDENTITY])

    def test_sample_at_clamped_left_endpoint_and_advance_full_track(self):
        masks = bytes([0x45,0x12,0xf0,0, 0x45,4,0,0])
        knots = struct.pack('<HB4Bx',1,1,0,0,2,2)
        position = knots + struct.pack('<fffHH', 1., 5., -2., 32768, 65535)
        rotation = knots[:-1] + packed_w() + packed_w(True) + bytes(3)
        a, b = idle.first_block(masks + position + rotation + struct.pack('<f', 21.),2)
        self.assertAlmostEqual(a[3], 1+4*32768/65535)
        self.assertEqual((a[7], a[11]), (-2.,0.))
        self.assertEqual(b[11], 21.)

    def test_unknown_or_bad_curves_never_guess_the_next_track(self):
        for data in (bytes([0x49,0,0xf0,0]), bytes([0x45,0,0xf0,0]),
                     bytes([0x45,0x10,0,0])+struct.pack('<HB4Bx',1,1,0,1,2,2),
                     bytes([0x45,0,0,0,0]), bytes([0x45,1,0,0])+struct.pack('<f', math.nan)):
            with self.subTest(data=data), self.assertRaises(ValueError):
                idle.first_block(data,1)

    def test_parent_rotation_carries_descendant_and_bind_is_identity(self):
        root = idle.transform((0.,0.,4.),(0.,0.,0.,1.))
        child = idle.transform((3.,0.,0.), (0.,0.,0.,1.))
        turn = idle.transform((0.,0.,4.),(0.,0.,1.,0.))
        joints = idle.world_matrices([-1,0], [turn,child])
        self.assertEqual([joints[1][i] for i in (3,7,11)],[-3.,0.,4.])
        self.assertEqual(idle.multiply(root,idle.inverse(root)),idle.IDENTITY)
        with self.assertRaises(ValueError):idle.world_matrices([-1,1],[root,child])

    def test_placement_file_shares_one_rig_only_between_its_own_models(self):
        import bgs_scene_worker as W
        import tempfile
        # Multiplication in f64 leaves tiny residuals on an identity delta.
        # C++ from_chars rejects decimal strings below the f32 subnormal limit.
        tiny = list(idle.IDENTITY)
        tiny[2] = -7.71711106e-49
        pose = {'Root':tiny, 'LArm_Hand':idle.IDENTITY}
        models = {'meshes/a.nif':'a','meshes/b.nif':'b','meshes/c.nif':'c'}
        with tempfile.TemporaryDirectory() as temp:
            rows = Path(temp)/'actors.txt'
            W.write_place_matrix_file(rows,models,[],poses={'meshes/a.nif':pose,'meshes/c.nif':pose,
                                                          'meshes/outside.nif':{'Other':idle.IDENTITY}})
            text = rows.read_text(encoding='utf8')
            self.assertEqual(text.count('idle_bone '),2)
            self.assertNotIn('e-49', text)
            self.assertIn('idle a p0',text)
            self.assertIn('idle c p0',text)
            self.assertNotIn('idle b ',text)
            self.assertNotIn('Other',text)

    def test_missing_skin_helper_marks_only_the_affected_actor(self):
        actors = [dict(idle=dict(status='actor_idle_pose'), parts=[dict(model='meshes/'+k+'.nif')])
                  for k in ('suit', 'outfit')]
        idle.mark_partial(actors, ['meshes/suit.nif:actor_idle_pose_partial:unmapped_bone:block 4'])
        self.assertEqual(actors[0]['idle']['status'], 'actor_idle_pose_partial')
        self.assertEqual(actors[0]['parts'][0]['idle_partial'], ['unmapped_bone:block 4'])
        self.assertEqual(actors[1]['idle']['status'], 'actor_idle_pose')

    def test_unknown_layout_and_missing_idle_degrade_instead_of_losing_actor(self):
        with self.assertRaises(ValueError):idle.Pack(bytes(320))
        info = dict(appearance={'skeleton':idle.RIG_NIF}, sex='Male', parts=[{'model':'meshes/head.nif'}])
        with self.assertRaisesRegex(ValueError, 'unsupported'):
            idle.decode(bytes(16),bytes(16))
        import tempfile
        with tempfile.TemporaryDirectory() as temp:
            self.assertEqual(idle.prepare([info],lambda _:Path(temp)), {})
            self.assertIn('actor_idle_pose_partial',info['idle']['status'])
