#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
PYTHON="${PYTHON:-python3}"
PYTHON="$(command -v "$PYTHON")"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
"$PYTHON" -B -m unittest discover -s "$ROOT/services/audio/tests" -p test_intelligence.py -v
node --check "$ROOT/apps/audio/web/audio-intelligence.js"
mkdir -p "$TMP/services/audio" "$TMP/var/audio/intelligence/.venv-rocm/bin"
cp "$ROOT/services/audio/intelligence_worker.py" "$TMP/services/audio/"
ln -s "$PYTHON" "$TMP/var/audio/intelligence/.venv-rocm/bin/python"
"$PYTHON" - "$TMP/tone.wav" <<'PY'
import wave,sys,math,struct
with wave.open(sys.argv[1],"wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
    w.writeframes(b"".join(struct.pack("<h",round(16000*math.sin(2*math.pi*440*i/16000))) for i in range(16000)))
PY
c++ -std=c++20 -Wall -Wextra -Werror -pthread "$ROOT/apps/audio/tests/AudioIntelligenceTests.cpp" -o "$TMP/test"
"$TMP/test" "$TMP" "$TMP/tone.wav"
echo "EXP01-B: CPU tests PASS (no real GPU/model inference)"
