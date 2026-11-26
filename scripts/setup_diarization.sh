#!/usr/bin/env bash
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RUNTIME_DIR="$ROOT_DIR/var/tools/diarization"
MODEL_DIR="${SISTER_STUDIO_MODEL_DIR:-$ROOT_DIR/var/models}/diarization"
mkdir -p "$RUNTIME_DIR/include/sherpa-onnx/c-api" "$MODEL_DIR"
download() {
  local target="$1" url="$2" digest="$3"
  if [[ -f "$target" ]] && printf '%s  %s\n' "$digest" "$target" | sha256sum -c - >/dev/null 2>&1; then return; fi
  curl --fail --location --silent --show-error --retry 2 "$url" -o "$target.part"
  printf '%s  %s\n' "$digest" "$target.part" | sha256sum -c -
  mv "$target.part" "$target"
}
download "$RUNTIME_DIR/runtime.tar.bz2" \
  https://github.com/k2-fsa/sherpa-onnx/releases/download/v2.0.3/sherpa-onnx-v2.0.3-linux-x64-shared-lib.tar.bz2 \
  898e710a00ae0ed64e82d8696f65e40969e18c65e664b41fa80c52c4d865bd33
download "$RUNTIME_DIR/include/sherpa-onnx/c-api/c-api.h" \
  https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/v2.0.3/sherpa-onnx/c-api/c-api.h \
  1f738de63a206328253ff471edda96b011fa1bd6f2a028f82967a7761abc2edd
download "$MODEL_DIR/segmentation.tar.bz2" \
  https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-segmentation-models/sherpa-onnx-pyannote-segmentation-3-0.tar.bz2 \
  24615ee884c897d9d2ba09bb4d30da6bb1b15e685065962db5b02e76e4996488
download "$MODEL_DIR/identity-campplus.onnx" \
  https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/3dspeaker_speech_campplus_sv_en_voxceleb_16k.onnx \
  98daf9bcf1c8abf3db374fec4c27a5eda7c58705bb3f180d057b085a72a88bb5
tar -xjf "$RUNTIME_DIR/runtime.tar.bz2" -C "$RUNTIME_DIR" --strip-components=1
tar -xjf "$MODEL_DIR/segmentation.tar.bz2" -C "$MODEL_DIR"
cmake -S "$ROOT_DIR/apps/audio" -B "$ROOT_DIR/apps/audio/build" -G Ninja
cmake --build "$ROOT_DIR/apps/audio/build" --target sister_voice_speakers -j2
"$ROOT_DIR/scripts/setup_neural_diarization.sh"
echo "Motores locais instalados. Referências CAM++ permanecem opcionais."
