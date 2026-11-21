"""Execution provenance without downloading models or generating neural audio."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import numpy as np
import soundfile as sf
import torch
from fastapi import HTTPException

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import app
from engines import inference_worker as worker

OWNER = '00000000-0000-4000-8000-000000000001'
GENERATION = '00000000-0000-4000-8000-000000000002'
TEST_ROOT = app.WORKSPACE / 'var/tests'
TEST_ROOT.mkdir(parents=True, exist_ok=True)


class ExecutionEvidenceTests(unittest.TestCase):
    def test_generation_records_exact_segments_and_cleans_up_if_database_fails(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            reference = root / 'reference.wav'
            sf.write(reference, np.zeros(2400), 24000)
            voice = {'reference_path': str(reference), 'reference_text': 'Minha referência.'}

            def generate(items, *args, **kwargs):
                for _, output in items:
                    sf.write(output, np.zeros(2400), 24000)
                return {'execution': {'effective': {'reference': {'transcript': 'Minha referência.'}}}}

            def synthesize():
                return app.gerar_audio(text='Um, com professores, completo.\n\nSegundo parágrafo.',
                    language='portuguese', voice=f'profile:{GENERATION}', engine='qwen3-tts-1.7b-base',
                    actor={'user_id': OWNER})

            with patch('app.OUTPUTS', root), patch('app.authdb.voice_for', return_value=voice), \
                 patch('app.executar_qwen', side_effect=generate), patch('app.authdb.add_generation') as add, \
                 patch('app.analisar_fidelidade', return_value={'status': 'complete'}), \
                 patch('app.inspecionar_referencia'):
                result = synthesize()
                self.assertEqual(result['execution_url'], f'/outputs/{result["id"]}.json')
                report = root / OWNER / f'{result["id"]}.execution.json'
                data = json.loads(report.read_text())
                self.assertEqual([s['text'] for s in data['segments']],
                                 ['Um, com professores, completo.', 'Segundo parágrafo.'])
                self.assertEqual([s['pause_after_seconds'] for s in data['segments']], [.65, 0])
                before = set((root / OWNER).iterdir())
                add.side_effect = RuntimeError('database unavailable')
                with self.assertRaises(RuntimeError):
                    synthesize()
                self.assertEqual(set((root / OWNER).iterdir()), before)

    def test_reference_pair_and_resolved_parameters_match_actual_inference(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            reference = root / 'profile.reference.wav'
            crop = root / 'profile.qwen.wav'
            transcript = root / 'profile.qwen.txt'
            sf.write(reference, np.zeros(4800), 24000)
            sf.write(crop, np.ones(2400) * .1, 24000)
            talker = torch.nn.Linear(1, 1)
            calls = []

            def generate(**kwargs):
                calls.append(kwargs)
                talker(torch.zeros(1, 1))
                return [np.zeros(2400)], 24000

            model = SimpleNamespace(
                model=SimpleNamespace(talker=talker), generate_voice_clone=generate,
                _merge_generate_kwargs=lambda **kwargs: {'top_k': 37, 'do_sample': True, **kwargs},
            )
            req = worker.SynthesisRequest(engine='qwen3-tts-1.7b-base', reference=str(reference),
                reference_text='Transcrição manual completa.', temperature=.6,
                items=[worker.SynthesisItem(text='Projetos Político-Pedagógicos.', output=str(root / 'out.wav'))])
            with patch.object(worker, 'get_qwen_model', return_value=model):
                # An audio-only crop must not silently inherit the full transcript.
                for content, selection in [(None, 'full_reference'), ('', 'full_reference'),
                                           ('Trecho reconhecido.', 'full_reference')]:
                    if content is not None:
                        transcript.write_text(content)
                    result = worker.synthesize(req)
                    evidence = result['execution']
                    self.assertEqual(evidence['effective']['reference']['selection'], selection)
                    expected = reference if selection == 'full_reference' else crop
                    self.assertEqual(calls[-1]['ref_audio'], str(expected.resolve()))
                    self.assertEqual(calls[-1]['ref_text'], evidence['effective']['reference']['transcript'])
                    self.assertEqual(calls[-1]['top_k'], evidence['effective']['parameters']['top_k'])
                    self.assertEqual(evidence['requested']['reference']['transcript'], req.reference_text)
                    self.assertEqual(evidence['observed_forward_calls'], 1)
                    self.assertNotIn(str(root), json.dumps(evidence))
                    self.assertFalse(talker._forward_hooks)
                self.assertIs(calls[-1]['non_streaming_mode'], True)
                self.assertEqual(evidence['effective']['reference']['selection'], 'full_reference')
                req.non_streaming_mode = False
                req.reference_confirmed = True
                changed = worker.synthesize(req)['execution']
                self.assertIs(calls[-1]['non_streaming_mode'], False)
                self.assertEqual(changed['effective']['reference']['confirmation'], 'user_reported_audio_text_match')
                self.assertIs(changed['effective']['parameters']['non_streaming_mode'], False)
                self.assertIs(changed['requested']['parameters']['non_streaming_mode'], False)

    def test_cpp_report_retention_owner_access_and_deletion(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            owner = root / OWNER
            owner.mkdir()
            wav, srt = owner / f'{GENERATION}.wav', owner / f'{GENERATION}.srt'
            wav.touch()
            srt.touch()
            evidence = {'engine': 'qwen3-tts-1.7b-base', 'worker': {'effective': {'seed': 42}},
                        'segments': [{'text': 'como professores, gestores e estudantes',
                                      'duration_seconds': 2, 'pause_after_seconds': .65}]}
            command = [str(app.VOICE_EXECUTION_TOOL), str(root), OWNER, GENERATION]
            subprocess.run(command, input=json.dumps(evidence), text=True, capture_output=True, check=True)
            report = wav.with_suffix('.execution.json')
            saved = report.read_text()
            self.assertEqual(report.stat().st_mode & 0o777, 0o600)
            data = json.loads(saved)
            self.assertEqual(data['evaluation']['pronunciation'], 'not_evaluated')
            self.assertEqual(data['segments'], evidence['segments'])
            self.assertEqual(data['subtitle']['source'], 'requested_script')
            # No overwrite or cleanup of an existing report on duplicate requests.
            self.assertNotEqual(subprocess.run(command, input=json.dumps(evidence), text=True,
                                               capture_output=True).returncode, 0)
            self.assertEqual(report.read_text(), saved)
            with patch('app.authdb.generation_for', return_value=None):
                with self.assertRaises(HTTPException) as caught:
                    app.baixar_saida(GENERATION, 'json', actor={'user_id': 'other'})
                self.assertEqual(caught.exception.status_code, 404)
            record = {'audio_path': str(wav), 'subtitle_path': str(srt)}
            with patch('app.authdb.generation_for', return_value=record):
                response = app.baixar_saida(GENERATION, 'json', actor={'user_id': OWNER})
                self.assertEqual(response.media_type, 'application/json')
                self.assertIn('attachment', response.headers['content-disposition'])
            with patch('app.authdb.delete_generation', return_value=record), patch('app.OUTPUTS', root):
                app.excluir_saida(GENERATION, actor={'user_id': OWNER})
            self.assertFalse(report.exists())
            self.assertFalse(wav.exists())
            self.assertFalse(srt.exists())

    def test_adapter_preserves_requested_reference_until_worker_selection(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            reference = root / 'profile.reference.wav'
            (root / 'profile.qwen.wav').touch()
            (root / 'profile.qwen.txt').write_text('Recorte ASR')
            with patch('app.executar_via_worker', return_value={'execution': {}}) as dispatch:
                app.executar_qwen([], reference, 'Transcrição manual', root / 'unused')
            self.assertEqual(dispatch.call_args.kwargs['reference'], reference)
            self.assertEqual(dispatch.call_args.kwargs['reference_text'], 'Transcrição manual')
