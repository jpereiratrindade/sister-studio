#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PID_FILE="$ROOT_DIR/.run/sister-audio.pid"

if [[ ! -f "$PID_FILE" ]]; then
  echo "Sister-Audio is not running."
  exit 0
fi

PID="$(<"$PID_FILE")"
if [[ -n "$PID" ]] && kill -0 "$PID" >/dev/null 2>&1; then
  kill "$PID"
  for _ in $(seq 1 40); do
    if ! kill -0 "$PID" >/dev/null 2>&1 &&
       ! curl -fsS "http://127.0.0.1:${SISTER_AUDIO_PORT:-8013}/api/health" >/dev/null 2>&1; then
      break
    fi
    sleep 0.25
  done
  echo "Stopped Sister-Audio PID ${PID}."
fi
rm -f "$PID_FILE"
