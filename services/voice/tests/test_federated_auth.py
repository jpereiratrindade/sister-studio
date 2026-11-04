import unittest
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

import numpy as np
import soundfile as sf
from fastapi import HTTPException
from starlette.requests import Request

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from app import (
    baixar_referencia_voz,
    baixar_saida,
    comparar_geracao,
    current_user,
    listar_vozes,
    normalizar_amostra_voz,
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


if __name__ == "__main__":
    unittest.main()
