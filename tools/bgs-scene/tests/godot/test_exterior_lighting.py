import sys
from pathlib import Path
import unittest
from types import SimpleNamespace

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'scripts'))
import bgs_scene_worker as W


class ExteriorLighting(unittest.TestCase):
    def test_missing_or_legacy_is_pixel_compatible(self):
        for job in ({}, {'lighting':{'preset':'legacy'}}):
            self.assertIsNone(W.exterior_lighting(SimpleNamespace(),job))
        self.assertIn('mobile',W.exterior_job_argv('godot','stage',1,'log','plan',{'bytes':1,'sha256':'x'}))

    def test_editor_override_and_units(self):
        config={'terrain':{'source':'btd_surface'},'lighting':{'preset':'quality'}}
        sf=W.exterior_lighting(SimpleNamespace(),config)
        classic=W.exterior_lighting(SimpleNamespace(),{'lighting':{'preset':'quality'}})
        self.assertEqual(sf['tonemap'],classic['tonemap'])
        self.assertGreater(classic['shadow_distance'],sf['shadow_distance']*40)
        self.assertGreater(classic['ao_radius'],sf['ao_radius']*40)
        self.assertFalse(W.exterior_lighting(SimpleNamespace(lighting='legacy'),config))
        self.assertIn('forward_plus', W.exterior_job_argv('godot','stage',1,'log','plan',{'bytes':1,'sha256':'x'},sf))

    def test_settings_are_bounded_before_start(self):
        for cfg in ({'preset':'night'}, {'ssao':1}, {'shadow_size':8193}, {'ao_radius':float('nan')},
                    {'shadow_distance':-5}, {'shadow_bias':True}, {'unexpected':'yes'}):
            with self.assertRaises(W.WorkerError):
                W.exterior_lighting(SimpleNamespace(), {'lighting':cfg})
