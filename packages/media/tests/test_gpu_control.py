"""Real C++ policy with synthetic sysfs; no GPU runtime or kernels."""
import ctypes
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
LIBRARY = Path(os.environ.get('SISTER_GPU_CONTROL_LIBRARY', ROOT / 'var/diagnostics/gpu/build/libsister_gpu_control.so'))


class GpuControlTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.lib = ctypes.CDLL(str(LIBRARY))
        cls.lib.sister_gpu_acquire.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        cls.lib.sister_gpu_acquire.restype = ctypes.c_void_p
        cls.lib.sister_gpu_last_error.restype = ctypes.c_char_p
        cls.lib.sister_gpu_inventory.argtypes = [ctypes.c_char_p]
        cls.lib.sister_gpu_inventory.restype = ctypes.c_char_p
        for name in ('step_begin', 'step_end', 'resume', 'release'):
            function = getattr(cls.lib, 'sister_gpu_' + name)
            function.argtypes = [ctypes.c_void_p]
            function.restype = ctypes.c_longlong if name == 'step_end' else (None if name == 'release' else ctypes.c_int)

    def setUp(self):
        (ROOT / 'var/tests').mkdir(exist_ok=True, parents=True)
        self.directory = tempfile.TemporaryDirectory(dir=ROOT / 'var/tests')
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.drm = self.root / 'drm'
        self.state = self.root / 'state'
        self.device = self.drm / 'card1/device'
        self.device.mkdir(parents=True)
        self.metric('gpu_busy_percent', 0)
        self.metric('mem_info_vram_total', 8 * 1073741824)
        self.metric('mem_info_vram_used', 1073741824)
        self.env = patch.dict(os.environ, {'SISTER_GPU_DRM_CARD':'card1', 'SISTER_GPU_DUTY_PERCENT':'80',
            'SISTER_GPU_RESERVE_MIB':'2048', 'SISTER_GPU_ADMIT_BELOW_PERCENT':'90'})
        self.env.start()
        self.addCleanup(self.env.stop)

    def metric(self, name, value):
        (self.device / name).write_text(str(value))

    def acquire(self):
        return self.lib.sister_gpu_acquire(str(self.drm).encode(), str(self.state).encode())

    def error(self):
        return self.lib.sister_gpu_last_error().decode()

    def test_real_pacing_and_atomic_private_evidence(self):
        handle = self.acquire()
        self.assertTrue(handle, self.error())
        try:
            self.assertEqual(self.lib.sister_gpu_step_begin(handle), 0)
            time.sleep(.04)
            pause = self.lib.sister_gpu_step_end(handle)
            self.assertGreaterEqual(pause, 9000)
            time.sleep(pause / 1000000)
            self.assertEqual(self.lib.sister_gpu_resume(handle), 0)
        finally:
            self.lib.sister_gpu_release(handle)
        report = json.loads((self.state / 'control.json').read_text())
        self.assertEqual(report['phase'], 'released')
        self.assertEqual(report['completed_steps'], 1)
        self.assertGreaterEqual(report['paused_microseconds'], pause)
        self.assertAlmostEqual(report['active_microseconds'] / pause, 4, delta=.01)
        self.assertEqual((self.state / 'control.json').stat().st_mode & 0o777, 0o600)
        self.assertEqual(list(self.state.glob('*.tmp')), [])

    def test_pressure_refuses_admission_then_releases_failed_lock(self):
        for metric, value, reason in [('gpu_busy_percent', 95, 'gpu_pressure'),
                ('mem_info_vram_used', 7 * 1073741824, 'vram_pressure'),
                ('gpu_busy_percent', 'not-a-number', 'telemetry_unavailable')]:
            with self.subTest(reason=reason):
                self.metric('gpu_busy_percent', 0)
                self.metric('mem_info_vram_used', 1073741824)
                self.metric(metric, value)
                self.assertIsNone(self.acquire())
                self.assertEqual(self.error(), reason)
        self.metric('gpu_busy_percent', 0)
        handle = self.acquire()
        self.assertTrue(handle)
        self.lib.sister_gpu_release(handle)

    def test_invalid_policy_and_unknown_metrics_fail_closed(self):
        os.environ['SISTER_GPU_DUTY_PERCENT'] = '101'
        self.assertIsNone(self.acquire())
        self.assertEqual(self.error(), 'invalid_policy')
        os.environ['SISTER_GPU_DUTY_PERCENT'] = '80'
        self.metric('mem_info_vram_used', 9 * 1073741824)
        self.assertIsNone(self.acquire())
        self.assertEqual(self.error(), 'telemetry_unavailable')
        report = json.loads(self.lib.sister_gpu_inventory(str(self.drm).encode()))
        self.assertIsNone(report['devices'][0]['metrics']['vram_used_bytes'])

    def test_cross_process_lease_survives_contenders_and_releases_on_exit(self):
        source = '''import ctypes,sys
lib=ctypes.CDLL(sys.argv[1]);lib.sister_gpu_acquire.restype=ctypes.c_void_p
handle=lib.sister_gpu_acquire(sys.argv[2].encode(),sys.argv[3].encode())
print(bool(handle),flush=True)
sys.stdin.read()
'''
        child = subprocess.Popen([sys.executable, '-c', source, str(LIBRARY), str(self.drm), str(self.state)],
                                 stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        try:
            self.assertEqual(child.stdout.readline().strip(), 'True')
            self.assertIsNone(self.acquire())
            self.assertEqual(self.error(), 'inference_busy')
        finally:
            child.communicate(timeout=5)
        handle = self.acquire()
        self.assertTrue(handle)
        self.lib.sister_gpu_release(handle)

    def test_hundred_percent_and_missing_devices(self):
        os.environ['SISTER_GPU_DUTY_PERCENT'] = '100'
        handle = self.acquire()
        try:
            self.lib.sister_gpu_step_begin(handle)
            self.assertEqual(self.lib.sister_gpu_step_end(handle), 0)
            self.lib.sister_gpu_resume(handle)
        finally:
            self.lib.sister_gpu_release(handle)
        report = json.loads(self.lib.sister_gpu_inventory(str(self.root / 'missing').encode()))
        self.assertEqual(report['devices'], [])
        self.assertEqual(self.lib.sister_gpu_step_begin(None), -1)


if __name__ == '__main__':
    unittest.main()
