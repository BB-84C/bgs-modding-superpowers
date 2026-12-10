"""CPU-only regression of integration's independent source-front oracle.

No filesystem writes, image decoder, native subprocess or graphics device.
"""
import importlib.util
import math
from pathlib import Path
import unittest

SOURCE=Path(__file__).resolve().parents[2]
assert (SOURCE/'include/bgs_scene/render.hpp').is_file()
spec=importlib.util.spec_from_file_location('cli_acceptance',SOURCE/'tests/integration/cli_acceptance.py')
acceptance=importlib.util.module_from_spec(spec); spec.loader.exec_module(acceptance)


def case(reverse=False, yaw=0, two_sided=False, paint=True):
    width,height=320,240
    # Explicit authored normal -Y: cross(p2-p0,p1-p0)=(0,-4,0).
    positions=[[-1,0,1],[1,0,1],[1,0,-1],[-1,0,-1]]
    indices=[0,2,1,0,3,2] if not reverse else [0,1,2,0,2,3]
    radians=math.radians(yaw); right=(math.cos(radians),math.sin(radians),0)
    forward=(-math.sin(radians),math.cos(radians),0)
    clip=[right[0]*.5,right[1]*.5,0,0, 0,0,2/3,0,
          forward[0]*.1,forward[1]*.1,0,.5, 0,0,0,1]
    identity=[1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1]
    meta={'asset':{'surfaces':[{'block_index':0,'world_matrix':identity,'positions':positions,
        'uvs':[[0,0],[1,0],[1,1],[0,1]],'indices':indices,'material':{'two_sided':two_sided}}]},
        'render':{'camera':{'yaw_degrees':yaw,'pitch_degrees':0,'target':[0,0,0],
            'vertical_span':3,'view_clip_matrix':clip},
            # Intentionally wrong: the oracle must never use this as authority.
            'draws':[{'front_face':'clockwise in render target'}]}}
    raw=bytearray([0,0,0,255]*(width*height))
    if paint:
        for y in range(40,200):
            for x in range(80,240): raw[4*(y*width+x):4*(y*width+x)+4]=bytes([255,0,0,255])
    return meta,raw,width,height


class SourceFrontOracle(unittest.TestCase):
    def test_front_minus_y_accepts_negative_screen_area(self):
        samples,report=acceptance.coverage_samples(*case())
        self.assertGreater(len(samples),100)
        self.assertEqual(report['retained_source_front_triangles'],['0:0','0:1'])

    def test_missing_front_pixels_rejects_old_behavior(self):
        with self.assertRaisesRegex(AssertionError,'projected coverage'):
            acceptance.coverage_samples(*case(paint=False))

    def test_painted_reversed_back_is_rejected(self):
        with self.assertRaisesRegex(AssertionError,'projected coverage'):
            acceptance.coverage_samples(*case(reverse=True))

    def test_opposite_eye_swaps_the_source_side(self):
        with self.assertRaisesRegex(AssertionError,'projected coverage'):
            acceptance.coverage_samples(*case(yaw=180))
        samples,_=acceptance.coverage_samples(*case(reverse=True,yaw=180))
        self.assertGreater(len(samples),100)

    def test_two_sided_both_orders_remain_accepted(self):
        for reverse in (False,True):
            samples,_=acceptance.coverage_samples(*case(reverse=reverse,two_sided=True))
            self.assertGreater(len(samples),100)


if __name__=='__main__': unittest.main(verbosity=2)
