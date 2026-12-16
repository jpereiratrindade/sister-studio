import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

from fastapi import HTTPException

VOICE_DIR = Path(__file__).resolve().parents[1]
ROOT_DIR = VOICE_DIR.parents[1]
sys.path.insert(0, str(VOICE_DIR))
sys.path.insert(0, str(VOICE_DIR / "engines"))

import app
import inference_worker


class CustomVoiceTests(unittest.TestCase):
    def test_voice_models_config_registers_mandarin_custom_voice(self):
        cfg = json.loads((ROOT_DIR / "config/voice_models.json").read_text(encoding="utf-8"))
        by_id = {entry["id"]: entry for entry in cfg["models"]}
        self.assertIn("qwen3-tts-0.6b-customvoice", by_id)
        self.assertIn("qwen3-tts-1.7b-customvoice", by_id)
        self.assertEqual(by_id["qwen3-tts-0.6b-customvoice"]["synthesis_mode"], "custom_voice")
        self.assertIn("chinese", by_id["qwen3-tts-0.6b-customvoice"]["languages"])
        self.assertIn("Serena", by_id["qwen3-tts-0.6b-customvoice"]["speakers"])

    def test_pt_br_cloning_selectors_exclude_mandarin_custom_voice(self):
        engines = app.get_qwen_engines()
        self.assertIn("qwen3-tts-1.7b-base", engines)
        self.assertIn("qwen3-tts-0.6b-base", engines)
        self.assertNotIn("qwen3-tts-0.6b-customvoice", engines)
        self.assertNotIn("qwen3-tts-1.7b-customvoice", engines)

        with patch("app.obter_status_hardware", return_value={"profile": "balanced", "recommended_tts": "qwen3-tts-0.6b-base"}), \
             patch("app.qwen_disponivel", return_value=True):
            result = app.engines(actor={"user_id": "00000000-0000-4000-8000-000000000001"})
        ids = {item["id"] for item in result["items"]}
        self.assertEqual(ids, {"qwen3-tts-0.6b-base", "qwen3-tts-1.7b-base"})

    def test_custom_voice_cli_describe(self):
        out = subprocess.check_output(
            [sys.executable, str(VOICE_DIR / "engines/qwen3_custom_voice.py"), "--describe"],
            text=True,
        )
        data = json.loads(out)
        self.assertEqual(data["mode"], "custom_voice")
        self.assertIn("Serena", data["recommended_speakers"])
        self.assertIn("Chinese", data["languages"])

    def test_custom_voice_request_validation_and_speaker_resolution(self):
        req = inference_worker.CustomVoiceRequest(
            engine="qwen3-tts-0.6b-customvoice",
            speaker="serena",
            language="Chinese",
            items=[inference_worker.CustomVoiceItem(text="你好", output="/tmp/out.wav", instruct="慢速清晰")],
        )
        self.assertEqual(req.items[0].text, "你好")

        class FakeModel:
            def get_supported_speakers(self):
                return ["Serena", "Vivian", "Uncle_Fu"]

        self.assertEqual(inference_worker._resolve_custom_speaker(FakeModel(), "serena"), "Serena")
        with self.assertRaises(HTTPException) as err:
            inference_worker._resolve_custom_speaker(FakeModel(), "UnknownSpeaker")
        self.assertEqual(err.exception.status_code, 400)

    def test_progress_accepts_learning_tmp_cancel_and_rejects_outside_paths(self):
        from inference_progress import QwenProgress

        with tempfile.TemporaryDirectory() as td:
            allowed_root = Path(td) / "learning_tmp"
            job_dir = allowed_root / "job-123"
            job_dir.mkdir(parents=True)
            cancel = job_dir / "cancel"
            progress = QwenProgress(
                str(cancel),
                (Path(td) / "voice_jobs", allowed_root),
                2,
            )
            self.assertEqual(progress.cancel, cancel.resolve())

            outside_dir = Path(td) / "outside"
            outside_dir.mkdir()
            with self.assertRaises(HTTPException) as err:
                QwenProgress(
                    str(outside_dir / "cancel"),
                    (Path(td) / "voice_jobs", allowed_root),
                    1,
                )
            self.assertEqual(err.exception.status_code, 400)


if __name__ == "__main__":
    unittest.main()

