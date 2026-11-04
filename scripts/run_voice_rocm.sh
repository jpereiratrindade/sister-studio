#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${VOICE_ROCM_IMAGE:-localhost/sister-studio-voice-rocm:7.2.1}"

exec podman run --rm -i \
  --device=/dev/kfd --device=/dev/dri \
  --group-add keep-groups --security-opt=label=disable --ipc=host \
  -e HIP_VISIBLE_DEVICES="${HIP_VISIBLE_DEVICES:-0}" \
  -e HF_HOME="$ROOT_DIR/var/models/huggingface" \
  -e CHATTERBOX_PT_BR_ROOT="$ROOT_DIR/var/models/chatterbox-pt-br-space" \
  -v "$ROOT_DIR:$ROOT_DIR" -w "$ROOT_DIR" \
  "$IMAGE" "$@"
