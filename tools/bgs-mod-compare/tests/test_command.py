import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from contextlib import asynccontextmanager
import json
import numpy as np
from PIL import Image

import compare
from test_comparison import encoded, checksum


class CommandTests(unittest.IsolatedAsyncioTestCase):
    async def test_capture_uses_explicit_args_and_matching_receipts(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            view = compare.parse_request({'worldspace':'0000003C','grid':[0,0,0,0],
                 'camera':{'eye':[0,1,0],'look_at':[1,0,0],'up':[0,1,0],'fov':65}})
            clone=root/'profiles'/'temp'
            clone.mkdir(parents=True)
            async def mo(tool, **args):
                if tool=='mo2_status':
                    return {'game':'skyrimSE','game_path':str(root)}
                return {'sources':[{'logical':'meshes/a.nif','winner':{'mod':'Trees' if enabled else 'base'}}],
                        'missing':[]}

            @asynccontextmanager
            async def live(folder, env, game, data):
                async def native(command, **args):
                    if command=='files.list':
                        return {'files':[{'fileName':'Skyrim.esm','loadOrderFileId':'00'}]}
                    self.assertEqual(args['grid'],[0,0])
                    return {'references':[{'signature':'REFR','formId':'00001234','base':{},
                                           'position':{'x':10 if enabled else 0}}]}
                yield 'xs_test', native

            @asynccontextmanager
            async def server(kind, env):
                async def take(tool, **args):
                    self.assertEqual(tool,'scene_view')
                    self.assertEqual(args['camera'],view['camera'])
                    img=Path(args['out'])/'real.png'
                    Image.new('RGB',(2,1),'red' if enabled else 'black').save(img)
                    maps=Path(env['BGS_SCENE_DRAW_MAP'])
                    first=encoded([[1,1]])
                    Image.fromarray(first).save(maps/'ids.png')
                    Image.fromarray(checksum(first)).save(maps/'check.png')
                    (maps/'draws.json').write_text(json.dumps([['refr-00001234',[['meshes/a.nif','a' if enabled else 'b']]]]))
                    return {'zeroConfig':{'launchMode':'mo2','session':'xs_test'},
                            'asset_source':f'mo2:{root}:temp','png':{'path':str(img),'bytes':img.stat().st_size},
                            'camera':view['camera']}
                yield take

            frames=[]
            env=compare.runtime(root)
            with patch.object(compare,'server',server), patch.object(compare,'live',live):
                for enabled in (False,True):
                    frames.append(await compare.capture(mo,env.copy(),root,clone,'Trees',root/str(enabled),view))
            result=compare.publish(root,*frames,'Trees',8)
            self.assertEqual(result['changed_pixels'],2)
            self.assertEqual(result['assets'][0]['pixels'],2)
            self.assertEqual(result['records'][0]['change'],'moved')
            self.assertEqual(json.loads((root/'comparison.json').read_text())['total_pixels'],2)
            for file in ('before.png','after.png','heatmap.png'):
                with Image.open(root/file) as image:
                    self.assertEqual(image.size,(2,1))
            frames[-1]['camera']={'eye':[100,100,100]}
            with self.assertRaisesRegex(ValueError,'Cameras'):
                compare.publish(root,*frames,'Trees',8)

    def test_rejects_ignored_pose_and_wrong_cell_asset_root(self):
        pose = dict(eye=[2.5,0,8], look_at=[1,0,0], up=[0,0,1], span=100)
        request = {'camera':pose,'cell':'000133C6'}
        actual = dict(camera=pose, cell={'asset_source':'stock'})
        with self.assertRaisesRegex(RuntimeError,'asset source'):
            compare.validate_view(request,actual,'mo2:instance:clone')
        actual['cell']['asset_source']='mo2:instance:clone'
        actual['camera']=dict(pose,eye=[5,8,3])
        with self.assertRaisesRegex(RuntimeError,'requested camera'):
            compare.validate_view(request,actual,'mo2:instance:clone')
        actual['camera']=dict(pose,eye=[2.50000005,0,8])
        compare.validate_view(request,actual,'mo2:instance:clone')

    def test_exterior_ledger_belongs_to_current_view(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp).resolve()
            sid='sv_0123456789abcdef'
            build=root/sid/sid/'build'
            build.mkdir(parents=True)
            rows=['meshes/model.nif:unsupported_format:one model']
            (build/'skipped.json').write_text(json.dumps({'schema':'bgs-scene-exterior-skips/v1',
                'count':1,'entries':rows}),encoding='utf-8')
            view={'session_id':sid,'root':str(build/'root'),'package':{'skipped':1}}
            self.assertEqual(compare.exterior_skips(root,view),rows)
            with self.assertRaises(ValueError):
                compare.exterior_skips(root,dict(view,root=str(root)))
            with self.assertRaises(ValueError):
                compare.exterior_skips(root,dict(view,package={'skipped':2}))

    def test_rejects_untrusted_worker_keys(self):
        with self.assertRaises(ValueError):
            compare.parse_request({'worldspace':'0000003C','grid':[0,0,0,0],'keepSession':True})
        with self.assertRaises(ValueError):
            compare.parse_request({'cell':'00001234','camera':{},'root':'elsewhere'})


if __name__=='__main__':
    unittest.main()
