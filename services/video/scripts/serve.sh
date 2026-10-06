#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PORT="${SISTER_VIDEO_PORT:-8014}"
VENV_DIR="${SISTER_VIDEO_VENV_DIR:-$ROOT_DIR/../../var/venvs/video}"
export SISTER_STUDIO_LOCAL_USER_ID="${SISTER_STUDIO_LOCAL_USER_ID:-00000000-0000-4000-8000-000000000001}"
cd "$ROOT_DIR"

mkdir -p .run
./scripts/stop.sh >/dev/null 2>&1 || true
./scripts/bootstrap.sh

SISTER_VIDEO_PORT="$PORT" setsid "$VENV_DIR/bin/python" app.py >.run/sister-video.log 2>&1 &
PID="$!"
echo "$PID" >.run/sister-video.pid

for _ in $(seq 1 30); do
  if curl -fsS "http://127.0.0.1:${PORT}/api/health" >/dev/null 2>&1; then
    echo "Sister-Video running at http://127.0.0.1:${PORT}"
    exit 0
  fi
  sleep 0.25
done

echo "Sister-Video failed to start." >&2
tail -n 80 .run/sister-video.log >&2
exit 1
