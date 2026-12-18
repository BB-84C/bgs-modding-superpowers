"""Unit tests for the classic input-byte spill split (no exporter, no game data).

The native package drops whole models when its deduplicated input-byte budget runs out and
reports them in `skipped`; the builder has to re-export exactly those models in a follow-up
package. These tests pin the split's three obligations: whole-model granularity, no loss of the
models the package already admitted, and a clean separation from every other skip reason.
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import exterior_job_build as B  # noqa: E402

SPILL = B.INPUT_BYTE_SPILL


def row(logical, refr):
    return {"logical": logical, "refr": refr, "translation": [0.0, 0.0, 0.0]}


class SplitInputByteSpillTest(unittest.TestCase):
    def test_budget_spill_moves_whole_models_and_keeps_their_placements_together(self):
        batch = [row("meshes/a.nif", "000001"), row("meshes/a.nif", "000002"),
                 row("meshes/b.nif", "000003"), row("meshes/c.nif", "000004")]
        ledger = ["meshes/b.nif:%s" % SPILL,
                  "meshes/c.nif:unsupported_feature:No supported reachable draw surfaces"]
        keep, carry, other = B.split_input_byte_spill(batch, ledger)
        # The model skipped for a non-budget reason stays in `keep` and keeps its ledger line: it is
        # not requeued, only budget spills are.
        self.assertEqual([r["logical"] for r in keep],
                         ["meshes/a.nif", "meshes/a.nif", "meshes/c.nif"])
        self.assertEqual([r["refr"] for r in carry], ["000003"])
        self.assertEqual(other, [ledger[1]])

    def test_every_placement_of_a_spilled_model_is_carried(self):
        batch = [row("meshes/spill.nif", "00000A"), row("meshes/spill.nif", "00000B"),
                 row("meshes/ok.nif", "00000C")]
        keep, carry, other = B.split_input_byte_spill(batch, ["meshes/spill.nif:%s" % SPILL])
        self.assertEqual([r["refr"] for r in carry], ["00000A", "00000B"])
        self.assertEqual([r["refr"] for r in keep], ["00000C"])
        self.assertEqual(other, [])

    def test_case_is_normalised_and_non_spill_skips_stay_reported(self):
        batch = [row("Meshes/Mixed.NIF", "00000D"), row("meshes/ok.nif", "00000E")]
        keep, carry, other = B.split_input_byte_spill(
            batch, ["meshes/mixed.nif:%s" % SPILL, "meshes/ok.nif:resource_limit:Scene model budget"])
        self.assertEqual([r["refr"] for r in carry], ["00000D"])
        self.assertEqual([r["refr"] for r in keep], ["00000E"])
        self.assertEqual(other, ["meshes/ok.nif:resource_limit:Scene model budget"])

    def test_no_spill_returns_the_batch_untouched(self):
        batch = [row("meshes/a.nif", "000001")]
        keep, carry, other = B.split_input_byte_spill(batch, ["meshes/a.nif:resource_limit:something else"])
        self.assertEqual(keep, batch)
        self.assertEqual(carry, [])
        self.assertEqual(other, ["meshes/a.nif:resource_limit:something else"])


if __name__ == "__main__":
    unittest.main()
