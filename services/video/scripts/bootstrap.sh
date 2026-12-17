#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VENV_DIR="${SISTER_VIDEO_VENV_DIR:-$ROOT_DIR/../../var/venvs/video}"
DATA_DIR="${SISTER_VIDEO_DATA_DIR:-$ROOT_DIR/var}"
cd "$ROOT_DIR"

cmake -S "$ROOT_DIR/../../apps/audio" -B "$ROOT_DIR/../../apps/audio/build"
cmake --build "$ROOT_DIR/../../apps/audio/build" --target sister_video_records sister_animation -j 2

for command_name in python3 ffmpeg ffprobe; do
  command -v "$command_name" >/dev/null 2>&1 || {
    echo "Required command not found: $command_name" >&2
    exit 1
  }
done

if [[ ! -x "$VENV_DIR/bin/python" ]]; then
  python3 -m venv "$VENV_DIR"
fi
"$VENV_DIR/bin/python" -m pip install --disable-pip-version-check --quiet -r requirements.txt
mkdir -p "$DATA_DIR/assets" "$DATA_DIR/output"
if [[ ! -f "$DATA_DIR/project.json" ]]; then
  cp project.example.json "$DATA_DIR/project.json"
fi
