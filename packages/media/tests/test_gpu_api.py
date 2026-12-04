"""Read-only API with an isolated shell process and ephemeral loopback test port."""
import fcntl
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import unittest
from urllib.request import ProxyHandler, build_opener

# Requests are exclusively to the isolated loopback server.
urlopen = build_opener(ProxyHandler({})).open

ROOT = Path(__file__).resolve().parents[3]
BINARY = Path(os.environ.get('SISTER_GPU_TEST_SERVER', ROOT / 'var/diagnostics/gpu/build/sister_audio'))


class GpuApiTests(unittest.TestCase):
    def test_live_lock_and_historical_state_are_distinguished(self):
        (ROOT / 'var/tests').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'var/tests') as temporary:
            root = Path(temporary)
            state = root / 'run/gpu'
            state.mkdir(parents=True)
            with socket.socket() as allocation:
                allocation.bind(('127.0.0.1', 0))
                port = allocation.getsockname()[1]
            env = dict(os.environ, SISTER_STUDIO_ROOT=str(ROOT),
                       SISTER_STUDIO_LOCAL_USER_ID='00000000-0000-4000-8000-000000000001')
            process = subprocess.Popen([str(BINARY), 'serve', '--host', '127.0.0.1', '--port', str(port),
                '--web', str(ROOT / 'apps/audio/web'), '--generated', str(root / 'audio/generated')],
                env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                endpoint = f'http://127.0.0.1:{port}/api/gpu/usage'
                for _ in range(100):
                    try:
                        with urlopen(endpoint, timeout=1) as response:
                            data = json.load(response)
                        break
                    except OSError:
                        if process.poll() is not None:
                            self.fail('Isolated server failed to start')
                        time.sleep(.05)
                else:
                    self.fail('Isolated server did not become ready')
                self.assertEqual(data['schema'], 'sister.gpu-usage/1.0')
                self.assertIsNone(data['control'])
                self.assertFalse(data['automatic_scheduling'])
                record = {'schema':'sister.gpu-control/1.0','phase':'admitted','pid':123,
                          'updated_at_unix_ms':1,'target_duty_percent':80}
                (state / 'control.json').write_text(json.dumps(record))
                with (state / 'admission.lock').open('w') as lease:
                    fcntl.flock(lease, fcntl.LOCK_EX)
                    with urlopen(endpoint) as response:
                        active = json.load(response)
                    self.assertTrue(active['control']['lease_held'])
                    self.assertNotIn('pid', active['control'])
                with urlopen(endpoint) as response:
                    inactive = json.load(response)
                self.assertFalse(inactive['control']['lease_held'])
                (state / 'control.json').write_text('broken')
                with urlopen(endpoint) as response:
                    self.assertIsNone(json.load(response)['control'])
            finally:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


if __name__ == '__main__':
    unittest.main()
