#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PORT="${SISTER_AUDIO_PORT:-8013}"
HOST="${SISTER_STUDIO_HOST:-0.0.0.0}"
DATA_DIR="${SISTER_AUDIO_DATA_DIR:-$ROOT_DIR/../../var/audio}"
GENERATED_DIR="$DATA_DIR/generated"
export SISTER_STUDIO_LOCAL_USER_ID="${SISTER_STUDIO_LOCAL_USER_ID:-00000000-0000-4000-8000-000000000001}"
export SISTER_STUDIO_ROOT="$(cd "$ROOT_DIR/../.." && pwd)"
cd "$ROOT_DIR"

cmake -S . -B build -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
cmake --build build --target sister_audio sister_video_records sister_record_labels sister_voice_jobs sister_voice_quality sister_voice_execution sister_voice_fidelity sister_voice_reference sister_voice_speakers
mkdir -p .run "$GENERATED_DIR"
./scripts/stop.sh >/dev/null 2>&1 || true

setsid ./build/sister_audio serve --host "$HOST" --port "$PORT" --web web --generated "$GENERATED_DIR" \
  >.run/sister-audio.log 2>&1 &
PID="$!"
echo "$PID" > .run/sister-audio.pid

for _ in $(seq 1 30); do
  if curl -fsS "http://127.0.0.1:${PORT}/api/health" >/dev/null 2>&1; then
    echo "Sister-Studio composition running at http://127.0.0.1:${PORT}"
    echo "Log: $ROOT_DIR/.run/sister-audio.log"
    exit 0
  fi
  sleep 0.25
done

echo "Sister-Studio composition failed to start." >&2
cat .run/sister-audio.log >&2
exit 1
