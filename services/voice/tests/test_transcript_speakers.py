import io
import json
import os
import subprocess
import sys
import tempfile
import threading
import unittest
import uuid
from http.server import BaseHTTPRequestHandler
from pathlib import Path
from socketserver import UnixStreamServer
from types import SimpleNamespace
from unittest.mock import MagicMock, patch

import numpy as np
import soundfile as sf
from fastapi import HTTPException, UploadFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import app
from engines import inference_worker as worker

OWNER = "00000000-0000-4000-8000-000000000001"
PROFILE = "00000000-0000-4000-8000-000000000009"
TEST_ROOT = app.WORKSPACE / "var/tests"
TEST_ROOT.mkdir(parents=True, exist_ok=True)


class TranscriptionTests(unittest.TestCase):
    def test_only_explicit_owned_profiles_are_sent_and_uploads_are_deleted(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            reference = root / "reference.wav"
            sf.write(reference, np.ones(48000) * .1, 24000)
            def normalize(source, target, **kwargs):
                self.assertEqual(source.stat().st_mode & 0o777, 0o600)
                self.assertEqual(target.stat().st_mode & 0o777, 0o600)
                sf.write(target, np.ones(48000) * .1, 24000)
            response = {"text": "Olá", "chunks": [], "speaker_analysis": {"segments": []}}
            with patch("app.VOICES", root), patch("app.authdb.voice_for", return_value={"name": "Maria", "reference_path": str(reference)}) as lookup, \
                 patch("app.inspecionar_referencia"), patch("app.normalizar_amostra_voz", side_effect=normalize), \
                 patch("app.subprocess.run", return_value=SimpleNamespace(returncode=0, stdout=json.dumps(response))) as run:
                result = app.transcrever_com_vozes(UploadFile(filename="video.mp4", file=io.BytesIO(b"fixture")),
                    language="portuguese", profile_ids=json.dumps([PROFILE]), actor={"user_id": OWNER})
                self.assertEqual(result["text"], "Olá")
                lookup.assert_called_once_with(OWNER, PROFILE)
                payload = json.loads(run.call_args.kwargs["input"])
                self.assertEqual([item["profile_id"] for item in payload["profiles"]], [PROFILE])
                self.assertFalse(Path(payload["audio_path"]).exists())
                self.assertEqual(list((root / OWNER).iterdir()), [])

    def test_long_transcription_duration_and_cleanup(self):
        for duration in (9001, 10800, 10801):
            with self.subTest(duration=duration), tempfile.TemporaryDirectory(dir=TEST_ROOT) as tmp:
                root = Path(tmp)
                with patch('app.VOICES', root), patch('app.normalizar_amostra_voz'), \
                     patch('app.sf.info', return_value=SimpleNamespace(duration=duration)), \
                     patch('app.subprocess.run', return_value=SimpleNamespace(returncode=0, stdout='{"text":"final"}')) as run:
                    def transcribe():
                        return app.transcrever_com_vozes(UploadFile(filename='audio.mp3', file=io.BytesIO(b'fixture')),
                            language='portuguese', profile_ids='[]', diarize=True, actor={'user_id': OWNER})
                    if duration <= 10800:
                        self.assertEqual(transcribe()['text'], 'final')
                        run.assert_called_once()
                    else:
                        with self.assertRaises(HTTPException) as error:
                            transcribe()
                        self.assertEqual(error.exception.status_code, 400)
                        run.assert_not_called()
                self.assertEqual(list((root / OWNER).iterdir()), [])
        self.assertEqual(worker.SpeakerWindow(start_seconds=9000, end_seconds=10800).end_seconds, 10800)
        with self.assertRaises(ValueError):
            worker.SpeakerWindow(end_seconds=10801)

    def test_foreign_profile_is_rejected_before_upload_or_inference(self):
        with patch("app.authdb.voice_for", return_value=None), patch("app.subprocess.run") as run:
            with self.assertRaises(HTTPException) as error:
                app.transcrever_com_vozes(UploadFile(filename="audio.wav", file=io.BytesIO(b"fixture")),
                    language="portuguese", profile_ids=json.dumps([PROFILE]), actor={"user_id": OWNER})
            self.assertEqual(error.exception.status_code, 404)
            run.assert_not_called()

    def test_anonymous_grouping_accepts_no_enrolled_profiles(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            def normalize(source,target,**kwargs):
                sf.write(target,np.ones(48000)*.1,24000)
            with patch('app.VOICES',Path(temporary)),patch('app.authdb.voice_for') as lookup, \
                 patch('app.normalizar_amostra_voz',side_effect=normalize), \
                 patch('app.subprocess.run',return_value=SimpleNamespace(returncode=0,stdout='{"text":"teste"}')) as run:
                result=app.transcrever_com_vozes(UploadFile(filename='audio.wav',file=io.BytesIO(b'fixture')),
                    language='portuguese',profile_ids='[]',diarize=True,expected_speakers=6,actor={'user_id':OWNER})
            lookup.assert_not_called()
            self.assertEqual(result['text'],'teste')
            self.assertEqual(json.loads(run.call_args.kwargs['input'])['profiles'],[])
            self.assertTrue(json.loads(run.call_args.kwargs['input'])['diarize'])
            self.assertEqual(json.loads(run.call_args.kwargs['input'])['expected_speakers'],6)

    def test_large_transcription_upload_limit_and_cleanup(self):
        for megabytes in (65, 101):
            with self.subTest(megabytes=megabytes), tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
                root = Path(temporary)
                upload = root / 'upload.mp4'
                with upload.open('wb') as target:
                    target.truncate(megabytes * 1024 * 1024)
                def normalize(source, target, **kwargs):
                    self.assertEqual(source.stat().st_size, megabytes * 1024 * 1024)
                    sf.write(target, np.ones(48000) * .1, 24000)
                with upload.open('rb') as stream, patch('app.VOICES', root), \
                     patch('app.normalizar_amostra_voz', side_effect=normalize) as normalizer, \
                     patch('app.subprocess.run', return_value=SimpleNamespace(returncode=0, stdout='{"text":"teste"}')) as run:
                    def transcribe():
                        return app.transcrever_com_vozes(UploadFile(filename='video.mp4', file=stream),
                            language='portuguese', profile_ids='[]', diarize=True, actor={'user_id':OWNER})
                    if megabytes == 65:
                        self.assertEqual(transcribe()['text'], 'teste')
                        normalizer.assert_called_once()
                    else:
                        with self.assertRaises(HTTPException) as error:
                            transcribe()
                        self.assertEqual(error.exception.status_code, 413)
                        normalizer.assert_not_called()
                        run.assert_not_called()
                self.assertEqual(list((root / OWNER).iterdir()), [])

    def test_expected_count_requires_valid_range_and_separation(self):
        for expected, separate in [(13, True), (-1, True), (6, False)]:
            with patch('app.authdb.voice_for') as lookup, self.assertRaises(HTTPException) as error:
                app.transcrever_com_vozes(UploadFile(filename='audio.wav',file=io.BytesIO(b'fixture')),
                    language='portuguese',profile_ids='[]',diarize=separate,expected_speakers=expected,actor={'user_id':OWNER})
            self.assertEqual(error.exception.status_code,400)
            lookup.assert_not_called()

    def test_reanalysis_reuses_owner_scoped_word_report_without_sending_names_to_asr(self):
        source_id=str(uuid.uuid4());job_id=str(uuid.uuid4())
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary, patch('app.VOICES',Path(temporary)), \
             patch('app.transcription_job',return_value={'status':'completed','audio_available':True,'result':{'timestamp_granularity':'word'}}) as jobs, \
             patch('app.subprocess.run',return_value=SimpleNamespace(returncode=0,stdout='{"text":"fixture"}')) as run:
            result=app.reanalyze_transcription.__wrapped__(source_id,job_id=job_id,expected_speakers=6,actor={'user_id':OWNER})
            self.assertEqual(result['text'],'fixture')
            self.assertEqual([c.args[0] for c in jobs.call_args_list],['status','attach-audio'])
            self.assertEqual(jobs.call_args_list[0].args[1],OWNER)
            request=json.loads(run.call_args.kwargs['input']);self.assertEqual(request['source_job_id'],source_id)
            self.assertEqual(request['profiles'],[]);self.assertNotIn('speaker_names',request)

    def test_reanalysis_rejects_absent_or_foreign_source_before_reading_audio(self):
        with patch('app.transcription_job',return_value=None),patch('app.subprocess.run') as run:
            with self.assertRaises(HTTPException) as error:
                app.reanalyze_transcription.__wrapped__(str(uuid.uuid4()),job_id=str(uuid.uuid4()),expected_speakers=6,actor={'user_id':OWNER})
            self.assertEqual(error.exception.status_code,404);run.assert_not_called()

    def test_reference_identification_only_uses_saved_owner_source(self):
        source_id=str(uuid.uuid4());job_id=str(uuid.uuid4())
        source={'status':'completed','audio_available':True,'result':{'speaker_analysis':{'confirmed_references':[{'label':'Person'}]}}}
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary,patch('app.VOICES',Path(temporary)),patch('app.transcription_job',return_value=source) as jobs,patch('app.subprocess.run',return_value=SimpleNamespace(returncode=0,stdout='{"text":"fixture"}')) as run:
            app.identify_transcription_references.__wrapped__(source_id,job_id=job_id,actor={'user_id':OWNER})
            request=json.loads(run.call_args.kwargs['input'])
            self.assertTrue(request['identify_references']);self.assertEqual(request['source_job_id'],source_id)
            self.assertNotIn('references',request);self.assertNotIn('profiles',request)
            self.assertEqual([c.args[0] for c in jobs.call_args_list],['status','attach-audio'])
        with patch('app.transcription_job',return_value=None),patch('app.subprocess.run') as run:
            with self.assertRaises(HTTPException) as error:
                app.identify_transcription_references.__wrapped__(source_id,job_id=job_id,actor={'user_id':OWNER})
            self.assertEqual(error.exception.status_code,404);run.assert_not_called()

    def test_invalid_speaker_names_are_rejected_before_lookup(self):
        for names in ({'unselected':'Pessoa'},{PROFILE:'A'*161},{PROFILE:7}):
            with patch('app.authdb.voice_for') as lookup,self.assertRaises(HTTPException) as error:
                app.transcrever_com_vozes(UploadFile(filename='audio.wav',file=io.BytesIO(b'fixture')),
                    language='portuguese',profile_ids=json.dumps([PROFILE]),speaker_names=json.dumps(names),actor={'user_id':OWNER})
            self.assertEqual(error.exception.status_code,400);lookup.assert_not_called()

    def test_profile_selection_is_required_and_bounded(self):
        for selected in ([], [PROFILE] * 13, "all", [7]):
            with self.subTest(selected=selected), self.assertRaises(HTTPException) as error:
                app.transcrever_com_vozes(UploadFile(filename="audio.wav", file=io.BytesIO(b"fixture")),
                    language="portuguese", profile_ids=json.dumps(selected), actor={"user_id": OWNER})
            self.assertEqual(error.exception.status_code, 400)

    def test_video_audio_extraction_and_missing_audio_error(self):
        for extension in (".mp4", ".mkv", ".mov", ".avi", ".webm"):
            with self.subTest(extension=extension):
                with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
                    root = Path(temporary)
                    media, normalized = root / f"recording{extension}", root / "normalized.wav"
                    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=c=black:s=32x32:r=10:d=3",
                                    *([] if extension == ".avi" else ["-itsoffset", "0.5"]),
                                    "-f", "lavfi", "-i", "sine=frequency=330:duration=2",
                                    # AVI cannot represent this delayed start; encode leading silence.
                                    *(["-af", "adelay=500:all=1"] if extension == ".avi" else []),
                                    "-c:v", "libvpx" if extension == ".webm" else "mpeg4",
                                    "-c:a", "libopus" if extension == ".webm" else "aac", str(media)], check=True)
                    metadata = app.normalizar_amostra_voz(media, normalized, allow_long=True)
                    self.assertEqual(metadata["source_codec"], "opus" if extension == ".webm" else "aac")
                    audio, rate = sf.read(normalized)
                    self.assertGreater(len(audio) / rate, 2.4)
                    self.assertLess(float(np.max(np.abs(audio[:int(rate * .35)]))), .001)
                    silent = root / f"no-audio{extension}"
                    subprocess.run(["ffmpeg", "-v", "error", "-i", str(media), "-an", "-c:v", "copy", str(silent)], check=True)
                    with self.assertRaises(HTTPException) as error:
                        app.normalizar_amostra_voz(silent, normalized, allow_long=True)
                    self.assertEqual(error.exception.status_code, 400)
                    self.assertIn("faixa de áudio", error.exception.detail)
                    self.assertFalse(normalized.exists())

    def test_video_is_accepted_by_plain_transcription(self):
        for extension in (".mp4", ".mkv", ".mov", ".avi", ".webm"):
            with self.subTest(extension=extension):
                with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary, patch("app.VOICES", Path(temporary)):
                    def normalize(source, target, **kwargs):
                        self.assertEqual(source.suffix, extension)
                        target.write_bytes(b"fixture")
                    with patch("app.normalizar_amostra_voz", side_effect=normalize), \
                         patch("app.transcrever_via_worker", return_value={"text": "Olá", "chunks": []}):
                        result = app.transcrever_audio(UploadFile(filename=f"recording{extension}", file=io.BytesIO(b"fixture")),
                            language="portuguese", actor={"user_id": OWNER})
                    self.assertEqual(result["text"], "Olá")
                    self.assertEqual(list((Path(temporary) / OWNER).iterdir()), [])


class UnixHTTPServer(UnixStreamServer):
    # HTTP handlers need these only for logging; log_message below suppresses it.
    server_name = "worker"
    server_port = 0


class SpeakerInferenceTests(unittest.TestCase):
    def test_busy_worker_rejects_matching_without_interfering_with_synthesis_lock(self):
        request = worker.SpeakerFeaturesRequest(audio_path="unused", references=["unused"], windows=[])
        worker._SYNTHESIS_LOCK.acquire()
        try:
            with self.assertRaises(HTTPException) as error:
                worker.speaker_features(request)
            self.assertEqual(error.exception.status_code, 503)
            self.assertTrue(worker._SYNTHESIS_LOCK.locked())
        finally:
            worker._SYNTHESIS_LOCK.release()

    def test_silent_short_and_untimed_audio_does_not_produce_identity_features(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            audio = Path(temporary) / "silence.wav"
            sf.write(audio, np.zeros(48000), 24000)
            extractor, encoder = MagicMock(), MagicMock()
            encoder.config._commit_hash = "test-revision"
            request = worker.SpeakerFeaturesRequest(audio_path=str(audio), references=[str(audio)], windows=[
                worker.SpeakerWindow(start_seconds=0, end_seconds=2),
                worker.SpeakerWindow(start_seconds=0, end_seconds=.5), worker.SpeakerWindow()])
            with patch.dict(worker._MODELS, {"speaker-wavlm": (extractor, encoder)}):
                result = worker.speaker_features(request)
            self.assertTrue(all(not feature["available"] for feature in result["references"] + result["windows"]))
            extractor.assert_not_called(); encoder.assert_not_called()
            self.assertFalse(worker._SYNTHESIS_LOCK.locked())


class SpeakerCliTests(unittest.TestCase):
    def test_cpp_orchestrates_timed_matching_without_exporting_vectors_or_paths(self):
        with tempfile.TemporaryDirectory(dir=TEST_ROOT) as temporary:
            root = Path(temporary)
            owner = root / OWNER
            owner.mkdir()
            audio, reference = owner / "audio.wav", owner / "reference.wav"
            audio.touch(); reference.touch()
            # Unix socket path has a small system length limit; use a short runtime directory.
            socket = app.WORKSPACE / "var/run" / f"sp-{os.getpid()}.sock"
            socket.parent.mkdir(parents=True, exist_ok=True)
            calls = []
            class Handler(BaseHTTPRequestHandler):
                def log_message(self, *args):
                    pass
                def do_POST(self):
                    payload = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
                    calls.append((self.path, payload))
                    if self.path == "/transcribe":
                        result = {"text": "Olá Maria", "audio_seconds": 3, "timestamp_granularity": "word",
                                  "chunks": [{"text": "Olá", "timestamp": [0, 1]}, {"text": " Maria", "timestamp": [1, 2]}]}
                    else:
                        result = {"references": [{"available": True, "embedding": [1, 0]}],
                                  "windows": [{"available": True, "embedding": [1, 0]}]}
                    self.send_response(200); self.end_headers(); self.wfile.write(json.dumps(result).encode())
            try:
                with UnixHTTPServer(str(socket), Handler) as server:
                    thread = threading.Thread(target=server.serve_forever, daemon=True)
                    thread.start()
                    try:
                        completed = subprocess.run([str(app.VOICE_SPEAKERS_TOOL), str(root), OWNER, str(socket), str(root / "legacy")],
                            input=json.dumps({"audio_path": str(audio), "profiles": [{"profile_id": PROFILE, "label": "Maria", "audio_path": str(reference)}]}),
                            capture_output=True, text=True, timeout=15)
                    finally:
                        server.shutdown(); thread.join()
            finally:
                socket.unlink(missing_ok=True)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            report = json.loads(completed.stdout)
            segment = report["speaker_analysis"]["segments"][0]
            self.assertEqual(segment["speaker"]["profile_id"], PROFILE)
            self.assertEqual(segment["human_review"]["status"], "pending")
            self.assertNotIn("embedding", completed.stdout)
            self.assertNotIn(str(root), completed.stdout)
            self.assertEqual([call[0] for call in calls], ["/transcribe", "/speaker-features"])
            self.assertTrue(calls[0][1]["word_timestamps"])
            self.assertEqual(list(owner.glob(".speakers-*")), [])
