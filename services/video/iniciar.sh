#!/usr/bin/env bash
set -Eeuo pipefail

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
VENV_DIR="${SISTER_VIDEO_VENV_DIR:-$ROOT_DIR/../../var/venvs/video}"
export SISTER_VIDEO_DATA_DIR="${SISTER_VIDEO_DATA_DIR:-$ROOT_DIR/../../var/video}"
cd "$ROOT_DIR"

for command_name in python3 ffmpeg ffprobe; do
  if ! command -v "$command_name" >/dev/null 2>&1; then
    echo "Erro: '$command_name' não foi encontrado no sistema." >&2
    exit 1
  fi
done

echo "Preparando dependências…"
SISTER_VIDEO_VENV_DIR="$VENV_DIR" ./scripts/bootstrap.sh

PORT="${SISTER_VIDEO_PORT:-8014}"
export SISTER_VIDEO_PORT="$PORT"
URL="http://127.0.0.1:${PORT}"
echo
echo "Sister-Video disponível em: $URL"
echo "Pressione Ctrl+C para encerrar."

if [[ -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]] && command -v xdg-open >/dev/null 2>&1; then
  (sleep 1; xdg-open "$URL" >/dev/null 2>&1 || true) &
fi

exec "$VENV_DIR/bin/python" app.py
