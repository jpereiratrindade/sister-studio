"""Binding tests with mocked GPU synchronization; no model/runtime import."""
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import MagicMock, patch
from fastapi import HTTPException

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from engines import gpu_control as gpu


class BindingTests(unittest.TestCase):
    def setUp(self):
        self.env = patch.dict(os.environ, {'SISTER_GPU_CONTROL_ENABLED':'1'})
        self.env.start()
        self.addCleanup(self.env.stop)
        self.lib = MagicMock()
        self.lib.sister_gpu_acquire.return_value = 1
        self.lib.sister_gpu_step_begin.return_value = 0
        self.lib.sister_gpu_step_end.return_value = 0
        self.lib.sister_gpu_resume.return_value = 0
        self.native = patch.object(gpu, 'native', return_value=self.lib)
        self.native.start()
        self.addCleanup(self.native.stop)
        self.torch = MagicMock()
        self.modules = patch.dict(sys.modules, {'torch':self.torch})
        self.modules.start()
        self.addCleanup(self.modules.stop)

    def test_synchronize_before_pause_and_release(self):
        with gpu.GpuControl(True):
            gpu.before_step(lambda: None)
            gpu.after_step(lambda: None)
        self.assertEqual(self.torch.cuda.synchronize.call_count, 3)
        self.lib.sister_gpu_release.assert_called_once_with(1)
        self.assertIsNone(gpu._CURRENT.get())

    def test_cancel_during_pause_releases_after_sync(self):
        self.lib.sister_gpu_step_end.return_value = 100000
        check = MagicMock(side_effect=HTTPException(409, 'cancelled'))
        with self.assertRaises(HTTPException):
            with gpu.GpuControl(True):
                gpu.after_step(check)
        self.lib.sister_gpu_resume.assert_not_called()
        self.lib.sister_gpu_release.assert_called_once()

    def test_sync_failure_retains_lease_and_clears_context(self):
        self.torch.cuda.synchronize.side_effect = RuntimeError('GPU failed')
        with self.assertRaises(RuntimeError):
            with gpu.GpuControl(True):
                pass
        self.lib.sister_gpu_release.assert_not_called()
        self.assertIsNone(gpu._CURRENT.get())

    def test_admission_refusal_has_retry_without_scheduling(self):
        self.lib.sister_gpu_acquire.return_value = None
        self.lib.sister_gpu_last_error.return_value = b'vram_pressure'
        with self.assertRaises(HTTPException) as caught:
            with gpu.GpuControl(True):
                self.fail('Must not execute inference')
        self.assertEqual(caught.exception.status_code, 503)
        self.assertEqual(caught.exception.headers['Retry-After'], '30')

    def test_nested_evaluation_scope_reuses_outer_admission(self):
        with gpu.GpuControl(True):
            with gpu.GpuControl(True):
                gpu.before_step(lambda: None)
                gpu.after_step(lambda: None)
            self.lib.sister_gpu_release.assert_not_called()
        self.lib.sister_gpu_acquire.assert_called_once()
        self.lib.sister_gpu_release.assert_called_once()

    def test_cpu_and_disabled_mode_do_not_load_native_runtime(self):
        with gpu.GpuControl(False):
            pass
        with patch.dict(os.environ, {'SISTER_GPU_CONTROL_ENABLED':'0'}):
            with gpu.GpuControl(True):
                pass
        self.lib.sister_gpu_acquire.assert_not_called()


if __name__ == '__main__':
    unittest.main()
