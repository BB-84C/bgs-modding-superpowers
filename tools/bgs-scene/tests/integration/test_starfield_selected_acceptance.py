import copy
import unittest

import starfield_selected_acceptance as selected


class CapabilityTests(unittest.TestCase):
    def test_selected_scope_does_not_promote_whole_asset(self):
        data = {'commands': selected.COMMANDS, 'games': selected.ASSET_GAMES, 'planned_games': ['starfield'],
                'selected_geometry_games': ['starfield'], 'graphics_device_created': False,
                'command_game_support': {**{n: selected.ASSET_GAMES for n in ('inspect', 'render-asset')},
                                         **{n: ['starfield'] for n in selected.COMMANDS[4:]}},
                'selected_geometry': {'preview_expression': 'checked-reference-base-map-v1',
                                      'scene_scope': 'selected-geometry-only', 'whole_weapon_claim': False}}
        selected.capabilities(data)
        wrong = copy.deepcopy(data); wrong['games'].append('starfield')
        with self.assertRaises(AssertionError): selected.capabilities(wrong)
        wrong = copy.deepcopy(data); wrong['selected_geometry']['whole_weapon_claim'] = True
        with self.assertRaises(AssertionError): selected.capabilities(wrong)
        wrong = copy.deepcopy(data); wrong['command_game_support']['render-asset'].append('starfield')
        with self.assertRaises(AssertionError): selected.capabilities(wrong)
        wrong = copy.deepcopy(data); wrong['command_game_support']['inspect-geometry'] = selected.ASSET_GAMES
        with self.assertRaises(AssertionError): selected.capabilities(wrong)


if __name__ == '__main__': unittest.main()
