import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import AsyncMock

import numpy as np

from conflicts import visible, choose, preview, verify_move


def loose(mod):
    return {'kind':'loose','mod':mod}


def frame():
    return {'ids':np.array([[1,1,1,2,0,0]]), 'draws':{1:('a',['a.nif','color.dds','color.dds']),
            2:('b',['b.nif','color.dds']),3:('c',['hidden.dds'])},
            'providers':{'a.nif':[loose('A'),loose('B'),loose('C')], 'b.nif':[loose('A')],
                         'color.dds':[loose('D'),loose('E')], 'hidden.dds':[loose('B'),loose('C')]},
            'assets':{'a.nif':{'sha256':'a','mod':'A'},'color.dds':{'sha256':'c','mod':'D'}},
            'files':[{'fileName':'Game.esm'}]}


class VisibleConflicts(unittest.IsolatedAsyncioTestCase):
    def test_only_observed_multiple_providers_ordered_by_union(self):
        rows=visible(frame())
        self.assertEqual([(r['path'],r['pixels']) for r in rows],[('color.dds',4),('a.nif',3)])
        self.assertEqual(rows[1]['winner']['mod'],'A')
        self.assertEqual([m['mod'] for m in rows[1]['losers']],['B','C'])
        self.assertEqual(choose(rows,'A.NIF')['runner_up'],'B')
        with self.assertRaisesRegex(ValueError,'not visible'):
            choose(rows,'hidden.dds')

    def test_archive_does_not_claim_left_pane_reordering(self):
        f=frame();f['providers']['color.dds'][1]={'kind':'archive','mod':'P','archive':'P.bsa'}
        rows=visible(f)
        self.assertFalse(rows[0]['previewable'])
        with self.assertRaisesRegex(ValueError,'archive'):
            choose(rows,'color.dds')

    def test_detects_collateral_order_drift(self):
        verify_move(['+A','+Q','+B'],['+B','+A','+Q'],'B','A')
        with self.assertRaisesRegex(RuntimeError,'order'):
            verify_move(['+A','+Q','+B'],['+B','+Q','+A'],'B','A')
        with self.assertRaisesRegex(RuntimeError,'order'):
            verify_move(['+A','+Q','+B'],['+B','+A','-Q'],'B','A')

    async def test_verify_resolver_before_and_after_shot(self):
        with TemporaryDirectory() as tmp:
            p=Path(tmp);folder=p/'bgs-compare-0123456789abcdef0123456789abcdef';folder.mkdir()
            contents='# profile\n+A\n+Q\n+B\n'
            mods=folder/'modlist.txt'; mods.write_text(contents)
            loser = p/'a.nif'
            loser.write_bytes(b'material from second')
            async def mo(tool, **args):
                if tool=='mo2_assets_resolve':
                    return {'sources':[{'logical':'a.nif','winner':dict(loose('B'),path=str(loser))}]}
                if tool=='mo2_modlist':
                    return {'mods':[{'name':n,'priority':i,'enabled':True} for i,n in enumerate(['B','Q','A'])]}
                self.assertEqual(tool,'mo2_send_mod_to')
                if args['mode']=='plan':
                    self.assertEqual(args['name'],'B')
                    self.assertEqual(args['profile'],folder.name)
                    return {'plan_id':'123','lease_token':'ls','affected_files':[str(mods)]}
                mods.write_text('# profile\n+B\n+A\n+Q\n');return {'plan_id':'123'}
            with self.assertRaisesRegex(RuntimeError,'second provider'):
                await preview(mo,folder,frame(),'a.nif',AsyncMock(return_value=frame()))
            mods.write_text(contents)
            changed=frame()
            changed['assets']['a.nif']['mod']='B'
            with self.assertRaisesRegex(RuntimeError,'bytes'):
                await preview(mo,folder,frame(),'a.nif',AsyncMock(return_value=changed))
            mods.write_text(contents)
            import hashlib
            changed['assets']['a.nif']['sha256']=hashlib.sha256(loser.read_bytes()).hexdigest()
            after, selected=await preview(mo,folder,frame(),'a.nif',AsyncMock(return_value=changed))
            self.assertEqual(selected['runner_up'],'B')
            self.assertIs(after,changed)


if __name__=='__main__':
    unittest.main()
