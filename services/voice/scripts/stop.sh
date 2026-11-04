#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PID_FILE="$ROOT_DIR/.run/pocket-tts.pid"

if [[ ! -f "$PID_FILE" ]]; then
  exit 0
fi
PID="$(<"$PID_FILE")"
if [[ "$PID" =~ ^[0-9]+$ ]] && kill -0 "$PID" 2>/dev/null; then
  kill -- "-$PID" 2>/dev/null || kill "$PID" 2>/dev/null || true
  SCHEME="https"
  [[ "${VOICE_INTERNAL_HTTP:-false}" == "true" ]] && SCHEME="http"
  for _ in $(seq 1 40); do
    if ! kill -0 "$PID" 2>/dev/null &&
       ! curl -kfsS "${SCHEME}://127.0.0.1:${PORT:-8443}/api/health" >/dev/null 2>&1; then
      break
    fi
    sleep 0.25
  done
fi
rm -f "$PID_FILE"

