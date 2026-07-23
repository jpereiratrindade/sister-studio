#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PID_FILE="$ROOT_DIR/.run/sister-video.pid"

if [[ ! -f "$PID_FILE" ]]; then
  exit 0
fi
PID="$(<"$PID_FILE")"
if [[ "$PID" =~ ^[0-9]+$ ]] && kill -0 "$PID" 2>/dev/null; then
  kill -- "-$PID" 2>/dev/null || kill "$PID" 2>/dev/null || true
  for _ in $(seq 1 40); do
    if ! kill -0 "$PID" 2>/dev/null &&
       ! curl -fsS "http://127.0.0.1:${SISTER_VIDEO_PORT:-8014}/api/health" >/dev/null 2>&1; then
      break
    fi
    sleep 0.25
  done
fi
rm -f "$PID_FILE"
