#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export POCKET_TTS_DATA_DIR="${POCKET_TTS_DATA_DIR:-$ROOT_DIR/var/pocket-tts}"
export SISTER_VIDEO_DATA_DIR="${SISTER_VIDEO_DATA_DIR:-$ROOT_DIR/var/video}"
export SISTER_AUDIO_DATA_DIR="${SISTER_AUDIO_DATA_DIR:-$ROOT_DIR/var/audio}"
export SISTER_STUDIO_MODEL_DIR="${SISTER_STUDIO_MODEL_DIR:-$ROOT_DIR/var/models}"
DEFAULT_FLUIDSYNTH="$ROOT_DIR/scripts/fluidsynth-toolbox"
DEFAULT_SOUNDFONT="$SISTER_STUDIO_MODEL_DIR/soundfonts/FluidR3_GM.sf2"
if [[ -x "$DEFAULT_FLUIDSYNTH" && -f "$DEFAULT_SOUNDFONT" ]]; then
  export SISTER_AUDIO_FLUIDSYNTH="${SISTER_AUDIO_FLUIDSYNTH:-$DEFAULT_FLUIDSYNTH}"
  export SISTER_AUDIO_SOUNDFONT="${SISTER_AUDIO_SOUNDFONT:-$DEFAULT_SOUNDFONT}"
fi
export HF_HOME="${HF_HOME:-$SISTER_STUDIO_MODEL_DIR/huggingface}"
export VOICE_VENV_DIR="${VOICE_VENV_DIR:-$ROOT_DIR/var/venvs/voice}"
export SISTER_VIDEO_VENV_DIR="${SISTER_VIDEO_VENV_DIR:-$ROOT_DIR/var/venvs/video}"
export PORT=18043
export HOST=127.0.0.1
export VOICE_INTERNAL_HTTP=true
export SISTER_VIDEO_PORT=18014
export SISTER_VIDEO_HOST=127.0.0.1
export SISTER_AUDIO_PORT=18013
export SISTER_STUDIO_HOST=127.0.0.1
rollback() {
  local result=$?
  echo "Falha ao iniciar o Sister-Studio; encerrando os módulos iniciados." >&2
  "$ROOT_DIR/scripts/stop_gateway.sh" >/dev/null 2>&1 || true
  "$ROOT_DIR/apps/audio/scripts/stop.sh" >/dev/null 2>&1 || true
  "$ROOT_DIR/services/voice/scripts/stop.sh" >/dev/null 2>&1 || true
  "$ROOT_DIR/services/video/scripts/stop.sh" >/dev/null 2>&1 || true
  exit "$result"
}
trap rollback ERR INT TERM

"$ROOT_DIR/services/voice/scripts/bootstrap.sh"
"$ROOT_DIR/services/video/scripts/bootstrap.sh"
"$ROOT_DIR/scripts/run_quality.sh"
"$ROOT_DIR/services/voice/scripts/serve.sh"
"$ROOT_DIR/services/video/scripts/serve.sh"
"$ROOT_DIR/apps/audio/scripts/serve.sh"
"$ROOT_DIR/apps/audio/scripts/smoke.sh"
"$ROOT_DIR/services/video/scripts/smoke.sh"
"$ROOT_DIR/scripts/serve_gateway.sh"
"$ROOT_DIR/scripts/smoke_gateway.sh"

VOICE_MODULE_STATUS="$(curl -kfsS "https://127.0.0.1:${SISTER_STUDIO_PORT:-8443}/api/modules/voice")"
grep -q '"status":"available"' <<<"$VOICE_MODULE_STATUS"
VIDEO_MODULE_STATUS="$(curl -kfsS "https://127.0.0.1:${SISTER_STUDIO_PORT:-8443}/api/modules/video")"
grep -q '"status":"available"' <<<"$VIDEO_MODULE_STATUS"
trap - ERR INT TERM
echo
LAN_IP="$(hostname -I 2>/dev/null | awk '{print $1}')"
echo "Sister-Studio pronto: https://${LAN_IP:-127.0.0.1}:${SISTER_STUDIO_PORT:-8443}"
echo "Apps: Composição · Voz · Vídeo"
