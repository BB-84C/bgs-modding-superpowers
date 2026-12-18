"""Synthetic exported triangle controls; no renderer, archives or installed games."""
import hashlib
import json
import math
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import interior_clearance as camera


def room(root, scale=1.0, glass=False, tilted=False):
    files, surfaces, draws = [], [], []
    def quad(label, vertices, centre, transparent=False):
        matrix = [scale, 0, 0, centre[0]*scale, 0, scale, 0, centre[1]*scale, 0, 0, scale, centre[2]*scale, 0, 0, 0, 1]
        geometry = {}
        for kind, raw, stride in [('vertices', b''.join(struct.pack('<5f', *v, 0, 0) for v in vertices), 20),
                                  ('indices', struct.pack('<6I', 0, 1, 2, 0, 2, 3), 4)]:
            name = label + '-' + kind + '.bin'
            (root / name).write_bytes(raw)
            files.append(dict(path=name, file_id=name, bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest()))
            geometry[kind] = dict(file_id=name, stride_bytes=stride, count=len(raw)//stride)
        surfaces.append(dict(surface_id=label, geometry=geometry, material={'raster': {'alpha_blend': transparent}}))
        draws.append(dict(surface_id=label, instance_id='refr-'+label, effective_world_source=matrix))
    quad('floor',[(-6,-5,0),(6,-5,0),(6,5,0),(-6,5,0)],(0,0,0))
    quad('ceiling',[(-6,-5,0),(6,-5,0),(6,5,0),(-6,5,0)],(0,0,3.5))
    wall = [(0,-5,0),(0,5,0),(0,5,3.5),(0,-5,3.5)]
    quad('wall',wall,(6,0,0));quad('far',wall,(-6,0,0))
    quad('screen',[(0,-1,0),(0,1,0),(0,1,3),(0,-1,3)],(1,0,0),glass)
    for i in range(5):
        quad('pillar%d'%i,[(0,-.35,0),(0,.35,0),(0,.35,2.1),(0,-.35,2.1)],(-4,(i-2)*1.3,0))
    if tilted:
        quad('sliver',[(0,-1,0),(0,1,0),(0,1,1.8),(0,.9,1.8)],(.5,0,0))
    path = root / 'scene.json'
    path.write_text(json.dumps(dict(files=files,surfaces=surfaces,draws=draws)))
    return path


class CameraClearanceTests(unittest.TestCase):
    def test_foreground_screen_scored_at_native_scale_not_aabb_occupancy(self):
        for game, scale in [('starfield', 1), ('fallout4', 70), ('skyrim-ng', 70)]:
            with self.subTest(game=game), tempfile.TemporaryDirectory() as tmp:
                view = {'eye':[0,0,1.6*scale], 'look_at':[6*scale,0,1.6*scale], 'up':[0,0,1], 'span':5*scale}
                path = room(Path(tmp), scale)
                objects = [{'translation':[-4*scale, i*scale, 0]} for i in range(-2,3)]
                pose, proof = camera.choose(path, game, view, objects, [])
                self.assertTrue(proof['before']['blocked_2m'])
                self.assertAlmostEqual(proof['before']['forward_m'], 1.0)
                self.assertFalse(proof['after']['blocked_2m'])
                self.assertGreaterEqual(proof['after']['visible_instances'], 3)
                self.assertGreater(math.dist(pose['eye'], pose['look_at']), 2*scale)
                self.assertEqual(view['eye'],[0,0,1.6*scale])
                self.assertEqual(camera.choose(path,game,view,objects,[]), (pose,proof))

    def test_glass_and_an_empty_triangle_corner_are_not_opaque_walls(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = room(Path(tmp), glass=True, tilted=True)
            view = {'eye':[0,0,1.6], 'look_at':[6,0,1.6], 'up':[0,0,1], 'span':5}
            _, proof = camera.choose(path,'starfield',view,[],[])
            self.assertFalse(proof['before']['blocked_2m'])
            self.assertAlmostEqual(proof['before']['forward_m'],6.0)

    def test_multipart_uses_per_part_files_and_checks_pins(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp); pins=[]
            for n in range(2):
                part=root/('part-%d'%n);part.mkdir();raw=room(part,glass=(n==0)).read_bytes()
                pins.append({'bytes':len(raw),'sha256':hashlib.sha256(raw).hexdigest()})
            fn=root/'scene-set.json';fn.write_text(json.dumps({'parts':pins}))
            view={'eye':[0,0,1.6],'look_at':[6,0,1.6],'up':[0,0,1],'span':5}
            _, proof=camera.choose(fn,'starfield',view,[],[])
            self.assertAlmostEqual(proof['before']['forward_m'],1.0)
            (root/'part-1/scene.json').write_text('{}')
            with self.assertRaises(ValueError):camera.choose(fn,'starfield',view,[],[])
