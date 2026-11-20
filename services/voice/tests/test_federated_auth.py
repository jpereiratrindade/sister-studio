import unittest
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

import numpy as np
import soundfile as sf
from fastapi import HTTPException, UploadFile
from starlette.requests import Request

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from app import (
    baixar_referencia_voz,
    baixar_saida,
    comparar_geracao,
    current_user,
    executar_via_worker,
    exportar_voz,
    gerar_audio,
    listar_vozes,
    normalizar_amostra_voz,
    transcrever_audio,
    transcrever_via_worker,
)


def request_with_headers(headers: dict[str, str]) -> Request:
    return Request(
        {
            "type": "http",
            "method": "GET",
            "path": "/api/status",
            "headers": [
                (name.lower().encode("ascii"), value.encode("ascii"))
                for name, value in headers.items()
            ],
        }
    )


class LocalAuthenticationTests(unittest.TestCase):
    @patch.dict("os.environ", {"SISTER_STUDIO_LOCAL_USER_ID": "00000000-0000-4000-8000-000000000007"})
    @patch("app.authdb.ensure_local_user")
    def test_local_workspace_identity_is_materialized(self, ensure_local_user):
        ensure_local_user.return_value = {
            "user_id": "00000000-0000-4000-8000-000000000007",
            "name": "Workspace local",
            "role": "admin",
        }
        request = request_with_headers({})

        actor = current_user(request)

        self.assertEqual(actor["role"], "admin")
        ensure_local_user.assert_called_once_with("00000000-0000-4000-8000-000000000007")

    @patch.dict("os.environ", {}, clear=True)
    @patch("app.authdb.session_user", return_value=None)
    def test_untrusted_forwarded_identity_is_rejected(self, _session_user):
        request = request_with_headers(
            {
                "X-Sister-User-Id": "00000000-0000-4000-8000-000000000007",
                "X-Sister-User-Role": "admin",
            }
        )

        with self.assertRaises(HTTPException) as error:
            current_user(request)

        self.assertEqual(error.exception.status_code, 401)

    @patch("app.authdb.generation_for")
    def test_wav_download_uses_attachment_disposition(self, generation_for):
        generation_id = "00000000-0000-4000-8000-000000000008"
        with tempfile.TemporaryDirectory() as directory:
            audio = Path(directory) / "voice.wav"
            audio.write_bytes(b"RIFF-test")
            generation_for.return_value = {
                "audio_path": str(audio),
                "subtitle_path": str(audio.with_suffix(".srt")),
            }

            response = baixar_saida(
                generation_id,
                "wav",
                True,
                {"user_id": "00000000-0000-4000-8000-000000000001"},
            )

        self.assertEqual(
            response.headers["content-disposition"],
            'attachment; filename="audio-pocket-tts.wav"',
        )

    @patch("app.authdb.voice_for")
    def test_reference_audio_serves_wav_file(self, voice_for):
        profile_id = "00000000-0000-4000-8000-000000000009"
        with tempfile.TemporaryDirectory() as directory:
            ref = Path(directory) / "reference.wav"
            ref.write_bytes(b"RIFF-ref")
            voice_for.return_value = {
                "profile_id": profile_id,
                "reference_path": str(ref),
            }

            response = baixar_referencia_voz(
                profile_id,
                False,
                {"user_id": "00000000-0000-4000-8000-000000000001"},
            )

        self.assertEqual(response.media_type, "audio/wav")

    @patch("app.authdb.generation_for")
    def test_comparison_endpoint_returns_unavailable_for_builtin_voices(self, generation_for):
        generation_id = "00000000-0000-4000-8000-000000000008"
        generation_for.return_value = {
            "generation_id": generation_id,
            "voice_reference": "rafael",
            "audio_path": "/tmp/dummy.wav",
        }

        result = comparar_geracao(
            generation_id,
            {"user_id": "00000000-0000-4000-8000-000000000001"},
        )

        self.assertFalse(result["available"])
        self.assertIn("perfil clonado", result["message"])


class VoiceSampleQualityTests(unittest.TestCase):
    def test_clean_reference_reports_metrics(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source.wav"
            destination = Path(directory) / "normalized.wav"
            sample_rate = 24_000
            timeline = np.arange(sample_rate * 6) / sample_rate
            audio = (0.2 * np.sin(2 * np.pi * 220 * timeline)).astype("float32")
            sf.write(source, audio, sample_rate)

            metrics = normalizar_amostra_voz(source, destination)

        self.assertEqual(metrics["warnings"], [])
        self.assertLess(metrics["clipping_percent"], 0.1)
        self.assertGreater(metrics["rms_dbfs"], -30)

    def test_short_reference_gets_actionable_warning(self):
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / "source.wav"
            destination = Path(directory) / "normalized.wav"
            sample_rate = 24_000
            timeline = np.arange(sample_rate * 3) / sample_rate
            audio = (0.2 * np.sin(2 * np.pi * 220 * timeline)).astype("float32")
            sf.write(source, audio, sample_rate)

            metrics = normalizar_amostra_voz(source, destination)

        self.assertIn("pelo menos 5 segundos", metrics["warnings"][0])

    @patch("app.authdb.voices_for")
    def test_only_retained_reference_enables_chatterbox(self, voices_for):
        with tempfile.TemporaryDirectory() as directory:
            reference = Path(directory) / "reference.wav"
            reference.touch()
            voices_for.return_value = [
                {
                    "profile_id": "00000000-0000-4000-8000-000000000009",
                    "name": "Voz clonada 1",
                    "language": "portuguese",
                    "reference_path": str(reference),
                }
            ]

            result = listar_vozes({"user_id": "user"})

        self.assertIn("chatterbox-v3-pt-br", result["custom"][0]["engines"])


class VoiceDecouplingTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        for name in ("OUTPUTS", "VOICES"):
            root = Path(directory.name) / name.lower()
            root.mkdir()
            patcher = patch(f"app.{name}", root)
            patcher.start()
            self.addCleanup(patcher.stop)

    @patch("app.authdb.next_voice_name", return_value="Minha voz")
    @patch("app.authdb.add_voice")
    @patch("app.normalizar_amostra_voz")
    def test_voice_export_creates_pure_canonical_reference(
        self, normalizar, add_voice, next_voice_name
    ):
        normalizar.return_value = {"warnings": [], "clipping_percent": 0.0, "rms_dbfs": -20.0}

        with tempfile.NamedTemporaryFile(suffix=".wav") as tmp:
            tmp.write(b"RIFF" + b"\x00" * 100)
            tmp.seek(0)
            upload_file = UploadFile(filename="minha_voz.wav", file=tmp)

            result = exportar_voz(
                voice_file=upload_file,
                language="portuguese",
                reference_text="Teste de fala",
                actor={"user_id": "00000000-0000-4000-8000-000000000001"},
            )

        self.assertTrue(result["reference_retained"])
        self.assertIn("profile:", result["voice_path"])
        add_voice.assert_called_once()
        args, _ = add_voice.call_args
        self.assertTrue(str(args[4]).endswith(".reference.wav"))

    @patch("app.authdb.voice_for")
    @patch("app.executar_pocket_tts")
    @patch("app.sf.read")
    @patch("app.sf.write")
    @patch("app.sf.info")
    @patch("app.authdb.add_generation")
    def test_pocket_tts_compiles_safetensors_lazily(
        self, add_gen, sf_info, sf_write, sf_read, executar_pocket, voice_for
    ):
        with tempfile.TemporaryDirectory() as tmpdir:
            ref_wav = Path(tmpdir) / "profile.reference.wav"
            ref_wav.write_bytes(b"RIFF")
            voice_for.return_value = {
                "file_path": str(ref_wav),
                "reference_path": str(ref_wav),
                "reference_text": "",
            }
            sf_read.return_value = (np.zeros((24000, 1), dtype=np.float32), 24000)
            info_mock = unittest.mock.MagicMock()
            info_mock.duration = 1.0
            sf_info.return_value = info_mock

            def fake_pocket(args):
                if args[0] == "export-voice":
                    Path(args[-1]).write_bytes(b"safetensors")
                elif args[0] == "generate":
                    out_idx = args.index("--output-path") + 1
                    Path(args[out_idx]).write_bytes(b"wav")

            executar_pocket.side_effect = fake_pocket

            result = gerar_audio(
                text="Olá mundo.",
                language="portuguese",
                voice="profile:00000000-0000-4000-8000-000000000009",
                engine="pocket-tts",
                actor={"user_id": "00000000-0000-4000-8000-000000000001"},
            )

            self.assertIn("id", result)
            call_args_list = [c[0][0] for c in executar_pocket.call_args_list]
            self.assertTrue(any(cmd[0] == "export-voice" for cmd in call_args_list))

    def test_chatterbox_prosody_parameters_validation(self):
        with self.assertRaises(HTTPException) as ctx:
            gerar_audio(
                text="Teste.",
                language="portuguese",
                voice="rafael",
                cfg_weight=0.1,  # Invalid: min is 0.2
                actor={"user_id": "00000000-0000-4000-8000-000000000001"},
            )
        self.assertEqual(ctx.exception.status_code, 400)
        self.assertIn("CFG", ctx.exception.detail)

        with self.assertRaises(HTTPException) as ctx:
            gerar_audio(
                text="Teste.",
                language="portuguese",
                voice="rafael",
                exaggeration=0.1,  # Invalid: min is 0.25
                actor={"user_id": "00000000-0000-4000-8000-000000000001"},
            )
        self.assertEqual(ctx.exception.status_code, 400)
        self.assertIn("exagero", ctx.exception.detail)

    @patch("app.WORKSPACE")
    def test_worker_fallback_when_socket_missing(self, mock_workspace):
        mock_workspace.__truediv__.return_value.is_socket.return_value = False
        result = executar_via_worker(
            engine="qwen3-tts-1.7b-base",
            items=[("Olá", Path("/tmp/out.wav"))],
            reference=Path("/tmp/ref.wav"),
        )
        self.assertIsNone(result)

    @patch("app.WORKSPACE")
    @patch("httpx.Client")
    def test_worker_dispatches_when_socket_available(self, mock_client_cls, mock_workspace):
        with tempfile.TemporaryDirectory() as tmpdir:
            sock = Path(tmpdir) / "var/run/voice_worker.sock"
            sock.parent.mkdir(parents=True, exist_ok=True)
            # Create a real socket to satisfy is_socket()
            import socket
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.bind(str(sock))
            mock_workspace.__truediv__.return_value = sock

            mock_client = mock_client_cls.return_value.__enter__.return_value
            mock_resp = unittest.mock.MagicMock()
            mock_resp.status_code = 200
            mock_resp.json.return_value = {"cached_model": True, "realtime_factor": 0.2}
            mock_client.post.return_value = mock_resp

            ref = Path(tmpdir) / "ref.wav"
            ref.touch()
            res = executar_via_worker(
                engine="qwen3-tts-1.7b-base",
                items=[("Olá", Path(tmpdir) / "out.wav")],
                reference=ref,
            )

            s.close()
            self.assertIsNotNone(res)
            self.assertTrue(res["cached_model"])

    @patch("app.transcrever_via_worker")
    @patch("app.normalizar_amostra_voz")
    def test_transcribe_endpoint_processes_audio(self, mock_norm, mock_transcribe):
        mock_norm.return_value = {}
        mock_transcribe.return_value = {"text": "Transcrição automática de teste.", "chunks": []}

        with tempfile.NamedTemporaryFile(suffix=".wav") as tmp:
            tmp.write(b"RIFF" + b"\x00" * 100)
            tmp.seek(0)
            upload_file = UploadFile(filename="amostra.wav", file=tmp)

            res = transcrever_audio(
                audio_file=upload_file,
                language="portuguese",
                actor={"user_id": "00000000-0000-4000-8000-000000000001"},
            )

        self.assertEqual(res["text"], "Transcrição automática de teste.")
        mock_transcribe.assert_called_once()


if __name__ == "__main__":
    unittest.main()
