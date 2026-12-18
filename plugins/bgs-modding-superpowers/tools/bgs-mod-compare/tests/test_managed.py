import shutil
import tempfile
import unittest
from pathlib import Path
from unittest.mock import AsyncMock

from managed import experiment, check_masters, compare_profile, clean_clone


class Profiles(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.src = self.root / 'profiles' / 'Source'
        self.src.mkdir(parents=True)
        (self.root/'ModOrganizer.ini').write_text('[General]\nselected_profile=@ByteArray(Source)\n')
        (self.src/'modlist.txt').write_bytes(b'+Trees\r\n+Walls\r\n')
        (self.src/'plugins.txt').write_bytes(b'*Main.esp\r\n')
        (self.src/'saves').mkdir()
        (self.src/'saves'/'save.ess').write_bytes(b'never copy')
        self.calls = []
        self.plans = {}

    async def fake(self, name, /, **args):
        self.calls.append((name, args))
        if name == 'mo2_session':
            return {'state':'bound', 'profileDir':str(self.root/'profiles'/args['profile']), 'profile':args['profile']}
        if name == 'mo2_status':
            return {'permission_ceiling':'full-control','detection':{'process_running':False}, 'game':'skyrimse'}
        if name == 'mo2_modlist':
            lines = (self.root/'profiles'/args['profile']/'modlist.txt').read_text().splitlines()
            return {'mods':[{'enabled':s.startswith('+'),'name':s[1:]} for s in lines]}
        if args['mode']=='plan':
            dest=self.root/'profiles'/args.get('target',args.get('profile'))
            if name!='mo2_clone_profile':dest/='modlist.txt'
            self.plans[name]=args
            return {'plan_id':name,'lease_token':'lease','affected_files':[str(dest)]}
        self.assertEqual(args['lease_token'],'lease')
        plan=self.plans[name]
        if name=='mo2_clone_profile':
            self.assertFalse(plan['include_saves'])
            path=self.src.parent/plan['target']
            shutil.copytree(self.src,path,ignore=shutil.ignore_patterns('saves'))
            return {'plan_id':name,'cloned_from':plan['source'],'to':plan['target'],'dst_path':str(path)}
        self.assertNotEqual(plan['profile'],'Source')
        path=self.src.parent/plan['profile']/'modlist.txt'
        path.write_text(path.read_text().replace('+Trees','-Trees'))
        return {'plan_id':name}

    async def test_order_on_off_and_original_unchanged(self):
        async def shot(tmp,enabled):
            self.assertFalse((tmp/'saves').exists())
            self.assertEqual((tmp/'modlist.txt').read_text().startswith('+Trees'), enabled)
            return {'files':[], 'plugins':[], 'enabled':enabled}
        on,off=await experiment(self.fake,self.root,'Source','Trees',shot)
        self.assertTrue(on['enabled']);self.assertFalse(off['enabled'])
        self.assertEqual(list(self.src.parent.iterdir()),[self.src])
        self.assertEqual((self.src/'modlist.txt').read_bytes(),b'+Trees\r\n+Walls\r\n')
        self.assertEqual((self.src/'saves'/'save.ess').read_bytes(),b'never copy')

    async def test_failure_on_second_capture_cleans_only_owned_clone(self):
        shot=AsyncMock(side_effect=[{'files':[], 'plugins':[]}, RuntimeError('capture failed')])
        with self.assertRaisesRegex(RuntimeError,'capture failed'):
            await experiment(self.fake,self.root,'Source','Trees',shot)
        self.assertEqual(list(self.src.parent.iterdir()),[self.src])

    async def test_refuses_unowned_profile_and_preexisting_files(self):
        with self.assertRaises(ValueError):
            clean_clone(self.src,'Source',None)
        self.assertTrue((self.src/'modlist.txt').exists())
        with self.assertRaises(ValueError):
            await experiment(self.fake,self.root,'../profiles/Source','Trees',AsyncMock())
        self.assertFalse(self.calls)

    async def test_unrestored_selection_retains_the_owned_clone(self):
        async def failed_restore(folder, enabled):
            (self.root/'ModOrganizer.ini').write_text('[General]\nselected_profile='+folder.name+'\n')
            raise RuntimeError('supervisor restoration did not finish')
        with self.assertRaisesRegex(RuntimeError,'selected_profile'):
            await experiment(self.fake,self.root,'Source','Trees',failed_restore)
        clone = self.src.parent / self.plans['mo2_clone_profile']['target']
        self.assertTrue((clone/'modlist.txt').exists())

    async def test_read_only_never_mutates(self):
        async def agent(name,**args):
            if name=='mo2_status':return {'permission_ceiling':'read-only','detection':{'process_running':False}}
            return await self.fake(name,**args)
        with self.assertRaisesRegex(PermissionError,'T3'):
            await experiment(agent,self.root,'Source','Trees',AsyncMock())
        self.assertFalse(any(name=='mo2_clone_profile' for name,_ in self.calls))

    async def test_refuse_clone_destination_or_new_save_data(self):
        async def misdirected(tool, **kwargs):
            value = await self.fake(tool,**kwargs)
            if tool == 'mo2_clone_profile':
                value['affected_files'] = [str(self.src)]
            return value
        with self.assertRaisesRegex(RuntimeError,'Unexpected mutation target'):
            await experiment(misdirected,self.root,'Source','Trees',AsyncMock())
        self.assertEqual(list(self.src.parent.iterdir()),[self.src])
        async def foreign(folder, enabled):
            (folder/'saves').mkdir()
            (folder/'saves'/'unexpected.ess').write_bytes(b'must retain')
            raise RuntimeError('a new save appeared')
        with self.assertRaisesRegex(ValueError,'Unexpected saves'):
            await experiment(self.fake,self.root,'Source','Trees',foreign)
        clone = self.src.parent / self.plans['mo2_clone_profile']['target']
        self.assertEqual((clone/'saves'/'unexpected.ess').read_bytes(),b'must retain')

    async def test_no_silent_plugin_or_mod_drift(self):
        async def scope_changed(folder, enabled):
            if not enabled: (folder/'modlist.txt').write_text('+Trees\\n+Walls\\n')
            return dict(files=[],plugins=[])
        with self.assertRaisesRegex(ValueError,'unexpected'):
            await experiment(self.fake,self.root,'Source','Trees',scope_changed)
        self.assertEqual(list(self.src.parent.iterdir()),[self.src])

    def test_single_mod_dependency_boundaries(self):
        with self.assertRaisesRegex(RuntimeError,'Patch.esp'):
            check_masters([{'fileName':'Patch.esp','masters':['Trees.esp']}], ['trees.esp'])
        with self.assertRaisesRegex(ValueError,'unexpected'):
            compare_profile(['+Trees','+Walls'],['-Trees','-Walls'],'Trees')
        compare_profile(['+Trees','+Walls'],['-Trees','+Walls'],'Trees')

if __name__=='__main__':
    unittest.main()
