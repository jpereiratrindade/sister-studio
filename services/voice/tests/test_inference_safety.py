import sys
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

import httpx
import numpy as np
import soundfile as sf
from fastapi import HTTPException

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import app
from engines import inference_worker as worker


class WorkerDispatchTests(unittest.TestCase):
    def dispatch(self):
        return app.executar_via_worker(
            "qwen3-tts-1.7b-base", [("Teste", Path("/tmp/out.wav"))], Path("/tmp/ref.wav")
        )

    @patch("app.WORKSPACE")
    def test_qwen_unavailable_without_worker(self, workspace):
        workspace.__truediv__.return_value.is_socket.return_value = False
        self.assertFalse(app.qwen_disponivel())

    @patch("app.WORKSPACE")
    @patch("httpx.Client")
    def test_long_inference_waits_without_read_deadline(self, client, workspace):
        workspace.__truediv__.return_value.is_socket.return_value = True
        response = client.return_value.__enter__.return_value.post.return_value
        response.status_code = 200
        response.json.return_value = {"outputs": 1}
        self.assertEqual(self.dispatch(), {"outputs": 1})
        timeout = client.call_args.kwargs["timeout"]
        self.assertIsNone(timeout.read)
        self.assertEqual(timeout.connect, 5.0)

    @patch("app.WORKSPACE")
    @patch("httpx.Client")
    def test_connection_failure_never_returns_fallback(self, client, workspace):
        workspace.__truediv__.return_value.is_socket.return_value = True
        post = client.return_value.__enter__.return_value.post
        for error in (httpx.ReadTimeout, httpx.ConnectError, httpx.ReadError):
            with self.subTest(error=error):
                post.reset_mock()
                post.side_effect = error("test")
                with self.assertRaises(HTTPException) as caught:
                    self.dispatch()
                self.assertEqual(caught.exception.status_code, 503)
                post.assert_called_once()

    @patch("app.WORKSPACE")
    @patch("httpx.Client")
    def test_worker_errors_never_return_fallback(self, client, workspace):
        workspace.__truediv__.return_value.is_socket.return_value = True
        response = client.return_value.__enter__.return_value.post.return_value
        for worker_status, api_status in ((503, 503), (500, 502), (400, 502)):
            with self.subTest(status=worker_status):
                response.status_code = worker_status
                with self.assertRaises(HTTPException) as caught:
                    self.dispatch()
                self.assertEqual(caught.exception.status_code, api_status)

    @patch("app.executar_via_worker", return_value=None)
    def test_qwen_requires_worker(self, dispatch):
        with self.assertRaises(HTTPException) as caught:
            app.executar_qwen([], Path("/tmp/ref.wav"), "Teste", Path("/tmp/request.json"))
        self.assertEqual(caught.exception.status_code, 503)


class WorkerConcurrencyTests(unittest.TestCase):
    def test_simultaneous_synthesis_is_rejected_then_lock_released(self):
        started, finish = threading.Event(), threading.Event()
        results = []

        def infer(req):
            started.set()
            if not finish.wait(5):
                raise RuntimeError("Test timed out")
            return {"outputs": 1}

        with patch.object(worker, "_synthesize", side_effect=infer) as synth:
            thread = threading.Thread(target=lambda: results.append(worker.synthesize(MagicMock())))
            thread.start()
            try:
                self.assertTrue(started.wait(5))
                with self.assertRaises(HTTPException) as caught:
                    worker.synthesize(MagicMock())
                self.assertEqual(caught.exception.status_code, 503)
                synth.assert_called_once()
            finally:
                finish.set()
                thread.join(5)
            self.assertEqual(results, [{"outputs": 1}])
        with patch.object(worker, "_synthesize", return_value={"outputs": 2}):
            self.assertEqual(worker.synthesize(MagicMock()), {"outputs": 2})

    def test_inference_failure_releases_lock(self):
        with patch.object(worker, "_synthesize", side_effect=RuntimeError("Inference failed")):
            with self.assertRaises(RuntimeError):
                worker.synthesize(MagicMock())
        with patch.object(worker, "_synthesize", return_value={"outputs": 1}):
            self.assertEqual(worker.synthesize(MagicMock()), {"outputs": 1})


class ComparisonAvailabilityTests(unittest.TestCase):
    @patch("app.authdb.generation_for")
    @patch("app.authdb.voice_for")
    def test_basic_quality_works_without_optional_model_environment(self, voice, generation):
        with tempfile.TemporaryDirectory() as directory:
            audio = Path(directory) / "audio.wav"
            timeline = np.arange(24000) / 24000
            sf.write(audio, 0.2 * np.sin(2 * np.pi * 220 * timeline), 24000)
            generation.return_value = {
                "voice_reference": "profile:00000000-0000-4000-8000-000000000009",
                "audio_path": str(audio), "text_content": "Atenção ao campo.",
            }
            voice.return_value = {"reference_path": str(audio), "name": "Voz"}
            result = app.comparar_geracao(
                "00000000-0000-4000-8000-000000000008", {"user_id": "local"}
            )
            self.assertTrue(result["available"])
            self.assertFalse(result["quality"]["speaker"]["available"])
            self.assertEqual(result["quality"]["candidate"]["clipping_percent"], 0)
            self.assertIsNone(result["quality"]["overall_score"])
            self.assertNotIn("path", result["quality"]["candidate"])

    @patch("httpx.Client")
    @patch("app.authdb.generation_for")
    @patch("app.authdb.voice_for")
    def test_neural_features_are_scored_in_cpp_without_exposing_embeddings(self, voice, generation, client):
        response = client.return_value.__enter__.return_value.post.return_value
        response.status_code = 200
        response.json.return_value = {
            "speaker": {"available": True, "model": "evaluation-model", "reference_embedding": [1, 0], "candidate_embedding": [0, 1]},
            "transcription": {"available": True, "text": "atenção ao campo", "model": "asr-model"},
        }
        with tempfile.TemporaryDirectory() as directory:
            audio = Path(directory) / "audio.wav"
            sf.write(audio, np.full(24000, 0.1, dtype=np.float32), 24000)
            generation.return_value = {"voice_reference": "profile:00000000-0000-4000-8000-000000000009",
                                       "audio_path": str(audio), "text_content": "Atenção ao campo!"}
            voice.return_value = {"reference_path": str(audio), "name": "Voz"}
            result = app.comparar_geracao("00000000-0000-4000-8000-000000000008", {"user_id": "local"}, neural=True, transcribe=True)
        self.assertEqual(result["quality"]["speaker"]["cosine_similarity"], 0)
        self.assertEqual(result["quality"]["pronunciation"]["wer"], 0)
        self.assertNotIn("reference_embedding", str(result))


class VoiceJobLifecycleTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.owner = "00000000-0000-4000-8000-000000000001"
        self.job = "00000000-0000-4000-8000-000000000002"

    def command(self, action, job=None, result=None, owner=None):
        import json
        import os
        args = [str(app.VOICE_JOBS_TOOL), str(self.root), owner or self.owner, action]
        if action != "active":
            args.append(job or self.job)
        if action == "start":
            args.append(str(os.getpid()))
        completed = subprocess.run(args, input=json.dumps(result) if result else None,
                                   capture_output=True, text=True, check=True)
        return json.loads(completed.stdout)

    def test_refresh_recovers_progress_and_cancellation(self):
        import json
        self.command("start")
        directory = self.root / self.owner / self.job
        (directory / "progress.json").write_text(json.dumps({"phase": "synthesizing", "percent": 25}))
        recovered = self.command("active")
        self.assertEqual(recovered["id"], self.job)
        self.assertEqual(recovered["progress"]["percent"], 25)
        self.assertEqual(self.command("cancel")["status"], "cancelling")
        self.assertTrue((directory / "cancel").is_file())
        self.assertEqual(self.command("fail")["status"], "cancelled")

    def test_completed_result_survives_disconnected_browser(self):
        self.command("start")
        self.command("complete", result={"id": "audio", "duration": 2.5})
        recovered = self.command("status")
        self.assertEqual(recovered["status"], "completed")
        self.assertEqual(recovered["result"]["duration"], 2.5)
        # An execution id belonging to another owner exposes no state.
        self.assertIsNone(self.command("status", owner="00000000-0000-4000-8000-000000000003"))

    def test_duplicate_start_is_rejected(self):
        self.command("start")
        with self.assertRaises(subprocess.CalledProcessError) as caught:
            self.command("start", job="00000000-0000-4000-8000-000000000004")
        self.assertEqual(caught.exception.returncode, 73)


class QwenProgressTests(unittest.TestCase):
    def test_audio_tokens_report_activity_without_inventing_total(self):
        import json
        from engines.inference_progress import QwenProgress
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            directory = root / "job"
            directory.mkdir()
            cancel = directory / "cancel"
            progress = QwenProgress(str(cancel), root, items=1)
            progress.begin(0)
            for _ in range(8):
                progress.before_step(None, ())
                progress.after_step(None, (), None)
            payload = json.loads((directory / "progress.json").read_text())
            self.assertIsNone(payload["percent"])
            self.assertEqual(payload["completed_tokens"], 8)
            cancel.touch()
            with self.assertRaises(HTTPException) as caught:
                progress.before_step(None, ())
            self.assertEqual(caught.exception.status_code, 409)

    def test_percentage_counts_completed_segments(self):
        import json
        from engines.inference_progress import QwenProgress
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            progress = QwenProgress(str(root / "cancel"), root, items=4)
            progress.begin(0)
            progress.finish_item(0)
            self.assertEqual(json.loads((root / "progress.json").read_text())["percent"], 25)

    def test_download_callback_honors_cancel(self):
        from engines.inference_progress import QwenProgress
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            progress = QwenProgress(str(root / "cancel"), root, items=1)
            bar = progress.download_bar()(total=100)
            try:
                (root / "cancel").touch()
                with self.assertRaises(HTTPException) as caught:
                    bar.update(10)
                self.assertEqual(caught.exception.status_code, 409)
            finally:
                bar.close()

    def test_control_paths_are_confined(self):
        from engines.inference_progress import QwenProgress
        with tempfile.TemporaryDirectory() as temporary:
            with self.assertRaises(HTTPException):
                QwenProgress("/tmp/cancel", Path(temporary), items=1)


class EngineCatalogTests(unittest.TestCase):
    @patch("app.chatterbox_disponivel", return_value=False)
    @patch("app.qwen_disponivel", return_value=True)
    def test_catalog_keeps_qwen_and_removes_non_portuguese_engine(self, qwen, chatterbox):
        catalog = app.engines({})
        by_id = {item["id"]: item for item in catalog["items"]}
        self.assertIn("qwen3-tts-1.7b-base", by_id)
        self.assertIn("qwen3-tts-0.6b-base", by_id)
        self.assertNotIn("f5-tts-base", by_id)
        self.assertIn("portuguese", by_id["qwen3-tts-1.7b-base"]["languages"])

    def test_removed_engine_is_rejected_before_inference(self):
        with self.assertRaises(HTTPException) as caught:
            app.gerar_audio(text="Teste", engine="f5-tts-base", language="portuguese", actor={"user_id": "local"})
        self.assertEqual(caught.exception.status_code, 400)
        self.assertIn("inválido", caught.exception.detail)

class QwenRuntimeCancellationTests(unittest.TestCase):
    def test_worker_cancels_between_real_module_calls_and_can_run_again(self):
        import json
        from types import SimpleNamespace
        import torch
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            job = root / "var/run/voice_jobs/local/job"
            job.mkdir(parents=True)
            cancel = job / "cancel"
            reference = root / "reference.wav"
            sf.write(reference, np.zeros(2400, dtype=np.float32), 24000)
            output = root / "output.wav"
            talker = torch.nn.Linear(1, 1)
            should_cancel = True

            def generate(**kwargs):
                for index in range(6):
                    talker(torch.zeros(1, 1))
                    if should_cancel and index == 2:
                        cancel.touch()
                return [np.zeros(2400, dtype=np.float32)], 24000

            model = SimpleNamespace(model=SimpleNamespace(talker=talker), generate_voice_clone=generate)
            request = worker.SynthesisRequest(
                engine="qwen3-tts-1.7b-base", reference=str(reference), reference_text="Teste",
                items=[worker.SynthesisItem(text="Teste", output=str(output))], cancel_file=str(cancel),
            )
            with patch.object(worker, "ROOT_DIR", root), patch.object(worker, "get_qwen_model", return_value=model):
                with self.assertRaises(HTTPException) as caught:
                    worker.synthesize(request)
                self.assertEqual(caught.exception.status_code, 409)
                self.assertFalse(output.exists())
                self.assertFalse(talker._forward_hooks)
                self.assertFalse(talker._forward_pre_hooks)
                cancel.unlink()
                should_cancel = False
                result = worker.synthesize(request)
                self.assertEqual(result["outputs"], 1)
                self.assertTrue(output.is_file())
                telemetry = json.loads((job / "progress.json").read_text())
                self.assertEqual(telemetry["completed_tokens"], 6)

class QwenVariantRoutingTests(unittest.TestCase):
    @patch("app.authdb.voice_for")
    @patch("app.authdb.add_generation")
    @patch("app.executar_pocket_tts", side_effect=AssertionError("Qwen must not invoke Pocket"))
    @patch("app.executar_qwen")
    def test_small_variant_finishes_without_entering_pocket_path(self, infer, pocket, add, voice):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            reference = root / "reference.wav"
            sf.write(reference, np.full(24000,0.1,dtype=np.float32),24000)
            voice.return_value = {"file_path":str(reference),"reference_path":str(reference),"reference_text":"Teste"}
            def generate(items, *args, **kwargs):
                for _, output in items:
                    sf.write(output,np.full(24000,0.1,dtype=np.float32),24000)
            infer.side_effect = generate
            with patch("app.OUTPUTS",root), patch("app.inspecionar_referencia"):
                result=app.gerar_audio(text="Teste",language="portuguese",
                    voice="profile:00000000-0000-4000-8000-000000000009",engine="qwen3-tts-0.6b-base",
                    actor={"user_id":"00000000-0000-4000-8000-000000000001"})
            self.assertEqual(result["engine"],"qwen3-tts-0.6b-base")
            self.assertEqual(result["duration"],1)
            self.assertEqual(infer.call_args.kwargs["engine"],"qwen3-tts-0.6b-base")
            add.assert_called_once()
            pocket.assert_not_called()


class ModelDownloadBridgeTests(unittest.TestCase):
    @patch('huggingface_hub.hf_hub_download')
    def test_pinned_hub_http_bridge_honors_cancel_and_restores_hook(self, download):
        import inspect
        from huggingface_hub import file_download
        from engines.model_download import download_file
        original = file_download.http_get
        progress = MagicMock()
        bar = progress.download_bar.return_value.return_value.__enter__.return_value
        bar.update.side_effect = HTTPException(status_code=409, detail='cancelled')
        # Make signature selection deterministic even if a developer uses Hub 1.x.
        def run(*args, **kwargs):
            file_download.http_get('url', object(), expected_size=10)
        download.side_effect = run
        with patch('engines.model_download.inspect.signature', return_value=inspect.Signature()), \
             patch('huggingface_hub.file_download.http_get') as http_get:
            saved = file_download.http_get
            http_get.side_effect = lambda *args, **kwargs: kwargs['_tqdm_bar'].update(10)
            with self.assertRaises(HTTPException):
                download_file('repo', 'weights', 'revision', progress)
            self.assertIs(file_download.http_get, saved)
        self.assertIs(file_download.http_get, original)

class OfflineQwenSnapshotTests(unittest.TestCase):
    def snapshot(self, directory):
        from engines.model_download import _REQUIRED_QWEN_FILES
        folder = Path(directory)
        for name in _REQUIRED_QWEN_FILES:
            target = folder / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text('{}', encoding='utf-8')
        for name in ('model.safetensors', 'speech_tokenizer/model.safetensors'):
            (folder / name).write_bytes(b'weights')
        return folder

    def test_complete_cache_works_without_any_metadata_request(self):
        from engines.model_download import resolve_qwen_snapshot
        with tempfile.TemporaryDirectory() as directory:
            folder = self.snapshot(directory)
            with patch('huggingface_hub.snapshot_download', return_value=str(folder)) as cache, \
                 patch('huggingface_hub.HfApi.model_info', side_effect=AssertionError('Network must not be used')) as network:
                self.assertEqual(resolve_qwen_snapshot('Qwen/test'), str(folder))
                cache.assert_called_once_with('Qwen/test', local_files_only=True)
                network.assert_not_called()

    def test_partial_cache_is_not_treated_as_ready(self):
        from engines.model_download import complete_qwen_snapshot
        with tempfile.TemporaryDirectory() as directory:
            folder = self.snapshot(directory)
            self.assertTrue(complete_qwen_snapshot(folder))
            (folder / 'speech_tokenizer/model.safetensors').unlink()
            self.assertFalse(complete_qwen_snapshot(folder))

    def test_sharded_checkpoint_requires_every_shard(self):
        import json
        from engines.model_download import complete_qwen_snapshot
        with tempfile.TemporaryDirectory() as directory:
            folder = self.snapshot(directory)
            (folder / 'model.safetensors').unlink()
            (folder / 'model.safetensors.index.json').write_text(json.dumps({'weight_map':{'a':'one.safetensors','b':'two.safetensors'}}))
            (folder / 'one.safetensors').write_bytes(b'one')
            self.assertFalse(complete_qwen_snapshot(folder))
            (folder / 'two.safetensors').write_bytes(b'two')
            self.assertTrue(complete_qwen_snapshot(folder))

    def test_missing_cache_metadata_query_has_a_timeout(self):
        from engines.model_download import resolve_qwen_snapshot
        from requests import Timeout
        with patch('engines.model_download.local_qwen_snapshot', return_value=None), \
             patch('huggingface_hub.HfApi.model_info', side_effect=Timeout()) as metadata:
            with self.assertRaises(HTTPException) as caught:
                resolve_qwen_snapshot('Qwen/test')
            self.assertEqual(caught.exception.status_code, 503)
            metadata.assert_called_once_with('Qwen/test', timeout=10)


if __name__ == "__main__":
    unittest.main()
