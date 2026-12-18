import unittest
import json
from pathlib import Path
import tempfile
from unittest.mock import AsyncMock, Mock, patch
import health
import numpy as np

from health import plugin_check, asset_findings, record_check, summary_text, highlights


class HealthTests(unittest.IsolatedAsyncioTestCase):
    def test_offline_broker_or_zero_scan_is_not_clean(self):
        for result in [{'pollFailed':'live_broker_required'}, {'scannedCount':0,'enabledCount':0}]:
            self.assertEqual(plugin_check(result)['state'], 'unavailable')
        warn = plugin_check({'enabledCount':42,'scannedCount':42,'warnings':[
            {'plugin':'Some.esp','missingMasters':['One.esm','One.esm']},
            {'plugin':'Other.esp','missingMasters':[]}]})
        self.assertEqual(warn['missing'], [{'plugin':'Some.esp','masters':['One.esm']}])
        self.assertEqual(warn['state'],'warning')

    def test_exporter_skips_and_scanner_misses_not_assumed_missing(self):
        view={'zeroConfig':{'assets':{'missing':27}},'cell':{'degraded':[
            {'reason':'unsupported_feature','logical_nif':'meshes/c.nif'},
            {'reason':'missing_asset','logical_nif':'meshes/a.nif','detail':'Required resource is missing: meshes/a.nif', 'instances':3},
            {'reason':'missing_asset','logical_nif':'meshes/b.nif','detail':'Required resource is missing: textures/b.dds','instances':1}]},
            'assets':{'unresolved':['textures/a.dds','meshes/a.nif','textures/b.dds']}}
        report=asset_findings(view,{'meshes/a.nif','textures/a.dds'})
        self.assertEqual(report['initial_missing'],27)
        self.assertEqual(report['unsupported'],1)
        self.assertEqual([row['path'] for row in report['confirmed']],['meshes/a.nif'])
        self.assertEqual(report['confirmed'][0]['placements'],3)
        self.assertEqual(report['unconfirmed'],['textures/a.dds','textures/b.dds'])

    def test_derived_facegen_and_scol_are_not_reported_as_installation_defects(self):
        paths = ['meshes/actors/character/facegendata/facegeom/sample.esp/12.nif',
                 'meshes/scol/sample.esp/cm12.nif']
        report = asset_findings({'cell':{'degraded':[
            dict(reason='missing_asset', detail='Required resource is missing: '+p,
                 logical_nif=p,instances=1) for p in paths]}},set(paths))
        self.assertFalse(report['confirmed'])
        self.assertEqual([row['path'] for row in report['generated']], paths)

    async def test_only_native_breaking_top_n_and_real_sample_count(self):
        inspect=AsyncMock(side_effect=[{'verdict':'minor'}, {'verdict':'breaking','rawStatus':'caConflictCritical',
                           'participants':[{'fileName':'A.esp'},{'fileName':'B.esp'}]}, {'verdict':'breaking'}])
        rows={f'game.esm:{i:06X}':{'form':f'{i:08X}','source':'Patch.esp'} for i in range(1,5)}
        audit=await record_check(inspect,rows,1,3)
        self.assertEqual(len(audit['breaking']),1)
        self.assertEqual(audit['checked'],2)
        self.assertEqual(inspect.await_args.kwargs['file'],'Patch.esp')
        self.assertEqual(audit['available'],4)
        self.assertTrue(audit['limited'])

    def test_conflicts_are_not_broken_files(self):
        data=dict(profile='Sample',cell='00001E53',issues=[],status={'counts':{'mods_enabled':17},'blockingDialogsState':{'available':True}},
                  plugins={'state':'checked','missing':[],'scanned':20,'enabled':20},
                  records={'checked':4,'available':70,'limited':True,'breaking':[],'errors':0},
                  assets={'initial_missing':27,'unsupported':3,'confirmed':[],'unconfirmed':[]},
                  conflicts=[dict(path='a.dds',pixels=6,winner={'mod':'Mod A'},runner_up='Mod B')])
        text=summary_text(data,5)
        self.assertIn('27',text);self.assertIn('抽查',text);self.assertIn('Mod B',text)
        self.assertNotIn('27 个缺失文件',text);self.assertNotIn('全部正常',text)

    async def test_warning_blocks_render_before_xedit_and_releases_the_lease(self):
        with tempfile.TemporaryDirectory() as tmp:
            work=Path(tmp)
            folder=work/'profiles'/'clone'
            status=dict(profile='clone',broker_connected=True,detection={'mo2_pid':123},
                        counts={'mods_enabled':17},blockingDialogs=[],blockingDialogsState={'available':True})
            warnings=dict(scannedCount=57,enabledCount=57,warnings=[
                {'plugin':'A.esp','missingMasters':['Absent.esm']}])
            mo=AsyncMock(side_effect=[{'pipeConnected':True},status,{'pluginWarnings':warnings},{}])
            def launch_with_legacy_stdout(*args,**kwargs):
                token='0123456789abcdef0123456789abcdef'
                leaf=work/'organizer'/token
                leaf.mkdir()
                (leaf/'ready.json').write_text(json.dumps(dict(ok=True,leaseToken=token,pid=123,
                    profile='clone',previousProfile='废土蓝调'),ensure_ascii=False),encoding='utf-8')
                return Mock(stdout='废土蓝调'.encode('gbk'))
            data={'profile':'Source','issues':[]}
            with patch.object(health.subprocess,'run',side_effect=launch_with_legacy_stdout), \
                 patch.object(health,'capture',AsyncMock()) as capture, \
                 patch.object(health,'close_organizer') as close:
                await health.inspect_profile(mo,work,folder,{},None,work,work,data,5,10)
            capture.assert_not_awaited()
            close.assert_called_once()
            self.assertEqual(mo.await_args_list[2].args,('mo2_plugin_warnings',))
            self.assertIn('Absent.esm',summary_text(data,5))
            self.assertNotIn('scene.png',summary_text(data,5))

    def test_exterior_probes_and_generated_lod_are_not_broken_assets(self):
        view={'worldspace':{'formId':'0000003C'},'asset_resolutions':{'requested':100,'materialized':81},
              'package':{'skipped':2,'skip_codes':{'unsupported_feature':1,'missing_asset':1}},
              'lod_degradation':{'ring':'stock archives'},
              'exterior_skips':['meshes/a.nif:unsupported_feature:shader type',
                                'meshes/b.nif:missing_asset:Required resource is missing: textures/b.dds']}
        assets=asset_findings(view,{'textures/b.dds'})
        self.assertEqual(assets['unsupported'],1)
        self.assertEqual(assets['confirmed'][0]['path'],'textures/b.dds')
        self.assertIsNone(assets['confirmed'][0]['placements'])
        text=summary_text(dict(profile='Pack',status={'game':'skyrimSE'},assets=assets),5)
        self.assertIn('19',text)
        self.assertIn('LOD',text)
        self.assertIn('SKSE',text)
        self.assertNotIn('19 个缺失',text)
        self.assertNotIn('None 次',text)

    def test_actual_fe_slots_and_bsa_chain_instead_of_file_extensions(self):
        slots=health.light_plugins([{'fileName':'Skyrim.esm','loadOrderFileId':'00'},
             {'fileName':'LightFlag.esp','loadOrderFileId':'FE:014'},
             {'fileName':'Small.esl','loadOrderFileId':'FE 015'},
             {'fileName':'NotLight.esl','loadOrderFileId':'D1'}])
        self.assertEqual(slots,2)
        data=dict(profile='Example',status={'game':'skyrimSE'},frame={'files':4},light_plugins=slots,
            conflicts=[{'path':'textures/a.dds','pixels':20,'winner':{'mod':'New Look'},
                        'losers':[{'kind':'archive','mod':'<game data>','archive':'Skyrim - Textures1.bsa'}],
                        'runner_up':'<game data>'}])
        text=summary_text(data,5)
        self.assertIn('2 个使用 FE',text)
        self.assertIn('Skyrim - Textures1.bsa',text)
        self.assertNotIn('NotLight.esl',text)

    def test_lod_probe_names_are_not_general_missing_models(self):
        generated=['meshes/terrain/tamriel/objects/tamriel.4.0.0.bto',
                   'textures/terrain/tamriel/tamriel.4.0.0.dds',
                   'meshes/dyndolod/data/sample.nif']
        real='meshes/terrain/ordinaryrock.nif'
        skips=[p+':missing_asset:Required resource is missing: '+p for p in generated+[real]]
        assets=asset_findings({'worldspace':{},'exterior_skips':skips},set(generated+[real]))
        self.assertEqual([r['path'] for r in assets['confirmed']],[real])
        self.assertEqual({r['path'] for r in assets['generated']},set(generated))

    def test_optional_page_is_preview_limit_not_an_install_instruction(self):
        data=dict(instance='Pack 3',profile='Backup 2',issues=[],assets=dict(initial_missing=1,
              unsupported=0,unconfirmed=[],confirmed=[dict(path='textures/sample_m.dds',placements=2)]))
        text=summary_text(data,5)
        self.assertIn('Pack 3 · Backup 2',text)
        self.assertIn('预览限制',text)
        self.assertIn('可选材质贴图',text)
        self.assertNotIn('核对安装',text)
        data['assets']['confirmed'][0]['possible_cause']='已核对原版引用'
        self.assertIn('已核对原版引用',summary_text(data,5))

    def test_overlay_only_colors_observed_conflict_surface(self):
        frame=dict(ids=np.array([[0,1,1,2,3]]),draws={1:(None,['metal.dds','a.nif']),
                      2:(None,['b.nif']),3:(None,['a.nif'])},pixels=np.zeros((1,5,3),dtype='uint8'))
        out=highlights(frame,[{'path':'a.nif'}]);self.assertEqual(out.any(axis=2).tolist(),[[False,True,True,False,True]])
