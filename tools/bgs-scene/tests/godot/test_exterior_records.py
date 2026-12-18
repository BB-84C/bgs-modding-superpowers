"""Read selected live world placements, not stale exported cell rosters."""
import sys
import unittest
from threading import Lock
from unittest.mock import MagicMock, patch
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import exterior_records as E


class Caller:
    def __init__(self):
        self.world = '0000003C'
        self.calls = []
        self.deleted = False

    def call(self, command, args):
        self.calls.append((command, args))
        if command == 'records.winning_override':
            return {'ok': True, 'result': {'locator': {'file': 'Edit.esp', 'formId': args['formId']},
                    'object': {'signature': 'REFR', 'isDeleted': self.deleted}}}
        if command == 'records.get':
            assert args['file'] == 'Edit.esp' and args['includeParents']
            return {'ok': True, 'result': {'relations': {'parents': [
                {'object': {'signature': 'CELL'}, 'locator': {'file': 'Edit.esp', 'formId': '00009712'}},
                {'object': {'signature': 'WRLD'}, 'locator': {'file': 'Edit.esp', 'formId': self.world}}]}}}
        assert command == 'cell.references'
        return {'ok': True, 'result': {'references': [{'sourceFile': 'Edit.esp', 'formId': '0002AD11',
                'signature': 'REFR', 'base': {'modelLogical': 'meshes/clutter/barrel.nif'},
                'position': {'x': -0.2, 'y': 8193, 'z': 125}, 'rotation': {'x': 0, 'y': 0, 'z': 90},
                'scale': 1}]}}


class ReadEdits(unittest.TestCase):
    def setUp(self):
        self.pipe = Caller()
        self.args = SimpleNamespace(game='skyrim-ng', worldspace='0000003C')

    def test_winner_full_id_and_current_cell_not_previous_cell(self):
        row, = E.read_edits(self.pipe, self.args, ['Skyrim.esm:2ad11'])
        self.assertEqual((row['source_file'], row['instance_id'], row['cell']),
                         ('Edit.esp', 'refr-0002AD11', '-1,2'))
        self.assertAlmostEqual(row['placement']['angles'][2], 1.57079632679)
        self.args.game = 'starfield'
        self.assertEqual(E.read_edits(self.pipe, self.args, ['Edit.esp:0002AD11'])[0]['cell'], '-1,81')

    def test_classic_edit_pins_the_scene_not_the_input_spill_ledger(self):
        import exterior_job_build as builder_module
        row, = E.read_edits(self.pipe, self.args, ['Skyrim.esm:2ad11'])
        self.args.xedit_pid = 42
        builder = MagicMock(args=self.args, input_lock=Lock(), aliases={})
        scene = Path('fixture') / 'scene.json'
        builder.export.return_value = (scene, [])
        with patch.object(E.W, 'write_cell_refr_list'), patch.object(E.W, 'write_new_json'), \
                patch.object(builder_module, 'pin', return_value={'path':str(scene)}) as pin, \
                patch.object(E.W, 'read_json', return_value={'draws':[{'instance_id':row['instance_id']}]}):
            E._export_item(builder, MagicMock(), row, False)
            pin.assert_called_once_with(scene)
            builder.export.return_value = (None, [])
            with self.assertRaisesRegex(ValueError, 'skipped'):
                E._export_item(builder, MagicMock(), row, False)

    def test_deleted_override_requires_no_model(self):
        self.pipe.deleted = True
        row, = E.read_edits(self.pipe, self.args, ['Edit.esp:0002AD11'])
        self.assertEqual(row['action'], 'deleted')
        self.assertNotIn('cell.references', [k for k, _ in self.pipe.calls])

    def test_wrong_world_and_unknown_or_ambiguous_selection_rejected(self):
        self.pipe.world = '00000060'
        with self.assertRaisesRegex(ValueError, 'worldspace'):
            E.read_edits(self.pipe, self.args, ['Edit.esp:2ad11'])
        for bad in [[], ['anything'], ['A.esm:2ad11', 'Edit.esp:0002AD11'], ['A.esm:00ZZ0012']]:
            with self.assertRaises(ValueError):
                E.read_edits(self.pipe, self.args, bad)
