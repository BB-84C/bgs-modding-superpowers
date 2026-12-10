"""SOURCE-only tests. All bundles are synthetic, not live MCP/native evidence.

Set BGS_SCENE_REF_TEST_WORK to an existing, explicitly owned workspace directory.
Each test owns and removes its child directory; no default system temp is used.
"""
import copy
import contextlib
import hashlib
import json
import io
import math
import os
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

SCRIPTS = Path(__file__).resolve().parents[2] / "scripts"
sys.path.insert(0, str(SCRIPTS))
import starfield_ref_math as refmath
import starfield_ref_packet as packet
import starfield_ref_preview as preview


def details(value):
    raw = struct.pack("<f", value)
    bits = int.from_bytes(raw, "little")
    exponent, fraction = (bits >> 23) & 255, bits & 0x7fffff
    classification = "zero" if not exponent and not fraction else "subnormal" if not exponent else "normal"
    return dict(schemaVersion=1, authority="current-element-payload", originalFileBytesClaim=False,
                valueType="f32", payloadByteCount=4, payloadHex=raw.hex().upper(),
                bitsHex=f"{bits:08X}", classification=classification, signBit=bits >> 31,
                roundTripText=format(struct.unpack("<f", raw)[0], ".9g"))


def identity(form_id, signature="REFR", file="Fixture.esm"):
    return dict(status="resolved", file=file, id=form_id, fileFormId=form_id,
                fileLoadOrder=0, signature=signature, editorId="Synthetic", deleted=False)


def element(path, value):
    return dict(path=path, present=True, status="ok", value=value)


def envelope(tool, data):
    return dict(tool=tool, summary="Synthetic non-live fixture", data=data,
                status="completed", ok=True, warnings=[])


class SyntheticBundle:
    def __init__(self, root, members=22, selected=1):
        self.root = root
        self.assets = root / "resources"
        (self.assets / "meshes").mkdir(parents=True)
        (self.assets / "meshes" / "fixture.nif").write_bytes(b"synthetic NIF; never rendered")
        (root / "fixture.cdb").write_bytes(b"synthetic CDB; never rendered")
        (root / "renderer.exe").write_bytes(b"synthetic EXE; never executed")
        self.cell = identity("00000001", "CELL")
        self.base = identity("00000002", "STAT")
        self.rows = [dict(status="ok", errors=[], member=identity(f"{256+i:08X}"),
                          winner=identity(f"{256+i:08X}"), memberCell=self.cell,
                          winnerCell=self.cell, name=element("NAME", 2),
                          base=self.base, globalBase=self.base,
                          model=element("Model\\MODL", "Meshes\\Fixture.NIF"),
                          recordFlags=element("Record Header\\Record Flags", 0),
                          hasXSCL=True, hasXLMS=False, xlms={"status": "unresolved"})
                     for i in range(members)]
        self.metadata = dict(schema="starfield-ref-metadata-v1",
                             exporter="bgs-scene/starfield-ref-metadata-v1",
                             scope="single-interior-cell-physical-members",
                             valueSemantics="identities-and-presence-only-no-floating-point-getters",
                             atomic=False, readOnlyGuaranteed=False, complete=True, status="ok", errors=[],
                             memberBudget=4096, childGroupPresent=True, cell=self.cell,
                             cellWinner=self.cell, cellFlags=element("DATA", 1), rows=self.rows)
        self.snapshot = dict(schema="bgs-scene-starfield-ref-snapshot-v1", session={},
                             metadata_before=None, metadata_after=None, fields=[],
                             selected=[dict(file="Fixture.esm", formId=f"{256+i:08X}") for i in range(selected)])
        for endpoint in ("before", "after"):
            self.snapshot["session"][endpoint] = {}
            for tool in ("status", "session"):
                data = dict(status="ready", pid=123, daemonPid=123, readySince=123456) if tool == "status" else dict(
                    gameMode="Starfield", contractVersion="0.26", loadOrderSize=1, consentEnabled=False,
                    mcpModeActive=True, dirty=False)
                response = envelope("xedit_" + tool, data)
                if tool == "status":
                    response = dict(ok=True, tool="xedit_status", data=data)
                self.snapshot["session"][endpoint][tool] = self.capture(endpoint + tool, "xedit_" + tool, None, {}, response)
        self.refresh_metadata()
        for sel in self.snapshot["selected"]:
            for path, value in zip(packet.FIELD_PATHS, (-0.0, 2.0, 3.0, 0.2, -0.3, 0.4, 0.98)):
                args = dict(**sel, path=path, includeValueDetails=True)
                data = dict(object=dict(kind="element", elementType="etValue" if path != "XSCL" else "etSubRecord",
                                        name=path.rsplit("\\", 1)[-1], path=path),
                            locator=dict(**sel, path=path), relations={}, valueDetails=details(value))
                self.snapshot["fields"].append(self.capture(sel["formId"] + str(len(self.snapshot["fields"])),
                    "xedit_call", "elements.get", args, envelope("xedit_call", data)))
        self.bindings = dict(schema="bgs-scene-starfield-ref-bindings-v1", resource_root=str(self.assets),
                             cdb=self.pin(root / "fixture.cdb"), models=[dict(base=dict(file="Fixture.esm", formId="00000002"),
                             logical_nif="meshes/fixture.nif", root_block=0,
                             nif=self.pin(self.assets / "meshes" / "fixture.nif"),
                             provider_claim="explicit-frozen-provider-not-runtime-winner")])
        self.save()

    def pin(self, path):
        raw = path.read_bytes()
        return dict(path=str(path), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())

    def capture(self, name, tool, command, args, response):
        path = self.root / (name + ".json")
        path.write_text(json.dumps(dict(request=dict(tool=tool, command=command, args=args), response=response)), encoding="utf-8")
        return self.pin(path)

    def refresh_metadata(self):
        for endpoint in ("before", "after"):
            result = dict(id="Agent/synthetic", compile=dict(ok=True), lintBypassed=False, lintWarnings=[],
                          ranInitialize=True, ranFinalize=True, processed=1, terminatedEarly=False,
                          terminationCode=None, timedOut=False, statementBudgetExceeded=False,
                          messages=[packet.PREFIX + json.dumps(self.metadata)], messagesTruncated=False, dirtyFiles=[])
            self.snapshot["metadata_" + endpoint] = self.capture("metadata_" + endpoint, "xedit_call", "scripts.run",
                dict(id="Agent/synthetic", targets=[dict(file="Fixture.esm", formId="00000001")], timeoutMs=30000,
                     maxStatements=1000000), envelope("xedit_call", result))

    def mutate_capture(self, descriptor, mutate):
        path = Path(descriptor["path"])
        value = json.loads(path.read_text(encoding="utf-8"))
        mutate(value)
        path.write_text(json.dumps(value), encoding="utf-8")
        descriptor.update(self.pin(path))

    def save(self):
        (self.root / "snapshot.json").write_text(json.dumps(self.snapshot), encoding="utf-8")
        (self.root / "bindings.json").write_text(json.dumps(self.bindings), encoding="utf-8")

    def prepare(self, **kwargs):
        self.save()
        return preview.prepare(self.root / "snapshot.json", self.root / "bindings.json",
                               self.root / "renderer.exe", self.root / "new-output", **kwargs)


class AdapterTests(unittest.TestCase):
    def setUp(self):
        work = os.environ.get("BGS_SCENE_REF_TEST_WORK")
        if not work:
            raise RuntimeError("BGS_SCENE_REF_TEST_WORK must explicitly name an owned workspace directory")
        work = Path(work)
        if not work.is_absolute() or not work.is_dir() or len(work.parts) < 4:
            raise RuntimeError("test work must be an existing non-root owned directory")
        self.temp = tempfile.TemporaryDirectory(prefix="test-", dir=work)
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def test_full_membership_no_silent_filter_and_no_output(self):
        result = SyntheticBundle(self.root).prepare()
        self.assertEqual(result["membership"]["total"], 22)
        self.assertEqual(result["membership"]["selected_count"], 1)
        self.assertEqual(result["membership"]["unselected_count"], 21)
        self.assertEqual(len(result["membership"]["rows"]), 22)
        self.assertFalse((self.root / "new-output").exists())
        self.assertIn("--place-matrix", result["native_argv"])
        self.assertNotIn("--place", result["native_argv"])
        self.assertEqual(result["instances"][0]["matrix_bits"][3], "80000000")
        self.assertFalse(result["provenance"]["atomic"])

    def test_two_owned_refs_are_not_sample_whitelisted(self):
        bundle = SyntheticBundle(self.root, members=2, selected=2)
        result = bundle.prepare()
        self.assertEqual(len(result["instances"]), 2)
        self.assertEqual(len(result["models"]), 1)
        self.assertEqual(result["native_argv"].count("--place-matrix"), 2)

    def test_unresolved_unselected_member_is_retained_not_filtered(self):
        bundle = SyntheticBundle(self.root)
        bundle.rows[1].update(member={"status": "unresolved"}, status="refused", errors=["unresolved-member"])
        bundle.refresh_metadata()
        result = bundle.prepare()
        self.assertEqual(result["membership"]["total"], 22)
        self.assertEqual(result["membership"]["rows"][1]["metadata"]["member"], {"status": "unresolved"})
        self.assertFalse(result["membership"]["rows"][1]["selected"])

    def test_unknown_envelope_script_session_fields_and_bool_compile_rejected(self):
        bundle = SyntheticBundle(self.root)
        for desc, mutate in [
            (bundle.snapshot["session"]["before"]["status"], lambda c: c["response"]["data"].update(futureStatus="unknown")),
            (bundle.snapshot["session"]["before"]["session"], lambda c: c["response"]["data"].update(futureVersion=99)),
            (bundle.snapshot["metadata_before"], lambda c: c["response"]["data"].update(compile={"ok": 1})),
            (bundle.snapshot["metadata_before"], lambda c: c["response"]["data"].update(futureOutput="unknown")),
        ]:
            with self.subTest(mutate=mutate):
                original = Path(desc["path"]).read_bytes()
                bundle.mutate_capture(desc, mutate)
                with self.assertRaises(ValueError):
                    bundle.prepare()
                Path(desc["path"]).write_bytes(original)
                desc.update(bundle.pin(Path(desc["path"])))

    def test_cli_stdout_only_prepare_and_exporter_source(self):
        bundle = SyntheticBundle(self.root)
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            code = preview.main(["prepare", "--snapshot", str(self.root / "snapshot.json"),
                                 "--bindings", str(self.root / "bindings.json"),
                                 "--renderer", str(self.root / "renderer.exe"), "--out", str(self.root / "new-output"),
                                 "--width", "128", "--height", "72"])
        self.assertEqual(code, 0)
        self.assertFalse(json.loads(stdout.getvalue())["native_invoked"])
        self.assertFalse((self.root / "new-output").exists())
        with patch.object(preview.Path, "read_text", return_value="MaxMembers = @@MAX_MEMBERS@@;"):
            self.assertEqual(preview.exporter_source(73), "MaxMembers = 73;")
        with patch.object(preview.Path, "read_text", return_value="@@MAX_MEMBERS@@@@MAX_MEMBERS@@"):
            with self.assertRaises(ValueError):
                preview.exporter_source(73)

    def test_archived_seven_payloads_preserve_raw_scale_and_translation(self):
        # Archived cell-survey 027..032 and input-closure XSCL. Synthetic
        # wrappers only: this is not a fresh sourcepack or native node oracle.
        bundle = SyntheticBundle(self.root)
        bits = ["3BCB886E", "BD0A6281", "BBEEC000", "00000000", "80000000", "4096CBE4", "3F7AE147"]
        for descriptor, word in zip(bundle.snapshot["fields"], bits):
            value = struct.unpack(">f", bytes.fromhex(word))[0]
            bundle.mutate_capture(descriptor, lambda c, value=value: c["response"]["data"].update(valueDetails=details(value)))
        instance = bundle.prepare()["instances"][0]
        self.assertEqual([instance["matrix_bits"][i] for i in (3, 7, 11)], bits[:3])
        self.assertEqual(instance["raw_fields"]["DATA\\Rotation\\Y"]["valueDetails"]["bitsHex"], "80000000")

    def test_archived_payload_shape_and_signed_zero(self):
        # Exact archived XSCL details shape/value, not a fresh MCP capture.
        archived = dict(schemaVersion=1, authority="current-element-payload", originalFileBytesClaim=False,
                        valueType="f32", payloadByteCount=4, payloadHex="47E17A3F", bitsHex="3F7AE147",
                        classification="normal", signBit=0, roundTripText="0.979999959")
        self.assertEqual(refmath.decode_f32(archived, "archive XSCL"), struct.unpack("<f", bytes.fromhex("47E17A3F"))[0])
        self.assertEqual(math.copysign(1, refmath.decode_f32(details(-0.0), "negative zero")), -1)

    def test_noncommuting_affine_matches_independent_axis_application(self):
        t, angles, scale = [-0.0, 2, 3], [0.2, -0.3, 0.4], 1.7
        matrix = refmath.placement_matrix(t, angles, scale)
        p = [0.37, -0.8, 1.3]
        # Independent point route: inverse Z, inverse Y, inverse X, then S/T.
        x, y, z = p
        a, b, c = angles
        x, y = math.cos(c)*x + math.sin(c)*y, -math.sin(c)*x + math.cos(c)*y
        x, z = math.cos(b)*x - math.sin(b)*z, math.sin(b)*x + math.cos(b)*z
        y, z = math.cos(a)*y + math.sin(a)*z, -math.sin(a)*y + math.cos(a)*z
        actual = [sum(matrix[4*i+j]*p[j] for j in range(3)) + matrix[4*i+3] for i in range(3)]
        for observed, expected in zip(actual, [scale*x+t[0], scale*y+t[1], scale*z+t[2]]):
            self.assertAlmostEqual(observed, expected, places=6)
        self.assertEqual(matrix[12:], [0, 0, 0, 1])

    def test_payload_corruptions(self):
        for field, value in [("schemaVersion", True), ("payloadByteCount", True), ("signBit", False),
                             ("bitsHex", "80000000"), ("classification", "zero"),
                             ("roundTripText", "1"), ("payloadHex", "0000807F"), ("authority", "display")]:
            with self.subTest(field=field):
                source = details(0.98)
                source[field] = value
                with self.assertRaises(ValueError):
                    refmath.decode_f32(source, "bad XSCL")

    def test_selected_chain_rejections_before_assets(self):
        bundle = SyntheticBundle(self.root)
        mutations = [lambda r: r.update(hasXSCL=False), lambda r: r.update(hasXLMS=True),
                     lambda r: r["winner"].update(deleted=True),
                     lambda r: r["recordFlags"].update(value=0x800),
                     lambda r: r.update(base=identity("00000002", "ACTI")),
                     lambda r: r.update(winnerCell=identity("00000003", "CELL")),
                     lambda r: r.update(winner=identity("00000999")),
                     lambda r: r.update(model=element("Model\\MODL", "../escape.nif"))]
        original = copy.deepcopy(bundle.rows[0])
        for mutate in mutations:
            with self.subTest(mutation=mutate):
                bundle.rows[0] = copy.deepcopy(original)
                mutate(bundle.rows[0])
                bundle.refresh_metadata()
                with patch.object(preview, "verify_asset", side_effect=AssertionError("asset IO too early")):
                    with self.assertRaises(ValueError):
                        bundle.prepare()
        # Require rejection at the MODL admission seam, not a later binding
        # mismatch that would also happen before asset IO for this fixture.
        for model in ("meshes/CON .nif", "meshes/NUL   .nif"):
            with self.subTest(model=model):
                bundle.rows[0] = copy.deepcopy(original)
                bundle.rows[0]["model"] = element("Model\\MODL", model)
                bundle.refresh_metadata()
                with patch.object(preview, "verify_asset", side_effect=AssertionError("asset IO too early")) as verify:
                    with self.assertRaisesRegex(ValueError, "selected\\[0\\].MODL: reserved model device name"):
                        bundle.prepare()
                    verify.assert_not_called()

    def test_model_dos_alias_spaces_before_extension_match_native_policy(self):
        for stem in ("CON", "nul", "PrN", "AUX", "CONIN$", "CONOUT$", "COM1", "LPT9", "COM\u00b9", "LPT\u00b3"):
            for spaces in (" ", "   "):
                model = "meshes/" + stem + spaces + ".nif"
                with self.subTest(model=model), self.assertRaisesRegex(ValueError, "reserved model device name"):
                    preview.normalized_model(model, "MODL")
        self.assertEqual(preview.normalized_model("meshes/Console .nif", "MODL"), "meshes/console .nif")
        # Native trims ASCII space only, not Unicode whitespace.
        self.assertEqual(preview.normalized_model("meshes/CON\u00a0.nif", "MODL"), "meshes/con\u00a0.nif")

    def test_capture_and_output_dos_alias_spaces_before_extension_are_rejected(self):
        bundle = SyntheticBundle(self.root)
        for filename in ("NUL .json", "CON   .json", "COM1 .json", "LPT9   .json"):
            with self.subTest(capture=filename):
                desc = dict(bundle.snapshot["fields"][0], path=str(self.root / filename))
                reader = packet.CaptureReader(self.root, packet.DEFAULT_BUDGETS, self.root / "new-output")
                with patch.object(packet, "read_bytes", side_effect=AssertionError("reserved capture was opened")) as read:
                    with self.assertRaisesRegex(ValueError, "fields\\[0\\].path: reserved device name"):
                        reader.read(desc, "xedit_call", "elements.get", "fields[0]")
                    read.assert_not_called()
            with self.subTest(output=filename):
                with patch.object(preview, "verify_asset", side_effect=AssertionError("asset IO too early")) as verify:
                    with self.assertRaisesRegex(ValueError, "out: reserved device name"):
                        preview.prepare(self.root / "snapshot.json", self.root / "bindings.json",
                                        self.root / "renderer.exe", self.root / filename)
                    verify.assert_not_called()
        self.assertEqual(packet.safe_path("Console .json", self.root, "capture"), self.root / "Console .json")

    def test_request_locator_and_packet_failures(self):
        bundle = SyntheticBundle(self.root)
        descriptor = bundle.snapshot["fields"][0]
        for mutate in [lambda c: c["request"].update(tool="other"),
                       lambda c: c["request"]["args"].update(includeValueDetails=False),
                       lambda c: c["response"]["data"]["locator"].update(formId="00000003"),
                       lambda c: c["response"].update(ok=False),
                       lambda c: c["response"]["data"].update(truncated=True)]:
            original = Path(descriptor["path"]).read_bytes()
            bundle.mutate_capture(descriptor, mutate)
            with self.assertRaises(ValueError):
                bundle.prepare()
            Path(descriptor["path"]).write_bytes(original)
            descriptor.update(bundle.pin(Path(descriptor["path"])))

    def test_sessions_use_actual_status_pid_not_invented_session_pid(self):
        bundle = SyntheticBundle(self.root)
        bundle.mutate_capture(bundle.snapshot["session"]["after"]["status"], lambda c: c["response"]["data"].update(pid=124, daemonPid=124))
        with self.assertRaisesRegex(ValueError, "session.*changed"):
            bundle.prepare()

    def test_duplicate_keys_nonfinite_unknown_schema_and_digest(self):
        for text in ['{"a":1,"a":2}', '{"a":NaN}', '{"a":1e999}']:
            with self.assertRaises(ValueError):
                packet.parse_json(text, "synthetic")
        bundle = SyntheticBundle(self.root)
        bundle.snapshot["schema"] = "unknown"
        with self.assertRaises(ValueError):
            bundle.prepare()
        bundle.snapshot["schema"] = "bgs-scene-starfield-ref-snapshot-v1"
        bundle.snapshot["fields"][0]["sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "sha256"):
            bundle.prepare()

    def test_multiple_packets_and_changed_metadata_and_missing_fields(self):
        bundle = SyntheticBundle(self.root)
        desc = bundle.snapshot["metadata_after"]
        bundle.mutate_capture(desc, lambda c: c["response"]["data"]["messages"].extend(c["response"]["data"]["messages"]))
        with self.assertRaisesRegex(ValueError, "packet"):
            bundle.prepare()
        bundle.refresh_metadata()
        bundle.mutate_capture(bundle.snapshot["metadata_after"], lambda c: c["response"]["data"].update(messagesTruncated=True))
        with self.assertRaises(ValueError):
            bundle.prepare()
        bundle.refresh_metadata()
        bundle.snapshot["fields"].pop()
        with self.assertRaisesRegex(ValueError, "seven|7|fields"):
            bundle.prepare()

    def test_output_overlap_includes_every_capture_and_root(self):
        bundle = SyntheticBundle(self.root)
        for out in [self.root, self.root / "resources" / "child", self.root / "snapshot.json" / "child",
                    Path(bundle.snapshot["fields"][0]["path"]) / "child", self.root / "renderer.exe"]:
            with self.subTest(out=out), self.assertRaises(ValueError):
                preview.prepare(self.root / "snapshot.json", self.root / "bindings.json", self.root / "renderer.exe", out)

    def test_explicit_budgets_and_windows_quoting(self):
        bundle = SyntheticBundle(self.root)
        with self.assertRaisesRegex(ValueError, "member"):
            bundle.prepare(budgets={"max_members": 2})
        result = bundle.prepare(budgets={"max_members": 23}, render_options=["--width", "128", "--height", "72"])
        self.assertEqual(result["budgets"]["max_members"]["value"], 23)
        self.assertEqual(result["budgets"]["max_members"]["source"], "caller")
        self.assertEqual(preview.windows_command_line(["a b", 'c"d', "e\\"]), '"a b" c\\"d e\\')
        with self.assertRaisesRegex(ValueError, "32767"):
            preview.windows_command_line(["x" * 32767])

    def test_model_binding_failures_precede_asset_reads(self):
        bundle = SyntheticBundle(self.root)
        original = copy.deepcopy(bundle.bindings)
        mutations = [lambda b: b["models"][0].update(provider_claim="runtime-winner"),
                     lambda b: b["models"][0].update(logical_nif="meshes/other.nif"),
                     lambda b: b["models"][0].update(root_block=True),
                     lambda b: b["models"][0]["base"].update(formId="00000003"),
                     lambda b: b["models"].append(copy.deepcopy(b["models"][0])),
                     lambda b: b["models"][0]["nif"].update(path=str(self.root / "outside.nif")),
                     lambda b: b["models"][0].update(logical_nif="meshes/CON.nif")]
        for mutate in mutations:
            with self.subTest(mutate=mutate):
                bundle.bindings = copy.deepcopy(original)
                mutate(bundle.bindings)
                with patch.object(preview, "verify_asset", side_effect=AssertionError("asset read too early")):
                    with self.assertRaises(ValueError):
                        bundle.prepare()

    def test_zero_negative_scale_duplicate_field_and_metadata_change(self):
        bundle = SyntheticBundle(self.root)
        desc = bundle.snapshot["fields"][-1]
        for value in (0.0, -0.0, -1.0):
            bundle.mutate_capture(desc, lambda c, value=value: c["response"]["data"].update(valueDetails=details(value)))
            with self.assertRaisesRegex(ValueError, "XSCL"):
                bundle.prepare()
        bundle.mutate_capture(desc, lambda c: c["response"]["data"].update(valueDetails=details(1.0)))
        original = bundle.snapshot["fields"][-1]
        bundle.snapshot["fields"][-1] = bundle.snapshot["fields"][0]
        with self.assertRaisesRegex(ValueError, "duplicate"):
            bundle.prepare()
        bundle.snapshot["fields"][-1] = original
        d = bundle.snapshot["metadata_after"]
        def changed(c):
            meta = json.loads(c["response"]["data"]["messages"][0][len(packet.PREFIX):])
            meta["rows"][1]["hasXSCL"] = False
            c["response"]["data"]["messages"][0] = packet.PREFIX + json.dumps(meta)
        bundle.mutate_capture(d, changed)
        with self.assertRaisesRegex(ValueError, "metadata.*changed"):
            bundle.prepare()

    def test_transport_wrapper_and_no_native_result_confusion(self):
        bundle = SyntheticBundle(self.root)
        desc = bundle.snapshot["fields"][0]
        bundle.mutate_capture(desc, lambda c: c.update(response=dict(content=[dict(type="text", text=json.dumps(c["response"]))], isError=False)))
        self.assertEqual(bundle.prepare()["membership"]["selected_count"], 1)
        bundle.mutate_capture(desc, lambda c: c["response"].update(isError=True))
        with self.assertRaisesRegex(ValueError, "transport"):
            bundle.prepare()

    def test_path_traversal_reparse_and_asset_digest_mismatch(self):
        bundle = SyntheticBundle(self.root)
        for path in ("../escape", "meshes/../escape", "CON", "bad.", "D:relative"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                packet.safe_path(path, self.root, "test input")
        with patch.object(preview, "verify_asset", wraps=preview.verify_asset) as verify:
            bundle.bindings["models"][0]["nif"]["sha256"] = "0" * 64
            with self.assertRaisesRegex(ValueError, "sha256"):
                bundle.prepare()
            self.assertTrue(verify.called)
        # Simulate Windows' actual reparse attribute at lstat, without requiring
        # the machine's symlink-creation privilege or creating a real junction.
        original = Path.lstat
        def reparsed(path, *args, **kwargs):
            info = original(path, *args, **kwargs)
            if path == bundle.assets:
                class Reparse:
                    st_mode = info.st_mode
                    st_file_attributes = 0x400
                return Reparse()
            return info
        with patch.object(Path, "lstat", reparsed):
            with self.assertRaisesRegex(ValueError, "reparse"):
                bundle.prepare()

    def test_unknown_versions_and_fractional_metadata_are_rejected(self):
        bundle = SyntheticBundle(self.root)
        bundle.metadata["memberBudget"] = 4096.0
        bundle.refresh_metadata()
        with self.assertRaisesRegex(ValueError, "float"):
            bundle.prepare()
        bundle.metadata["memberBudget"] = 4096
        bundle.refresh_metadata()
        desc = bundle.snapshot["session"]["before"]["session"]
        bundle.mutate_capture(desc, lambda c: c["response"]["data"].update(contractVersion="99.0"))
        with self.assertRaisesRegex(ValueError, "contractVersion"):
            bundle.prepare()

    def test_all_budget_paths_are_overridable_and_reported(self):
        bundle = SyntheticBundle(self.root)
        for budget, value in [("max_snapshot_bytes", 20), ("max_capture_bytes", 20),
                              ("max_captures", 12), ("max_selected", 0)]:
            with self.subTest(budget=budget), self.assertRaises(ValueError):
                bundle.prepare(budgets={budget: value})
        with self.assertRaisesRegex(ValueError, "unknown"):
            bundle.prepare(budgets={"misspelled_budget": 10})
        result = bundle.prepare(budgets={"max_selected": 2, "max_capture_bytes": 1024*1024})
        self.assertEqual(result["budgets"]["max_selected"], dict(value=2, source="caller"))
        self.assertEqual(result["budgets"]["max_captures"]["source"], "default")

    def test_render_argument_unknown_mixed_and_nonfinite_rejections(self):
        for args in [["--place", "ref"], ["--out", "elsewhere"], ["--future", "1"],
                     ["--width", "true"], ["--width", "4097"], ["--view", "depth"],
                     ["--target-x", "0"], ["--span", "0"], ["--light-direction", "0", "0", "0"],
                     ["--light-radiance", "1", "-1", "1"], ["--roughness", "1.1"],
                     ["--exposure-ev", "NaN"], ["--width", "10", "--width", "20"]]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                preview.render_arguments(args)

    def test_source_error_never_opens_any_asset_or_renderer(self):
        bundle = SyntheticBundle(self.root)
        descriptor = bundle.snapshot["fields"][0]
        bundle.mutate_capture(descriptor, lambda c: c["response"]["data"]["valueDetails"].update(signBit=0))
        original = Path.open
        forbidden = {self.root / "renderer.exe", self.root / "fixture.cdb", self.root / "resources" / "meshes" / "fixture.nif"}
        def guarded(path, *args, **kwargs):
            if path in forbidden:
                self.fail("invalid source touched an asset/renderer")
            return original(path, *args, **kwargs)
        with patch.object(Path, "open", guarded), self.assertRaisesRegex(ValueError, "signBit"):
            bundle.prepare()

    def test_cli_duplicate_required_flags_fail_and_negative_scientific_light_is_valid(self):
        bundle = SyntheticBundle(self.root)
        argv = ["prepare", "--snapshot", str(self.root / "snapshot.json"), "--bindings", str(self.root / "bindings.json"),
                "--renderer", str(self.root / "renderer.exe"), "--out", str(self.root / "new-output")]
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            self.assertEqual(preview.main(argv + ["--snapshot", str(self.root / "snapshot.json")]), 2)
        stdout = io.StringIO()
        with contextlib.redirect_stdout(stdout):
            self.assertEqual(preview.main(argv + ["--light-direction", "1", "-2e-2", "1"]), 0)
        self.assertIn("-2e-2", json.loads(stdout.getvalue())["native_argv"])


if __name__ == "__main__":
    unittest.main()
