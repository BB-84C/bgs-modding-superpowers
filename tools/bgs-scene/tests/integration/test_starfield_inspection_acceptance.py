"""Bounded CPU tests for the new acceptance's independent control/roster seams."""
import copy
import json
import struct
import unittest

import starfield_inspection_acceptance as sf


class InspectionAcceptanceTests(unittest.TestCase):
    def test_legacy_repeat_json_accepts_success_or_post_parse_game_error(self):
        for command in ('capabilities', 'help'):
            doc = {'command': command, 'tool': 'bgs-scene', 'ok': True, 'data': {}, 'error': None}
            sf.json_flag_assertions(command, doc)
            broken = dict(doc, ok=False, data=None, error={'code': 'invalid_arguments', 'message': 'Duplicate argument'})
            with self.assertRaises(AssertionError): sf.json_flag_assertions(command, broken)
        for command in ('inspect', 'render-asset'):
            doc = {'command': command, 'tool': 'bgs-scene', 'ok': False, 'data': None,
                   'error': {'code': 'unsupported_game', 'context': {'game': 'json-parse-probe'}}}
            sf.json_flag_assertions(command, doc)
            broken = copy.deepcopy(doc); broken['error']['code'] = 'invalid_arguments'
            with self.assertRaises(AssertionError): sf.json_flag_assertions(command, broken)

    def test_new_repeat_json_rejects_duplicate_not_missing_required_flag(self):
        for command in ('inspect-material', 'inspect-mesh'):
            doc = {'command': command, 'tool': 'bgs-scene', 'ok': False, 'data': None,
                   'error': {'code': 'invalid_arguments', 'message': 'Duplicate argument', 'context': {'argument': '--json'}}}
            sf.json_flag_assertions(command, doc)
            accepted = dict(doc, ok=True, data={}, error=None)
            with self.assertRaises(AssertionError): sf.json_flag_assertions(command, accepted)
            wrong = copy.deepcopy(doc); wrong['error']['message'] = 'Missing required argument'
            wrong['error']['context']['argument'] = '--game'
            with self.assertRaises(AssertionError): sf.json_flag_assertions(command, wrong)

    def test_exact_command_support_not_starfield_renderer(self):
        data = {'commands': ['capabilities', 'help', 'inspect', 'render-asset', 'inspect-material', 'inspect-mesh',
                             'inspect-geometry', 'render-geometry', 'inspect-membership', 'inspect-diagnostic-scene', 'render-diagnostic-scene',
                             'inspect-lit-geometry', 'render-lit-geometry', 'inspect-lit-object', 'render-lit-object', 'inspect-lit-scene', 'render-lit-scene'],
                 'games': sf.ASSET_GAMES, 'providers': ['frozen-root'], 'planned_games': ['starfield'],
                 'graphics_device_created': False,
                 'command_game_support': {'inspect': sf.ASSET_GAMES, 'render-asset': sf.ASSET_GAMES,
                                         'inspect-material': ['starfield'], 'inspect-mesh': ['starfield'],
                                         'inspect-geometry': ['starfield'], 'render-geometry': ['starfield'],
                                            'inspect-membership': ['starfield'], 'inspect-diagnostic-scene': ['starfield'], 'render-diagnostic-scene': ['starfield'],
                                            'inspect-lit-geometry': ['starfield'], 'render-lit-geometry': ['starfield'],
                                             'inspect-lit-object': ['starfield'], 'render-lit-object': ['starfield'],
                                             'inspect-lit-scene': ['starfield'], 'render-lit-scene': ['starfield']},
                'selected_geometry_games': ['starfield'],
                'selected_geometry': {'preview_expression': 'checked-reference-base-map-v1',
                                      'scene_scope': 'selected-geometry-only', 'whole_weapon_claim': False}}
        sf.roster(data)
        for command in ('inspect', 'render-asset'):
            wrong = copy.deepcopy(data); wrong['command_game_support'][command].append('starfield')
            with self.assertRaises(AssertionError): sf.roster(wrong)
        for command in ('inspect-material', 'inspect-mesh'):
            wrong = copy.deepcopy(data); wrong['command_game_support'][command] = sf.ASSET_GAMES
            with self.assertRaises(AssertionError): sf.roster(wrong)
        wrong = copy.deepcopy(data); wrong['commands'].remove('inspect-mesh')
        with self.assertRaises(AssertionError): sf.roster(wrong)

    def test_control_cdb_raw_chunk_closure(self):
        raw = sf.tiny_cdb(); at = 0; tags = []
        while at < len(raw):
            tag, size = struct.unpack_from('<4sI', raw, at)
            self.assertLessEqual(at + 8 + size, len(raw))
            tags.append(tag); at += 8 + size
        self.assertEqual(at, len(raw))
        self.assertEqual(struct.unpack_from('<II', raw, 8), (4, len(tags)))
        self.assertEqual(tags, [b'BETH', b'STRT', b'TYPE', *[b'CLAS'] * 4, b'LIST', b'LIST', b'OBJT'])
        self.assertEqual(raw[-6:], b'\x04\x00test')

    def test_control_mesh_has_all_sections_to_eof(self):
        raw = sf.tiny_mesh()
        self.assertEqual(struct.unpack_from('<II3HfII', raw), (2, 3, 0, 1, 2, 1., 0, 3))
        self.assertEqual(struct.unpack_from('<9h', raw, 26), (0, 0, 0, 32767, 0, 0, 0, 32767, 0))
        self.assertEqual(struct.unpack_from('<I6H', raw, 44), (3, 0, 0, 0x3c00, 0, 0, 0x3c00))
        self.assertEqual(struct.unpack_from('<2I', raw, 60), (0, 0))
        self.assertEqual(struct.unpack_from('<I3II3I', raw, 68), (3, 0, 0, 0, 3, 0, 0, 0))
        self.assertEqual(struct.unpack_from('<4I', raw, 100), (0, 0, 0, 0))
        self.assertEqual(len(raw), 116)


if __name__ == '__main__':
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(InspectionAcceptanceTests)
    result = unittest.TextTestRunner().run(suite)
    print(json.dumps({'ok': result.wasSuccessful(), 'unit_tests': result.testsRun}))
    raise SystemExit(0 if result.wasSuccessful() else 1)
