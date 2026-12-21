#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export PORT="${PORT:-18043}" VOICE_INTERNAL_HTTP="${VOICE_INTERNAL_HTTP:-false}"
export SISTER_AUDIO_PORT="${SISTER_AUDIO_PORT:-18013}"
export SISTER_VIDEO_PORT="${SISTER_VIDEO_PORT:-18014}"
"$ROOT_DIR/scripts/stop_gateway.sh"
if systemctl --user cat sister-studio-learning.service >/dev/null 2>&1; then
  "$ROOT_DIR/scripts/learning.sh" stop
fi
"$ROOT_DIR/scripts/stop_voice_worker.sh" >/dev/null 2>&1 || true
"$ROOT_DIR/apps/audio/scripts/stop.sh"
"$ROOT_DIR/services/voice/scripts/stop.sh"
"$ROOT_DIR/services/video/scripts/stop.sh"
echo "Sister-Studio encerrado; os dados locais e o PostgreSQL foram mantidos."
