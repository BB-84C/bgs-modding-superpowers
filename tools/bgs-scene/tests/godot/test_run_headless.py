"""False positives in Godot logs must never override a script exception."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from run_headless import passed


class HeadlessResultTests(unittest.TestCase):
    def test_diagnostics_override_exit_zero_and_pass(self):
        for marker in ('SCRIPT ERROR: Invalid access', 'SHADER ERROR: invalid', 'Parse Error: bad'):
            for stdout, stderr in [('Emissive admission: PASS', marker),
                                   ('Emissive admission: PASS\n' + marker, '')]:
                with self.subTest(stdout=stdout, stderr=stderr):
                    self.assertFalse(passed('emissive', 0, stdout, stderr))
        self.assertFalse(passed('alpha_reference', 0, '{"ok":true,"failures":[]}', 'SCRIPT ERROR: error'))

    def test_require_successful_termination_and_positive_receipt(self):
        self.assertTrue(passed('emissive', 0, 'Emissive admission: PASS\r\n', ''))
        self.assertFalse(passed('emissive', 1, 'Emissive admission: PASS', ''))
        self.assertFalse(passed('emissive', 0, '', ''))
        self.assertTrue(passed('alpha_reference', 0, 'Godot\n{"ok":true,"failures":[]}', ''))
        self.assertFalse(passed('alpha_reference', 0, '{"ok":false,"failures":[]}', ''))
        self.assertFalse(passed('admission', 0, '{"failures":["fail"]}', ''))
