"""A renderer may exit at native level, bypassing the GDScript failure writer."""
from pathlib import Path
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import bgs_scene_worker as worker


class ExteriorFailureTests(unittest.TestCase):
    def test_abrupt_windows_exit_keeps_last_log_and_peak_in_sidecar_and_response(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            layout = worker.new_session_layout(root, 'sv_0123456789abcdef')
            args = SimpleNamespace(adapter_index=1, dry_run=False, job_timeout=5, out=root/'frames')
            def spawn(*a):
                layout['log'].write_text('device\nBGS_EXTERIOR_MEMORY 888\nBGS_EXTERIOR_MEMORY 456\nlast frame\n')
                layout['stderr'].write_text('graphics error\n')
                return SimpleNamespace(pid=6543, wait=lambda **kw: 0xffffffff)
            with patch.object(worker,'spawn_worker',side_effect=spawn), patch.object(worker,'hide_process_windows'), \
                    patch.object(worker,'stage_project'), patch.object(worker,'validate_exterior_poses'):
                with self.assertRaisesRegex(worker.WorkerError, 'exterior_failed') as caught:
                    worker.run_exterior_job(args, {}, layout, root/'godot', root)
            record = worker.read_json(layout['job']/'output'/'failed.json')
            self.assertEqual(record['exit_code'], -1)
            self.assertEqual(record['last_log'], 'last frame')
            self.assertEqual(record['last_stderr'], 'graphics error')
            self.assertEqual(record['vram_peak_bytes'], 888)
            self.assertIn('888', str(caught.exception))
            self.assertIn('graphics error', str(caught.exception))
            self.assertEqual(worker.read_json(args.out/'sv_0123456789abcdef-failed.json'), record)

    def test_missing_gpu_sample_is_not_reported_as_zero_and_renderer_code_survives(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            layout = worker.new_session_layout(root, 'sv_0123456789abcdef')
            output = layout['job']/'output'
            output.mkdir(parents=True)
            worker.write_new_json(output/'failed.json', {'ok':False,'code':'package_pin','detail':{'part':9}})
            result = worker.exterior_exit_failure(layout, output, 65)
            self.assertEqual(result['exit_code'], 65)
            self.assertEqual(result['code'], 'package_pin')
            self.assertEqual(result['detail']['part'], 9)
            self.assertIsNone(result['vram_peak_bytes'])
            self.assertEqual(worker.read_json(output/'failed.json'), result)


if __name__ == '__main__':
    unittest.main()
