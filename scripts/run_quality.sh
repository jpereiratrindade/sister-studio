#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export POCKET_TTS_DATA_DIR="${POCKET_TTS_DATA_DIR:-$ROOT_DIR/var/pocket-tts}"
export SISTER_VIDEO_DATA_DIR="${SISTER_VIDEO_DATA_DIR:-$ROOT_DIR/var/video}"
export SISTER_AUDIO_DATA_DIR="${SISTER_AUDIO_DATA_DIR:-$ROOT_DIR/var/audio}"
export SISTER_STUDIO_MODEL_DIR="${SISTER_STUDIO_MODEL_DIR:-$ROOT_DIR/var/models}"
export HF_HOME="${HF_HOME:-$SISTER_STUDIO_MODEL_DIR/huggingface}"
export VOICE_VENV_DIR="${VOICE_VENV_DIR:-$ROOT_DIR/var/venvs/voice}"
export SISTER_VIDEO_VENV_DIR="${SISTER_VIDEO_VENV_DIR:-$ROOT_DIR/var/venvs/video}"
"$ROOT_DIR/services/voice/scripts/bootstrap.sh"
"$ROOT_DIR/services/video/scripts/bootstrap.sh"
python3 "$ROOT_DIR/scripts/validate_workspace.py"
(
  cd "$ROOT_DIR/services/voice"
  ./scripts/run_quality.sh
)
(
  cd "$ROOT_DIR/services/video"
  ./scripts/run_quality.sh
)
(
  cd "$ROOT_DIR/apps/audio"
  ./scripts/run_quality.sh
)
