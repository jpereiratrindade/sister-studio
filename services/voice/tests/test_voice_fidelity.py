"""Exercise real C++/FFmpeg orchestration with an isolated ASR HTTP fixture."""
import hashlib
import json
import socketserver
import subprocess
import sys
import tempfile
import threading
import unittest
from http.server import BaseHTTPRequestHandler
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import MagicMock, patch

import numpy as np
import soundfile as sf
from fastapi import HTTPException

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import app
from engines import inference_worker as worker

OWNER = '00000000-0000-4000-8000-000000000001'
GENERATION = '00000000-0000-4000-8000-000000000003'
TEST_ROOT = app.WORKSPACE / 'var/tests'
TEST_ROOT.mkdir(parents=True, exist_ok=True)


class FidelityTests(unittest.TestCase):
    def test_actual_wave_is_transcribed_independently_and_reports_are_reviewable(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            owner = root / OWNER
            owner.mkdir()
            wav = owner / f'{GENERATION}.wav'
            sf.write(wav, np.zeros(60000), 24000)
            execution = wav.with_suffix('.execution.json')
            execution.write_text(json.dumps({'schema': 'sister.voice-execution/1.0',
                'generation_id': GENERATION, 'segments': [
                    {'text': 'Passone', 'duration_seconds': 1, 'pause_after_seconds': .5},
                    {'text': 'performatividade', 'duration_seconds': 1, 'pause_after_seconds': 0}]}))
            original_hash = hashlib.sha256(wav.read_bytes()).hexdigest()
            original_execution = execution.read_bytes()
            calls = []
            entered, release = threading.Event(), threading.Event()

            class Handler(BaseHTTPRequestHandler):
                def log_message(self, *args):
                    pass

                def do_POST(self):
                    payload = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
                    calls.append(payload)
                    assert set(payload) == {'audio_path', 'language', 'word_timestamps'}
                    assert payload['word_timestamps'] is True
                    assert abs(sf.info(payload['audio_path']).duration - 1) < .001
                    entered.set()
                    assert release.wait(10)
                    text = 'Passione' if len(calls) == 1 else 'tolerância'
                    data = json.dumps({'text': text, 'chunks': [{'text': text, 'timestamp': [0, .8]}],
                                       'model': 'fixture-asr', 'revision': 'fixture',
                                       'timestamp_granularity': 'word'}).encode()
                    self.send_response(200)
                    self.send_header('Content-Length', str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)

            socket = root / 'asr.sock'
            server = socketserver.UnixStreamServer(str(socket), Handler)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            command = [str(app.VOICE_FIDELITY_TOOL), str(root), OWNER, GENERATION, 'analyze', str(socket)]
            try:
                process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
                self.assertTrue(entered.wait(10))
                # Another analysis and deletion cannot race the running analysis.
                duplicate = subprocess.run(command, capture_output=True, text=True)
                self.assertEqual(duplicate.returncode, 73)
                with patch('app.OUTPUTS', root), patch('app.authdb.delete_generation') as delete:
                    with self.assertRaises(HTTPException) as error:
                        app.excluir_saida(GENERATION, actor={'user_id': OWNER})
                    self.assertEqual(error.exception.status_code, 409)
                    delete.assert_not_called()
                release.set()
                out, err = process.communicate(timeout=20)
                self.assertEqual(process.returncode, 0, err)
                self.assertEqual(json.loads(out)['status'], 'complete')
                self.assertEqual(len(calls), 2)
                self.assertTrue(all(not Path(call['audio_path']).exists() for call in calls))
                report = wav.with_suffix('.fidelity.json')
                data = json.loads(report.read_text())
                self.assertEqual(data['audio_sha256'], original_hash)
                self.assertEqual(hashlib.sha256(wav.read_bytes()).hexdigest(), original_hash)
                self.assertEqual(execution.read_bytes(), original_execution)
                self.assertEqual(data['segments'][1]['differences'][0]['interval']['start_seconds'], 1.5)
                self.assertIsNone(data['linguistic_approval'])
                self.assertNotIn(str(root), report.read_text())
                self.assertEqual(report.stat().st_mode & 0o777, 0o600)
                record = {'audio_path': str(wav), 'subtitle_path': str(wav.with_suffix('.srt'))}
                with patch('app.OUTPUTS', root), patch('app.authdb.generation_for', return_value=record):
                    app.revisar_fidelidade(GENERATION, app.FidelityReview(segment_index=0,
                        status='speech_error', notes='Ouvi Passione.'), actor={'user_id': OWNER})
                    review = app.obter_fidelidade(GENERATION, actor={'user_id': OWNER})
                    self.assertEqual(review['segments'][0]['human_review']['status'], 'speech_error')
                    self.assertEqual(review['segments'][0]['recognized_text'], 'Passione')
                    with self.assertRaises(HTTPException) as error:
                        app.aprovar_fidelidade(GENERATION, actor={'user_id': OWNER})
                    self.assertEqual(error.exception.status_code, 400)
                    for index in (0, 1):
                        app.revisar_fidelidade(GENERATION, app.FidelityReview(segment_index=index,
                            status='no_issue_heard', notes='Escuta de teste.'), actor={'user_id': OWNER})
                    approved = app.aprovar_fidelidade(GENERATION, actor={'user_id': OWNER})
                    self.assertEqual(approved['human_approval']['status'], 'approved_by_operator')
                    self.assertIsNone(approved['linguistic_approval'])
                    # Editing a review invalidates manual approval, without changing the ASR.
                    changed = app.revisar_fidelidade(GENERATION, app.FidelityReview(segment_index=0,
                        status='uncertain'), actor={'user_id': OWNER})
                    self.assertEqual(changed['human_approval']['status'], 'pending')
                    self.assertEqual(changed['segments'][0]['recognized_text'], 'Passione')
                    response = app.obter_fidelidade(GENERATION, download=True, actor={'user_id': OWNER})
                    self.assertIn('attachment', response.headers['content-disposition'])
                    with self.assertRaises(HTTPException) as error:
                        app.aprovar_fidelidade(GENERATION,actor={'user_id':OWNER})
                    self.assertEqual(error.exception.status_code,400)
                    for index in (0,1):
                        app.revisar_fidelidade(GENERATION,app.FidelityReview(segment_index=index,
                            status='no_issue_heard',notes='Escuta realizada.'),actor={'user_id':OWNER})
                    approved=app.aprovar_fidelidade(GENERATION,actor={'user_id':OWNER})
                    self.assertEqual(approved['human_approval']['status'],'approved_by_operator')
                    self.assertIsNone(approved['linguistic_approval'])
                    changed=app.revisar_fidelidade(GENERATION,app.FidelityReview(segment_index=0,
                        status='uncertain'),actor={'user_id':OWNER})
                    self.assertEqual(changed['human_approval']['status'],'pending')
                subprocess.run(command, capture_output=True, text=True, check=True)
                self.assertEqual(len(calls), 2, 'Completed evidence must not be silently regenerated')
                with patch('app.authdb.generation_for', return_value=None):
                    for action in (app.obter_fidelidade, app.avaliar_fidelidade):
                        with self.assertRaises(HTTPException) as error:
                            action(GENERATION, actor={'user_id': 'other'})
                        self.assertEqual(error.exception.status_code, 404)
                with patch('app.OUTPUTS', root), patch('app.authdb.delete_generation', return_value=record):
                    app.excluir_saida(GENERATION, actor={'user_id': OWNER})
                self.assertFalse(report.exists())
                self.assertFalse(execution.exists())
            finally:
                release.set()
                if process.poll() is None:
                    process.kill()
                    process.communicate()
                server.shutdown()
                server.server_close()
                thread.join(5)

    def test_missing_asr_is_not_a_pass_and_wave_is_preserved(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            owner = root / OWNER
            owner.mkdir()
            wav = owner / f'{GENERATION}.wav'
            sf.write(wav, np.zeros(2400), 24000)
            wav.with_suffix('.execution.json').write_text(json.dumps({
                'schema': 'sister.voice-execution/1.0', 'generation_id': GENERATION,
                'segments': [{'text': 'controle', 'duration_seconds': .1, 'pause_after_seconds': 0}]}))
            result = subprocess.run([str(app.VOICE_FIDELITY_TOOL), str(root), OWNER, GENERATION,
                'analyze', str(root / 'missing.sock')], capture_output=True, text=True, check=True)
            self.assertEqual(json.loads(result.stdout)['status'], 'unavailable')
            report = json.loads(wav.with_suffix('.fidelity.json').read_text())
            self.assertEqual(report['segments'][0]['status'], 'unavailable')
            self.assertIsNone(report['linguistic_approval'])
            self.assertTrue(wav.is_file())
            command = [str(app.VOICE_FIDELITY_TOOL), str(root), OWNER, GENERATION, 'review', str(root / 'missing.sock')]
            subprocess.run(command, input=json.dumps({'segment_index': 0, 'status': 'uncertain',
                'notes': 'Revisão preservada entre tentativas.'}), capture_output=True, text=True, check=True)
            calls = []

            class Handler(BaseHTTPRequestHandler):
                def log_message(self, *args):
                    pass

                def do_POST(self):
                    self.rfile.read(int(self.headers['Content-Length']))
                    calls.append(1)
                    text = '' if len(calls) == 1 else 'controle'
                    body = json.dumps({'text': text, 'chunks': [], 'timestamp_granularity': 'word'}).encode()
                    self.send_response(200)
                    self.send_header('Content-Length', str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)

            server = socketserver.UnixStreamServer(str(root / 'missing.sock'), Handler)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            command[4] = 'analyze'
            try:
                for expected in ('unavailable', 'complete'):
                    response = subprocess.run(command, capture_output=True, text=True, check=True)
                    self.assertEqual(json.loads(response.stdout)['status'], expected)
                updated = json.loads(wav.with_suffix('.fidelity.json').read_text())
                self.assertEqual(len(calls), 2, 'Empty ASR must remain retryable')
                self.assertEqual(updated['segments'][0]['human_review']['status'], 'uncertain')
            finally:
                server.shutdown()
                server.server_close()
                thread.join(5)

    def test_worker_requests_word_timestamps_without_script_or_prompt(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            audio = Path(temporary) / 'audio.wav'
            sf.write(audio, np.zeros(2400), 24000)
            pipeline = MagicMock(return_value={'text': 'controle', 'chunks': []})
            pipeline.feature_extractor.sampling_rate = 16000
            pipeline.model = SimpleNamespace(config=SimpleNamespace(_commit_hash='test-revision'))
            with patch.object(worker, 'get_whisper_pipeline', return_value=pipeline):
                result = worker.transcribe(worker.TranscribeRequest(audio_path=str(audio), word_timestamps=True))
            self.assertEqual(pipeline.call_args.kwargs['return_timestamps'], 'word')
            self.assertEqual(pipeline.call_args.kwargs['batch_size'], 1)
            self.assertEqual(set(pipeline.call_args.kwargs['generate_kwargs']), {'task', 'language'})
            self.assertEqual(result['timestamp_granularity'], 'word')
            self.assertEqual(result['revision'], 'test-revision')
            waveform = pipeline.call_args.args[0]
            self.assertEqual(waveform['sampling_rate'], 16000)
            self.assertEqual(waveform['raw'].shape, (1600,))
            self.assertEqual(waveform['raw'].dtype, np.float32)
