#!/usr/bin/env bash
# Build only. No inference, GPU access, downloads or worker restart.
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DESTINATION="$ROOT_DIR/var/tools/gpu/lib"
mkdir -p "$DESTINATION"
TEMPORARY="$DESTINATION/libsister_gpu_control.$$.so"
trap 'rm -f "$TEMPORARY"' EXIT
SOURCE="$ROOT_DIR/packages/media/src/gpu_control.cpp"
INCLUDE="$ROOT_DIR/packages/media/include"
IMAGE="${VOICE_ROCM_IMAGE:-localhost/sister-studio-voice-rocm:7.2.1}"
if command -v podman >/dev/null 2>&1 && podman image exists "$IMAGE"; then
  # Match the inference image ABI; host glibc may be newer than the container.
  podman run --rm --network=none --security-opt=label=disable \
    -v "$ROOT_DIR:$ROOT_DIR" -w "$ROOT_DIR" "$IMAGE" \
    g++ -std=c++20 -O2 -Wall -Wextra -Werror -fPIC -shared -pthread \
    -I "$INCLUDE" "$SOURCE" -o "$TEMPORARY"
else
  c++ -std=c++20 -O2 -Wall -Wextra -Werror -fPIC -shared -pthread \
    -I "$INCLUDE" "$SOURCE" -o "$TEMPORARY"
fi
mv "$TEMPORARY" "$DESTINATION/libsister_gpu_control.so"
echo "Controle GPU compilado; nenhum worker foi reiniciado."
