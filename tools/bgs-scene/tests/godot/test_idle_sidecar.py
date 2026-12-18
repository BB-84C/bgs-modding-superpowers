"""Godot rejects any file beyond the exporter manifest's declared set."""
import sys
from pathlib import Path
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'scripts'))
import bgs_scene_worker as worker


class IdleNoteCache(unittest.TestCase):
    def test_partial_notes_survive_warm_hit_without_poisoning_package(self):
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)
            package=root/'packages'/'one'
            package.mkdir(parents=True)
            (package/'scene.json').write_text('{}')
            note='meshes/clothes/dress.nif:actor_idle_pose_partial:unmapped_bone:block 101'
            reply={'data':{'accepted_approximations':['other',note]}}
            self.assertEqual(worker.cached_idle_notes(root,'one',reply),[note])
            self.assertEqual(worker.cached_idle_notes(root,'one',None),[note])
            self.assertEqual(worker.cached_idle_notes(root,'two',None),[])
            self.assertEqual([p.name for p in package.iterdir()],['scene.json'])
            self.assertEqual(worker.cached_idle_notes(root,'one',{}),[])
            self.assertEqual(worker.cached_idle_notes(root,'one',None),[])
            self.assertEqual(worker.cached_idle_notes(root,'one',reply,publish=False),[note])
            self.assertEqual(worker.cached_idle_notes(root,'one',None),[])
