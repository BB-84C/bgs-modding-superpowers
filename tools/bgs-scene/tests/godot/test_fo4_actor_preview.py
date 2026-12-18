"""Fallout 4 actor wire fixtures: Models array, ACBS sex flag, NAM4 height, skin fill."""
import math
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import bgs_scene_worker as W


def actor(form='0001A2B3'):
    return dict(signature='ACHR', formId=form, base=dict(file='Fallout4.esm', formId='0001A2B4',
                signature='NPC_', modelLogical='', editorId='DiamondCityActor'),
                position=dict(x=100, y=-20, z=0, present=True), scale=1.0,
                rotation=dict(x=0, y=0, z=180, unit='degrees'))


class Fo4Wire:
    def __init__(self, female=True):
        self.models_path_index = 12
        self.models_members = {}
        self.values = {
            ('0001A2B4', 'RNAM'): 'HumanRace [RACE:00013746]',
            ('0001A2B4', 'ACBS\\Flags'): 'Female, Unique' if female else 'Unique',
            ('0001A2B4', 'DOFT'): 'DiamondCityOutfit [OTFT:0010C0E1]',
            ('0001A2B4', 'NAM4'): '1.05', ('0001A2B4', 'NAM6'): '1.0',
            ('0001A2B4', 'WNAM'): 'SkinNaked [ARMO:0001D9A3]',
            ('00013746', 'DATA\\Female Height'): '0.95', ('00013746', 'DATA\\Male Height'): '1.0',
        }
        self.lists = {('0010C0E1', 'INAM'): ['Clothes [ARMO:0010C0E0]'],
                      ('0010C0E0', 'Models'): ['0010C0E2'],
                      ('0001D9A3', 'Models'): ['0001D9A4', '0001D9A5']}
        for form, slot, stem in [('0010C0E2', 32, 'Clothes\\DiamondCity\\Dress'),
                                 ('0001D9A4', 33, 'Actors\\Character\\Hands'),
                                 ('0001D9A5', 32, 'Actors\\Character\\Duplicate')]:
            self.values[(form, 'RNAM')] = 'HumanRace [RACE:00013746]'
            self.values[(form, 'BOD2\\First Person Flags')] = f'{slot} - Part'
            self.values[(form, 'Biped Model\\Female\\MOD3')] = stem + 'F_1.nif'
            self.values[(form, 'Biped Model\\Male\\MOD2')] = stem + 'M_1.nif'
            self.lists[(form, 'Additional Races')] = []

    def call(self, op, args):
        form = args['formId']
        key = form, args.get('path', '')
        if op == 'records.winning_override':
            return {'ok': True, 'result': {'locator': {'file': args['file'], 'formId': form},
                                           'object': {'formId': form, 'editorId': 'Actor'}}}
        if op == 'elements.get' and key in self.values:
            return {'ok': True, 'result': {'object': {'value': self.values[key]}}}
        if op == 'elements.children':
            if key in self.lists:
                if key[1] != 'Models':
                    return {'ok': True, 'result': {'children': [{'object': {'value': v}}
                                                                for v in self.lists[key]]}}
                # FO4 Models rows are etSubRecordStruct: the daemon answers with a
                # breadcrumb locator, and the members come from that locator path.
                rows = []
                for index, addon in enumerate(self.lists[key]):
                    path = '[%d]\\[%d]' % (self.models_path_index, index)
                    rows.append({'object': {'kind': 'element', 'elementType': 'etSubRecordStruct',
                                            'name': 'Model', 'path': path},
                                 'locator': {'file': 'Fallout4.esm', 'formId': form, 'path': path},
                                 'relations': {'children': {'command': 'elements.children',
                                                            'locator': {'file': 'Fallout4.esm',
                                                                        'formId': form, 'path': path}}}})
                self.models_members[form] = [a for a in self.lists[key]]
                return {'ok': True, 'result': {'children': rows}}
            if form in self.models_members and key[1].startswith('['):
                index = int(key[1].split('\\')[-1].strip('[]'))
                addon = self.models_members[form][index]
                return {'ok': True, 'result': {'children': [
                    {'object': {'value': str(index)}},
                    {'object': {'value': 'Addon [ARMA:%s]' % addon}}]}}
        return {'ok': False, 'error': {'code': 'element_not_found'}}


class Fo4ActorTests(unittest.TestCase):
    def resolve(self, female=True):
        wire = Fo4Wire(female)
        return W.interior_actors(wire, [{'fileName': 'Fallout4.esm', 'loadOrderFileId': '00'}],
                                 'fallout4', [actor()]), wire

    def test_native_appearance_replaces_the_field_walk_without_changing_a_placement(self):
        expected, _ = self.resolve()
        native = {
            'root': '0001A2B4', 'npc': '0001A2B4', 'defining_plugin': 'Fallout4.esm',
            'race': '00013746', 'sex': 'Female', 'skin': '0001D9A3', 'outfit': '0010C0E1',
            'appearance': {'raceHeights': {'Female': 0.949999997}}, 'height': 1.049999997,
            'parts': [{k: v for k, v in part.items() if k != 'instance_id'}
                      for part in expected[1][0]['parts']],
        }
        calls = []
        class Wire:
            def call(self, op, args):
                calls.append((op, args))
                return {'ok': True, 'result': native}
        one, two = actor(), actor('0001A2B5')
        two.update(scale=2, position=dict(x=500, y=10, z=42))
        rows, actors = W.interior_actors(Wire(), [{'fileName': 'Fallout4.esm', 'loadOrderFileId': '00'}],
                                        'fallout4', [one, two])
        self.assertEqual(calls, [('actor.appearance', {'file': 'Fallout4.esm', 'formId': '0001A2B4'})])
        self.assertEqual((rows[:3], actors[:1]), expected)
        self.assertEqual(rows[3]['translation'], [500, 10, 42])
        self.assertEqual(rows[3]['scale'], 2 * rows[0]['scale'])
        self.assertNotEqual(rows[3]['instance_id'], rows[0]['instance_id'])

    def test_leased_cache_reuses_only_a_read_only_daemons_base_appearance(self):
        import tempfile
        from unittest.mock import patch

        class Wire:
            pid = 3123
            consent = False
            calls = 0

            def call(self, cmd, args):
                if cmd == 'system.capabilities':
                    return {'ok': True, 'result': {'supports': {'elementsMutation': {
                        'iKnowWhatImDoing': self.consent}}}}
                if cmd != 'actor.appearance':
                    raise AssertionError(cmd)
                self.calls += 1
                return {'ok': True, 'result': {
                    'root': args['formId'], 'npc': args['formId'], 'defining_plugin': 'Fallout4.esm',
                    'race': '00013746', 'sex': 'Male', 'height': 1,
                    'appearance': {'raceHeights': {'Male': 1}, 'hair': {
                        'clfm': '00012345', 'lutField': 'HNAM', 'index': .33100000023, 'lut': ''}},
                    'parts': [{'part': 'facegen', 'model': 'meshes/actor.nif'}]}}

        wire = Wire()
        files = [{'fileName': 'Fallout4.esm', 'loadOrderFileId': '00'}]
        pages = [{'cell': {'exterior': False}, 'references': [actor()]}]
        with tempfile.TemporaryDirectory() as root, patch.dict(W.os.environ, {'BGS_SCENE_ACTOR_CACHE': root}):
            stats = {}
            for _ in range(2):
                _, actors = W._actor_parts(wire, files, 'fallout4', pages, stats)
                self.assertEqual(actors[0]['appearance']['hair']['index'], .331)
            self.assertEqual(stats, dict(reused=1, resolved=0))
            self.assertEqual(wire.calls, 1)
            pages[0]['references'][0]['position']['x'] = 44
            self.assertEqual(W._actor_parts(wire, files, 'fallout4', pages)[0][0]['translation'][0], 44)
            self.assertEqual(wire.calls, 1)
            wire.pid += 1
            W._actor_parts(wire, files, 'fallout4', pages)
            self.assertEqual(wire.calls, 2)
            wire.consent = True
            W._actor_parts(wire, files, 'fallout4', pages)
            W._actor_parts(wire, files, 'fallout4', pages)
            self.assertEqual(wire.calls, 4)

    def test_native_armor_race_and_leveled_variants_do_not_replace_direct_preview_skin(self):
        npc = actor()['base']['formId']
        costume = dict(part='outfit', model='meshes/costume.nif', arma='00010001',
                       armo='00010002', race='00013746', slots=[30, 32])
        nested = dict(costume, armo='00010003', race='00020001', model='meshes/leveled.nif')
        body = dict(costume, part='skin', race='00020001', model='meshes/body.nif', slots=[32])
        face = dict(part='facegen', model='meshes/face.nif')
        native = dict(root=npc, npc=npc, defining_plugin='Fallout4.esm', race='00020001',
                      sex='Male', height=1, armorRace='00013746', outfitItems=[{'item': costume['armo']}],
                      appearance={'raceHeights': {'Male': 1}, 'skeleton': 'meshes/rig.nif', 'hair_top_covered': True},
                      parts=[face, costume, nested], addons=[costume, nested, body])
        class Wire:
            def call(self, cmd, args):
                return {'ok': True, 'result': native}
        cache = {}
        for _ in range(2):
            rows, actors = W.interior_actors(Wire(), [{'fileName': 'Fallout4.esm', 'loadOrderFileId': '00'}],
                                             'fallout4', [actor()], cache)
            self.assertEqual([r['model'] for r in rows], ['meshes/face.nif', 'meshes/body.nif'])
            self.assertNotIn('hair_top_covered', actors[0]['appearance'])

    def test_models_array_gender_and_skin_fill(self):
        for female, sex in [(True, 'f'), (False, 'm')]:
            (rows, receipt), _ = self.resolve(female)
            models, instances, *_ = W.build_cell_scene(rows)
            # facegen + outfit dress + skin hands; the skin addon on the covered slot is skipped
            self.assertEqual(len(instances), 3)
            self.assertIn('meshes/actors/character/facegendata/facegeom/fallout4.esm/0001a2b4.nif', models)
            self.assertIn('meshes/clothes/diamondcity/dress' + sex + '_1.nif', models)
            self.assertIn('meshes/actors/character/hands' + sex + '_1.nif', models)
            self.assertNotIn('meshes/actors/character/duplicate' + sex + '_1.nif', models)
            # Every part is authored at the character's own bind pose, so all three
            # instances land on the actor origin: no part carries a height offset.
            lifted = sorted(round(i['translation'][2], 3) for i in instances)
            self.assertEqual(lifted[0], 0.0)
            self.assertEqual(lifted[-1], 0.0)
            self.assertTrue(all(i['translation'][:2] == [100, -20] for i in instances))
            # heading 180 is clockwise from +Y, so the matrix faces -Y
            self.assertTrue(all(abs(i['angles'][2] + math.pi) < 1e-6 for i in instances))
            self.assertTrue(all(i['matrix'][5] < 0 for i in instances))
            self.assertTrue(all(abs(i['scale'] - 1.05 * (0.95 if female else 1.0)) < 1e-6 for i in instances))
            self.assertEqual(receipt[0]['mode'], 'actor_bind_pose')
            self.assertEqual(receipt[0]['sex'], 'Female' if female else 'Male')
            self.assertEqual(receipt[0]['parts'][0]['part'], 'facegen')
            self.assertNotIn('lift_units', receipt[0]['parts'][0])

    def test_head_appearance_resolves_sex_and_remap_not_packed_rgb(self):
        wire = Fo4Wire()
        wire.values.update({
            ('00013746', 'DFTF'): 'Female [TXST:0004D0EA]',
            ('0004D0EA', 'Textures (RGB/A)\\TX00'): 'Actors\\Character\\BaseFemaleHead_d.DDS',
            ('00013746', 'HNAM'): 'Actors/Character/Hair/HairColor_LGrad_d.dds',
            ('0001A2B4', 'HCLF'): 'Auburn [CLFM:0019EE69]',
            ('0019EE69', 'FNAM'): 'Playable, Remapping Index',
            ('0019EE69', 'CNAM'): '0.331000',
        })
        original = wire.call
        def read(cmd, args):
            if cmd == 'elements.children' and args['formId'] == '00013746' and args['path'] == '':
                return {'ok': True, 'result': {'children': [
                    {'object': {'name': 'ANAM - Male Skeletal Model', 'value': 'Male.nif'}},
                    {'object': {'name': 'ANAM - Female Skeletal Model', 'value': 'Female.nif'}}]}}
            return original(cmd, args)
        wire.call = read
        def resolve():
            _, actors = W.interior_actors(wire, [{'fileName': 'Fallout4.esm', 'loadOrderFileId': '00'}],
                                           'fallout4', [actor()])
            return actors[0]['appearance']
        appearance = resolve()
        self.assertEqual(appearance['skeleton'], 'meshes/female.nif')
        self.assertEqual(appearance['base'], 'textures/actors/character/basefemalehead_d.dds')
        self.assertEqual(appearance['hair'], {'clfm': '0019EE69', 'index': .331,
                         'lut': 'textures/actors/character/hair/haircolor_lgrad_d.dds'})
        wire.values['0019EE69', 'FNAM'] = 'Playable'
        wire.values['0019EE69', 'CNAM'] = 'rgba(36, 71, 123, 255)'
        self.assertEqual(resolve()['hair']['rgb'], [36, 71, 123])
        wire.values['0019EE69', 'CNAM'] = 'rgba(36, 71, 1234, 255)'
        self.assertNotIn('hair', resolve())
        wire.values['0004D0EA', 'Textures (RGB/A)\\TX00'] = '../wrong.dds'
        self.assertNotIn('base', resolve())

    def test_optional_appearance_can_converge_without_skipping_model(self):
        result = {'ok': True, 'data': {'skipped': [], 'accepted_approximations': [
            'meshes/head.nif:facegen_optional_missing:meshes/actors/rig.nif',
            'meshes/head.nif:facegen_optional_missing:textures/../bad.dds',
            'meshes/head.nif:facegen_diffuse_only:block 4']}}
        self.assertEqual(W._missing_assets(result, []), {'meshes/actors/rig.nif'})

    def test_native_cutout_is_not_reported_as_drawn_opaque(self):
        material = {'kind': 'single-layer-v1', 'raster': {'alpha_test': True, 'alpha_test_ref': 90},
                    'bindings': [{'kind': 'texture', 'texture_id': 'page'}]}
        scene = {'textures': [{'texture_id': 'page', 'image_format': 'DXT5'}],
                 'surfaces': [{'surface_id': 'hair', 'material': material}]}
        self.assertEqual(W._raster_degradations(scene), [])
        scene['textures'][0]['image_format'] = 'DXT1'
        self.assertEqual(W._raster_degradations(scene), [])
        scene['textures'][0]['image_format'] = 'RGTC_R'
        self.assertIn('alpha_test->opaque', W._raster_degradations(scene)[0]['notes'])

    def test_missing_models_degrades_one_actor_only(self):
        wire = Fo4Wire()
        del wire.lists[('0010C0E0', 'Models')]
        rows, receipt = W.interior_actors(wire, [{'fileName': 'Fallout4.esm', 'loadOrderFileId': '00'}],
                                         'fallout4', [actor()])
        self.assertEqual(rows, [])
        self.assertIn('degraded', receipt[0])

    def test_other_games_add_nothing(self):
        self.assertEqual(W.interior_actors(None, [], 'skyrim-se-classic', [actor()]), ([], []))


if __name__ == '__main__':
    unittest.main()
