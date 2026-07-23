#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VOICE_ROOT="${SISTER_AUDIO_VOICE_ROOT:-$ROOT_DIR/../../services/voice}"
VOICE_PORT="${PORT:-18043}"

if curl -fsS "http://127.0.0.1:${VOICE_PORT}/api/health" >/dev/null 2>&1; then
  echo "Sister-Audio voice module already running at http://127.0.0.1:${VOICE_PORT}"
  exit 0
fi

if [[ ! -x "$VOICE_ROOT/scripts/serve.sh" ]]; then
  echo "Voice module launcher not found at $VOICE_ROOT/scripts/serve.sh" >&2
  exit 1
fi

VOICE_INTERNAL_HTTP=true HOST=127.0.0.1 PORT="$VOICE_PORT" "$VOICE_ROOT/scripts/serve.sh"
