"""Unit tests for cell_lights.py: recorded xEdit element trees, no daemon needed.

Run: python -m unittest discover -s tools/bgs-scene/scripts/tests -v
(or `python tools/bgs-scene/scripts/tests/test_cell_lights.py`)
"""
import json
import os
from pathlib import Path
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import cell_lights  # noqa: E402


def element(name, value=None, path=None, kind="etSubRecord", children=False):
    node = {"object": {"kind": kind, "name": name}, "locator": {"path": path or ("[%d]" % element.counter)}}
    element.counter += 1
    if value is not None:
        node["object"]["value"] = value
    if children:
        node["relations"] = {"children": {"locator": {"path": node["locator"]["path"]}}}
    return node


element.counter = 0


def record_tree(tree):
    """Turn {formId: {path: [nodes]}} into a children() callback."""
    def children(file, form_id, path=""):
        return tree.get(form_id, {}).get(path or "", [])
    return children


# Recorded shape of LIGH 00059A93 FarmInteriorLight01 (record header carries a 64-bit
# Record Flags dump that must NOT be mistaken for the DATA flags). Child locator paths
# are absolute from the record root, which is what the daemon reports.
LIGH = {
    "00059A93": {
        "": [
            element("Record Header", path="[0]", kind="etStruct", children=True),
            element("EDID - Editor ID", "FarmInteriorLight01", path="[1]"),
            element("DATA - Data", path="[3]", children=True),
        ],
        "[0]": [element("Record Flags", "0000000000000000000000000000000000000000000000000000000000000000", path="[0]/[0]")],
        "[3]": [
            element("Time", "-1", path="[3]/[0]"),
            element("Radius", "512", path="[3]/[1]"),
            element("Color", path="[3]/[2]", children=True),
            element("Flags", "Dynamic, Flicker", path="[3]/[3]"),
            element("Flicker Effect", path="[3]/[5]", children=True),
            element("Value", "2", path="[3]/[6]"),
            element("Weight", "0.5000", path="[3]/[7]"),
        ],
        "[3]/[2]": [element("Red", "198", path="[3]/[2]/[0]"), element("Green", "162", path="[3]/[2]/[1]"),
                    element("Blue", "100", path="[3]/[2]/[2]")],
        "[3]/[5]": [element("Period", "0.0033", path="[3]/[5]/[0]"),
                    element("Intensity Amplitude", "0.4000", path="[3]/[5]/[1]"),
                    element("Movement Amplitude", "16.0000", path="[3]/[5]/[2]")],
    }
}

REFR = {
    "0005ED8F": {
        "": [
            element("XRDS - Radius", "-260.991913", path="[3]"),
            element("XLIG - Light Data", path="[4]", children=True),
        ],
        "[4]": [element("FOV 90+/-", "0.000000", path="[4]/[0]")],
    }
}

CELL = {
    "000133C6": {
        "": [
            element("XCLL - Lighting", path="[4]", children=True),
            element("LTMP - Lighting Template", "FarmLightingTemplate [LGTM:000A1196]", path="[5]"),
        ],
        "[4]": [
            element("Ambient Color", path="[4]/[0]", children=True),
            element("Directional Color", path="[4]/[2]", children=True),
            element("Fog Color Near", path="[4]/[3]", children=True),
            element("Fog Near", "0.000000", path="[4]/[4]"),
            element("Fog Far", "4000.000000", path="[4]/[5]"),
            element("Directional Rotation XY", "0", path="[4]/[8]"),
            element("Directional Rotation Z", "150", path="[4]/[9]"),
            element("Directional Fade", "0.000000", path="[4]/[10]"),
            element("Fog Power", "1.000000", path="[4]/[13]"),
            element("Inherits", "Ambient Color, Fog Near", path="[4]/[16]"),
        ],
        "[4]/[0]": [element("Red", "45", path="[4]/[0]/[0]"), element("Green", "48", path="[4]/[0]/[1]"),
                    element("Blue", "48", path="[4]/[0]/[2]")],
        "[4]/[2]": [element("Red", "35", path="[4]/[2]/[0]"), element("Green", "40", path="[4]/[2]/[1]"),
                    element("Blue", "50", path="[4]/[2]/[2]")],
        "[4]/[3]": [element("Red", "31", path="[4]/[3]/[0]"), element("Green", "52", path="[4]/[3]/[1]"),
                    element("Blue", "46", path="[4]/[3]/[2]")],
    },
    "000A1196": {
        "": [element("DATA - Lighting Template", path="[0]", children=True)],
        "[0]": [element("Fog Near", "100.000000", path="[0]/[0]")],
    },
}

CELL_REFS = {
    "cell": {"file": "Skyrim.esm", "formId": "000133C6", "editorId": "RiverwoodSleepingGiantInn",
             "interior": True},
    "references": [
        {"formId": "0005ED8F", "base": {"signature": "LIGH", "formId": "00059A93",
                                        "editorId": "FarmInteriorLight01"},
         "position": {"x": -771.535156, "y": -767.61499, "z": 180.169068},
         "rotation": {"x": 0.0, "y": 0.0, "z": 0.0}, "scale": 1.0,
         "initiallyDisabled": False, "deleted": False},
        {"formId": "00000001", "base": {"signature": "STAT", "formId": "00000002"},
         "position": {"x": 0, "y": 0, "z": 0}, "rotation": {"x": 0, "y": 0, "z": 0}, "scale": 1.0},
        {"formId": "00000003", "base": {"signature": "LIGH", "formId": "00059A93"},
         "position": {"x": 1, "y": 2, "z": 3}, "rotation": {"x": 0, "y": 0, "z": 90},
         "scale": 1.0, "deleted": True},
        {"formId": "00000004", "base": {"signature": "LIGH", "formId": "00059A93"},
         "position": {"x": 4, "y": 5, "z": 6}, "rotation": {"x": 0, "y": 0, "z": 0},
         "scale": 1.0, "initiallyDisabled": True},
    ],
}


class SelectTests(unittest.TestCase):
    def test_only_ligh_and_not_deleted(self):
        refs = cell_lights.select_light_refs(CELL_REFS)
        self.assertEqual([ref["formId"] for ref in refs], ["0005ED8F", "00000004"])


class ParseTests(unittest.TestCase):
    def setUp(self):
        tree = {}
        for source in (LIGH, REFR, CELL):
            tree.update(source)
        self.children = record_tree(tree)

    def test_ligh_flags_come_from_data_not_the_record_header(self):
        fields = cell_lights._flatten(self.children, "Skyrim.esm", "00059A93")
        data = cell_lights.parse_ligh(fields)
        self.assertEqual(data["flagsText"], "Dynamic, Flicker")
        self.assertIsNone(data["flags"])  # The legacy walk supplies names, not raw bits.
        self.assertEqual(data["radius"], 512.0)
        self.assertEqual(data["color"], [round(198 / 255.0, 6), round(162 / 255.0, 6), round(100 / 255.0, 6)])
        self.assertEqual(data["flickerPeriod"], 0.0033)
        self.assertEqual(data["flickerIntensity"], 0.4)
        self.assertEqual(data["value"], 2.0)
        self.assertEqual(data["weight"], 0.5)

    def test_xcll_and_template(self):
        fields = cell_lights._flatten(self.children, "Skyrim.esm", "000133C6")
        local = cell_lights.parse_xcll(fields)
        self.assertEqual(local["ambient"], [round(45 / 255.0, 6), round(48 / 255.0, 6), round(48 / 255.0, 6)])
        self.assertEqual(local["fogNear"], 0.0)
        self.assertEqual(local["fogFar"], 4000.0)
        self.assertEqual(local["directionalRotationZ"], 150.0)
        self.assertEqual(local["inherits"], ["Ambient Color", "Fog Near"])


class CollectTests(unittest.TestCase):
    def setUp(self):
        tree = {}
        for source in (LIGH, REFR, CELL):
            tree.update(source)
        self.children = record_tree(tree)
        self.document = cell_lights.collect(CELL_REFS, self.children, "Skyrim.esm")

    def test_document_shape(self):
        self.assertEqual(self.document["schema"], cell_lights.SCHEMA)
        self.assertEqual(len(self.document["lights"]), 2)
        light = self.document["lights"][0]
        self.assertEqual(light["radius"], 260.991913)
        self.assertEqual(light["radiusSource"], "xrds")
        self.assertEqual(light["color"], [round(198 / 255.0, 6), round(162 / 255.0, 6), round(100 / 255.0, 6)])
        self.assertEqual(light["flicker"]["period"], 0.0033)
        self.assertTrue(self.document["lights"][1]["initiallyDisabled"])
        self.assertEqual(self.document["cell"]["editorId"], "RiverwoodSleepingGiantInn")
        self.assertTrue(self.document["cell"]["interior"])

    def test_template_is_read_through_ltmp(self):
        template = self.document["cellLighting"]["template"]
        self.assertEqual(template["formId"], "000A1196")
        self.assertEqual(template["values"]["fogNear"], 100.0)

    def test_render_text_is_the_exporter_row_format(self):
        text = cell_lights.render_text(self.document)
        light_rows = [line for line in text.splitlines() if line.startswith("light ")]
        # the disabled light is not written; the row carries the three flicker columns
        self.assertEqual(len(light_rows), 1)
        columns = light_rows[0].split()
        self.assertEqual(len(columns), 20)
        self.assertEqual(columns[0], "light")
        self.assertEqual(columns[2], "0005ED8F")
        self.assertEqual(columns[3], "00059A93")
        self.assertAlmostEqual(float(columns[12]), 260.991913, places=6)
        self.assertEqual(int(columns[16]), 0)  # Legacy text format requires an integer.
        self.assertAlmostEqual(float(columns[17]), 0.0033, places=6)
        self.assertTrue(any(line.startswith("cell ambient ") for line in text.splitlines()))


    def test_interior_comes_from_the_exterior_marker(self):
        # cell.references spells an interior as `exterior: false`, not `interior: true`.
        refs = {"cell": {"file": "Skyrim.esm", "formId": "000133C6",
                         "editorId": "RiverwoodSleepingGiantInn", "exterior": False},
                "references": CELL_REFS["references"]}
        document = cell_lights.collect(refs, self.children, "Skyrim.esm")
        self.assertTrue(document["cell"]["interior"])
        self.assertIn("cell interior 1", cell_lights.render_text(document))


class CacheTests(unittest.TestCase):
    def test_cache_avoids_rereading_records(self):
        # Light REFRs are per-instance and deliberately re-read; the record-level cache is
        # what has to hold, so the second pass must not ask for a LIGH, CELL or LGTM again.
        calls = []

        def counting_children(file, form_id, path=""):
            calls.append(form_id)
            return record_tree({**LIGH, **REFR, **CELL})(file, form_id, path)

        cache = {}
        cell_lights.collect(CELL_REFS, counting_children, "Skyrim.esm", cache=cache)
        records_first = [f for f in calls if f in ("00059A93", "000133C6", "000A1196")]
        self.assertTrue(records_first, "the first pass reads the records")
        self.assertIn("00059A93", cache)
        self.assertIn("000133C6", cache)

        del calls[:]
        cell_lights.collect(CELL_REFS, counting_children, "Skyrim.esm", cache=cache)
        records_second = [f for f in calls if f in ("00059A93", "000133C6", "000A1196")]
        self.assertEqual(records_second, [], "second pass must serve records from the cache")

    def test_walk_stays_within_the_container_whitelist(self):
        # Guard against a typo in CONTAINERS silently emptying the walk (an "xccl" for
        # "xcll" spelling once made every cell light colour come out 0).
        seen = []

        def counting_children(file, form_id, path=""):
            seen.append((form_id, path or ""))
            return record_tree({**LIGH, **REFR, **CELL})(file, form_id, path)

        document = cell_lights.collect(CELL_REFS, counting_children, "Skyrim.esm")
        self.assertIsNotNone(document["cellLighting"]["local"]["ambient"])
        self.assertIsNotNone(document["cellLighting"]["local"]["directionalColor"])
        self.assertIsNotNone(document["cellLighting"]["local"]["fogColorNear"])
        self.assertLessEqual(len(seen), 40, "the walk must stay near the whitelist size")
        # the six-way Ambient Colors cube is never entered
        self.assertFalse([1 for form_id, path in seen if "Ambient Colors" in path])


    def test_light_radius_on_the_row_skips_the_refr_walk(self):
        # Contract 0.35 `cell.references {includeLightRadius:true}` puts the REFR's XRDS radius
        # on the reference row, so the per-light children walk must not run at all, and the
        # negative stored value is still used through abs().
        import copy

        cell_refs = copy.deepcopy(CELL_REFS)
        light_rows = [row for row in cell_refs["references"]
                      if (row.get("base") or {}).get("signature") == "LIGH"]
        self.assertTrue(light_rows, "the fixture must carry light references")
        for row in light_rows:
            row["lightRadius"] = {"present": True, "value": -260.991913, "unit": "native BU"}
        seen = []

        def counting_children(file, form_id, path=""):
            seen.append(form_id)
            return record_tree({**LIGH, **REFR, **CELL})(file, form_id, path)

        document = cell_lights.collect(cell_refs, counting_children, "Skyrim.esm")
        lights = document["lights"]
        self.assertTrue(lights, "the fixture carries light rows")
        from_row = [light for light in lights if light.get("radiusFromRow")]
        self.assertEqual(len(from_row), len(lights),
                         "every emitted light takes its radius from its own row")
        for light in from_row:
            self.assertAlmostEqual(light["radius"], 260.991913, places=4)
            self.assertEqual(light["radiusSource"], "xrds")
        walked_light_rows = [form_id for form_id in seen
                             if form_id in {row["formId"] for row in light_rows}]
        self.assertEqual(walked_light_rows, [],
                         "a row that already carries the radius must not be walked")

    def test_missing_radius_on_the_row_falls_back_to_the_walk(self):
        document = cell_lights.collect(CELL_REFS, record_tree({**LIGH, **REFR, **CELL}),
                                       "Skyrim.esm")
        for light in document["lights"]:
            self.assertFalse(light.get("radiusFromRow"),
                             "without the option the radius still comes from the walk")


class DaemonLightingTests(unittest.TestCase):
    def test_fo4_recorded_response_needs_no_element_walk(self):
        # Lighting-only projection of 0.38 cell.references for Earl Sterling's House;
        # the 14 LIGH rows and cellLighting block retain their original values.
        path = Path(__file__).with_name("fixtures") / "fo4-cell-00001E44-lights.json"
        reply = json.loads(path.read_text(encoding="utf-8"))
        calls = []

        def call(command, args):
            calls.append((command, args))
            return reply

        def unexpected_walk(*args):
            self.fail(f"inline lighting must not walk elements: {args}")

        refs = cell_lights.fetch_cell_references(call, "Fallout4.esm", "00001E44")
        document = cell_lights.collect(refs, unexpected_walk, "Fallout4.esm", game="fallout4")
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0][0], "cell.references")
        self.assertIs(calls[0][1]["includeLightRadius"], True)
        self.assertTrue(document["cell"]["interior"])
        self.assertEqual(document["cellLighting"], reply["result"]["cellLighting"])
        self.assertEqual(document["cellLighting"]["effective"]["nearHeightRange"], 10000.0)
        self.assertEqual(document["cellLighting"]["effective"]["fogColorHighNear"],
                         [0.294118, 0.388235, 0.380392])
        self.assertEqual(len(document["lights"]), 14)
        cool, warm = document["lights"][:2]
        self.assertEqual((cool["flags"], cool["flagsBinary"]), (12289, "10000000000011"))
        self.assertEqual(cool["radius"], 343.336365)
        self.assertEqual(warm["radius"], 116.166001)
        self.assertEqual(cool["fadeTime"], -1.0)
        self.assertEqual(len([line for line in cell_lights.render_text(document).splitlines()
                              if line.startswith("light ")]), 14)

    def test_explicitly_absent_radius_uses_base_and_effective_wins(self):
        reply = {"cell": CELL_REFS["cell"], "references": [{**CELL_REFS["references"][0],
                 "lightRadius": {"present": False},
                 "baseLight": {"radius": 512.0, "color": [1.0, 0.0, 0.0],
                               "flags": 9, "flagsBinary": "1001"}}],
                 "cellLighting": {"local": {"fogFar": 10}, "effective": {"fogFar": 30}}}
        def unexpected_walk(*args):
            self.fail(f"an explicitly absent XRDS does not require a re-read: {args}")
        document = cell_lights.collect(reply, unexpected_walk, "Skyrim.esm")
        self.assertEqual(document["lights"][0]["radius"], 512.0)
        self.assertIn("cell fog 0.000000 0.000000 0.000000 0.0000 30.0000 1.0000",
                      cell_lights.render_text(document))


if __name__ == "__main__":
    unittest.main(verbosity=2)
