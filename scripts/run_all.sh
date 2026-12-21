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
source "$ROOT_DIR/scripts/configure_media.sh"
export HF_HOME="${HF_HOME:-$SISTER_STUDIO_MODEL_DIR/huggingface}"
export VOICE_VENV_DIR="${VOICE_VENV_DIR:-$ROOT_DIR/var/venvs/voice}"
export SISTER_VIDEO_VENV_DIR="${SISTER_VIDEO_VENV_DIR:-$ROOT_DIR/var/venvs/video}"
export SISTER_STUDIO_LOCAL_USER_ID="${SISTER_STUDIO_LOCAL_USER_ID:-00000000-0000-4000-8000-000000000001}"
export PORT=18043
export HOST=0.0.0.0
export VOICE_INTERNAL_HTTP=false
export VOICE_PUBLIC_HTTPS_PORT="$PORT"
export SISTER_VIDEO_PORT=18014
export SISTER_VIDEO_HOST=0.0.0.0
export SISTER_AUDIO_PORT=18013
export SISTER_STUDIO_HOST=0.0.0.0
rollback() {
  local result=$?
  echo "Falha ao iniciar o Sister-Studio; encerrando os módulos iniciados." >&2
  "$ROOT_DIR/apps/audio/scripts/stop.sh" >/dev/null 2>&1 || true
  "$ROOT_DIR/services/voice/scripts/stop.sh" >/dev/null 2>&1 || true
  "$ROOT_DIR/scripts/stop_voice_worker.sh" >/dev/null 2>&1 || true
  "$ROOT_DIR/services/video/scripts/stop.sh" >/dev/null 2>&1 || true
  "$ROOT_DIR/scripts/learning.sh" stop >/dev/null 2>&1 || true
  exit "$result"
}
trap rollback ERR INT TERM

# Garante que um processo legado da antiga arquitetura não permaneça ativo.
"$ROOT_DIR/scripts/stop_gateway.sh"
"$ROOT_DIR/services/voice/scripts/bootstrap.sh"
"$ROOT_DIR/scripts/setup_neural_diarization.sh"
"$ROOT_DIR/services/video/scripts/bootstrap.sh"
if [[ "${SKIP_QUALITY:-false}" != "true" && "${1:-}" != "--fast" && "${1:-}" != "--quick" ]]; then
  "$ROOT_DIR/scripts/run_quality.sh"
fi
"$ROOT_DIR/scripts/run_voice_worker.sh"
"$ROOT_DIR/services/voice/scripts/serve.sh"
"$ROOT_DIR/services/video/scripts/serve.sh"
"$ROOT_DIR/apps/audio/scripts/serve.sh"
"$ROOT_DIR/scripts/learning.sh" start
cmake --build "$ROOT_DIR/apps/audio/build" --target sister_studio_health -j 2
"$ROOT_DIR/apps/audio/scripts/smoke.sh"
"$ROOT_DIR/services/video/scripts/smoke.sh"
curl -kfsS "https://127.0.0.1:${PORT}/" >/dev/null
"$ROOT_DIR/apps/audio/build/sister_studio_health" "$ROOT_DIR"
trap - ERR INT TERM
echo
LAN_IP="$(hostname -I 2>/dev/null | awk '{print $1}')"
LAN_IP="${LAN_IP:-127.0.0.1}"
echo "Sister-Studio pronto para a rede local (sem login e sem gateway):"
echo "Composição: http://${LAN_IP}:${SISTER_AUDIO_PORT}"
echo "Voz: https://${LAN_IP}:${PORT}"
echo "Vídeo: http://${LAN_IP}:${SISTER_VIDEO_PORT}"
echo "Sound Lab: http://${LAN_IP}:${SISTER_AUDIO_PORT}/sound-lab.html"
echo "Animação: http://${LAN_IP}:${SISTER_VIDEO_PORT}/animation"
echo "Learning (local): http://127.0.0.1:18015/"
echo
if [[ -x "$ROOT_DIR/scripts/check_updates.sh" ]]; then
  "$ROOT_DIR/scripts/check_updates.sh" --startup || true
fi
