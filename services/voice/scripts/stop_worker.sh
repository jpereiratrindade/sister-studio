#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
PID_FILE="$ROOT_DIR/var/run/voice_worker.pid"
SOCK_FILE="$ROOT_DIR/var/run/voice_worker.sock"
CONTAINER_NAME="sister_voice_worker"

if command -v podman >/dev/null 2>&1; then
  podman stop -t 2 "$CONTAINER_NAME" >/dev/null 2>&1 || true
fi

if [[ -f "$PID_FILE" ]]; then
  TARGET="$(<"$PID_FILE")"
  if [[ "$TARGET" =~ ^[0-9]+$ ]] && kill -0 "$TARGET" 2>/dev/null; then
    kill -- "-$TARGET" 2>/dev/null || kill "$TARGET" 2>/dev/null || true
    # Wait for inference threads before a successor binds the same socket.
    for _ in $(seq 1 20); do
      kill -0 "$TARGET" 2>/dev/null || break
      sleep 0.1
    done
    if kill -0 "$TARGET" 2>/dev/null; then
      kill -KILL -- "-$TARGET" 2>/dev/null || kill -KILL "$TARGET" 2>/dev/null || true
    fi
  fi
  rm -f "$PID_FILE"
fi
pkill -f "^[^ ]*python[0-9.]* $ROOT_DIR/services/voice/engines/inference_worker.py( |$)" 2>/dev/null || true

rm -f "$SOCK_FILE"
