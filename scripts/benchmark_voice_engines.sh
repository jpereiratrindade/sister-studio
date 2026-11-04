#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CHATTERBOX_VENV_DIR="${CHATTERBOX_VENV_DIR:-$ROOT_DIR/var/venvs/chatterbox-pt-br}"
POCKET_VENV_DIR="${VOICE_VENV_DIR:-$ROOT_DIR/var/venvs/voice}"
RESULT_DIR="${VOICE_BENCHMARK_DIR:-$ROOT_DIR/var/benchmarks/voice}"
REFERENCE="${1:-}"
TEXT="${2:-A voz deve preservar identidade, sotaque e expressão com naturalidade.}"

if [ -z "$REFERENCE" ] || [ ! -f "$REFERENCE" ]; then
  echo "Uso: $0 <referencia.wav> [texto com até 300 caracteres]" >&2
  exit 2
fi
if [ "${#TEXT}" -gt 300 ]; then
  echo "Erro: texto deve ter até 300 caracteres." >&2
  exit 2
fi
if [ ! -x "$CHATTERBOX_VENV_DIR/bin/python" ]; then
  echo "Erro: execute scripts/bootstrap_chatterbox.sh primeiro." >&2
  exit 1
fi

RUN_ID="$(date -u +%Y%m%dT%H%M%SZ)"
RUN_DIR="$RESULT_DIR/$RUN_ID"
mkdir -p "$RUN_DIR"
REFERENCE="$(readlink -f "$REFERENCE")"
printf '%s\n' "$TEXT" > "$RUN_DIR/text.txt"

if [ -x "$POCKET_VENV_DIR/bin/python" ]; then
  "$POCKET_VENV_DIR/bin/python" -m pocket_tts export-voice --quiet \
    --language portuguese "$REFERENCE" "$RUN_DIR/pocket-tts.safetensors"
  /usr/bin/time -f '%e' -o "$RUN_DIR/pocket-tts.seconds" \
    "$POCKET_VENV_DIR/bin/python" -m pocket_tts generate --quiet \
    --language portuguese --voice "$RUN_DIR/pocket-tts.safetensors" \
    --text "$TEXT" --output-path "$RUN_DIR/pocket-tts.wav"
  "$POCKET_VENV_DIR/bin/python" - \
    "$RUN_DIR/pocket-tts.wav" "$RUN_DIR/pocket-tts.seconds" \
    "$RUN_DIR/pocket-tts.json" <<'PY'
import json, sys
import soundfile as sf
audio_path, seconds_path, output_path = sys.argv[1:]
duration = sf.info(audio_path).duration
generation = float(open(seconds_path, encoding="utf-8").read())
with open(output_path, "w", encoding="utf-8") as output:
    json.dump({
        "engine": "pocket-tts",
        "audio_seconds": round(duration, 3),
        "generation_seconds": round(generation, 3),
        "realtime_factor": round(generation / duration, 3),
    }, output, ensure_ascii=False)
PY
  rm -f "$RUN_DIR/pocket-tts.safetensors" "$RUN_DIR/pocket-tts.seconds"
else
  echo "Aviso: Pocket TTS indisponível; baseline ignorado." >&2
fi

export HF_HOME="${HF_HOME:-$ROOT_DIR/var/models/huggingface}"
"$CHATTERBOX_VENV_DIR/bin/python" \
  "$ROOT_DIR/services/voice/engines/chatterbox_pt_br.py" \
  --text "$TEXT" --reference "$REFERENCE" \
  --output "$RUN_DIR/chatterbox-pt-br.wav" | tee "$RUN_DIR/chatterbox-pt-br.json"

echo "Benchmark salvo em $RUN_DIR"
