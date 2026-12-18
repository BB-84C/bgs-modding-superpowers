"""The finite exterior path must retain the namespace byte on every placement."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import exterior_job_build as builder  # noqa: E402


class ClassicPlacementIds(unittest.TestCase):
    def test_same_local_id_in_distinct_plugins_reaches_export_as_distinct_placements(self):
        forms = ['01000B04', '39000B04', 'FE001B04']
        rows = [builder.roster_row({'formId': form, 'base': {'modelLogical': 'meshes/tree.nif'}})
                for form in forms]
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            land, roster = root / 'land.json', root / 'roster.json'
            land.write_text('{}', encoding='utf-8')
            roster.write_text(json.dumps(rows), encoding='utf-8')
            args = ['--land-json', str(land), '--roster-json', str(roster), '--out', str(root / 'out'),
                    '--data-dir', temp, '--bgs-archive', 'unused', '--exporter', 'unused', '--terrain', 'unused']
            build = builder.W.build_cell_scene
            ids = []

            def capture(*args, **kwargs):
                ids.extend(row['refr'] for row in build(*args, **kwargs)[1])
                raise StopIteration

            with patch.object(builder.W, 'build_cell_scene', side_effect=capture), self.assertRaises(StopIteration):
                builder.main(args)
            self.assertEqual(ids, ['refr-' + form for form in forms])


if __name__ == '__main__':
    unittest.main()
