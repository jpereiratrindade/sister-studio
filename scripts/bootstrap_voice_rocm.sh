#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${VOICE_ROCM_IMAGE:-localhost/sister-studio-voice-rocm:7.2.1}"
BASE_IMAGE="docker.io/rocm/pytorch:rocm7.2.1_ubuntu24.04_py3.12_pytorch_release_2.9.1"

for device in /dev/kfd /dev/dri; do
  [ -e "$device" ] || { echo "Erro: dispositivo ROCm ausente: $device" >&2; exit 1; }
done

podman pull "$BASE_IMAGE"
podman build -t "$IMAGE" -f "$ROOT_DIR/services/voice/containers/Containerfile.rocm" "$ROOT_DIR"
"$ROOT_DIR/scripts/run_voice_rocm.sh" python -c \
  'import torch; assert torch.cuda.is_available(); print(torch.cuda.get_device_name(0))'
