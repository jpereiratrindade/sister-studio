#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PORT="${SISTER_STUDIO_PORT:-8443}"
CERT_DIR="${POCKET_TTS_DATA_DIR:-$ROOT_DIR/var/pocket-tts}/certs"
RUN_DIR="$ROOT_DIR/var/run"
mkdir -p "$RUN_DIR"
"$ROOT_DIR/scripts/stop_gateway.sh" >/dev/null 2>&1 || true

cmake --build "$ROOT_DIR/apps/audio/build" --target sister_studio_gateway
setsid "$ROOT_DIR/apps/audio/build/sister_studio_gateway" \
  --port "$PORT" --cert "$CERT_DIR/server.crt" --key "$CERT_DIR/server.key" \
  >"$RUN_DIR/gateway.log" 2>&1 &
PID="$!"
echo "$PID" >"$RUN_DIR/gateway.pid"

for _ in $(seq 1 40); do
  if curl -kfsS "https://127.0.0.1:${PORT}/api/health" >/dev/null 2>&1; then
    echo "Sister-Studio gateway running at https://0.0.0.0:${PORT}"
    exit 0
  fi
  sleep 0.25
done
echo "Sister-Studio gateway failed to start." >&2
tail -n 80 "$RUN_DIR/gateway.log" >&2
exit 1
