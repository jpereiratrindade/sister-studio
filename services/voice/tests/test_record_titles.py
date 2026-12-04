"""Titles use the real C++ sidecar policy and disappear with generated records."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from fastapi import HTTPException
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import app
OWNER='00000000-0000-4000-8000-000000000001'
RECORD='00000000-0000-4000-8000-000000000003'
class RecordTitleTests(unittest.TestCase):
 def test_generation_title_is_private_versioned_and_deleted_with_media(self):
  with tempfile.TemporaryDirectory(dir=app.WORKSPACE/'var/tests') as tmp:
   root=Path(tmp);owner=root/OWNER;owner.mkdir();audio=owner/'legacy-name.wav';subtitle=owner/'legacy-name.srt';audio.write_bytes(b'original');subtitle.write_text('original')
   row={'generation_id':RECORD,'text_content':'Texto original','duration_seconds':2,'engine':'qwen3-tts-0.6b-base','created_at':'2026-12-04T12:00:00Z','audio_path':str(audio),'subtitle_path':str(subtitle)}
   with patch.object(app,'OUTPUTS',root),patch.object(app.authdb,'generation_for',return_value=row),patch.object(app.authdb,'generations_for',return_value=[row]),patch.object(app,'vozes_com_rotulo',return_value=[]),patch.object(app.authdb,'delete_generation',return_value=row):
    saved=app.rename_generation(RECORD,{'title':'Abertura','version':0},actor={'user_id':OWNER})
    self.assertEqual(saved['version'],1)
    self.assertEqual(app.listar_arquivos(actor={'user_id':OWNER})['generated'][0]['name'],'Abertura')
    self.assertEqual(audio.read_bytes(),b'original')
    with self.assertRaises(HTTPException) as error:app.rename_generation(RECORD,{'title':'Obsoleto','version':0},actor={'user_id':OWNER})
    self.assertEqual(error.exception.status_code,409)
    app.excluir_saida(RECORD,actor={'user_id':OWNER})
    self.assertFalse(audio.exists());self.assertFalse((owner/(RECORD+'.label.json')).exists())
 def test_transcription_title_does_not_change_result(self):
  with tempfile.TemporaryDirectory(dir=app.WORKSPACE/'var/tests') as tmp:
   root=Path(tmp);job=root/OWNER/RECORD;job.mkdir(parents=True);(job/'state').write_text('completed');(job/'result.json').write_text('{"text":"original"}')
   with patch.object(app,'TRANSCRIPTION_JOBS',root),patch.object(app,'transcription_job',side_effect=lambda action,*args,**kwargs:[{'id':RECORD}] if action=='list' else {'id':RECORD}):
    app.rename_transcription(RECORD,{'title':'Reunião','version':0},actor={'user_id':OWNER})
    self.assertEqual(app.list_transcription_jobs(actor={'user_id':OWNER})[0]['title'],'Reunião')
    self.assertEqual(json.loads((job/'result.json').read_text()),{'text':'original'})
if __name__=='__main__':unittest.main()
