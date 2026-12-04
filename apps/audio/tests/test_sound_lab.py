"""Real HTTP/PCM checks against an isolated C++20 Sound Lab instance."""
import array
import copy
import io
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time
import unittest
from urllib.error import HTTPError
from urllib.request import Request, urlopen
import wave

ROOT = Path(__file__).resolve().parents[3]
OWNER = '00000000-0000-4000-8000-000000000001'


def score():
    return dict(format='SIS-SOUND-SCORE', version='0.1.0', title='Pulso de teste', seed=7,
                timing=dict(bpm=120, beats_per_bar=4, beat_unit=4, steps_per_bar=16),
                bars=[dict(bar=1, tracks={'crash': [[15, 100]], 'kick': [[0, 95]]}),
                      dict(bar=2, silence=True, tracks={}),
                      dict(bar=3, tracks={'rim': [[4, 90]]})])


class SoundLabTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'var/tests').mkdir(parents=True, exist_ok=True)
        cls.temporary = tempfile.TemporaryDirectory(dir=ROOT / 'var/tests')
        cls.directory = Path(cls.temporary.name)
        with socket.socket() as allocation:
            allocation.bind(('127.0.0.1', 0))
            cls.port = allocation.getsockname()[1]
        env = dict(os.environ, SISTER_STUDIO_ROOT=str(ROOT), SISTER_STUDIO_LOCAL_USER_ID=OWNER,
                   SISTER_SOUND_LAB_ENABLED='1')
        binary = os.environ.get('SISTER_STUDIO_TEST_SERVER', str(ROOT / 'apps/audio/build/sister_audio'))
        cls.process = subprocess.Popen([binary, 'serve', '--host', '127.0.0.1', '--port', str(cls.port),
                                        '--web', str(ROOT / 'apps/audio/web'), '--generated', str(cls.directory / 'audio/generated')],
                                       env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            try:
                cls.call('/api/health')
                break
            except OSError:
                time.sleep(.03)
        else:
            cls.process.terminate()
            raise RuntimeError('Server unavailable')

    @classmethod
    def tearDownClass(cls):
        cls.process.terminate()
        cls.process.wait(timeout=5)
        cls.temporary.cleanup()

    @classmethod
    def call(cls, path, method='GET', body=None, origin=None):
        headers = {'Content-Type': 'application/json'}
        if origin:
            headers['Origin'] = origin
        request = Request(f'http://127.0.0.1:{cls.port}{path}', method=method, headers=headers,
                          data=json.dumps(body).encode() if body is not None else None)
        try:
            response = urlopen(request, timeout=15)
        except HTTPError as error:
            response = error
        with response:
            data = response.read()
            return response.status, (json.loads(data) if 'application/json' in response.headers.get('Content-Type', '') else data)

    def test_pcm_determinism_silence_and_seed(self):
        status, data = self.call('/api/sound-lab/render', 'POST', score())
        self.assertEqual(status, 200)
        self.assertEqual(data, self.call('/api/sound-lab/render', 'POST', score())[1])
        with wave.open(io.BytesIO(data)) as audio:
            self.assertEqual((audio.getnchannels(), audio.getsampwidth(), audio.getframerate(), audio.getnframes()), (2, 2, 44100, 264600))
            samples = array.array('h', audio.readframes(audio.getnframes()))
        self.assertTrue(any(samples[:176400]))
        self.assertFalse(any(samples[176400:352800]))
        self.assertTrue(any(samples[352800:]))
        changed = score()
        changed['seed'] = 8
        self.assertNotEqual(data, self.call('/api/sound-lab/render', 'POST', changed)[1])
        changed['timing']['bpm'] = 76
        rendered = self.call('/api/sound-lab/render', 'POST', changed)[1]
        with wave.open(io.BytesIO(rendered)) as audio:
            self.assertEqual(audio.getnframes(), round(3 * 4 * 60 / 76 * 44100))

    def test_projects_versions_copy_delete_and_private_storage(self):
        status, first = self.call('/api/sound-lab/projects', 'POST', score())
        self.assertEqual(status, 201)
        path = '/api/sound-lab/projects/' + first['id']
        changed = copy.deepcopy(first['score'])
        changed['title'] = 'Título revisado'
        status, saved = self.call(path, 'PUT', dict(version=1, score=changed))
        self.assertEqual(status, 200)
        self.assertEqual(saved['version'], 2)
        self.assertEqual(self.call(path)[1]['score']['title'], changed['title'])
        self.assertEqual(self.call(path, 'PUT', dict(version=1, score=score()))[0], 409)
        self.assertEqual(self.call(path, 'DELETE', dict(version=1))[0], 409)
        duplicate = self.call('/api/sound-lab/projects', 'POST', saved['score'])[1]
        self.assertNotEqual(duplicate['id'], first['id'])
        local = self.directory / 'audio/sound-lab' / OWNER / (first['id'] + '.json')
        self.assertEqual(local.stat().st_mode & 0o777, 0o600)
        self.assertEqual(local.parent.stat().st_mode & 0o777, 0o700)
        self.assertEqual(self.call(path, 'DELETE', dict(version=2))[0], 200)
        self.assertFalse(local.exists())
        self.assertEqual(self.call(path)[0], 404)
        self.assertEqual(self.call('/api/sound-lab/projects/' + duplicate['id'])[0], 200)
        self.call('/api/sound-lab/projects/' + duplicate['id'], 'DELETE', dict(version=1))
        self.assertFalse(list(self.directory.rglob('*.wav')))

    def test_validation_origin_and_path_boundaries(self):
        mutations = [lambda s: s.update(version='9'), lambda s: s.update(seed=-1),
                     lambda s: s['timing'].update(bpm=0), lambda s: s['timing'].update(bpm=76.5),
                     lambda s: s['timing'].update(steps_per_bar=15), lambda s: s['bars'][1]['tracks'].update(kick=[[0, 90]]),
                     lambda s: s['bars'][0]['tracks'].update(unknown=[[0, 90]]),
                     lambda s: s['bars'][0]['tracks'].update(kick=[[16, 90]]),
                     lambda s: s['bars'][0]['tracks'].update(kick=[[0, 128]]),
                     lambda s: s['bars'][0]['tracks'].update(kick=[[0, 90], [0, 80]]),
                     lambda s: s['bars'][0].update(bar=2), lambda s: s.update(title='<unsafe>\n'),
                     lambda s: s.update(bars=[dict(bar=i+1, tracks={}) for i in range(33)])]
        for mutate in mutations:
            value = score()
            mutate(value)
            self.assertEqual(self.call('/api/sound-lab/validate', 'POST', value)[0], 400)
        self.assertEqual(self.call('/api/sound-lab/projects', 'POST', score(), 'https://foreign.invalid')[0], 403)
        self.assertEqual(self.call('/api/sound-lab/projects/../../escape')[0], 400)
        link = self.directory / 'audio/sound-lab' / OWNER / ('f'*32 + '.json')
        external = self.directory / 'external.json'
        external.write_text('{}')
        link.symlink_to(external)
        self.assertEqual(self.call('/api/sound-lab/projects/'+'f'*32)[0], 400)
        link.unlink()

    def test_depth_limits_and_owner_isolation(self):
        value = score()
        nested = []
        for _ in range(40):
            nested = [nested]
        value['extra'] = nested
        self.assertEqual(self.call('/api/sound-lab/validate', 'POST', value)[0], 400)
        other = self.directory / 'audio/sound-lab' / '00000000-0000-4000-8000-000000000002'
        other.mkdir(parents=True, exist_ok=True)
        (other / ('e' * 32 + '.json')).write_text(json.dumps(dict(id='e'*32, version=1, score=score())))
        self.assertEqual(self.call('/api/sound-lab/projects/' + 'e'*32)[0], 404)
        value = score()
        value['timing']['bpm'] = 40
        value['bars'] = [dict(bar=i+1, tracks={}) for i in range(32)]
        self.assertEqual(self.call('/api/sound-lab/validate', 'POST', value)[0], 400)

    def test_feature_can_be_disabled(self):
        with socket.socket() as allocation:
            allocation.bind(('127.0.0.1', 0))
            port = allocation.getsockname()[1]
        binary = os.environ.get('SISTER_STUDIO_TEST_SERVER', str(ROOT / 'apps/audio/build/sister_audio'))
        env = dict(os.environ, SISTER_STUDIO_ROOT=str(ROOT), SISTER_STUDIO_LOCAL_USER_ID=OWNER,
                   SISTER_SOUND_LAB_ENABLED='0')
        process = subprocess.Popen([binary, 'serve', '--host', '127.0.0.1', '--port', str(port),
                                    '--web', str(ROOT / 'apps/audio/web'), '--generated', str(self.directory / 'disabled/generated')],
                                   env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(100):
                try:
                    with urlopen(f'http://127.0.0.1:{port}/api/health', timeout=2):
                        break
                except OSError:
                    time.sleep(.03)
            with self.assertRaises(HTTPError) as error:
                urlopen(f'http://127.0.0.1:{port}/api/sound-lab/projects', timeout=2)
            self.assertEqual(error.exception.code, 404)
            error.exception.close()
            self.assertFalse((self.directory / 'disabled/sound-lab').exists())
        finally:
            process.terminate()
            process.wait(timeout=5)

    def test_platform_home_and_composition_are_separate(self):
        home = self.call('/')[1].decode()
        composition = self.call('/composition.html')[1].decode()
        self.assertIn('Sua plataforma criativa', home)
        self.assertNotIn('src="app.js', home)
        self.assertIn('view-studio', composition)
        self.assertIn('sound-lab.html', home)


if __name__ == '__main__':
    unittest.main()
