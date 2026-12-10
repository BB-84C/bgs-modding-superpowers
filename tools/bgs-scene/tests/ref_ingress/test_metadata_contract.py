"""SOURCE-only Pascal contract checks, not a Pascal interpreter or MCP test.

Run with python -B and an explicit existing workspace --work directory. Optional
--legacy-source and --registry-root add checks against read-only xEdit sources.
The tiny JSON examples below are declared synthetic, never captured records.
"""

import argparse
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest


PACKET_KEYS = {
    "schema", "exporter", "scope", "valueSemantics", "atomic",
    "readOnlyGuaranteed", "complete", "status", "errors", "memberBudget",
    "childGroupPresent", "cell", "cellWinner", "cellFlags", "rows",
}
ROW_KEYS = {
    "status", "errors", "member", "winner", "memberCell", "winnerCell",
    "name", "base", "globalBase", "model", "recordFlags", "hasXSCL",
    "hasXLMS", "xlms",
}
IDENTITY_KEYS = {
    "status", "file", "id", "fileFormId", "fileLoadOrder", "signature",
    "editorId", "deleted",
}
TEST_FILE = Path(__file__).resolve()
SCENE_ROOT = TEST_FILE.parents[2]
if (not (SCENE_ROOT / "CMakeLists.txt").is_file()
        or TEST_FILE.relative_to(SCENE_ROOT).parts != ("tests", "ref_ingress", "test_metadata_contract.py")):
    raise RuntimeError("cannot establish the bgs-scene source root from this test location")
SOURCE = SCENE_ROOT / "scripts/xedit/starfield_ref_metadata_v1.pas.in"
WORK = None
LEGACY = None
REGISTRY = None


def tokens(text):
    """Small lexical scanner: preserve Pascal strings, ignore real comments.

    This only supports the source assertions below. It does not execute Pascal
    or claim to validate the interpreter's grammar/type system.
    """
    out = []
    i = 0
    while i < len(text):
        c = text[i]
        if c.isspace():
            i += 1
        elif text.startswith("//", i):
            end = text.find("\n", i)
            i = len(text) if end < 0 else end + 1
        elif c == "{" or text.startswith("(*", i):
            close = "}" if c == "{" else "*)"
            end = text.find(close, i + (1 if c == "{" else 2))
            if end < 0:
                raise ValueError("unterminated Pascal comment")
            i = end + len(close)
        elif c == "'":
            i += 1
            value = ""
            while True:
                if i >= len(text):
                    raise ValueError("unterminated Pascal string")
                if text[i] == "'":
                    if i + 1 < len(text) and text[i + 1] == "'":
                        value += "'"
                        i += 2
                    else:
                        i += 1
                        break
                else:
                    value += text[i]
                    i += 1
            out.append(("string", value))
        elif c.isalpha() or c == "_":
            start = i
            i += 1
            while i < len(text) and (text[i].isalnum() or text[i] == "_"):
                i += 1
            out.append(("word", text[start:i].lower()))
        else:
            out.append(("punct", c))
            i += 1
    return out


def routine(ts, name):
    for i in range(len(ts) - 1):
        if ts[i][1] in ("function", "procedure") and ts[i + 1] == ("word", name.lower()):
            end = i + 2
            while end < len(ts) and ts[end][1] not in ("procedure", "function"):
                end += 1
            return ts[i:end]
    raise AssertionError("missing routine: " + name)


def keys_for(ts, obj):
    return {
        ts[i + 4][1]
        for i in range(len(ts) - 5)
        if ts[i] == ("word", obj.lower()) and ts[i + 1][1] == "."
        and ts[i + 2][1] in ("s", "b", "i", "l", "o", "a")
        and ts[i + 3][1] == "[" and ts[i + 4][0] == "string"
        and ts[i + 5][1] == "]"
    }


def call_arguments(ts, name):
    """Read argument token groups at call sites, excluding declarations."""
    result = []
    for i, token in enumerate(ts):
        if token != ("word", name.lower()) or ts[i + 1][1] != "(":
            continue
        if i and ts[i - 1][1] in ("function", "procedure"):
            continue
        args = [[]]
        depth = 1
        for t in ts[i + 2:]:
            if t[1] == "(":
                depth += 1
            elif t[1] == ")":
                depth -= 1
                if depth == 0:
                    break
            if t[1] == "," and depth == 1:
                args.append([])
            else:
                args[-1].append(t)
        else:
            raise AssertionError("unterminated call: " + name)
        result.append(args)
    return result


def assert_float_isolation(test, text):
    ts = tokens(text)
    names = [v for kind, v in ts if kind == "word"]
    # No alternate getter may bypass the two typed leaf routines.
    for forbidden in ("getelementnativevalues", "getelementeditvalues", "geteditvalue",
                      "getvalue", "getposition", "getrotation", "getisinitiallydisabled"):
        test.assertNotIn(forbidden, names)
    for kind, value in ts:
        if kind == "string":
            test.assertFalse(value.startswith("DATA\\"), "float leaf leaked into Pascal getter")
    test.assertEqual(names.count("getnativevalue"), 2)
    for name in ("UInt32Field", "StringField"):
        body = routine(ts, name)
        test.assertEqual(sum(t == ("word", "getnativevalue") for t in body), 1)
    for name, expected in (("UInt32Field", {"DATA", "NAME", "Record Header\\Record Flags"}),
                           ("StringField", {"Model\\MODL"})):
        actual = set()
        for args in call_arguments(ts, name):
            test.assertEqual(len(args), 3)
            test.assertEqual(len(args[-1]), 1, "native field path must be a literal")
            test.assertEqual(args[-1][0][0], "string")
            actual.add(args[-1][0][1])
        test.assertEqual(actual, expected)


def synthetic_packet():
    """Declared synthetic shape example; no native API is mocked or executed."""
    cell = dict(status="resolved", file="Synthetic.esm", id="01000001",
                fileFormId="00000001", fileLoadOrder=1, signature="CELL",
                editorId="SyntheticInterior", deleted=False)
    member = dict(cell, id="01000002", fileFormId="00000002", signature="NAVM",
                  editorId="SyntheticUnsupportedMember")
    row = {key: {"status": "unresolved"} for key in ROW_KEYS}
    row.update(status="refused", errors=["unsupported-member-signature"],
               hasXSCL=False, hasXLMS=False, member=member, winner=dict(member),
               memberCell=dict(cell), winnerCell=dict(cell))
    for name, path in (("name", "NAME"), ("model", "Model\\MODL"),
                       ("recordFlags", "Record Header\\Record Flags")):
        row[name] = {"path": path, "present": False, "status": "missing"}
    return dict(schema="starfield-ref-metadata-v1", exporter="bgs-scene/starfield-ref-metadata-v1",
                scope="single-interior-cell-physical-members",
                valueSemantics="identities-and-presence-only-no-floating-point-getters",
                atomic=False, readOnlyGuaranteed=False, complete=True, status="ok", errors=[],
                memberBudget=3, childGroupPresent=True, cell=cell, cellWinner=dict(cell),
                cellFlags={"path": "DATA", "present": True, "status": "ok", "value": 1},
                rows=[row])


class MetadataSourceContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = SOURCE.read_text(encoding="utf-8")
        cls.ts = tokens(cls.source)

    def test_fixed_packet_row_and_identity_field_names(self):
        self.assertEqual(keys_for(self.ts, "Packet"), PACKET_KEYS)
        self.assertEqual(keys_for(self.ts, "row"), ROW_KEYS)
        self.assertEqual(keys_for(routine(self.ts, "Identity"), "o"), IDENTITY_KEYS)
        literals = {value for kind, value in self.ts if kind == "string"}
        self.assertTrue({"BGS_SCENE_REF_METADATA_V1:", "starfield-ref-metadata-v1",
                         "bgs-scene/starfield-ref-metadata-v1",
                         "single-interior-cell-physical-members",
                         "identities-and-presence-only-no-floating-point-getters"} <= literals)

    def test_unique_positive_budget_placeholder(self):
        self.assertEqual(self.source.count("@@MAX_MEMBERS@@"), 1)
        for n in (1, 3, 4096):
            generated = self.source.replace("@@MAX_MEMBERS@@", str(n))
            self.assertNotIn("@@", generated)
            self.assertIn("MaxMembers = " + str(n) + ";", generated)
        self.assertIn("invalid-member-budget", self.source)
        self.assertIn("member-budget-exceeded", self.source)
        self.assertIn("memberBudget", self.source)

    def test_no_float_getters_or_legacy_coercion(self):
        assert_float_isolation(self, self.source)
        uint = routine(self.ts, "UInt32Field")
        words = [v for _, v in uint]
        self.assertIn("vartype", words)
        self.assertIn("scenevtmask", words)
        self.assertNotIn("scenevtsingle", words)
        self.assertNotIn("scenevtdouble", words)
        self.assertIn("4294967295", self.source)

    def test_float_guard_detects_mutation_not_just_comments(self):
        with self.assertRaises(AssertionError):
            assert_float_isolation(self, self.source + "\nprocedure Bad; begin GetNativeValue(ElementByPath(e, 'DATA\\Rotation\\X')); end;")
        assert_float_isolation(self, self.source + "\n// GetNativeValue(e) is forbidden for DATA\\Rotation\\X\n")
        with self.assertRaises(AssertionError):
            assert_float_isolation(self, self.source.replace(
                "UInt32Field(row.O['name'], w, 'NAME')",
                "UInt32Field(row.O['name'], w, 'XSCL')"))

    def test_real_tree_and_native_relationship_calls(self):
        for api in ("ChildGroup", "ChildrenOf", "GetContainer", "ElementCount", "ElementByIndex",
                    "ElementType", "WinningOverride", "BaseRecord", "LinksTo", "GetIsDeleted",
                    "GetLoadOrderFormID", "LoadOrderFormIDtoFileFormID"):
            self.assertIn(("word", api.lower()), self.ts)
        member = routine(self.ts, "Member")
        self.assertIn(("string", "XLMS"), member)
        self.assertIn(("string", "XSCL"), member)
        for code in ("wrong-member-CELL", "winner-outside-CELL", "LinksTo-BaseRecord-disagree",
                     "initially-disabled-winner", "deleted-winner", "unsupported-member-signature"):
            self.assertIn(("string", code), member)
        for code in ("requires-single-CELL-target", "target-not-CELL", "missing-ChildGroup",
                     "changed-ChildGroup-owner", "unexpected-childgroup-element",
                     "foreign-or-unresolved-CELL-winner", "not-interior-CELL"):
            self.assertIn(("string", code), self.ts)

    def test_row_refusal_does_not_invalidate_metadata_traversal(self):
        row_error = routine(self.ts, "RowError")
        self.assertEqual(keys_for(row_error, "Packet"), set())
        final = routine(self.ts, "Finalize")
        self.assertNotIn(("string", "rows"), final)
        self.assertNotIn(("string", "selected"), self.ts)
        self.assertIn(("word", "packeterror"), final)

    def test_no_hardcoded_provider_or_selection_or_mutation(self):
        literals = [value for kind, value in self.ts if kind == "string"]
        for value in literals:
            self.assertFalse(value.lower().endswith((".esm", ".esp", ".esl", ".nif")))
            self.assertFalse(":/" in value or ":\\" in value)
            self.assertNotIn("selected", value.lower())
        words = {value for kind, value in self.ts if kind == "word"}
        for bad in ("free", "freeandnil", "dispose", "setnativevalue", "seteditvalue",
                    "recordbyformid", "getcurrentdatetime", "now"):
            self.assertNotIn(bad, words)
        self.assertIn("Packet.Clear", self.source)
        self.assertIn("Packet.B['atomic'] := False", self.source)
        self.assertIn("Packet.B['readOnlyGuaranteed'] := False", self.source)

    def test_declared_synthetic_shapes_preserve_unselected_bad_row(self):
        packet = json.loads(json.dumps(synthetic_packet()))
        self.assertEqual(set(packet), PACKET_KEYS)
        self.assertEqual(set(packet["rows"][0]), ROW_KEYS)
        self.assertTrue(packet["complete"])
        self.assertEqual(packet["rows"][0]["status"], "refused")
        self.assertEqual(packet["rows"][0]["xlms"], {"status": "unresolved"})
        self.assertNotIn("value", packet["rows"][0]["model"])
        packet.update(complete=False, status="refused", errors=["member-budget-exceeded"])
        self.assertEqual(len(packet["rows"]), 1)  # Partial rows stay visible.
        self.assertFalse(packet["complete"])

    def test_declared_synthetic_unsigned_high_bit_and_missing_scale(self):
        packet = synthetic_packet()
        row = packet["rows"][0]
        row["recordFlags"] = dict(path="Record Header\\Record Flags", present=True,
                                  status="ok", value=0x80000820)
        restored = json.loads(json.dumps(packet))["rows"][0]
        self.assertIs(type(restored["recordFlags"]["value"]), int)
        self.assertEqual(restored["recordFlags"]["value"], 2147485728)
        self.assertTrue(restored["recordFlags"]["value"] & 32)
        self.assertTrue(restored["recordFlags"]["value"] & 2048)
        self.assertFalse(restored["hasXSCL"])
        self.assertNotIn("scale", restored)  # No guessed 1.0 in metadata.

    def test_workspace_scratch_is_owned_and_removed(self):
        if WORK is None:
            self.skipTest("run this module with explicit --work for scratch checks")
        with tempfile.TemporaryDirectory(prefix="metadata-contract-", dir=WORK) as temp:
            owned = Path(temp)
            self.assertTrue(owned.is_relative_to(WORK))
            p = owned / "synthetic-example.json"
            p.write_text(json.dumps(synthetic_packet()), encoding="utf-8")
            self.assertEqual(set(json.loads(p.read_text(encoding="utf-8"))), PACKET_KEYS)
        self.assertFalse(owned.exists())

    def test_actual_legacy_source_is_rejected_by_float_guard(self):
        if LEGACY is None:
            self.skipTest("optional read-only --legacy-source not provided")
        old = LEGACY.read_text(encoding="utf-8")
        self.assertIn("DATA\\Rotation\\X", old)
        self.assertIn("value := GetNativeValue(v)", old)
        with self.assertRaisesRegex(AssertionError, "float leaf leaked"):
            assert_float_isolation(self, old)

    def test_actual_registry_and_angle_pitfall_source(self):
        if REGISTRY is None:
            self.skipTest("optional read-only --registry-root not provided")
        adapter = tokens((REGISTRY / "xEdit/JvI/xejviScriptAdapter.pas").read_text(encoding="utf-8-sig"))
        registered = {
            adapter[i + 4][1]
            for i in range(len(adapter) - 4)
            if adapter[i] == ("word", "addfunction") and adapter[i + 4][0] == "string"
        }
        for name in ("GetNativeValue", "GetIsDeleted", "ChildGroup", "ChildrenOf", "LinksTo",
                     "BaseRecord", "WinningOverride", "ElementByPath", "ElementByIndex",
                     "ElementCount", "GetContainer", "GetFile", "GetFileName", "GetLoadOrder",
                     "LoadOrderFormIDtoFileFormID", "GetLoadOrderFormID", "EditorID", "Signature"):
            self.assertIn(name, registered)
        interface = (REGISTRY / "Core/wbInterface.pas").read_text(encoding="utf-8-sig")
        angle = routine(tokens(interface), "wbFloatAngle")
        # The first declaration may precede the implementation; the actual
        # constructor expression independently pins scale/normalizer/digits.
        self.assertTrue(angle)
        self.assertIn("wbRadiansToDegreesScale, wbAngleDigits, aDontShow, wbNormalizeRadians", interface)
        self.assertIn("Value := fdNormalizer(aElement, Value)", interface)
        self.assertIn("Value := Value * fdScale", interface)
        self.assertIn("Result := RoundToEx(Value, -fdDigits)", interface)
        native_float = interface.split("function TwbFloatDef.ToNativeValue", 1)[1].split("\nfunction ", 1)[0]
        self.assertIn("Value := ToValue(aBasePtr, aEndPtr, aElement)", native_float)
        self.assertIn("VarClear(Result)", native_float)
        common = (REGISTRY / "Core/wbDefinitionsCommon.pas").read_text(encoding="utf-8-sig")
        self.assertIn("wbFloatAngle('X')", common)
        self.assertIn("wbStruct('Record Header'", common)
        sf = (REGISTRY / "Core/wbDefinitionsSF1.pas").read_text(encoding="utf-8-sig")
        self.assertIn("wbRecordFlags := wbInteger('Record Flags', itU32", sf)
        self.assertIn("wbInteger(DATA, 'Flags', itU32", sf)
        self.assertIn("11, 'Initially Disabled'", sf)
        self.assertIn("wbArray(XLMS, 'Layered Material Swaps', wbFormIDCk", sf)


def main():
    global WORK, LEGACY, REGISTRY
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--legacy-source", type=Path)
    parser.add_argument("--registry-root", type=Path)
    args = parser.parse_args()
    if not args.work.is_absolute() or not args.work.is_dir():
        parser.error("--work must be an existing absolute workspace directory")
    WORK = args.work.resolve(strict=True)
    if WORK == Path(WORK.anchor) or len(WORK.parts) < 4:
        parser.error("--work must not be a drive root or shallow directory")
    LEGACY, REGISTRY = args.legacy_source, args.registry_root
    drive = Path(WORK.anchor)
    before = sorted(p.name for p in drive.iterdir())
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(MetadataSourceContract)
    result = unittest.TextTestRunner(verbosity=2).run(suite)
    after = sorted(p.name for p in drive.iterdir())
    added = sorted(set(after) - set(before))
    evidence = {
        "kind": "source-contract-only-not-Pascal-or-MCP-execution",
        "testsRun": result.testsRun, "failures": len(result.failures), "errors": len(result.errors),
        "skipped": len(result.skipped), "driveRootAdded": added,
        "driveRootBefore": before, "driveRootAfter": after,
        "templateSha256": hashlib.sha256(SOURCE.read_bytes()).hexdigest() if SOURCE.exists() else None,
        "legacySha256": hashlib.sha256(LEGACY.read_bytes()).hexdigest() if LEGACY else None,
    }
    (WORK / "source-test-result.json").write_text(json.dumps(evidence, indent=2) + "\n", encoding="utf-8")
    return 0 if result.wasSuccessful() and not added else 1


if __name__ == "__main__":
    sys.exit(main())
