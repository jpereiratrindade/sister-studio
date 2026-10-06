import unittest
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

from fastapi import HTTPException
from starlette.requests import Request

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from app import baixar_saida, current_user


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


if __name__ == "__main__":
    unittest.main()
