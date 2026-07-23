#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"
mkdir -p .run
./scripts/stop.sh >/dev/null 2>&1 || true

setsid ./run.sh >.run/pocket-tts.log 2>&1 &
PID="$!"
echo "$PID" >.run/pocket-tts.pid

SCHEME="https"
[[ "${VOICE_INTERNAL_HTTP:-false}" == "true" ]] && SCHEME="http"
for _ in $(seq 1 90); do
  if curl -kfsS "${SCHEME}://127.0.0.1:${PORT:-8443}/api/health" >/dev/null 2>&1; then
    echo "Pocket TTS internal module running at ${SCHEME}://127.0.0.1:${PORT:-8443}"
    exit 0
  fi
  sleep 1
done

echo "Pocket TTS failed to start." >&2
tail -n 100 .run/pocket-tts.log >&2
exit 1
