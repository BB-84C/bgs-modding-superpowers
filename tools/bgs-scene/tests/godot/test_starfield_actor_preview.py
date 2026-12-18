"""Starfield actor readback, from xEdit's nested records to package placements."""
import math
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import bgs_scene_worker as worker


FILES = [{'fileName': 'Starfield.esm', 'loadOrderFileId': '00'}]


def actor(achr='00005986'):
    return dict(formId=achr, signature='ACHR', base={'formId': '00005983', 'signature': 'NPC_'},
                position={'x': -3, 'y': 10, 'z': 2, 'present': True}, scale=1.25,
                rotation={'x': 0, 'y': 0, 'z': 90, 'unit': 'degrees'})


class Wire:
    def __init__(self, sex='Female'):
        self.calls = []
        self.values = {
            ('00005983', 'ACBS\\Flags'): 'Female, Unique' if sex == 'Female' else 'Unique',
            ('00005983', 'RNAM'): 'HumanRace [RACE:0000347D]',
            ('00005983', 'DOFT'): 'Outfit [OTFT:00066AEE]',
            ('00005983', 'NAM6'): '1.1',
            ('0000347D', 'WNAM'): 'Skin [ARMO:00000D64]',
            ('0000347D', f'DAT2\\{sex} Height'): '0.95',
            ('0000347D', f'Skeleton Data\\{sex} Data\\ANAM'): f'Actors\\Human\\{sex} rig.nif',
            ('0000347D', '[32]\\[1]\\[1]\\[0]\\HEAD'): 'Head [HDPT:00012201]',
            ('00012201', 'Model\\MODL'): f'Actors\\Human\\{sex}Head.nif',
            ('00012201', 'PNAM'): 'Face',
            ('00012202', 'Model\\MODL'): 'Actors\\Human\\Eye.nif',
            ('00012202', 'PNAM'): 'Right Eye',
            ('00012203', 'Model\\MODL'): 'Actors\\Human\\Hair.nif',
            ('00012203', 'PNAM'): 'Hair',
            ('00055906', 'NAM6'): 'JacketMorph [MRPH:00014C64]',
        }
        self.children = {
            ('0000347D', f'Head Parts and Bone Modifiers\\{sex} Data\\Head Parts'):
                [{'object': {'path': '[32]\\[1]\\[1]\\[0]'}, 'locator': {'path': '[32]\\[1]\\[1]\\[0]'}},
                 {'object': {'summary': 'Eye [HDPT:00012202]'}}],
            ('00005983', 'Head Parts'): [{'object': {'value': 'Hair [HDPT:00012203]'}}],
            ('00066AEE', 'INAM'): [{'object': {'value': 'Clothes [ARMO:001C8E08]'}}],
            ('001C8E08', 'Models'): [{'object': {'summary': f'Item [ARMA:{i}]'}}
                                     for i in ('00055906', '00014DE6', '00014DF9')],
            ('00000D64', 'Models'): [{'object': {'summary': f'Item [ARMA:{i}]'}}
                                     for i in ('00012204', '00030580')],
        }
        for form, name, slots in [('00055906', 'Jacket', '3 - BODY, 5 - Backpack'),
                                  ('00014DE6', 'Legs', '3 - BODY'), ('00014DF9', 'OtherRace', '4 - HANDS'),
                                  ('00012204', 'BareBody', '3 - BODY'), ('00030580', 'Hands', '4 - HANDS')]:
            self.values[form, 'RNAM'] = '[RACE:0000347D]' if name != 'OtherRace' else '[RACE:00000019]'
            self.values[form, 'BO64\\First Person Flags'] = slots
            self.values[form, 'Biped Model\\Male Biped Model\\MOD2'] = f'Clothes/{name}_M.nif'
            self.values[form, 'Biped Model\\Female Biped Model\\MOD3'] = f'Clothes/{name}_F.nif'

    def call(self, op, args):
        key = args['formId'], args.get('path')
        self.calls.append((op, key, args['file']))
        if op == 'records.winning_override':
            owner = 'Updated.esm' if key[0] == '00055906' else args['file']
            return {'ok': True, 'result': {'object': {}, 'locator': {'file': owner, 'formId': key[0]}}}
        if op == 'elements.get' and key in self.values:
            return {'ok': True, 'result': {'object': {'value': self.values[key]}}}
        if op == 'elements.children' and key in self.children:
            return {'ok': True, 'result': {'children': self.children[key]}}
        return {'ok': False, 'error': {'code': 'element_not_found'}}


class StarfieldActors(unittest.TestCase):
    def test_clothed_actor_keeps_sibling_addons_but_not_hidden_skin(self):
        for sex in ('Female', 'Male'):
            with self.subTest(sex=sex):
                wire = Wire(sex)
                rows, notes = worker.interior_actors(wire, FILES, 'starfield', [actor(), actor('00005987')])
                models, instances, *_ = worker.build_cell_scene(rows)
                self.assertEqual(len(notes), 2)
                suffix = sex[0].lower()
                self.assertEqual(set(models), {f'meshes/actors/human/{sex.lower()}head.nif',
                                               'meshes/actors/human/eye.nif', 'meshes/actors/human/hair.nif',
                                               f'meshes/clothes/jacket_{suffix}.nif', f'meshes/clothes/legs_{suffix}.nif',
                                               f'meshes/clothes/hands_{suffix}.nif'})
                self.assertEqual(len({i['refr'] for i in instances}), 12)
                self.assertTrue(all(i['translation'] == [-3, 10, 2] for i in instances))
                self.assertTrue(all(abs(i['angles'][2] + math.pi/2) < 1e-6 for i in instances))
                self.assertAlmostEqual(notes[0]['scale'], 1.25 * .95 * 1.1)
                self.assertEqual(notes[0]['skeleton'], f'meshes/actors/human/{sex.lower()} rig.nif')
                self.assertIn('starfield_face_morph_unapplied', notes[0]['degradations'])
                self.assertTrue(any(c[1][0] == '00055906' and c[2] == 'Updated.esm' for c in wire.calls))
                self.assertEqual(sum(c[0] == 'records.winning_override' and c[1][0] == '0000347D' for c in wire.calls), 1)
                if sex == 'Female':
                    self.assertTrue(any(p.get('morph') == '00014C64' for p in notes[0]['parts']))

    def test_zero_flags_are_distinct_from_a_missing_actor_flags_element(self):
        class ZeroWire(Wire):
            def call(self, op, args):
                if op == 'elements.get' and args.get('path') == 'ACBS\\Flags':
                    # Empty bitset omits xEdit's display value entirely.
                    return {'ok': True, 'result': {'object': {'name': 'Flags', 'editValue': '0' * 64}}}
                return super().call(op, args)
        rows, actors = worker.interior_actors(ZeroWire('Male'), FILES, 'starfield', [actor()])
        self.assertEqual(actors[0].get('sex'), 'Male')
        self.assertIn('meshes/clothes/jacket_m.nif', {row['model'] for row in rows})
        wire = Wire('Male')
        del wire.values['00005983', 'ACBS\\Flags']
        rows, actors = worker.interior_actors(wire, FILES, 'starfield', [actor()])
        self.assertEqual(rows, [])
        self.assertEqual(actors[0]['degraded'], 'missing_actor_flags')

    def test_malformed_placement_isolated_deleted_and_disabled_not_read(self):
        wire = Wire()
        bad = dict(actor('00000001'), rotation={'unit': 'radians'})
        rows, notes = worker.interior_actors(wire, FILES, 'starfield', [bad, actor(), dict(actor(), deleted=True),
            dict(actor(), initiallyDisabled=True), dict(actor(), signature='REFR')])
        self.assertEqual([n['achr'] for n in notes], ['00000001', '00005986'])
        self.assertEqual(notes[0]['degraded'], 'invalid_actor_placement')
        self.assertTrue(rows and all(row['refr'] == '00005986' for row in rows))

    def test_no_actors_and_no_exterior_or_cross_game_dispatch(self):
        self.assertEqual(worker.interior_actors(None, FILES, 'starfield', []), ([], []))
        self.assertEqual(worker._actor_parts(None, FILES, 'starfield',
            [{'cell': {'exterior': True}, 'references': [actor()]}]), ([], []))
        self.assertEqual(worker.interior_actors(None, FILES, 'skyrim-se-classic', [actor()]), ([], []))

    def test_shared_rig_conflict_is_reported_and_never_last_writer_wins(self):
        from starfield_actor_preview import rig_map
        actors = [dict(skeleton=f'meshes/{name}.nif', parts=[dict(model='meshes/same.nif')], degradations=[])
                  for name in ('first', 'second')]
        actors[0]['parts'].append(dict(model='meshes/first-only.nif'))
        self.assertEqual(rig_map(actors), {'meshes/first-only.nif': 'meshes/first.nif'})
        self.assertTrue(all('starfield_shared_model_rig_conflict' in a['degradations'] for a in actors))

    def test_shared_third_person_model_when_female_variant_is_absent(self):
        wire = Wire()
        # A unisex addon can have only the first third-person model entry.
        del wire.values['00055906', 'Biped Model\\Female Biped Model\\MOD3']
        wire.values['00055906', 'Biped Model\\Male Biped Model\\MOD2'] = 'Clothes/Shared.nif'
        wire.values['00055906', 'NAM4'] = 'SharedMorph [MRPH:00001001]'
        wire.values['00055906', '1st Person\\Female\\MOD5'] = 'Clothes/FirstPerson.nif'
        rows, notes = worker.interior_actors(wire, FILES, 'starfield', [actor()])
        self.assertIn('meshes/clothes/shared.nif', {r['model'] for r in rows})
        self.assertNotIn('meshes/clothes/firstperson.nif', {r['model'] for r in rows})
        shared = next(p for p in notes[0]['parts'] if p.get('arma') == '00055906')
        self.assertEqual(shared['morph'], '00001001')
        self.assertEqual(shared['model_variant'], 'Male')
        self.assertEqual(notes[0]['sex'], 'Female')

    def test_missing_body_never_publishes_a_floating_head(self):
        wire = Wire()
        del wire.children['001C8E08', 'Models']
        del wire.children['00000D64', 'Models']
        rows, notes = worker.interior_actors(wire, FILES, 'starfield', [actor()])
        self.assertEqual(rows, [])
        self.assertEqual(notes[0]['degraded'], 'starfield_actor_body_unresolved')

    def test_unavailable_head_does_not_drop_the_outfit(self):
        wire = Wire()
        del wire.children['0000347D', 'Head Parts and Bone Modifiers\\Female Data\\Head Parts']
        del wire.children['00005983', 'Head Parts']
        rows, notes = worker.interior_actors(wire, FILES, 'starfield', [actor()])
        self.assertEqual(len(rows), 3)
        self.assertIn('starfield_default_head_missing', notes[0]['degradations'])

    def test_rig_goes_only_to_the_named_model_and_preserves_spaces(self):
        with patch.object(Path, 'write_text', autospec=True) as store:
            worker.write_place_matrix_file(Path('unused'), {'meshes/a.nif': 'a', 'meshes/b.nif': 'b'}, [],
                                           rigs={'meshes/a.nif': 'meshes/human/female rig.nif'})
        lines = store.call_args.args[1].splitlines()
        self.assertEqual([s for s in lines if s.startswith('rig ')], ['rig a meshes/human/female rig.nif'])


if __name__ == '__main__':
    unittest.main()
