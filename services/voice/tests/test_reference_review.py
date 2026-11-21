import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np
import soundfile as sf
from fastapi import HTTPException

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import app

OWNER='00000000-0000-4000-8000-000000000001'
PROFILE='00000000-0000-4000-8000-000000000009'
TEST_ROOT=app.WORKSPACE/'var/tests'
TEST_ROOT.mkdir(parents=True, exist_ok=True)


class ReferenceReviewTests(unittest.TestCase):
    def test_owned_legacy_reference_is_supported_but_other_owner_is_rejected(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root=Path(temporary)
            voices=root/'voices'
            voices.mkdir()
            base=root/'legacy'
            legacy=base/'var/voices'/OWNER
            legacy.mkdir(parents=True)
            audio=legacy/f'{PROFILE}.reference.wav'
            sf.write(audio,np.zeros(24000),24000)
            with patch('app.VOICES',voices), patch('app.BASE',base):
                details=app.inspecionar_referencia(OWNER,audio,'Texto conferível.')
                self.assertEqual(details['selection'],'full_reference')
                with self.assertRaises(HTTPException) as error:
                    app.inspecionar_referencia('00000000-0000-4000-8000-000000000008',audio,'Texto.')
                self.assertEqual(error.exception.status_code,502)

    def test_reference_snapshot_confirmation_and_actual_generation_dispatch(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root=Path(temporary)
            voices=root/'voices'
            owner=voices/OWNER
            owner.mkdir(parents=True)
            outputs=root/'outputs'
            outputs.mkdir()
            reference=owner/f'{PROFILE}.reference.wav'
            sf.write(reference,np.zeros(48000),24000)
            profile={'reference_path':str(reference),'reference_text':'Transcrição antiga.'}
            calls=[]
            def synthesize(items, ref, text, manifest, **kwargs):
                calls.append((ref,text,kwargs))
                for _, output in items:
                    sf.write(output,np.zeros(2400),24000)
                return None
            with patch('app.VOICES',voices), patch('app.OUTPUTS',outputs), \
                 patch('app.authdb.voice_for',return_value=profile), \
                 patch('app.authdb.add_generation'), patch('app.executar_qwen',side_effect=synthesize) as infer:
                details=app.detalhes_referencia(PROFILE,actor={'user_id':OWNER})
                self.assertEqual(details['selection'],'full_reference')
                self.assertEqual(details['audio_sha256'],hashlib.sha256(reference.read_bytes()).hexdigest())
                self.assertNotIn(str(root),json.dumps(details))
                request={'text':'Projetos Político-Pedagógicos.','language':'portuguese',
                         'voice':f'profile:{PROFILE}','engine':'qwen3-tts-1.7b-base',
                         'reference_transcript':'Transcrição corrigida.','reference_audio_sha256':details['audio_sha256'],
                         'actor':{'user_id':OWNER}}
                with self.assertRaises(HTTPException) as error:
                    app.gerar_audio(**request)
                self.assertEqual(error.exception.status_code,400)
                infer.assert_not_called()
                request['reference_confirmed']=True
                result=app.gerar_audio(**request)
                self.assertEqual(result['human_approval'],'pending')
                self.assertEqual(calls[-1][1],'Transcrição corrigida.')
                self.assertTrue(calls[-1][2]['non_streaming_mode'])
                self.assertTrue(calls[-1][2]['reference_confirmed'])
                sf.write(reference,np.ones(48000)*.1,24000)
                with self.assertRaises(HTTPException) as error:
                    app.gerar_audio(**request)
                self.assertEqual(error.exception.status_code,409)
                self.assertEqual(infer.call_count,1)
            with patch('app.authdb.voice_for',return_value=None):
                with self.assertRaises(HTTPException) as error:
                    app.detalhes_referencia(PROFILE,actor={'user_id':'other'})
                self.assertEqual(error.exception.status_code,404)

    def test_long_manual_transcript_is_not_replaced_or_cropped(self):
        from fastapi import UploadFile
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root=Path(temporary)
            voices=root/'voices'
            voices.mkdir()
            def normalize(source,target):
                sf.write(target,np.zeros(24000),24000)
                return {'duration':26,'warnings':[]}
            source=root/'source.wav'
            source.write_bytes(b'fixture')
            with source.open('rb') as stream, patch('app.VOICES',voices), \
                 patch('app.normalizar_amostra_voz',side_effect=normalize), \
                 patch('app.authdb.next_voice_name',return_value='Voz'), patch('app.authdb.add_voice') as save, \
                 patch('app.transcrever_via_worker',side_effect=AssertionError('Manual transcript must not trigger ASR')):
                app.exportar_voz(UploadFile(filename='source.wav',file=stream),language='portuguese',
                    reference_text='Transcrição manual conferida.',actor={'user_id':OWNER})
            self.assertEqual(save.call_args.args[-1],'Transcrição manual conferida.')
            self.assertEqual(list(voices.rglob('*.qwen.*')),[])
