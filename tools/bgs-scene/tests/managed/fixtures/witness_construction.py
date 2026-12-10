"""Source construction + actual witness main, with OS backend replaced, never live."""
import ast
from contextlib import redirect_stderr
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest import mock

PRODUCT_ROOT = OWNED_ROOT = None


def load_fixture(product):
    spec = importlib.util.spec_from_file_location("e_witness_lifecycle_fixture", product / "tests/managed/fixtures/lifecycle_fixture.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def source_constructor(product, b, root, identity, handle, creation):
    """Execute ONLY the argv assignment expression of the real gated live case.

    It may construct files through the fixture, never run the test/Popen itself.
    Both red's old list and green's shared constructor are tested at this seam.
    """
    tree = ast.parse((product / "tests/managed/test_lifecycle_live.py").read_bytes())
    method = next(n for n in ast.walk(tree) if isinstance(n, ast.FunctionDef) and n.name == "test_fake_closed_handle_and_stale_creation_do_not_reopen_saved_pid")
    node = next(n.value for n in ast.walk(method) if isinstance(n, ast.Assign) and any(isinstance(t, ast.Name) and t.id == "argv" for t in n.targets))
    values = {"sys": sys, "str": str, "PRODUCT": product, "output": root / "witness.json",
              "target": handle, "identity": identity, "creation": creation,
              "case_root": root, "f": load_fixture(product),
              "self": SimpleNamespace(b=b, root=root, nonce="source-only-witness")}
    return eval(compile(ast.Expression(node), "<actual-live-argv-expression>", "eval"), values)


class ValidationAPI:
    def __init__(self, identity, invalid):
        self.actual, self.invalid = identity, invalid
        self.identity_calls = 0
        self.inherit_calls = []
        self.closed = []

    def set_inherit(self, handle, value):
        self.inherit_calls.append((handle, value))

    def identity(self, handle):
        self.identity_calls += 1
        if self.invalid:
            raise OSError("pure backend: invalid inherited HANDLE")
        return dict(self.actual)

    def close(self, handle):
        self.closed.append(handle)

    def current_identity(self):
        raise AssertionError("negative must fail before ACK identity")

    def wait(self, *_):
        raise AssertionError("negative must not enter target-exit wait")

    def exit_code(self, *_):
        raise AssertionError("negative must not claim target exit")


def required_cli_fields(product):
    tree = ast.parse((product / "scripts/godot_witness.py").read_bytes())
    return {ast.literal_eval(n.args[0]) for n in ast.walk(tree)
            if isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute)
            and n.func.attr == "add_argument" and n.args
            and any(k.arg == "required" and isinstance(k.value, ast.Constant) and k.value.value is True for k in n.keywords)}


class WitnessConstructionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if PRODUCT_ROOT is None or OWNED_ROOT is None:
            raise unittest.SkipTest("explicit source verifier product and owned roots required")

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="pure-witness-", dir=OWNED_ROOT)
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.product = Path(PRODUCT_ROOT)
        self.identity = {"pid": 41, "creation_time": 7001, "image": str(self.root / "owned-control.exe")}
        import godot_win32
        import godot_witness
        self.b, self.w = godot_win32, godot_witness

    def argv(self, *, stale=False):
        return source_constructor(self.product, self.b, self.root, self.identity, 77,
                                  self.identity["creation_time"] + int(stale))

    def test_source_argv_has_all_actual_required_flags_and_real_b_pinned_context(self):
        argv = self.argv()
        self.assertEqual(argv[:3], [sys.executable, "-B", str(self.product / "scripts/godot_witness.py")])
        self.assertTrue(required_cli_fields(self.product) <= set(argv[3:]))
        fields = dict(zip(argv[3::2], argv[4::2]))
        descriptor = {"path": fields["--context-path"], "bytes": int(fields["--context-bytes"]), "sha256": fields["--context-sha256"]}
        context = self.b._pinned_json(descriptor)
        self.assertEqual(context["manager"], self.identity)
        self.assertEqual(context["context"], {"test_nonce": "source-only-witness", "work_root": str(self.root)})
        self.assertEqual(Path(descriptor["path"]), self.root / "witness-context.json")
        self.assertEqual(Path(fields["--admission-output"]), self.root / "witness-admission.json")
        self.assertEqual(Path(fields["--output"]), self.root / "witness.json")
        self.assertFalse(Path(fields["--admission-output"]).exists())

    def check_rejected(self, *, invalid=False, stale=False):
        api = ValidationAPI(self.identity, invalid)
        argv = self.argv(stale=stale)
        with mock.patch.object(self.w, "_api", return_value=api), redirect_stderr(io.StringIO()):
            try:
                code = self.w.main(argv[3:])
            except SystemExit as error:
                code = error.code
        self.assertEqual(api.identity_calls, 1, "must reach actual inherited-HANDLE identity validation, not argparse exit")
        self.assertEqual(api.inherit_calls, [(77, False)])
        self.assertEqual(code, 1)
        record = json.loads((self.root / "witness.json").read_text(encoding="utf-8"))
        self.assertEqual(record["state"], "observation_failed")
        self.assertFalse(record["target_exit_verified"])
        self.assertIsNone(record["exit_code"])
        self.assertFalse(record["terminated_anything"])
        self.assertEqual(record["error"]["type"], "OSError" if invalid else "RuntimeError")
        self.assertFalse((self.root / "witness-admission.json").exists())
        self.assertEqual(api.closed, [77])

    def test_fake_handle_reaches_identity_validation_without_ack(self):
        self.check_rejected(invalid=True)

    def test_stale_creation_reaches_identity_validation_without_ack(self):
        self.check_rejected(stale=True)
