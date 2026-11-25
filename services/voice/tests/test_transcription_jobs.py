import json
import subprocess
import sys
import tempfile
import unittest
import uuid
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import app
from engines.transcription_progress import TranscriptionProgress
from fastapi import HTTPException

OWNER = "00000000-0000-4000-8000-000000000001"
ROOT = app.WORKSPACE / "var/tests"
ROOT.mkdir(parents=True, exist_ok=True)


class TranscriptionJobsTests(unittest.TestCase):
    def test_cancel_wins_completion_and_owner_cannot_read_other_job(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as tmp:
            root = Path(tmp) / "transcription_jobs"
            job = str(uuid.uuid4())
            def run(owner, action, payload=None):
                return subprocess.run([str(app.VOICE_JOBS_TOOL), str(root), owner, action, job,
                    *([str(__import__('os').getpid())] if action == 'start' else [])],
                    input=json.dumps(payload) if payload else None, text=True, capture_output=True, check=True)
            run(OWNER, 'start')
            progress = TranscriptionProgress(str(root / OWNER / job / 'cancel'), root)
            progress.update('speakers', 3, 10)
            self.assertEqual(json.loads(run(OWNER, 'status').stdout)['progress']['percent'], 30)
            other = "00000000-0000-4000-8000-000000000002"
            self.assertIsNone(json.loads(run(other, 'status').stdout))
            run(OWNER, 'cancel')
            with self.assertRaises(HTTPException):
                progress.check()
            state = json.loads(run(OWNER, 'complete', {'text':'must not persist'}).stdout)
            self.assertEqual(state['status'], 'cancelled')
            self.assertFalse((root / OWNER / job / 'result.json').exists())

    def test_progress_rejects_paths_outside_job_root(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as tmp:
            with self.assertRaises(HTTPException):
                TranscriptionProgress(str(Path(tmp) / 'cancel'), Path(tmp) / 'allowed')

    def test_tracked_inference_failure_marks_job_failed_and_resets_context(self):
        @app.tracked_transcription
        def inference(**kwargs):
            self.assertTrue(app._TRANSCRIBE_CANCEL.get().endswith('/cancel'))
            raise ValueError('fixture')
        with patch('app.transcription_job') as jobs:
            with self.assertRaises(ValueError):
                inference(actor={'user_id':OWNER}, job_id=str(uuid.uuid4()))
            self.assertEqual([call.args[0] for call in jobs.call_args_list], ['start','fail'])
            self.assertEqual(app._TRANSCRIBE_CANCEL.get(), '')

    def test_tracked_completion_persists_result_for_reconnection(self):
        @app.tracked_transcription
        def inference(**kwargs):
            return {'text':'fixture'}
        with patch('app.transcription_job', return_value={'status':'running'}) as jobs:
            inference(actor={'user_id':OWNER}, job_id=str(uuid.uuid4()))
            self.assertEqual([call.args[0] for call in jobs.call_args_list], ['start','status','complete'])
            self.assertEqual(jobs.call_args_list[-1].args[-1], {'text':'fixture'})
