import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import uuid
import wave

WORKSPACE = Path(__file__).resolve().parents[3]
TOOL = WORKSPACE / 'apps/audio/build/sister_voice_jobs'
OWNER = '00000000-0000-4000-8000-000000000001'
OTHER = '00000000-0000-4000-8000-000000000002'


class HistoryTests(unittest.TestCase):
    def test_retention_owner_isolation_summary_and_delete(self):
        base = WORKSPACE / 'var/tests'
        base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            root = Path(tmp) / 'transcription_jobs'
            job = str(uuid.uuid4())

            def run(action, owner=OWNER, payload=None):
                args = [str(TOOL), str(root), owner, action]
                if action != 'list':
                    args.append(job)
                if action == 'start':
                    args.append(str(os.getpid()))
                return subprocess.run(args, input=json.dumps(payload) if payload else None,
                                      capture_output=True, text=True)

            self.assertEqual(run('start').returncode, 0)
            self.assertEqual(run('delete').returncode, 73)
            self.assertEqual(run('complete', payload={'text': 'private fixture'}).returncode, 0)
            (root / OWNER / job / 'finished').write_text('1')
            listing = json.loads(run('list').stdout)
            self.assertEqual(len(listing), 1)
            self.assertIsNone(listing[0]['result'])
            self.assertNotIn('private fixture', json.dumps(listing))
            self.assertEqual(json.loads(run('list', OTHER).stdout), [])
            self.assertIsNone(json.loads(run('status', OTHER).stdout))
            self.assertEqual(json.loads(run('status').stdout)['result']['text'], 'private fixture')
            self.assertEqual(run('delete', OTHER).returncode, 0)
            self.assertTrue((root / OWNER / job / 'result.json').exists())
            self.assertEqual(run('delete').returncode, 0)
            self.assertEqual(json.loads(run('list').stdout), [])

    def test_saved_audio_is_private_owner_scoped_and_deleted_with_job(self):
        base = WORKSPACE / 'var/tests'
        base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            root=Path(tmp)/'transcription_jobs';voices=Path(tmp)/'voices';(voices/OWNER).mkdir(parents=True)
            audio=voices/OWNER/'normalized.wav'
            with wave.open(str(audio),'wb') as wav:
                wav.setparams((1,2,24000,0,'NONE','not compressed'));wav.writeframes(b'\0\0'*240)
            job=str(uuid.uuid4())
            def run(action, owner=OWNER, extras=(), payload=None):
                return subprocess.run([str(TOOL),str(root),owner,action,job,*extras],input=payload,text=True,capture_output=True)
            self.assertEqual(run('start',extras=[str(os.getpid())]).returncode,0)
            self.assertNotEqual(run('attach-audio',OTHER,[str(audio),str(voices)]).returncode,0)
            self.assertEqual(run('attach-audio',extras=[str(audio),str(voices)]).returncode,0)
            saved=root/OWNER/job/'audio.wav'
            self.assertEqual(saved.stat().st_mode & 0o777,0o600)
            self.assertEqual(run('complete',payload='{"text":"fixture"}').returncode,0)
            self.assertTrue(json.loads(run('status').stdout)['audio_available'])
            self.assertEqual(run('delete').returncode,0);self.assertFalse(saved.exists())
            self.assertEqual(run('start',extras=[str(os.getpid())]).returncode,0)
            self.assertEqual(run('attach-audio',extras=[str(audio),str(voices)]).returncode,0)
            self.assertEqual(run('cancel').returncode,0)
            self.assertEqual(run('complete',payload='{"text":"cancelled"}').returncode,0)
            self.assertFalse(saved.exists())

class ReviewTests(unittest.TestCase):
    def test_review_is_separate_versioned_owner_scoped_and_preserves_original(self):
        base=WORKSPACE/'var/tests';base.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(dir=base) as tmp:
            root=Path(tmp)/'transcription_jobs';job=str(uuid.uuid4())
            def run(action,payload=None,owner=OWNER):
                args=[str(TOOL),str(root),owner,action,job]
                if action=='start':args.append(str(os.getpid()))
                return subprocess.run(args,input=json.dumps(payload) if payload is not None else None,text=True,capture_output=True)
            source={'audio_seconds':30,'speaker_analysis':{'segments':[{'text':'Texto original','start_seconds':1,'end_seconds':4,'speaker':{'status':'unidentified'},'human_review':{'status':'pending','profile_id':None,'label':None}}]}}
            self.assertEqual(run('start').returncode,0);self.assertEqual(run('complete',source).returncode,0)
            original=(root/OWNER/job/'result.json').read_bytes()
            payload={'version':0,'segments':[{'status':'corrected','label':'Pessoa','profile_id':None}],
                     'references':[{'label':'Pessoa','start_seconds':2,'end_seconds':7,'confirmed':True}]}
            self.assertEqual(run('save-review',payload,OTHER).returncode,76)
            self.assertEqual(json.loads(run('save-review',payload).stdout)['version'],1)
            self.assertEqual(run('save-review',payload).returncode,75)
            saved=json.loads(run('status').stdout)['result']
            self.assertEqual(saved['speaker_analysis']['segments'][0]['human_review']['label'],'Pessoa')
            self.assertEqual(saved['speaker_analysis']['segments'][0]['speaker']['status'],'unidentified')
            self.assertIn('Pessoa: Texto original',saved['srt'])
            self.assertEqual(saved['review_version'],1)
            self.assertEqual((root/OWNER/job/'result.json').read_bytes(),original)
            self.assertEqual((root/OWNER/job/'review.json').stat().st_mode&0o777,0o600)
            payload['version']=1;payload['references'][0]['end_seconds']=31
            self.assertEqual(run('save-review',payload).returncode,74)
            payload['references'][0]['end_seconds']=7;payload['references'][0]['confirmed']=False
            self.assertEqual(run('save-review',payload).returncode,74)
            payload['references']=[];payload['segments'][0]['parts']=[{'label':'A','text':'Changed'},{'label':'B','text':'original'}]
            self.assertEqual(run('save-review',payload).returncode,74)
            self.assertEqual(run('delete').returncode,0)
            self.assertFalse((root/OWNER/job/'review.json').exists())
