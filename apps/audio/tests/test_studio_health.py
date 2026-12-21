"""Readiness contracts and failure isolation, without touching live services."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BINARY = Path(sys.argv.pop(1)).resolve()


class ReadinessTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.responses = {
            "http://127.0.0.1:18013/api/health": {"status": "ok", "service": "sister-studio"},
            "http://127.0.0.1:18013/podcast.html": "<html>Podcast</html>",
            "http://127.0.0.1:18013/api/sound-lab/capabilities": {"engine": "procedural-0.2.0", "instruments": ["kick"]},
            "http://127.0.0.1:18013/sound-lab-layers.html": "<html>Layers</html>",
            "https://127.0.0.1:18043/api/health": {"status": "ok", "service": "pocket-tts"},
            "http://127.0.0.1:18014/api/health": {"status": "ok", "service": "sister-video", "animation": {"available": True}},
            "http://127.0.0.1:18014/animation": "<html>Animation</html>",
            "http://127.0.0.1:18015/api/health": {"status": "ready", "module": "learning"},
            "http://worker/health": {"status": "ok", "service": "voice-inference-worker"},
        }
        # Direct argv recording proves the socket path is one argument, never shell code.
        curl = self.root / "curl"
        curl.write_text("#!" + sys.executable + "\n" + '''import json, os, sys
from pathlib import Path
root=Path(os.environ["HEALTH_FIXTURE"])
with (root/"calls").open("a") as out: out.write(json.dumps(sys.argv[1:])+"\\n")
value=json.loads((root/"responses").read_text())[sys.argv[-1]]
if sys.argv[-1]=="http://127.0.0.1:18015/api/health" and (root/"fail_once").exists():
    (root/"fail_once").unlink()
    sys.exit(22)
if value is None: sys.exit(22)
print(value if isinstance(value,str) else json.dumps(value))
''')
        curl.chmod(0o700)

    def run_health(self, retry=False):
        (self.root / "responses").write_text(json.dumps(self.responses))
        return subprocess.run(
            [str(BINARY), str(self.root / "workspace with spaces;literal")] + (["--retry"] if retry else []),
            env=dict(os.environ, PATH=f"{self.root}:{os.environ['PATH']}", HEALTH_FIXTURE=str(self.root)),
            capture_output=True, text=True, timeout=20,
        )

    def test_all_modules_and_worker_are_required(self):
        result = self.run_health()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout.count(": disponível"), 9)
        calls = [json.loads(line) for line in (self.root / "calls").read_text().splitlines()]
        self.assertEqual(len(calls), 9)
        worker = calls[-1]
        self.assertEqual(worker[worker.index("--unix-socket") + 1],
                         str(self.root / "workspace with spaces;literal/var/run/voice_worker.sock"))

    def test_each_module_failure_is_reported_without_hiding_other_modules(self):
        original = self.responses.copy()
        for url in original:
            with self.subTest(url=url):
                self.responses = dict(original, **{url: None})
                result = self.run_health()
                self.assertEqual(result.returncode, 1)
                self.assertEqual(result.stdout.count(": indisponível"), 1)
                self.assertEqual(result.stdout.count(": disponível"), 8)

    def test_wrong_service_invalid_json_and_missing_animation_are_not_ready(self):
        cases = [
            ("http://127.0.0.1:18013/api/health", {"status": "ok", "service": "other"}),
            ("http://127.0.0.1:18015/api/health", "PRIVATE_INVALID_RESPONSE"),
            ("http://127.0.0.1:18014/api/health", {"status": "ok", "service": "sister-video"}),
            ("http://127.0.0.1:18014/api/health", {"status": "ok", "service": "sister-video", "animation": {"available": False}}),
        ]
        original = self.responses.copy()
        for url, response in cases:
            with self.subTest(url=url, response=response):
                self.responses = dict(original, **{url: response})
                result = self.run_health()
                self.assertEqual(result.returncode, 1)
                self.assertNotIn("PRIVATE_INVALID_RESPONSE", result.stdout + result.stderr)

    def test_transient_failure_recovers_without_requesting_a_restart(self):
        (self.root / "fail_once").touch()
        result = self.run_health(retry=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout.count("Learning: indisponível"), 1)
        self.assertEqual(result.stdout.count("Learning: disponível"), 1)


if __name__ == "__main__":
    unittest.main()
