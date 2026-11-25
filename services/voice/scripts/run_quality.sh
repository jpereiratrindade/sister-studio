#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VENV_DIR="${VOICE_VENV_DIR:-$ROOT_DIR/../../var/venvs/voice}"
cd "$ROOT_DIR"

"$VENV_DIR/bin/python" -m py_compile app.py authdb.py cert_server.py
"$VENV_DIR/bin/python" -m py_compile engines/hardware.py
"$VENV_DIR/bin/python" -m py_compile engines/qwen3_tts.py
"$VENV_DIR/bin/python" -m py_compile engines/inference_worker.py engines/inference_progress.py engines/model_download.py
cmake -S ../../apps/audio -B ../../apps/audio/build -G Ninja
cmake --build ../../apps/audio/build --target sister_voice_jobs sister_voice_quality sister_voice_execution sister_voice_fidelity sister_voice_reference sister_voice_speakers sister_voice_speakers_tests
../../apps/audio/build/sister_voice_speakers_tests
"$VENV_DIR/bin/python" engines/qwen3_tts.py --describe | grep -q 'qwen3-tts-1.7b-base'
"$VENV_DIR/bin/python" -m unittest discover -s tests -v
bash -n run.sh scripts/*.sh
if command -v node >/dev/null 2>&1; then
  node --check static/app.js
  node --check static/speakers.js
  node --check static/fidelity.js
  node --check static/fidelity.js
  node --test tests/*.test.cjs
fi
python3 -m json.tool ../../contracts/system_manifest.json >/dev/null
python3 -m json.tool ../../contracts/voice_fidelity_v1.json >/dev/null
python3 -m json.tool ../../contracts/voice_reference_v1.json >/dev/null
python3 -m json.tool ../../contracts/voice_speakers_v1.json >/dev/null
python3 -m json.tool ../../contracts/voice_profile_v1.json >/dev/null

TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TEMP_DIR"' EXIT
ffmpeg -hide_banner -loglevel error -f lavfi \
  -i "sine=frequency=220:duration=2.5" -c:a libopus "$TEMP_DIR/sample.webm"
"$VENV_DIR/bin/python" - "$TEMP_DIR/sample.webm" "$TEMP_DIR/normalized.wav" <<'PY'
import sys
from pathlib import Path
from app import normalizar_amostra_voz

metadata = normalizar_amostra_voz(Path(sys.argv[1]), Path(sys.argv[2]))
assert metadata["source_codec"] == "opus"
assert metadata["sample_rate"] == 24_000
assert metadata["channels"] == 1
PY
ffprobe -v error -select_streams a:0 \
  -show_entries stream=codec_name,sample_rate,channels \
  -of default=noprint_wrappers=1 "$TEMP_DIR/normalized.wav" |
  grep -q "codec_name=pcm_s16le"

ffmpeg -hide_banner -loglevel error -f lavfi \
  -i "sine=frequency=330:duration=2.5" -c:a libopus \
  -f webm -live 1 "$TEMP_DIR/browser-live.webm"
"$VENV_DIR/bin/python" - "$TEMP_DIR/browser-live.webm" "$TEMP_DIR/browser-live.wav" <<'PY'
import sys
from pathlib import Path
from app import normalizar_amostra_voz

metadata = normalizar_amostra_voz(Path(sys.argv[1]), Path(sys.argv[2]))
assert 2.4 <= metadata["duration"] <= 2.6
assert metadata["source_codec"] == "opus"
PY

echo "Pocket TTS quality and WebM normalization checks passed."
