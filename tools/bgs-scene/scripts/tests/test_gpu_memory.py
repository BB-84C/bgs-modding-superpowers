"""Readback and preflight regressions: no Godot, GPU or vendor command required."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import bgs_scene_worker as W
import exterior_stream


NAME = 'NVIDIA GeForce RTX 4090'
ADAPTER = dict(index=1, name=NAME, vendor_id=0x10de, device_id=0x2684, subsystem_id=0x89331043, flags=0)
# Reverse the vendor ordinals on purpose. Both boards have the same marketing name.
GPU = ('0, GPU-abcd, 00000000:0F:00.0, NVIDIA GeForce RTX 4090, {free}, 0x268410DE, 0x89331043\n'
       '1, GPU-dead, 00000000:01:00.0, NVIDIA GeForce RTX 4090, 22000, 0x268410DE, 0x51041462\n')
APPS = ('GPU-dead, 10, C:\\windows\\other.exe\nGPU-abcd, 24, "X:\\fixture\\private, stuff\\python.exe"\n'
        'GPU-abcd, 24, X:\\fixture\\private\\python.exe\nGPU-abcd, [N/A], bad\n')


class GPUMemoryTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.layout = W.new_session_layout(self.root, 'sc_00000001')
        self.args = SimpleNamespace(adapter_index=1, device_name=NAME, dry_run=False, job_timeout=5, out=None)
        self.job = {'device_name': NAME, 'resolution': {'width': 1280, 'height': 720}}

    def exterior(self):
        with patch.object(W, 'stage_project'), patch.object(W, 'validate_exterior_poses'), \
             patch.object(W, 'spawn_worker', side_effect=AssertionError('spawn reached')):
            W.run_exterior_job(self.args, self.job, self.layout, self.root/'Godot.exe', self.root)

    def test_insufficient_memory_stops_before_spawn_and_only_names_selected_users(self):
        with patch('gpu_memory._selected_adapter', return_value=ADAPTER), \
             patch('gpu_memory._smi', side_effect=[GPU.format(free=54), APPS]), \
             self.assertRaises(W.WorkerError) as error:
            self.exterior()
        exc = error.exception
        self.assertEqual(exc.code, 'gpu_memory_unavailable')
        self.assertEqual(exc.detail['freeMiB'], 54)
        self.assertGreater(exc.detail['requiredMiB'], 54)
        self.assertEqual(exc.detail['adapterIndex'], 1)
        self.assertEqual(exc.detail['pciBusId'], '00000000:0F:00.0')
        self.assertEqual(exc.detail['processes'], [{'name':'python.exe', 'pid':24}])
        self.assertNotIn('private', str(exc.detail))
        self.assertNotIn('other.exe', str(exc))
        self.assertIn('python.exe', str(exc))

    def test_enough_memory_does_not_change_adapter(self):
        with patch('gpu_memory._selected_adapter', return_value=ADAPTER), \
             patch('gpu_memory._smi', return_value=GPU.format(free=8192)), \
             self.assertRaisesRegex(AssertionError, 'spawn reached'):
            self.exterior()
        self.assertEqual((self.args.adapter_index, self.args.device_name), (1, NAME))

    def test_no_smi_or_unknown_telemetry_is_not_a_launch_gate(self):
        for i, problem in enumerate([FileNotFoundError(), TimeoutError(), 'no information', GPU.format(free='[N/A]')]):
            self.layout = W.new_session_layout(self.root, 'sc_test'+str(i))
            with patch('gpu_memory._selected_adapter', return_value=ADAPTER), \
                 patch('gpu_memory._smi', side_effect=[problem]), \
                 self.assertRaisesRegex(AssertionError, 'spawn reached'):
                self.exterior()

    def test_duplicate_board_or_missing_process_table(self):
        import gpu_memory as gpu
        plan = gpu.request(1, NAME, self.job, streaming=True)
        with patch('gpu_memory._selected_adapter', return_value=ADAPTER), \
             patch('gpu_memory._smi', return_value=GPU.format(free=1).replace('51041462', '89331043')):
            self.assertIsNone(gpu.diagnostic(self.layout, plan, 'preflight'))
        with patch('gpu_memory._selected_adapter', return_value=ADAPTER), \
             patch('gpu_memory._smi', side_effect=[GPU.format(free=1), FileNotFoundError()]):
            result = gpu.diagnostic(self.layout, plan, 'preflight')
        self.assertEqual(result['freeMiB'], 1)
        self.assertIsNone(result['processes'])

    def test_no_admission_check_for_software_or_dry_run(self):
        with patch('gpu_memory._selected_adapter', side_effect=AssertionError('probe reached')):
            self.args.device = 'software-regression'
            self.assertIsNone(W.gpu_preflight(self.layout, self.args, self.job))
            self.args.device = 'hardware'
            self.args.dry_run = True
            self.exterior()

    def test_retryable_stream_readback_keeps_retry_flag(self):
        renderer = exterior_stream.Renderer.__new__(exterior_stream.Renderer)
        renderer.W, renderer.seq = W, 0
        renderer.layout, renderer.control = self.layout, self.root
        renderer.gpu = dict(adapterIndex=1, deviceName=NAME, requiredMiB=1536)
        reply = dict(ok=False, seq=1, code='viewport_readback_empty', retryable=True, readback_errors=2)
        with patch.object(renderer, '_await', return_value=reply), \
             patch('gpu_memory._selected_adapter', return_value=None), self.assertRaises(W.WorkerError) as error:
            renderer.request(op='frame')
        self.assertEqual(error.exception.code, 'gpu_memory_unavailable')
        self.assertTrue(error.exception.detail['retryable'])

    def test_74_is_not_a_memory_code_by_itself(self):
        import gpu_memory as gpu
        self.assertFalse(gpu.readback_failed('Godot exited 74: png_encode_decode', self.layout))
        self.assertFalse(gpu.readback_failed('Godot exited 74: draw_map', self.layout))
        self.assertTrue(gpu.readback_failed('Godot exited 74: Condition "!tmp_buffer" is true. at: texture_get_data', self.layout))
        self.assertTrue(gpu.readback_failed('viewport_readback_empty', self.layout))

    def test_stream_translates_actual_failed_readback_instead_of_only_exit_code(self):
        renderer = exterior_stream.Renderer.__new__(exterior_stream.Renderer)
        renderer.W = W
        renderer.layout = self.layout
        renderer.gpu = dict(adapterIndex=1, deviceName=NAME, requiredMiB=1536)
        renderer.process = SimpleNamespace(poll=lambda:74, returncode=74)
        self.layout['session_dir'].mkdir()
        self.layout['stderr'].write_text('Condition "!tmp_buffer" is true\n at: texture_get_data\n')
        with patch('gpu_memory._smi', side_effect=FileNotFoundError()), self.assertRaises(W.WorkerError) as error:
            renderer._await(self.root/'never', timeout=1)
        self.assertEqual(error.exception.code, 'gpu_memory_unavailable')
        self.assertEqual(error.exception.detail['phase'], 'readback')
        self.assertIsNone(error.exception.detail['freeMiB'])

    def test_interactive_error_preserves_detail(self):
        import gpu_memory as gpu
        error = W.WorkerError(gpu.CODE, 'not enough', exit_code=5, detail={'freeMiB':3})
        with patch.dict(W.HANDLERS, {'capture':lambda _: (_ for _ in ()).throw(error)}), \
             patch.object(sys,'stdin',SimpleNamespace(buffer=io.BytesIO(b'{"id":1,"argv":["capture","--work-root","a","--session-id","sc_1"]}\n'))), \
             patch.object(W,'_interactive_stdio',False), contextlib.redirect_stdout(io.StringIO()) as replies:
            self.assertEqual(W.serve_interaction(), 0)
        self.assertEqual(json.loads(replies.getvalue())['detail']['freeMiB'], 3)


if __name__ == '__main__':
    unittest.main()
