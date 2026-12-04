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
from urllib.request import Request, ProxyHandler, build_opener
import wave

# This suite only contacts its own loopback HTTP server, never a proxy.
urlopen = build_opener(ProxyHandler({})).open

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
        import runpy, struct, math
        packer=runpy.run_path(str(ROOT/'apps/audio/scripts/build_sound_lab_kit.py'))
        # Original synthetic fixtures, not copyrighted samples; exercise the real packer.
        samples=[]
        for i in range(8):
            frames=22050 if i==6 else 3000
            pcm=b''.join(struct.pack('<hh',v,v) for n in range(frames)
                        for v in [int(12000*math.sin(2*math.pi*(140+i*71)*n/44100)*(1-n/frames))])
            samples.append(packer['wav_bytes'](pcm))
        cls.kit_directory=cls.directory/'kits'
        cls.kit_id,cls.kit_path=packer['install'](samples,dict(name='Test PCM Kit',license='Original test fixture',source_type='local-wav'),cls.kit_directory)
        # EXP03-C: distinct synthetic PCM waveforms; no FluidSynth dependency.
        layers=[]
        for i in range(8):
            instrument=[]
            frames=16000 if i==3 else (22050 if i==6 else 3000)
            for velocity in packer['VELOCITIES']:
                variants=[]
                for variant in range(2):
                    pcm=b''.join(struct.pack('<hh',v,v) for n in range(frames)
                                for v in [int(100*velocity*math.sin(2*math.pi*(140+i*71+velocity*2+variant*43)*n/44100)*(1-n/frames))])
                    variants.append(packer['wav_bytes'](pcm))
                instrument.append(variants)
            layers.append(instrument)
        cls.layered_id,cls.layered_path=packer['install_layered'](layers,dict(name='Test Layered Kit',license='Original test fixture',source_type='local-wav'),cls.kit_directory)
        with socket.socket() as allocation:
            allocation.bind(('127.0.0.1', 0))
            cls.port = allocation.getsockname()[1]
        env = dict(os.environ, SISTER_STUDIO_ROOT=str(ROOT), SISTER_STUDIO_LOCAL_USER_ID=OWNER,
                   SISTER_SOUND_LAB_ENABLED='1', SISTER_SOUND_LAB_KITS=str(cls.kit_directory))
        binary = os.environ.get('SISTER_STUDIO_TEST_SERVER', str(ROOT / 'apps/audio/build/sister_audio'))
        cls.process = subprocess.Popen([binary, 'serve', '--host', '127.0.0.1', '--port', str(cls.port),
                                        '--web', str(ROOT / 'apps/audio/web'), '--generated', str(cls.directory / 'audio/generated')],
                                       env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            try:
                status, health = cls.call('/api/health')
                if status == 200 and isinstance(health, dict) and health.get('status') == 'ok':
                    break
            except OSError:
                pass
            if cls.process.poll() is not None:
                break
            time.sleep(.03)
        else:
            cls.process.terminate()
            cls.process.wait(timeout=5)
            cls.temporary.cleanup()
            raise RuntimeError('Isolated Sound Lab server did not become ready')
        if cls.process.poll() is not None:
            cls.temporary.cleanup()
            raise RuntimeError('Isolated Sound Lab server exited during startup')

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

    def test_exp03_sample_bank(self):
        caps=self.call('/api/sound-lab/capabilities')[1]
        self.assertIn(self.kit_id,[b['id'] for b in caps['instrument_banks']])
        value=score(); original=copy.deepcopy(value)
        value.update(engine='sample-0.1.0',render=dict(instrument_bank=self.kit_id))
        status,report=self.call('/api/sound-lab/validate','POST',value)
        self.assertEqual(status,200,report)
        self.assertEqual(report['score']['bars'],original['bars'])
        self.assertEqual(report['report']['provenance']['bank_sha256'],self.kit_id.rsplit('-',1)[1])
        status,wav_data=self.call('/api/sound-lab/render','POST',value)
        self.assertEqual(status,200)
        self.assertEqual(wav_data,self.call('/api/sound-lab/render','POST',value)[1])
        self.assertNotEqual(wav_data,self.call('/api/sound-lab/render','POST',original)[1])
        with wave.open(io.BytesIO(wav_data)) as w:
            self.assertEqual(w.getnframes(),6*44100)
            pcm=w.readframes(w.getnframes())
        self.assertTrue(any(pcm[:3000*4]))
        self.assertFalse(any(pcm[2*44100*4:4*44100*4]))
        cut=copy.deepcopy(value)
        cut['bars']=[dict(bar=1,tracks={'crash':[[0,100]],'kick':[[8,100]]})]
        cut['controls']=[dict(bar=1,step=1,action='cut_all_tails',fade_ms=8)]
        cut['instruments']=[dict(id='crash',pan=-1),dict(id='kick',pan=-1)]
        status,data=self.call('/api/sound-lab/render','POST',cut)
        self.assertEqual(status,200)
        with wave.open(io.BytesIO(data)) as w: raw=w.readframes(w.getnframes())
        self.assertFalse(any(raw[i] for i in range(2,len(raw),4)))
        self.assertFalse(any(raw[i] for i in range(3,len(raw),4)))
        self.assertTrue(any(raw[:5512*4]))
        self.assertFalse(any(raw[5513*4:44100*4]))
        self.assertTrue(any(raw[44100*4:47100*4]))
        status,record=self.call('/api/sound-lab/projects','POST',dict(score=value,source=original))
        self.assertEqual(status,201,record)
        self.assertEqual(record['source'],original)
        self.assertEqual(record['score']['render']['instrument_bank'],self.kit_id)
        self.assertEqual(self.call('/api/sound-lab/projects/'+record['id'],'DELETE',dict(version=record['version']))[0],200)
        bad=copy.deepcopy(value);bad['render']['instrument_bank']='sample-kit-v1-'+'0'*64
        self.assertEqual(self.call('/api/sound-lab/validate','POST',bad)[0],400)
        bad['render']['instrument_bank']='../../outside'
        self.assertEqual(self.call('/api/sound-lab/validate','POST',bad)[0],400)
        content=self.kit_path.read_bytes()
        try:
            self.kit_path.write_bytes(content[:-1]+bytes([content[-1]^1]))
            self.assertEqual(self.call('/api/sound-lab/validate','POST',value)[0],400)
        finally: self.kit_path.write_bytes(content)

    def test_exp03c_layered_bank(self):
        caps=self.call('/api/sound-lab/capabilities')[1]
        bank=next(b for b in caps['instrument_banks'] if b['id']==self.layered_id)
        self.assertEqual(bank['engine'],'sample-0.2.0')
        self.assertEqual(bank['metadata']['velocity_layers'],[15,35,60,95,127])
        self.assertTrue(all(len(layer['sha256'])==2 for i in bank['metadata']['instruments'] for layer in i['layers']))
        value=score(); value.update(engine='sample-0.2.0',render=dict(instrument_bank=self.layered_id))
        value['bars']=[dict(bar=1,tracks={'kick':[[0,35],[4,35],[8,95],[12,35]]})]
        status,report=self.call('/api/sound-lab/validate','POST',value)
        self.assertEqual(status,200,report)
        self.assertEqual(report['score']['bars'],value['bars'])
        self.assertEqual(report['report']['provenance']['bank_sha256'],self.layered_id.rsplit('-',1)[1])
        data,_,pcm=self.pcm(value)
        self.assertEqual(data,self.pcm(value)[0])
        first,second,strong,third=[pcm[n*22050*2:n*22050*2+3000*2] for n in range(4)]
        self.assertNotEqual(first,second)
        self.assertEqual(first,third)
        self.assertGreater(sum(v*v for v in strong),sum(v*v for v in first))
        reversed_score=copy.deepcopy(value); reversed_score['bars'][0]['tracks']['kick'].reverse()
        self.assertEqual(data,self.pcm(reversed_score)[0])
        other_seed=copy.deepcopy(value);other_seed['seed']+=1
        self.assertNotEqual(data,self.pcm(other_seed)[0])
        wrong=copy.deepcopy(value);wrong['engine']='sample-0.1.0'
        self.assertEqual(self.call('/api/sound-lab/validate','POST',wrong)[0],400)
        wrong=copy.deepcopy(value);wrong['render']['instrument_bank']=self.kit_id
        self.assertEqual(self.call('/api/sound-lab/validate','POST',wrong)[0],400)
        original=score()
        status,record=self.call('/api/sound-lab/projects','POST',dict(score=value,source=original))
        self.assertEqual(status,201,record)
        self.assertEqual(record['source'],original)
        self.assertEqual(record['score']['render']['instrument_bank'],self.layered_id)
        self.assertEqual(self.call('/api/sound-lab/projects/'+record['id'],'DELETE',dict(version=record['version']))[0],200)
        content=self.layered_path.read_bytes()
        try:
            self.layered_path.write_bytes(content[:-1]+bytes([content[-1]^1]))
            self.assertEqual(self.call('/api/sound-lab/validate','POST',value)[0],400)
        finally: self.layered_path.write_bytes(content)

    def test_exp03c_closed_hat_choke(self):
        value=score();value.update(engine='sample-0.2.0',render=dict(instrument_bank=self.layered_id))
        value['bars']=[dict(bar=1,tracks={'hat_open':[[0,95]]}),dict(bar=2,silence=True,tracks={})]
        _,_,open_pcm=self.pcm(value)
        self.assertTrue(any(open_pcm[10000*2:15000*2]))
        value['bars'][0]['tracks']['hat_closed']=[[1,95]]
        _,_,closed_pcm=self.pcm(value)
        self.assertFalse(any(closed_pcm[10000*2:15000*2]))
        self.assertFalse(any(closed_pcm[88200*2:]))
        value['bars'][0]['tracks']['hat_closed']=[[0,95]]
        _,_,simultaneous=self.pcm(value)
        del value['bars'][0]['tracks']['hat_open']
        self.assertEqual(simultaneous,self.pcm(value)[2])
        value['bars'][0]['tracks']={'hat_open':[[0,95]]}
        value['controls']=[dict(bar=1,step=1,action='cut_all_tails',fade_ms=8)]
        _,_,cut=self.pcm(value)
        self.assertFalse(any(cut[5513*2:]))

    def test_exp03_long_sample_score_when_supported(self):
        caps=self.call('/api/sound-lab/capabilities')[1]['limits']
        if caps.get('bars',32)<182 or caps['seconds']<355.13:
            self.skipTest('Apply long-score patch to exercise 182 bars')
        value=score(); value.update(engine='sample-0.1.0',render=dict(instrument_bank=self.kit_id))
        value['timing']['bpm']=123
        value['bars']=[dict(bar=i+1,tracks={'kick':[[0,90]]}) for i in range(182)]
        req=Request(f'http://127.0.0.1:{self.port}/api/sound-lab/render',method='POST',
                    headers={'Content-Type':'application/json'},data=json.dumps(value).encode())
        with urlopen(req,timeout=90) as response:
            with wave.open(io.BytesIO(response.read())) as w:
                self.assertEqual(w.getnframes(),round(182*4*60/123*44100))
                w.setpos(round(181*4*60/123*44100))
                self.assertTrue(any(w.readframes(3000)))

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
                     lambda s: s.update(bars=[dict(bar=i+1, tracks={}) for i in range(257)])]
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
        value['bars'] = [dict(bar=i+1, tracks={}) for i in range(71)]
        self.assertEqual(self.call('/api/sound-lab/validate', 'POST', value)[0], 400)

    def test_long_score_import_render_save(self):
        # Original synthetic fixture: tests capacity without copying a musical work.
        value = score()
        value['title'] = 'Long score capacity fixture'
        value['timing']['bpm'] = 123
        value['bars'] = [dict(bar=i+1, label=f'Capacity test {i+1}', tracks={}) for i in range(182)]
        for item in value['bars'][:8]:
            item['silence'] = True
        for item in value['bars'][8:]:
            item['tracks'] = {'kick': [[0,80],[3,80],[8,80],[11,80]],
                              'snare': [[4,90],[12,90]],
                              'hat_closed': [[i,60] for i in range(0,16,2)]}
        caps = self.call('/api/sound-lab/capabilities')[1]['limits']
        self.assertEqual(caps['bars'], 256)
        self.assertEqual(caps['seconds'], 420)
        status, validated = self.call('/api/sound-lab/validate', 'POST', value)
        self.assertEqual(status, 200, validated)
        normalized = validated['score']
        self.assertEqual(normalized['bars'], value['bars'])
        source_text = json.dumps(value, indent=2, ensure_ascii=False)
        # Valid whitespace is retained as part of the original source; exercise the larger envelope.
        source_text += ' ' * max(0, 220000-len(source_text.encode()))
        payload = dict(score=normalized, source=value, source_text=source_text)
        self.assertGreater(len(json.dumps(payload).encode()), 262144)
        status, saved = self.call('/api/sound-lab/projects', 'POST', payload)
        self.assertEqual(status, 201, str(saved)[:400])
        try:
            status, recovered = self.call('/api/sound-lab/projects/'+saved['id'])
            self.assertEqual(status, 200)
            self.assertEqual(recovered['source_text'], source_text)
            self.assertEqual(recovered['score']['bars'], value['bars'])
            request = Request(f'http://127.0.0.1:{self.port}/api/sound-lab/render',
                              data=json.dumps(normalized).encode(), headers={'Content-Type':'application/json'}, method='POST')
            with urlopen(request, timeout=90) as response:
                data = response.read()
            with wave.open(io.BytesIO(data)) as audio:
                self.assertEqual(audio.getnframes(), round(182*4*60/123*44100))
                self.assertEqual(audio.getnchannels(), 2)
                self.assertEqual(audio.getframerate(), 44100)
                self.assertFalse(any(audio.readframes(44100)))
                audio.setpos(round(181*4*60/123*44100))
                self.assertTrue(any(audio.readframes(44100)))
        finally:
            self.call('/api/sound-lab/projects/'+saved['id'], 'DELETE', {'version':saved['version']})

    def fixture(self):
        return json.loads((ROOT / 'apps/audio/web/assets/sound-lab/killer_bunny_groove_original.json').read_text())

    def pcm(self, value):
        status, data = self.call('/api/sound-lab/render', 'POST', value)
        self.assertEqual(status, 200, data)
        with wave.open(io.BytesIO(data)) as audio:
            frames = audio.getnframes()
            samples = array.array('h', audio.readframes(frames))
        return data, frames, samples

    def test_exp02_original_fidelity_cut_and_provenance(self):
        original = self.fixture()
        status, result = self.call('/api/sound-lab/validate', 'POST', original)
        self.assertEqual(status, 200, result)
        normalized = result['score']
        self.assertEqual(normalized['seed'], 20261204)
        self.assertEqual([sum(map(len, b['tracks'].values())) for b in normalized['bars']], [14,15,25,23,0,1])
        self.assertEqual(normalized['bars'][3]['tracks']['tom'], original['bars'][3]['tracks']['tom_high'])
        self.assertEqual(result['report']['provenance']['events'], 78)
        self.assertEqual(original, self.fixture())
        data, frames, samples = self.pcm(original)
        self.assertEqual(frames, 835579)
        self.assertEqual(data, self.pcm(original)[0])
        cut = round((3*4+14/4)*60/76*44100)
        epilogue = round((5*4+8/4)*60/76*44100)
        self.assertTrue(any(samples[cut*2-800:cut*2]))
        self.assertFalse(any(samples[cut*2:epilogue*2]))
        self.assertTrue(any(samples[epilogue*2:]))
        source_text = json.dumps(original, indent=2)
        status, record = self.call('/api/sound-lab/projects', 'POST', dict(score=normalized, source=original, source_text=source_text))
        self.assertEqual(status, 201, record)
        import hashlib
        self.assertEqual(record['source_bytes_sha256'], hashlib.sha256(source_text.encode()).hexdigest())
        revised = copy.deepcopy(normalized)
        revised['title'] = 'Edição'
        saved = self.call('/api/sound-lab/projects/'+record['id'], 'PUT', dict(version=1, score=revised))[1]
        self.assertEqual(saved['source'], original)
        self.assertEqual(saved['normalized_source'], normalized)
        self.assertEqual(saved['score']['controls'], original['controls'])
        self.assertEqual(saved['source_text'], source_text)
        self.assertNotEqual(saved['provenance']['normalized_sha256'],record['provenance']['normalized_sha256'])
        self.assertEqual(saved['provenance']['musical_sha256'],record['provenance']['musical_sha256'])

    def test_exp02_wav_hash_and_later_attacks_survive_cut(self):
        import hashlib
        value=self.fixture()
        request=Request(f'http://127.0.0.1:{self.port}/api/sound-lab/render',data=json.dumps(value).encode(),headers={'Content-Type':'application/json'})
        with urlopen(request) as response:
            data=response.read()
            self.assertEqual(response.headers['X-Sound-Lab-Wav-SHA256'],hashlib.sha256(data).hexdigest())
        value['bars'][3]['tracks']['rim']=[[15,90]]
        _,_,samples=self.pcm(value)
        later=round((3*4+15/4)*60/76*44100)*2
        self.assertTrue(any(samples[later:later+4000]))

    def test_exp02_strict_diagnostics(self):
        mutations = [lambda s:s.update(seed=1), lambda s:s['render'].update(channels=1),
            lambda s:s['render'].update(sample_rate_hz=44100.5),lambda s:s['render'].update(master_gain=1.1),
            lambda s:s['render'].update(instrument_bank='other'),lambda s:s['render'].update(reverb=1),
            lambda s:s['timing'].update(bar_count=7),lambda s:s['timing'].update(unit='seconds'),
            lambda s:s['event_encoding'].update(step_index_base=1),lambda s:s['instruments'][0].update(gain=-1),
            lambda s:s['instruments'][0].update(pan=2),lambda s:s['instruments'][0].update(id='unknown'),
            lambda s:s['instruments'].append(dict(id='tom')),lambda s:s['bars'][3]['tracks'].update(tom=[[1,50]]),
            lambda s:s['controls'][0].update(action='shell'),lambda s:s['controls'][0].update(fade_ms=-1),
            lambda s:s['bars'][3]['tracks']['kick'].append([14,50]),lambda s:s.update(engine='other'),
            lambda s:s.update(controls=s['controls']*2),lambda s:s.update(unknown_audio_parameter=True)]
        for mutate in mutations:
            value=self.fixture();mutate(value)
            status, result=self.call('/api/sound-lab/validate','POST',value)
            self.assertEqual(status,400,result)
            self.assertFalse(result['report']['valid'])
            self.assertIn('path',result['report']['diagnostics'][0])
        self.assertEqual(self.call('/api/sound-lab/capabilities')[1]['engine'],'procedural-0.2.0')

    def test_exp02_gain_pan_master_and_empty_bar_tails(self):
        value=score();value['engine']='procedural-0.2.0'
        value['bars']=[dict(bar=1,tracks={'snare':[[0,60]]})]
        value['instruments']=[dict(id='snare',gain=1,pan=-1)]
        value['render']=dict(master_gain=1)
        _,_,full=self.pcm(value)
        self.assertFalse(any(full[1::2]))
        value['render']['master_gain']=.5
        _,_,half=self.pcm(value)
        self.assertAlmostEqual(max(map(abs,half))/max(map(abs,full)),.5,places=3)
        value['instruments'][0]['gain']=0
        self.assertFalse(any(self.pcm(value)[2]))
        value['instruments'][0].update(gain=1,pan=1)
        self.assertFalse(any(self.pcm(value)[2][0::2]))
        value=score();value['bars'][1].pop('silence')
        _,_,tails=self.pcm(value)
        self.assertTrue(any(tails[176400:180400]))
        value=self.fixture();value['controls'][0]['fade_ms']=0
        no_fade=self.pcm(value)[2]
        faded=self.pcm(self.fixture())[2]
        cut=round((3*4+14/4)*60/76*44100)*2
        self.assertGreater(sum(abs(x) for x in no_fade[cut-700:cut]), sum(abs(x) for x in faded[cut-700:cut]))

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

    def test_instrument_layers(self):
        base = score()
        bass = dict(format='SIS-SOUND-BASS', version='0.1.0', title='Bass original',
                    instrument='bass', timbre='procedural-finger-v1', timing=copy.deepcopy(base['timing']),
                    bar_count=1, notes=[dict(step=0,pitch=28,velocity=100,duration_steps=4)])
        prefix = '/api/sound-lab/'
        status, result = self.call(prefix+'bass/validate','POST',bass)
        self.assertEqual(status,200,result)
        status, data = self.call(prefix+'bass/render','POST',bass)
        self.assertEqual(status,200)
        self.assertEqual(data,self.call(prefix+'bass/render','POST',bass)[1])
        with wave.open(io.BytesIO(data)) as w:
            self.assertEqual((w.getframerate(),w.getnchannels(),w.getnframes()),(44100,2,88200))
            pcm = array.array('h',w.readframes(w.getnframes()))
            self.assertTrue(any(pcm[:44100]))
            self.assertFalse(any(pcm[44100:]))
        invalid=copy.deepcopy(bass)
        invalid['notes'].append(dict(step=2,pitch=32,velocity=100,duration_steps=2))
        self.assertEqual(self.call(prefix+'bass/validate','POST',invalid)[0],400)
        arr=dict(format='SIS-SOUND-ARRANGEMENT',version='0.1.0',title='Teste de camadas',
                 timing=copy.deepcopy(base['timing']),bar_count=4,layers=[
                 dict(kind='percussion',start_bar=1,gain=0.7,pan=0,mute=False,score=base),
                 dict(kind='bass',start_bar=4,gain=0.8,pan=0,mute=False,score=bass)])
        legacy_before=self.call(prefix+'render','POST',base)[1]
        status, mixed=self.call(prefix+'arrangement/render','POST',arr)
        self.assertEqual(status,200)
        self.assertEqual(mixed,self.call(prefix+'arrangement/render','POST',arr)[1])
        with wave.open(io.BytesIO(mixed)) as w:
            self.assertEqual(w.getnframes(),352800)
            w.setpos(264600)
            self.assertTrue(any(w.readframes(44100)))
        arr['layers'][1]['mute']=True
        status, muted=self.call(prefix+'arrangement/render','POST',arr)
        self.assertEqual(status,200)
        with wave.open(io.BytesIO(muted)) as w:
            w.setpos(264600)
            self.assertFalse(any(w.readframes(88200)))
        # Both instruments active at the same musical instant, then mute bass.
        arr['layers'][1].update(start_bar=1,mute=False)
        status, overlap=self.call(prefix+'arrangement/render','POST',arr)
        self.assertEqual(status,200)
        arr['layers'][1]['mute']=True
        self.assertNotEqual(overlap,self.call(prefix+'arrangement/render','POST',arr)[1])
        self.assertEqual(legacy_before,self.call(prefix+'render','POST',base)[1])
        arr['layers'][1]['score']['timing']['bpm']=90
        self.assertEqual(self.call(prefix+'arrangement/validate','POST',arr)[0],400)
        arr['layers'][1]['score']['timing']['bpm']=120
        arr['layers'][1]['start_bar']=5
        self.assertEqual(self.call(prefix+'arrangement/validate','POST',arr)[0],400)
        status, page = self.call('/sound-lab-layers.html')
        self.assertEqual(status,200)
        self.assertIn(b'id="bass"',page)


if __name__ == '__main__':
    unittest.main()
