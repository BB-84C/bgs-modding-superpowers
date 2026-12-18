"""Finite object LOD accepts dense distant tiles within the shared frame budget."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import exterior_object_lod as lod  # noqa: E402


class ObjectBudgetTest(unittest.TestCase):
    def build(self, near, far, *, total_bytes=None):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            args = SimpleNamespace(worldspace_name='world', game='skyrim-se-classic',
                                   terrain='unused', grid_min=(4, -12), grid_max=(6, -10))
            plan = {4: [(0, 0)], 16: [(16 * i, 0) for i in range(len(far))]}
            counts = iter([near, *far])

            def freeze(keys):
                for key in keys:
                    (root / key).parent.mkdir(parents=True, exist_ok=True)
                    (root / key).touch()

            def inspect(*args, **kwargs):
                packet = {'ok': True, 'data': {'parts': [{'triangle_count': next(counts)}]}}
                return SimpleNamespace(returncode=0, stdout=json.dumps(packet).encode())

            with patch('subprocess.run', side_effect=inspect), patch.object(
                    lod, 'LOCAL_TOTAL_BYTES', total_bytes or lod.LOCAL_TOTAL_BYTES):
                pin = lod.build(args, root, root, None, plan, [0, 0, 95, 15],
                                local=True, materialize=freeze)
            return json.loads(Path(pin['path']).read_text(encoding='utf-8'))

    def test_dense_lod16_spends_remaining_budget_after_lod4(self):
        # One aggregate near count and six generator tiles, near to far.
        far = [53405, 47402, 16805, 47802, 15805, 54795]
        layer = self.build(116905, far)
        self.assertEqual(layer['skipped'], [])
        self.assertEqual(layer['triangles'], 116905 + sum(far))
        self.assertEqual([t['level'] for t in layer['tiles']], [4] + [16] * 6)

    def test_far_tiles_cannot_exceed_total_triangle_or_packet_budget(self):
        layer = self.build(790000, [90000, 30000])
        self.assertEqual([t['triangles'] for t in layer['tiles']], [790000, 90000])
        self.assertEqual(layer['skipped'][0]['triangles'], 30000)
        constrained = self.build(790000, [90000, 30000], total_bytes=layer['packet_bytes'] - 1)
        self.assertEqual([t['level'] for t in constrained['tiles']], [4])


if __name__ == '__main__':
    unittest.main()
